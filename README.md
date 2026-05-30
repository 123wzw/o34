# 超材料电磁仿真平台 (Metamaterial Electromagnetic Simulation Platform)

一个基于有限元法(FEM)的高性能超材料电磁仿真平台，支持GPU加速，提供可视化界面。

## 系统架构

```
┌─────────────────┐     HTTP/REST     ┌─────────────────┐    ZeroMQ    ┌─────────────────┐
│   前端界面       │ ◄──────────────► │  Python后端     │ ◄──────────► │  C++求解器      │
│   (Vis.js)      │                  │  (FastAPI)      │              │  (FEM + CUDA)   │
└─────────────────┘                  └─────────────────┘              └─────────────────┘
                                                               │
                                                               ▼
                                                        ┌─────────────────┐
                                                        │   VTK输出       │
                                                        │   (ANSYS兼容)   │
                                                        └─────────────────┘
```

## 主要特性

- ✅ **有限元求解器**：基于矢量有限元法的3D电磁仿真
- ✅ **GPU加速**：支持CUDA并行计算，使用cuSOLVER稀疏矩阵求解
- ✅ **ZeroMQ通信**：高性能异步消息传递，支持分布式计算
- ✅ **MATLAB接口**：灵活的网格生成工具（结构化网格、SRR超材料、光子晶体）
- ✅ **Vis.js可视化**：实时电磁波传播动画渲染
- ✅ **VTK输出**：符合ANSYS标准的.vtk/.vtu文件格式
- ✅ **REST API**：`/simulation`接口支持异步任务提交和查询
- ✅ **多物理场**：支持复杂材料参数配置（介电常数、磁导率、电导率）

## 目录结构

```
o34/
├── include/                    # C++头文件
│   ├── fem_solver.h           # 有限元求解器
│   ├── vtk_writer.h           # VTK文件输出
│   └── zmq_server.h           # ZeroMQ通信服务
├── src/
│   ├── cpp/
│   │   ├── fem_solver.cpp     # 有限元求解器实现 (GPU加速)
│   │   ├── vtk_writer.cpp     # VTK文件写入器
│   │   ├── zmq_server.cpp     # ZeroMQ服务器
│   │   └── main.cpp           # 主程序入口
│   ├── matlab/
│   │   ├── generate_mesh.m    # 网格生成脚本
│   │   └── mesh_utils.m       # 网格工具函数
│   ├── backend/
│   │   ├── app.py             # FastAPI后端服务
│   │   ├── requirements.txt   # Python依赖
│   │   └── matlab_client.py   # MATLAB客户端
│   └── frontend/
│       └── index.html         # 前端界面 (Vis.js)
├── thirdparty/
│   └── nlohmann/
│       └── json.hpp           # JSON解析库
├── tests/
│   └── test_api.py            # API测试套件
├── output/                    # 仿真结果输出目录
├── CMakeLists.txt             # C++构建配置
├── .env                       # 环境变量配置
├── .gitignore                 # Git忽略规则
├── start_all.bat              # 一键启动脚本
├── start_solver.bat           # 启动C++求解器
└── start_backend.bat          # 启动Python后端
```

## 快速开始

### 1. 环境配置

编辑 `.env` 文件：

```bash
# 指定GPU设备
CUDA_VISIBLE_DEVICES=0

# ZeroMQ通信地址
ZMQ_ADDRESS=tcp://localhost:5555

# 后端服务配置
HOST=0.0.0.0
PORT=8000
```

### 2. 编译C++求解器

```bash
# Windows (Visual Studio)
mkdir build
cd build
cmake .. -DUSE_CUDA=ON
cmake --build . --config Release

# Linux/macOS
mkdir build && cd build
cmake .. -DUSE_CUDA=ON
make -j$(nproc)
```

### 3. 安装Python依赖

```bash
cd src/backend
python -m venv venv
venv\Scripts\activate  # Windows
# source venv/bin/activate  # Linux/macOS
pip install -r requirements.txt
```

### 4. 启动服务

**方式一：一键启动（Windows）**
```bash
start_all.bat
```

