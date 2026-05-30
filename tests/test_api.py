#!/usr/bin/env python3
import sys
import os
import json
import time
import zmq
import requests
import numpy as np

API_BASE = "http://localhost:8000"
ZMQ_ADDRESS = "tcp://localhost:5555"

def test_zmq_connection():
    print("Testing ZMQ connection...")
    context = zmq.Context()
    socket = context.socket(zmq.REQ)
    socket.setsockopt(zmq.RCVTIMEO, 5000)
    socket.connect(ZMQ_ADDRESS)
    
    try:
        socket.send_string(json.dumps({"type": "ping"}))
        response = json.loads(socket.recv_string())
        print(f"  ZMQ Ping: {response}")
        assert response.get("status") == "ok"
        print("  ✓ ZMQ connection working")
    except Exception as e:
        print(f"  ✗ ZMQ connection failed: {e}")
        return False
    finally:
        socket.close()
        context.term()
    return True

def test_backend_health():
    print("\nTesting backend health...")
    try:
        response = requests.get(f"{API_BASE}/health", timeout=5)
        assert response.status_code == 200
        data = response.json()
        print(f"  Health: {data}")
        assert data.get("status") == "healthy"
        print("  ✓ Backend healthy")
        return True
    except Exception as e:
        print(f"  ✗ Backend health check failed: {e}")
        return False

def test_backend_status():
    print("\nTesting backend status...")
    try:
        response = requests.get(f"{API_BASE}/status", timeout=5)
        assert response.status_code == 200
        data = response.json()
        print(f"  Status: {json.dumps(data, indent=2)}")
        print("  ✓ Status endpoint working")
        return True
    except Exception as e:
        print(f"  ✗ Status endpoint failed: {e}")
        return False

def test_simulation_submission():
    print("\nTesting simulation submission...")
    try:
        request = {
            "frequency": 1e9,
            "num_time_steps": 10,
            "time_step": 1e-12,
            "boundary_condition": "PEC",
            "use_gpu": False,
            "cuda_device": 0,
            "grid_size_x": 5,
            "grid_size_y": 5,
            "grid_size_z": 5,
            "cell_size": 0.01,
            "include_field_data": True,
            "geometry_type": "structured"
        }
        
        response = requests.post(
            f"{API_BASE}/simulation",
            json=request,
            timeout=10
        )
        assert response.status_code == 202
        data = response.json()
        task_id = data["task_id"]
        print(f"  Task submitted: {task_id}")
        print(f"  Status: {data['status']}")
        assert data["status"] == "queued"
        
        max_attempts = 30
        for i in range(max_attempts):
            response = requests.get(
                f"{API_BASE}/simulation/{task_id}",
                timeout=5
            )
            data = response.json()
            print(f"  Progress: {data['progress']*100:.1f}% - {data['status']}")
            
            if data["status"] == "completed":
                print("  ✓ Simulation completed")
                print(f"  Nodes: {data['result']['num_nodes']}")
                print(f"  Elements: {data['result']['num_elements']}")
                print(f"  Compute time: {data['result']['computation_time']:.4f}s")
                print(f"  VTK file: {data['result']['vtk_file']}")
                
                assert data["result"]["converged"] == True
                assert data["result"]["num_nodes"] == 125
                assert data["result"]["num_elements"] == 64
                
                return True
            elif data["status"] == "failed":
                print(f"  ✗ Simulation failed: {data.get('message', 'Unknown error')}")
                return False
            
            time.sleep(2)
        
        print("  ✗ Simulation timed out")
        return False
        
    except Exception as e:
        print(f"  ✗ Simulation submission failed: {e}")
        import traceback
        traceback.print_exc()
        return False

def test_vtk_output():
    print("\nTesting VTK output format...")
    
    output_dir = "output"
    vtk_files = [f for f in os.listdir(output_dir) if f.endswith(".vtk")]
    
    if not vtk_files:
        print("  No VTK files found, skipping test")
        return True
    
    latest_vtk = max(vtk_files, key=lambda f: os.path.getctime(os.path.join(output_dir, f)))
    vtk_path = os.path.join(output_dir, latest_vtk)
    
    print(f"  Checking: {vtk_path}")
    
    with open(vtk_path, 'r') as f:
        content = f.read()
    
    checks = [
        ("# vtk DataFile Version", "VTK version header"),
        ("DATASET UNSTRUCTURED_GRID", "Unstructured grid"),
        ("POINTS", "Points data"),
        ("CELLS", "Cells data"),
        ("CELL_TYPES", "Cell types"),
        ("E_magnitude", "E-field magnitude"),
        ("H_magnitude", "H-field magnitude"),
        ("E_field_real", "E-field real component"),
    ]
    
    all_passed = True
    for check_str, desc in checks:
        if check_str in content:
            print(f"  ✓ Found: {desc}")
        else:
            print(f"  ✗ Missing: {desc}")
            all_passed = False
    
    lines = content.split('\n')
    for i, line in enumerate(lines[:5]):
        print(f"  Line {i+1}: {line}")
    
    return all_passed

def test_gpu_environment():
    print("\nChecking GPU environment...")
    
    cuda_devices = os.environ.get("CUDA_VISIBLE_DEVICES", "")
    print(f"  CUDA_VISIBLE_DEVICES: {cuda_devices or 'not set'}")
    
    try:
        import subprocess
        result = subprocess.run(
            ["nvidia-smi", "--query-gpu=name,memory.total", "--format=csv,noheader"],
            capture_output=True, text=True, timeout=5
        )
        if result.returncode == 0:
            print(f"  NVIDIA GPUs found:\n{result.stdout}")
            print("  ✓ GPU environment detected")
            return True
        else:
            print("  No NVIDIA GPU detected (running on CPU only)")
            return True
    except Exception as e:
        print(f"  GPU check: {e}")
        print("  Running on CPU only")
        return True

def main():
    print("=" * 60)
    print("  Metamaterial Simulation Platform - Test Suite")
    print("=" * 60)
    
    results = []
    
    results.append(("GPU Environment", test_gpu_environment()))
    results.append(("Backend Health", test_backend_health()))
    results.append(("Backend Status", test_backend_status()))
    results.append(("ZMQ Connection", test_zmq_connection()))
    results.append(("Simulation Submission", test_simulation_submission()))
    results.append(("VTK Output Format", test_vtk_output()))
    
    print("\n" + "=" * 60)
    print("  Test Summary")
    print("=" * 60)
    
    passed = sum(1 for _, result in results if result)
    total = len(results)
    
    for name, result in results:
        status = "✓ PASS" if result else "✗ FAIL"
        print(f"  {status:10} {name}")
    
    print("\n" + "=" * 60)
    print(f"  Total: {passed}/{total} tests passed")
    print("=" * 60)
    
    return 0 if passed == total else 1

if __name__ == "__main__":
    sys.exit(main())
