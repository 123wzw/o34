import os
import json
import subprocess
import tempfile
from pathlib import Path
from typing import Dict, Any, Optional

class MatlabClient:
    def __init__(self, matlab_executable: str = "matlab"):
        self.matlab_executable = matlab_executable
        self.script_dir = Path(__file__).parent.parent / "matlab"

    def _check_available(self) -> bool:
        try:
            result = subprocess.run(
                [self.matlab_executable, "-batch", "disp('MATLAB available'); exit;"],
                capture_output=True,
                text=True,
                timeout=30
            )
            return result.returncode == 0
        except Exception:
            return False

    def generate_mesh(self, geometry_type: str, params: Dict[str, Any]) -> Dict[str, Any]:
        print(f"[Matlab] Generating {geometry_type} mesh...")
        
        script = f"""
        addpath('{self.script_dir}');
        
        params = struct();
        """
        
        for key, value in params.items():
            if isinstance(value, str):
                script += f"params.{key} = '{value}';\n"
            else:
                script += f"params.{key} = {value};\n"
        
        script += f"""
        [nodes, elements, materials] = generate_mesh('{geometry_type}', params);
        
        mesh_data = struct();
        mesh_data.nodes = num2cell(nodes, 2);
        
        mat_struct = struct();
        mat_struct.epsilon_r = num2cell(materials(:, 1));
        mat_struct.mu_r = num2cell(materials(:, 2));
        mat_struct.conductivity = num2cell(materials(:, 3));
        mesh_data.materials = mat_struct;
        
        elem_list = cell(size(elements, 1), 1);
        for e = 1:size(elements, 1)
            elem_list{{e}} = struct(...
                'id', elements(e, 1), ...
                'material_id', elements(e, 2), ...
                'nodes', num2cell(elements(e, 3:end)) ...
            );
        end
        mesh_data.elements = elem_list;
        
        json_str = jsonencode(mesh_data);
        fid = fopen(getenv('MESH_OUTPUT_FILE'), 'w');
        fprintf(fid, '%s', json_str);
        fclose(fid);
        
        fprintf('Mesh generated: %d nodes, %d elements\\n', size(nodes, 1), size(elements, 1));
        exit;
        """
        
        with tempfile.NamedTemporaryFile(mode='w', suffix='.m', delete=False) as f:
            f.write(script)
            script_file = f.name
        
        output_file = tempfile.NamedTemporaryFile(mode='r', suffix='.json', delete=False)
        output_file.close()
        
        try:
            env = os.environ.copy()
            env['MESH_OUTPUT_FILE'] = output_file.name
            
            result = subprocess.run(
                [self.matlab_executable, "-batch", f"run('{script_file}')"],
                capture_output=True,
                text=True,
                timeout=300,
                env=env
            )
            
            if result.returncode != 0:
                print(f"[Matlab] STDOUT: {result.stdout}")
                print(f"[Matlab] STDERR: {result.stderr}")
                raise RuntimeError(f"MATLAB execution failed: {result.stderr}")
            
            with open(output_file.name, 'r') as f:
                mesh_data = json.load(f)
            
            print(f"[Matlab] Mesh generated successfully")
            return mesh_data
            
        finally:
            os.unlink(script_file)
            os.unlink(output_file.name)

    def run_matlab_script(self, script_content: str, timeout: int = 300) -> str:
        with tempfile.NamedTemporaryFile(mode='w', suffix='.m', delete=False) as f:
            f.write(script_content)
            script_file = f.name
        
        try:
            result = subprocess.run(
                [self.matlab_executable, "-batch", f"run('{script_file}')"],
                capture_output=True,
                text=True,
                timeout=timeout
            )
            
            if result.returncode != 0:
                raise RuntimeError(f"MATLAB execution failed: {result.stderr}")
            
            return result.stdout
            
        finally:
            os.unlink(script_file)

if __name__ == "__main__":
    client = MatlabClient()
    
    if client._check_available():
        print("MATLAB is available")
        
        params = {
            "grid_size_x": 10,
            "grid_size_y": 10,
            "grid_size_z": 5,
            "cell_size": 0.01
        }
        
        mesh = client.generate_mesh("structured", params)
        print(f"Generated mesh with {len(mesh['nodes'])} nodes")
    else:
        print("MATLAB is not available, using built-in mesh generation")
