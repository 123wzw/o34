import os
import json
import zmq
import time
import uuid
import math
import threading
import heapq
from datetime import datetime
from typing import Dict, Any, Optional, List, Tuple
from pathlib import Path
from dataclasses import dataclass, field

from fastapi import FastAPI, HTTPException, BackgroundTasks
from fastapi.middleware.cors import CORSMiddleware
from fastapi.staticfiles import StaticFiles
from pydantic import BaseModel, Field

app = FastAPI(title="Metamaterial Electromagnetic Simulation Platform",
              description="GPU-accelerated FEM solver with WFQ scheduling for metamaterial simulations",
              version="1.1.0")

app.add_middleware(
    CORSMiddleware,
    allow_origins=["*"],
    allow_credentials=True,
    allow_methods=["*"],
    allow_headers=["*"],
)

OUTPUT_DIR = Path("output")
OUTPUT_DIR.mkdir(exist_ok=True)

DEFAULT_WEIGHTS = {
    "critical": float(os.getenv("WFQ_WEIGHT_CRITICAL", "10")),
    "high": float(os.getenv("WFQ_WEIGHT_HIGH", "5")),
    "normal": float(os.getenv("WFQ_WEIGHT_NORMAL", "2")),
    "low": float(os.getenv("WFQ_WEIGHT_LOW", "1"))
}

DEFAULT_QUANTUM = 1.0
MIN_SERVICE_RATIO = 0.05
AGING_THRESHOLD = float(os.getenv("AGING_THRESHOLD_SECONDS", "60"))

@dataclass(order=True)
class WFQTask:
    virtual_finish: float = field(compare=True)
    task_id: str = field(compare=False)
    priority: str = field(compare=False)
    weight: float = field(compare=False)
    arrival_time: float = field(compare=False)
    last_service_time: float = field(compare=False)
    request: Any = field(compare=False, repr=False)