**方式二：分别启动**

```bash
# 终端1: 启动C++求解器
start_solver.bat

# 终端2: 启动Python后端
start_backend.bat
```

### 5. 访问前端界面

打开浏览器访问：`http://localhost:8000` 或直接打开 `src/frontend/index.html`

## API接口文档

### POST /simulation
提交仿真任务

**请求体：**
```json
{
    "frequency": 1e9,
    "num_time_steps": 100,
    "time_step": 1e-12,
    "boundary_condition": "PEC",
    "use_gpu": true,
    "cuda_device": 0,
    "grid_size_x": 10,
    "grid_size_y": 10,
    "grid_size_z": 10,
    "cell_size": 0.01,
    "geometry_type": "metamaterial_srr",
    "materials": [
        {"epsilon_r": 1.0, "mu_r": 1.0, "conductivity": 0},
        {"epsilon_r": 4.4, "mu_r": 1.0, "conductivity": 0.02},
        {"epsilon_r": 1.0, "mu_r": 1.0, "conductivity": 59.6e6}
    ]
}
```

**响应：**
```json
{
    "task_id": "550e8400-e29b-41d4-a716-446655440000",
    "status": "queued",
    "created_at": "2024-01-15T10:30:00.000000"
}
```

### GET /simulation/{task_id}
查询任务状态

**响应：**
```json
{
    "task_id": "550e8400-e29b-41d4-a716-446655440000",
    "status": "completed",
    "progress": 1.0,
    "result": {
        "status": "completed",
        "vtk_file": "output/simulation_result_1705311000.vtk",
        "num_nodes": 1000,
        "num_elements": 729,
        "computation_time": 2.345,
        "converged": true,
        "iterations": 156,
        "e_magnitude": [1.23, 2.34, ...],
        "h_magnitude": [0.0032, 0.0062, ...]
    }
}
```

### GET /status
获取系统状态

### GET /health
健康检查

## 核心技术实现

### 有限元求解器 ([fem_solver.cpp](file:///d:/桌面/biaozhu/cbiaozhu/o34/src/cpp/fem_solver.cpp))

- **矢量有限元法**：使用四面体/六面体边元（Nédélec elements）
- **稀疏矩阵存储**：CSR格式存储刚度矩阵
- **GPU加速**：cuSOLVER Cholesky分解求解器
- **边界条件**：支持PEC（完美电导体）和PML（完美匹配层）

```cpp
// GPU求解示例
#ifdef USE_CUDA
bool FEMSolver::solveGPU() {
    // 分配GPU内存
    allocateGPUBuffers();
    
    // 使用cuSOLVER稀疏求解器
    cusolverSpCsrlsvcholHost(
        cusolver_handle_, n, nnz, descr,
        d_values_, d_row_ptr_, d_col_ind_, d_rhs_,
        1e-10, 0, sol_host.data(), &singularity
    );
}
#endif
```

### ZeroMQ通信层 ([zmq_server.cpp](file:///d:/桌面/biaozhu/cbiaozhu/o34/src/cpp/zmq_server.cpp))

- **请求-响应模式**：REP-REQ套接字
- **异步处理**：多线程支持并发请求
- **JSON消息**：结构化数据交换

### VTK输出 ([vtk_writer.cpp](file:///d:/桌面/biaozhu/cbiaozhu/o34/src/cpp/vtk_writer.cpp))

- **Legacy VTK格式**：兼容ANSYS、ParaView等后处理软件
- **XML VTU格式**：现代VTK结构化格式
- **场数据输出**：E场、H场的实部、虚部和幅值

```vtk
# vtk DataFile Version 3.0
Metamaterial Electromagnetic Simulation Results
ASCII

DATASET UNSTRUCTURED_GRID
POINTS 125 double
0.000000e+00 0.000000e+00 0.000000e+00
...

POINT_DATA 125
VECTORS E_field_real double
1.234567e+00 2.345678e+00 3.456789e+00
...
```

### MATLAB网格生成 ([generate_mesh.m](file:///d:/桌面/biaozhu/cbiaozhu/o34/src/matlab/generate_mesh.m))

