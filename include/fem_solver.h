#ifndef FEM_SOLVER_H
#define FEM_SOLVER_H

#include <vector>
#include <complex>
#include <string>
#include <memory>

#ifdef USE_CUDA
#include <cuda_runtime.h>
#include <cusparse.h>
#include <cusolverSp.h>
#endif

struct Node {
    double x, y, z;
    int id;
};

struct Element {
    std::vector<int> node_ids;
    int material_id;
    int id;
};

struct Material {
    double epsilon_r;
    double mu_r;
    double conductivity;
    int id;
};

struct SimulationParams {
    double frequency;
    double wavelength;
    int num_time_steps;
    double time_step;
    std::string boundary_condition;
    bool use_gpu;
    int cuda_device;
    std::string priority;
    double weight;
    std::string user_id;
};

struct FEMResult {
    std::vector<std::complex<double>> e_field;
    std::vector<std::complex<double>> h_field;
    std::vector<double> frequency_sweep;
    std::vector<std::complex<double>> s_parameters;
    double computation_time;
    int iterations;
    bool converged;
};

class FEMSolver {
public:
    FEMSolver();
    ~FEMSolver();
    
    bool initialize(const SimulationParams& params);
    bool loadMesh(const std::vector<Node>& nodes, 
                  const std::vector<Element>& elements,
                  const std::vector<Material>& materials);
    
    bool assembleStiffnessMatrix();
    bool solve();
    bool exportVTK(const std::string& filename);
    
    const FEMResult& getResult() const { return result_; }
    const SimulationParams& getParams() const { return params_; }
    
private:
    SimulationParams params_;
    FEMResult result_;
    
    std::vector<Node> nodes_;
    std::vector<Element> elements_;
    std::vector<Material> materials_;
    
    int num_dofs_;
    
    std::vector<int> row_ptr_;
    std::vector<int> col_ind_;
    std::vector<std::complex<double>> values_;
    std::vector<std::complex<double>> rhs_;
    std::vector<std::complex<double>> solution_;
    
    bool assembleElementMatrix(const Element& elem, 
                              std::vector<std::vector<std::complex<double>>>& ke,
                              std::vector<std::complex<double>>& fe);
    
    void applyBoundaryConditions();
    
#ifdef USE_CUDA
    cusparseHandle_t cusparse_handle_;
    cusolverSpHandle_t cusolver_handle_;
    
    bool solveGPU();
    
    void* d_row_ptr_;
    void* d_col_ind_;
    void* d_values_;
    void* d_rhs_;
    void* d_solution_;
    
    void allocateGPUBuffers();
    void freeGPUBuffers();
#endif
    
    bool solveCPU();
};

#endif