class WeightedFairQueueScheduler:
    def __init__(self, num_workers: int = 2):
        self.num_workers = num_workers
        self.ready_queue: List[WFQTask] = []
        self.tasks: Dict[str, WFQTask] = {}
        self.virtual_time: float = 0.0
        self.last_real_time: float = time.time()
        self.active_tasks: Dict[str, threading.Event] = {}
        self.completed_tasks: int = 0
        self.total_service_time: float = 0.0
        self.service_history: Dict[str, float] = {"critical": 0, "high": 0, "normal": 0, "low": 0}
        self.lock = threading.RLock()
        self.condition = threading.Condition(self.lock)
        self.running: bool = True
        self.workers: List[threading.Thread] = []
        
        self._start_workers()
    
    def _start_workers(self):
        for i in range(self.num_workers):
            t = threading.Thread(target=self._worker_loop, name=f"scheduler-worker-{i}", daemon=True)
            self.workers.append(t)
            t.start()
    
    def _get_priority_weight(self, priority: str) -> float:
        return DEFAULT_WEIGHTS.get(priority, DEFAULT_WEIGHTS["normal"])
    
    def _calculate_estimated_service_time(self, request: Any) -> float:
        if hasattr(request, 'grid_size_x') and hasattr(request, 'grid_size_y') and hasattr(request, 'grid_size_z'):
            nx = request.grid_size_x
            ny = request.grid_size_y
            nz = request.grid_size_z
            use_gpu = request.use_gpu
            num_elements = (nx - 1) * (ny - 1) * (nz - 1)
            base_time = max(1.0, num_elements * 1e-5)
            gpu_factor = 0.3 if use_gpu else 1.0
            return base_time * gpu_factor
        return 5.0
    
    def _update_virtual_time(self):
        now = time.time()
        real_elapsed = now - self.last_real_time
        if real_elapsed > 0 and self.ready_queue:
            total_weight = sum(task.weight for task in self.ready_queue)
            if total_weight > 0:
                self.virtual_time += real_elapsed / total_weight
        self.last_real_time = now
    
    def _apply_aging(self, task: WFQTask) -> float:
        now = time.time()
        wait_time = now - task.arrival_time
        if wait_time > AGING_THRESHOLD:
            aging_factor = 1.0 + (wait_time - AGING_THRESHOLD) * 0.01
            effective_weight = task.weight * aging_factor
            task.virtual_finish = task.last_service_time + (task.virtual_finish - task.last_service_time) * (task.weight / effective_weight)
            return effective_weight
        return task.weight
    
    def submit_task(self, task_id: str, request: Any, priority: str = "normal", weight: Optional[float] = None) -> bool:
        with self.lock:
            if task_id in self.tasks:
                return False
            
            actual_weight = weight if weight and weight > 0 else self._get_priority_weight(priority)
            estimated_service = self._calculate_estimated_service_time(request)
            
            self._update_virtual_time()
            
            task = WFQTask(
                virtual_finish=self.virtual_time + estimated_service / actual_weight,
                task_id=task_id,
                priority=priority,
                weight=actual_weight,
                arrival_time=time.time(),
                last_service_time=self.virtual_time,
                request=request
            )
            
            self.tasks[task_id] = task
            heapq.heappush(self.ready_queue, task)
            
            self.condition.notify_all()
            return True
    
    def get_next_task(self) -> Optional[WFQTask]:
        with self.condition:
            while self.running and not self.ready_queue:
                self.condition.wait(timeout=1.0)
            
            if not self.running and not self.ready_queue:
                return None
            
            if self.ready_queue:
                self._update_virtual_time()
                
                max_aging_effect = 0.0
                selected_idx = 0
                for i, task in enumerate(self.ready_queue):
                    effective_w = self._apply_aging(task)
                    if effective_w > task.weight:
                        heapq.heapify(self.ready_queue)
                        break
                
                task = heapq.heappop(self.ready_queue)
                self._update_virtual_time()
                task.last_service_time = self.virtual_time
                
                return task
            
            return None
    
    def mark_task_completed(self, task_id: str, service_time: float):
        with self.lock:
            if task_id in self.tasks:
                task = self.tasks[task_id]
                self.service_history[task.priority] += service_time
                self.total_service_time += service_time
                self.completed_tasks += 1
                del self.tasks[task_id]
    
    def cancel_task(self, task_id: str) -> bool:
        with self.lock:
            if task_id in self.tasks:
                task = self.tasks[task_id]
                if task in self.ready_queue:
                    self.ready_queue.remove(task)
                    heapq.heapify(self.ready_queue)
                del self.tasks[task_id]
                return True
            return False
    
    def get_queue_status(self) -> Dict[str, Any]:
        with self.lock:
            total_weight = sum(t.weight for t in self.ready_queue)
            priority_counts = {"critical": 0, "high": 0, "normal": 0, "low": 0}
            wait_times = {"critical": [], "high": [], "normal": [], "low": []}
            now = time.time()
            
            for t in self.ready_queue:
                priority_counts[t.priority] = priority_counts.get(t.priority, 0) + 1
                wait_times[t.priority].append(now - t.arrival_time)
            
            avg_wait = {}
            for prio, times in wait_times.items():
                avg_wait[prio] = sum(times) / len(times) if times else 0
            
            fair_share = {}
            total_hist = sum(self.service_history.values()) if sum(self.service_history.values()) > 0 else 1
            for prio in DEFAULT_WEIGHTS:
                actual_ratio = self.service_history.get(prio, 0) / total_hist
                ideal_ratio = DEFAULT_WEIGHTS[prio] / sum(DEFAULT_WEIGHTS.values())
                fairness = actual_ratio / ideal_ratio if ideal_ratio > 0 else 0
                fair_share[prio] = {
                    "service_time": self.service_history.get(prio, 0),
                    "actual_ratio": actual_ratio,
                    "ideal_ratio": ideal_ratio,
                    "fairness_index": fairness
                }
            
            return {
                "scheduler": {
                    "virtual_time": self.virtual_time,
                    "active_workers": len([e for e in self.active_tasks.values() if not e.is_set()]),
                    "max_workers": self.num_workers,
                    "total_completed": self.completed_tasks,
                    "total_service_time": self.total_service_time
                },
                "queues": {
                    "total_queued": len(self.ready_queue),
                    "total_weight": total_weight,
                    "priority_counts": priority_counts,
                    "avg_wait_time": avg_wait
                },
                "fairness": fair_share
            }
    
    def stop(self):
        with self.condition:
            self.running = False
            self.condition.notify_all()
        
        for t in self.workers:
            if t.is_alive():
                t.join(timeout=5.0)
    
    def _worker_loop(self):
        thread_name = threading.current_thread().name
        print(f"[Scheduler] Worker {thread_name} started")
        
        while self.running:
            task = self.get_next_task()
            if task is None:
                continue
            
            task_id = task.task_id
            start_time = time.time()
            completion_event = threading.Event()
            
            with self.lock:
                self.active_tasks[task_id] = completion_event
            
            if task_id in tasks:
                tasks[task_id].status = "running"
                tasks[task_id].progress = 0.1
            
            print(f"[Scheduler] {thread_name} executing task {task_id} (priority={task.priority}, weight={task.weight:.2f})")
            
            try:
                result = run_simulation(task_id, task.request)
                service_time = time.time() - start_time
                
                with self.lock:
                    self.mark_task_completed(task_id, service_time)
                
                if task_id in tasks:
                    if result and result.get("status") == "completed":
                        tasks[task_id].status = "completed"
                        tasks[task_id].result = result
                        tasks[task_id].completed_at = datetime.now().isoformat()
                        tasks[task_id].progress = 1.0
                        print(f"[Scheduler] {thread_name} completed task {task_id} in {service_time:.2f}s")
                    else:
                        tasks[task_id].status = "failed"
                        tasks[task_id].message = result.get("message", "Simulation failed") if result else "Simulation failed"
                        tasks[task_id].completed_at = datetime.now().isoformat()
                        print(f"[Scheduler] {thread_name} task {task_id} failed in {service_time:.2f}s")
            
            except Exception as e:
                service_time = time.time() - start_time
                print(f"[Scheduler] {thread_name} task {task_id} exception: {e}")
                
                with self.lock:
                    self.mark_task_completed(task_id, service_time)
                
                if task_id in tasks:
                    tasks[task_id].status = "failed"
                    tasks[task_id].message = str(e)
                    tasks[task_id].completed_at = datetime.now().isoformat()
            
            finally:
                completion_event.set()
                with self.lock:
                    if task_id in self.active_tasks:
                        del self.active_tasks[task_id]