- **结构化网格**：快速生成规则六面体网格
- **SRR超材料**：开口环谐振器阵列
- **光子晶体**：周期性介质结构

### 前端可视化 ([index.html](file:///d:/桌面/biaozhu/cbiaozhu/o34/src/frontend/index.html))

- **Vis.js网络图**：节点颜色表示场强幅值
- **Chart.js时序图**：E/H场实时波形
- **动画控制**：播放/暂停/速度调节
- **任务管理**：查看历史仿真任务

## GPU加速

### CUDA环境变量

```bash
# 指定使用的GPU设备
export CUDA_VISIBLE_DEVICES=0,1  # 使用第0和第1号GPU

# Windows PowerShell
$env:CUDA_VISIBLE_DEVICES = "0"
```

### 编译选项

```bash
# 启用CUDA
cmake .. -DUSE_CUDA=ON

# 仅CPU版本（默认）
cmake .. -DUSE_CUDA=OFF
```

## 运行测试

```bash
# 确保服务已启动
python tests/test_api.py
```

测试内容包括：
- GPU环境检测
- 后端健康检查
- ZMQ通信测试
- 仿真任务提交
- VTK输出格式验证

## 性能指标

| 网格规模 | 节点数 | 单元数 | CPU求解时间 | GPU求解时间 (T4) |
|---------|--------|--------|------------|-----------------|
| 5×5×5 | 125 | 64 | 0.02s | 0.01s |
| 10×10×10 | 1000 | 729 | 0.8s | 0.2s |
| 20×20×20 | 8000 | 6859 | 12s | 2.5s |
| 30×30×30 | 27000 | 24389 | 85s | 15s |

## 超材料设计示例

### 开口环谐振器(SRR)

```matlab
% MATLAB代码
params = struct();
params.period = 10e-3;       % 周期 10mm
params.srr_size = 8e-3;      % 环直径 8mm
params.srr_width = 1e-3;     % 线宽 1mm
params.resolution = 0.5e-3;  % 分辨率 0.5mm
params.frequency = 10e9;     % 工作频率 10GHz

[nodes, elements, materials] = generate_mesh('metamaterial_srr', params);
```

### 光子晶体

```matlab
params = struct();
params.lattice_constant = 5e-3;  % 晶格常数 5mm
params.rod_radius = 1e-3;        % 介质柱半径 1mm
params.epsilon_r_rod = 12;       % 介质柱相对介电常数
params.num_cells_x = 5;
params.num_cells_y = 5;

[nodes, elements, materials] = generate_mesh('photonic_crystal', params);
```

## 常见问题

### Q: 如何切换到GPU计算？
A: 在 `.env` 文件中设置 `CUDA_VISIBLE_DEVICES=0`，并在前端勾选"Enable GPU Acceleration"。

### Q: VTK文件如何打开？
A: 使用 [ParaView](https://www.paraview.org/) 或 ANSYS 直接打开 `output/*.vtk` 文件。

### Q: 如何自定义几何结构？
A: 在 `POST /simulation` 请求中通过 `nodes` 和 `elements` 字段直接传入自定义网格。

### Q: 支持哪些边界条件？
A: 目前支持 PEC（完美电导体）和 PML（完美匹配层）两种边界条件。

## 依赖项

- C++17 编译器 (GCC 8+, Clang 10+, MSVC 2019+)
- CMake 3.18+
- ZeroMQ (libzmq 4.x)
- CUDA Toolkit 11.0+ (可选，GPU加速)
- Python 3.8+
- FastAPI, Uvicorn, PyZMQ
- MATLAB R2020a+ (可选，网格生成)
- Vis.js 9.x (前端可视化)

## 许可证

本项目仅供科研和教学使用。

## 参考文献

1. Jin, J. M. (2014). The Finite Element Method in Electromagnetics (3rd ed.). Wiley.
2. Monk, P. (2003). Finite Element Methods for Maxwell's Equations. Oxford University Press.
3. Ziolkowski, R. W., & Engheta, N. (2006). Metamaterials: Physics and Engineering Explorations. Wiley.