class ZMQClient:
    def __init__(self, address: str = "tcp://localhost:5555"):
        self.address = address
        self.context = zmq.Context()
        self.socket = None
        self.lock = threading.Lock()
        self._connect()

    def _connect(self):
        if self.socket:
            self.socket.close()
        self.socket = self.context.socket(zmq.REQ)
        self.socket.setsockopt(zmq.RCVTIMEO, 300000)
        self.socket.setsockopt(zmq.SNDTIMEO, 10000)
        self.socket.connect(self.address)
        print(f"[Backend] Connected to ZMQ server at {self.address}")

    def send_request(self, request: Dict[str, Any], timeout: int = 300) -> Dict[str, Any]:
        with self.lock:
            try:
                request_json = json.dumps(request)
                self.socket.send_string(request_json)
                
                poller = zmq.Poller()
                poller.register(self.socket, zmq.POLLIN)
                socks = dict(poller.poll(timeout * 1000))
                
                if self.socket in socks and socks[self.socket] == zmq.POLLIN:
                    response = self.socket.recv_string()
                    return json.loads(response)
                else:
                    raise TimeoutError("ZMQ request timed out")
                    
            except zmq.ZMQError as e:
                print(f"[Backend] ZMQ error: {e}")
                self._connect()
                raise
            except Exception as e:
                print(f"[Backend] Request error: {e}")
                self._connect()
                raise

zmq_client = ZMQClient(os.getenv("ZMQ_ADDRESS", "tcp://localhost:5555"))

num_workers = int(os.getenv("SCHEDULER_WORKERS", "2"))
scheduler = WeightedFairQueueScheduler(num_workers=num_workers)

class Material(BaseModel):
    epsilon_r: float = Field(1.0, description="Relative permittivity")
    mu_r: float = Field(1.0, description="Relative permeability")
    conductivity: float = Field(0.0, description="Conductivity (S/m)")

class Element(BaseModel):
    nodes: list[int] = Field(..., description="Node indices")
    material_id: int = Field(0, description="Material ID")

class SimulationRequest(BaseModel):
    frequency: float = Field(1e9, description="Simulation frequency (Hz)")
    num_time_steps: int = Field(100, description="Number of time steps")
    time_step: float = Field(1e-12, description="Time step size (s)")
    boundary_condition: str = Field("PEC", description="Boundary condition (PEC, PML)")
    use_gpu: bool = Field(False, description="Enable GPU acceleration")
    cuda_device: int = Field(0, description="CUDA device ID")
    grid_size_x: int = Field(10, description="Grid size in X")
    grid_size_y: int = Field(10, description="Grid size in Y")
    grid_size_z: int = Field(10, description="Grid size in Z")
    cell_size: float = Field(0.01, description="Cell size (m)")
    nodes: Optional[list[list[float]]] = Field(None, description="Custom node coordinates")
    elements: Optional[list[Element]] = Field(None, description="Custom elements")
    materials: Optional[list[Material]] = Field(None, description="Custom materials")
    include_field_data: bool = Field(True, description="Include field data in response")
    geometry_type: str = Field("structured", description="Geometry type")
    priority: str = Field("normal", description="Task priority: critical, high, normal, low")
    weight: Optional[float] = Field(None, description="Custom scheduling weight (overrides priority)")
    user_id: Optional[str] = Field(None, description="User ID for fairness tracking")

class SimulationResponse(BaseModel):
    task_id: str
    status: str
    created_at: str

class TaskStatus(BaseModel):
    task_id: str
    status: str
    progress: float
    message: Optional[str]
    result: Optional[Dict[str, Any]]
    created_at: str
    completed_at: Optional[str]
    priority: Optional[str]
    weight: Optional[float]
    queue_position: Optional[int]
    estimated_wait: Optional[float]

tasks: Dict[str, TaskStatus] = {}

def run_simulation(task_id: str, request: SimulationRequest) -> Optional[Dict[str, Any]]:
    try:
        zmq_request = {
            "type": "simulation",
            "priority": request.priority,
            "weight": request.weight,
            "user_id": request.user_id,
            "frequency": request.frequency,
            "num_time_steps": request.num_time_steps,
            "time_step": request.time_step,
            "boundary_condition": request.boundary_condition,
            "use_gpu": request.use_gpu,
            "cuda_device": request.cuda_device,
            "grid_size_x": request.grid_size_x,
            "grid_size_y": request.grid_size_y,
            "grid_size_z": request.grid_size_z,
            "cell_size": request.cell_size,
            "include_field_data": request.include_field_data,
            "output_dir": str(OUTPUT_DIR)
        }
        
        if request.nodes:
            zmq_request["nodes"] = request.nodes
        
        if request.elements:
            zmq_request["elements"] = [e.model_dump() for e in request.elements]
        
        if request.materials:
            zmq_request["materials"] = [m.model_dump() for m in request.materials]
        
        cuda_devices = os.getenv("CUDA_VISIBLE_DEVICES", "")
        if cuda_devices:
            print(f"[Backend] CUDA_VISIBLE_DEVICES={cuda_devices}")
        
        result = zmq_client.send_request(zmq_request, timeout=600)
        
        return result
        
    except Exception as e:
        print(f"[Backend] Task {task_id} failed: {e}")
        return {"status": "failed", "message": str(e)}

@app.get("/")
async def root():
    return {
        "name": "Metamaterial Simulation Platform",
        "version": "1.0.0",
        "endpoints": {
            "POST /simulation": "Submit simulation task",
            "GET /simulation/{task_id}": "Get task status",
            "GET /status": "Server status",
            "GET /health": "Health check"
        }
    }

@app.post("/simulation", response_model=SimulationResponse, status_code=202)
async def create_simulation(request: SimulationRequest):
    task_id = str(uuid.uuid4())
    
    if request.priority not in ["critical", "high", "normal", "low"]:
        raise HTTPException(status_code=400, detail=f"Invalid priority. Must be one of: critical, high, normal, low")
    
    if request.weight is not None and request.weight <= 0:
        raise HTTPException(status_code=400, detail="Weight must be positive")
    
    tasks[task_id] = TaskStatus(
        task_id=task_id,
        status="queued",
        progress=0.0,
        message=f"Task queued with {request.priority} priority",
        result=None,
        created_at=datetime.now().isoformat(),
        completed_at=None,
        priority=request.priority,
        weight=request.weight,
        queue_position=None,
        estimated_wait=None
    )
    
    success = scheduler.submit_task(task_id, request, priority=request.priority, weight=request.weight)
    if not success:
        raise HTTPException(status_code=500, detail="Failed to submit task to scheduler")
    
    queue_status = scheduler.get_queue_status()
    queue_pos = queue_status["queues"]["total_queued"]
    tasks[task_id].queue_position = queue_pos
    
    avg_wait = queue_status["queues"]["avg_wait_time"].get(request.priority, 0)
    tasks[task_id].estimated_wait = avg_wait
    
    print(f"[Backend] Task {task_id} created with priority={request.priority}, "
          f"weight={tasks[task_id].weight}, queue_position={queue_pos}")
    
    return SimulationResponse(
        task_id=task_id,
        status="queued",
        created_at=tasks[task_id].created_at
    )

@app.get("/simulation/{task_id}", response_model=TaskStatus)
async def get_simulation_status(task_id: str):
    if task_id not in tasks:
        raise HTTPException(status_code=404, detail="Task not found")
    
    if tasks[task_id].status == "queued":
        queue_status = scheduler.get_queue_status()
        with scheduler.lock:
            queued_ids = [t.task_id for t in scheduler.ready_queue]
            if task_id in queued_ids:
                tasks[task_id].queue_position = queued_ids.index(task_id) + 1
    
    return tasks[task_id]

@app.delete("/simulation/{task_id}")
async def cancel_simulation(task_id: str):
    if task_id not in tasks:
        raise HTTPException(status_code=404, detail="Task not found")
    
    if tasks[task_id].status == "running":
        raise HTTPException(status_code=400, detail="Cannot cancel a running task")
    
    if tasks[task_id].status == "queued":
        success = scheduler.cancel_task(task_id)
        if success:
            tasks[task_id].status = "cancelled"
            tasks[task_id].message = "Task cancelled by user"
            return {"status": "success", "message": "Task cancelled"}
    
    raise HTTPException(status_code=400, detail=f"Cannot cancel task with status: {tasks[task_id].status}")

@app.get("/simulation")
async def list_simulations():
    return {
        "total": len(tasks),
        "tasks": [
            {
                "task_id": t.task_id,
                "status": t.status,
                "progress": t.progress,
                "created_at": t.created_at
            }
            for t in tasks.values()
        ]
    }

@app.get("/scheduler/status")
async def get_scheduler_status():
    status = scheduler.get_queue_status()
    return status

@app.get("/scheduler/weights")
async def get_scheduler_weights():
    return {
        "default_weights": DEFAULT_WEIGHTS,
        "aging_threshold_seconds": AGING_THRESHOLD,
        "min_service_ratio": MIN_SERVICE_RATIO,
        "description": "Critical gets 10x weight, High 5x, Normal 2x, Low 1x. Total weight sum = 18."
    }

@app.post("/scheduler/weights")
async def update_scheduler_weights(weights: Dict[str, float]):
    global DEFAULT_WEIGHTS
    required_priorities = ["critical", "high", "normal", "low"]
    for p in required_priorities:
        if p not in weights:
            raise HTTPException(status_code=400, detail=f"Missing weight for priority: {p}")
        if weights[p] <= 0:
            raise HTTPException(status_code=400, detail=f"Weight for {p} must be positive")
    
    DEFAULT_WEIGHTS.update(weights)
    return {"status": "success", "new_weights": DEFAULT_WEIGHTS}

@app.get("/status")
async def get_status():
    try:
        result = zmq_client.send_request({"type": "status"}, timeout=5)
        queue_status = scheduler.get_queue_status()
        
        return {
            "backend": "running",
            "solver_connected": True,
            "solver_status": result,
            "cuda_visible_devices": os.getenv("CUDA_VISIBLE_DEVICES", ""),
            "scheduler": queue_status["scheduler"],
            "queues": queue_status["queues"],
            "fairness": queue_status["fairness"],
            "active_tasks": sum(1 for t in tasks.values() if t.status == "running"),
            "queued_tasks": sum(1 for t in tasks.values() if t.status == "queued"),
            "completed_tasks": sum(1 for t in tasks.values() if t.status == "completed"),
            "failed_tasks": sum(1 for t in tasks.values() if t.status == "failed")
        }
    except Exception as e:
        queue_status = scheduler.get_queue_status()
        return {
            "backend": "running",
            "solver_connected": False,
            "solver_error": str(e),
            "cuda_visible_devices": os.getenv("CUDA_VISIBLE_DEVICES", ""),
            "scheduler": queue_status["scheduler"],
            "queues": queue_status["queues"],
            "fairness": queue_status["fairness"]
        }

@app.get("/health")
async def health_check():
    return {"status": "healthy"}

@app.get("/solver/ping")
async def solver_ping():
    try:
        result = zmq_client.send_request({"type": "ping"}, timeout=5)
        return result
    except Exception as e:
        raise HTTPException(status_code=503, detail=f"Solver not reachable: {e}")

if __name__ == "__main__":
    import uvicorn
    host = os.getenv("HOST", "0.0.0.0")
    port = int(os.getenv("PORT", "8000"))
    print(f"[Backend] Starting server on {host}:{port}")
    uvicorn.run(app, host=host, port=port)
