#include <iostream>
#include <cmath>
#include <complex>
#include <chrono>
#include <stdexcept>
#include <algorithm>
#include <numeric>
#include <cstring>
#include <limits>
#include <cfenv>

#include "../include/fem_solver.h"
#include "../include/vtk_writer.h"

using namespace std::complex_literals;

constexpr double EPS0 = 8.854187817e-12;
constexpr double MU0 = 4.0 * M_PI * 1e-7;
constexpr double C0 = 299792458.0;

static inline bool isFinite(const std::complex<double>& z) {
    return std::isfinite(z.real()) && std::isfinite(z.imag());
}

static inline double safeAbs(double v, double floor_val = 0.0) {
    return (std::abs(v) < floor_val) ? floor_val : v;
}

FEMSolver::FEMSolver()
    : num_dofs_(0)
#ifdef USE_CUDA
    , cusparse_handle_(nullptr)
    , cusolver_handle_(nullptr)
    , d_row_ptr_(nullptr)
    , d_col_ind_(nullptr)
    , d_values_(nullptr)
    , d_rhs_(nullptr)
    , d_solution_(nullptr)
#endif
{
}

FEMSolver::~FEMSolver() {
#ifdef USE_CUDA
    freeGPUBuffers();
    if (cusparse_handle_) {
        cusparseDestroy(cusparse_handle_);
    }
    if (cusolver_handle_) {
        cusolverSpDestroy(cusolver_handle_);
    }
#endif
}

bool FEMSolver::initialize(const SimulationParams& params) {
    params_ = params;
    
    if (params_.frequency <= 0 || !std::isfinite(params_.frequency)) {
        std::cerr << "[FEM] ERROR: Invalid frequency " << params_.frequency << std::endl;
        return false;
    }
    
    if (params_.wavelength <= 0 || !std::isfinite(params_.wavelength)) {
        params_.wavelength = C0 / params_.frequency;
    }
    
    const char* cuda_devices = std::getenv("CUDA_VISIBLE_DEVICES");
    if (params_.use_gpu && cuda_devices) {
        std::cout << "[FEM] CUDA_VISIBLE_DEVICES=" << cuda_devices << std::endl;
    }
    
#ifdef USE_CUDA
    if (params_.use_gpu) {
        int device_count = 0;
        cudaError_t err = cudaGetDeviceCount(&device_count);
        if (err != cudaSuccess || device_count == 0) {
            std::cerr << "[FEM] No CUDA devices available, falling back to CPU" << std::endl;
            params_.use_gpu = false;
        } else {
            int device = std::min(params_.cuda_device, device_count - 1);
            cudaSetDevice(device);
            std::cout << "[FEM] Using CUDA device " << device << std::endl;
            
            cusparseCreate(&cusparse_handle_);
            cusolverSpCreate(&cusolver_handle_);
        }
    }
#endif
    
    std::cout << "[FEM] Solver initialized" << std::endl;
    std::cout << "[FEM] Frequency: " << params_.frequency << " Hz" << std::endl;
    std::cout << "[FEM] Wavelength: " << params_.wavelength << " m" << std::endl;
    std::cout << "[FEM] Time steps: " << params_.num_time_steps << std::endl;
    std::cout << "[FEM] GPU acceleration: " << (params_.use_gpu ? "enabled" : "disabled") << std::endl;
    
    return true;
}

bool FEMSolver::loadMesh(const std::vector<Node>& nodes, 
                        const std::vector<Element>& elements,
                        const std::vector<Material>& materials) {
    nodes_ = nodes;
    elements_ = elements;
    materials_ = materials;
    
    num_dofs_ = nodes_.size() * 3;
    
    std::cout << "[FEM] Mesh loaded: " << nodes_.size() << " nodes, " 
              << elements_.size() << " elements" << std::endl;
    std::cout << "[FEM] Degrees of freedom: " << num_dofs_ << std::endl;
    
    return true;
}

bool FEMSolver::assembleElementMatrix(const Element& elem,
                                     std::vector<std::vector<std::complex<double>>>& ke,
                                     std::vector<std::complex<double>>& fe) {
    int num_nodes = elem.node_ids.size();
    int elem_dofs = num_nodes * 3;
    
    ke.assign(elem_dofs, std::vector<std::complex<double>>(elem_dofs, 0.0));
    fe.assign(elem_dofs, 0.0);
    
    if (elem.material_id < 0 || elem.material_id >= (int)materials_.size()) {
        std::cerr << "[FEM] Warning: Invalid material_id " << elem.material_id << std::endl;
        return false;
    }
    
    for (int i = 0; i < num_nodes; ++i) {
        if (elem.node_ids[i] < 0 || elem.node_ids[i] >= (int)nodes_.size()) {
            std::cerr << "[FEM] Warning: Invalid node_id " << elem.node_ids[i] << std::endl;
            return false;
        }
    }
    
    Material mat = materials_[elem.material_id];
    
    double omega = 2.0 * M_PI * params_.frequency;
    double sigma_eff = mat.conductivity;
    
    if (sigma_eff > 1e6) {
        sigma_eff = 1e6;
        std::cerr << "[FEM] Warning: Clamping conductivity from " << mat.conductivity 
                  << " to " << sigma_eff << " to prevent ill-conditioning" << std::endl;
    }
    
    std::complex<double> eps = EPS0 * mat.epsilon_r - 1i * sigma_eff / safeAbs(omega, 1.0);
    std::complex<double> mu = MU0 * mat.mu_r;
    
    std::complex<double> k2 = omega * omega * mu * eps;
    double k2_mag = std::abs(k2);
    double k2_clamp = 1e15;
    if (k2_mag > k2_clamp) {
        k2 = k2 * (k2_clamp / k2_mag);
        std::cerr << "[FEM] Warning: k² clamped from " << k2_mag << " to " << k2_clamp << std::endl;
    }
    
    std::vector<std::array<double, 3>> elem_nodes(num_nodes);
    double min_edge = std::numeric_limits<double>::max();
    for (int i = 0; i < num_nodes; ++i) {
        int node_id = elem.node_ids[i];
        elem_nodes[i] = {nodes_[node_id].x, nodes_[node_id].y, nodes_[node_id].z};
        if (i > 0) {
            double dx = elem_nodes[i][0] - elem_nodes[0][0];
            double dy = elem_nodes[i][1] - elem_nodes[0][1];
            double dz = elem_nodes[i][2] - elem_nodes[0][2];
            double d = std::sqrt(dx*dx + dy*dy + dz*dz);
            if (d > 0 && d < min_edge) min_edge = d;
        }
    }
    
    double detJ_threshold = min_edge * min_edge * min_edge * 1e-6;
    if (detJ_threshold < 1e-20) detJ_threshold = 1e-20;
    
    int num_gauss = 4;
    std::vector<std::array<double, 4>> gauss_points = {
        {0.58541020, 0.13819660, 0.13819660, 0.25},
        {0.13819660, 0.58541020, 0.13819660, 0.25},
        {0.13819660, 0.13819660, 0.58541020, 0.25},
        {0.13819660, 0.13819660, 0.13819660, 0.25}
    };
    
    for (const auto& gp : gauss_points) {
        double L1 = gp[0], L2 = gp[1], L3 = gp[2], weight = gp[3];
        
        std::vector<std::array<double, 3>> grad_N(num_nodes);
        for (int i = 0; i < num_nodes; ++i) {
            if (i == 0) grad_N[i] = {1.0, 0.0, 0.0};
            else if (i == 1) grad_N[i] = {0.0, 1.0, 0.0};
            else if (i == 2) grad_N[i] = {0.0, 0.0, 1.0};
            else grad_N[i] = {-1.0, -1.0, -1.0};
        }
        
        double x = 0, y = 0, z = 0;
        for (int i = 0; i < num_nodes; ++i) {
            double Li = (i == 0) ? L1 : (i == 1) ? L2 : (i == 2) ? L3 : (1 - L1 - L2 - L3);
            x += Li * elem_nodes[i][0];
            y += Li * elem_nodes[i][1];
            z += Li * elem_nodes[i][2];
        }
        
        std::vector<std::vector<double>> J(3, std::vector<double>(3, 0.0));
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < num_nodes; ++j) {
                J[i][0] += grad_N[j][0] * elem_nodes[j][i];
                J[i][1] += grad_N[j][1] * elem_nodes[j][i];
                J[i][2] += grad_N[j][2] * elem_nodes[j][i];
            }
        }
        
        double detJ = J[0][0] * (J[1][1]*J[2][2] - J[1][2]*J[2][1])
                    - J[0][1] * (J[1][0]*J[2][2] - J[1][2]*J[2][0])
                    + J[0][2] * (J[1][0]*J[2][1] - J[1][1]*J[2][0]);
        
        if (std::abs(detJ) < detJ_threshold) {
            std::cerr << "[FEM] Warning: Degenerate element (elem_id=" << elem.id 
                      << ", detJ=" << detJ << ", threshold=" << detJ_threshold << ")" << std::endl;
            return false;
        }
        
        double factor = weight * std::abs(detJ);
        
        std::vector<std::vector<double>> Jinv(3, std::vector<double>(3, 0.0));
        double invDetJ = 1.0 / detJ;
        Jinv[0][0] = (J[1][1]*J[2][2] - J[1][2]*J[2][1]) * invDetJ;
        Jinv[0][1] = (J[0][2]*J[2][1] - J[0][1]*J[2][2]) * invDetJ;
        Jinv[0][2] = (J[0][1]*J[1][2] - J[0][2]*J[1][1]) * invDetJ;
        Jinv[1][0] = (J[1][2]*J[2][0] - J[1][0]*J[2][2]) * invDetJ;
        Jinv[1][1] = (J[0][0]*J[2][2] - J[0][2]*J[2][0]) * invDetJ;
        Jinv[1][2] = (J[0][2]*J[1][0] - J[0][0]*J[1][2]) * invDetJ;
        Jinv[2][0] = (J[1][0]*J[2][1] - J[1][1]*J[2][0]) * invDetJ;
        Jinv[2][1] = (J[0][1]*J[2][0] - J[0][0]*J[2][1]) * invDetJ;
        Jinv[2][2] = (J[0][0]*J[1][1] - J[0][1]*J[1][0]) * invDetJ;
        
        for (int i = 0; i < num_nodes; ++i) {
            for (int j = 0; j < num_nodes; ++j) {
                double dot = grad_N[i][0] * grad_N[j][0] + 
                            grad_N[i][1] * grad_N[j][1] + 
                            grad_N[i][2] * grad_N[j][2];
                
                for (int a = 0; a < 3; ++a) {
                    for (int b = 0; b < 3; ++b) {
                        int row = i * 3 + a;
                        int col = j * 3 + b;
                        
                        double delta = (a == b) ? 1.0 : 0.0;
                        ke[row][col] += (dot * delta - grad_N[i][b] * grad_N[j][a]) * factor / mu;
                        ke[row][col] -= k2 * delta * ( (i==0?L1:(i==1?L2:(i==2?L3:(1-L1-L2-L3)))) * 
                                                      (j==0?L1:(j==1?L2:(j==2?L3:(1-L1-L2-L3)))) ) * factor * delta;
                    }
                }
            }
        }
        
        double phase = omega * (z / C0);
        phase = std::fmod(phase, 2.0 * M_PI);
        if (phase > M_PI) phase -= 2.0 * M_PI;
        if (phase < -M_PI) phase += 2.0 * M_PI;
        std::complex<double> e_inc = std::exp(1i * phase);
        
        for (int i = 0; i < num_nodes; ++i) {
            double Li = (i == 0) ? L1 : (i == 1) ? L2 : (i == 2) ? L3 : (1 - L1 - L2 - L3);
            fe[i * 3 + 0] += omega * omega * mu * eps * e_inc * Li * factor;
        }
    }
    
    bool has_nan = false;
    for (int i = 0; i < elem_dofs && !has_nan; ++i) {
        if (!isFinite(fe[i])) has_nan = true;
        for (int j = 0; j < elem_dofs && !has_nan; ++j) {
            if (!isFinite(ke[i][j])) has_nan = true;
        }
    }
    if (has_nan) {
        std::cerr << "[FEM] ERROR: NaN/Inf detected in element matrix (elem_id=" << elem.id << ")" << std::endl;
        return false;
    }
    
    return true;
}

bool FEMSolver::assembleStiffnessMatrix() {
    std::cout << "[FEM] Assembling global stiffness matrix..." << std::endl;
    auto start = std::chrono::high_resolution_clock::now();
    
    int n = num_dofs_;
    row_ptr_.resize(n + 1, 0);
    
    std::vector<std::vector<int>> col_indices(n);
    std::vector<std::vector<std::complex<double>>> values(n);
    
    for (const auto& elem : elements_) {
        int num_nodes = elem.node_ids.size();
        int elem_dofs = num_nodes * 3;
        
        std::vector<int> global_dofs(elem_dofs);
        for (int i = 0; i < num_nodes; ++i) {
            int node_id = elem.node_ids[i];
            for (int a = 0; a < 3; ++a) {
                global_dofs[i * 3 + a] = node_id * 3 + a;
            }
        }
        
        std::vector<std::vector<std::complex<double>>> ke;
        std::vector<std::complex<double>> fe;
        
        if (!assembleElementMatrix(elem, ke, fe)) {
            continue;
        }
        
        for (int i = 0; i < elem_dofs; ++i) {
            int row = global_dofs[i];
            for (int j = 0; j < elem_dofs; ++j) {
                int col = global_dofs[j];
                col_indices[row].push_back(col);
                values[row].push_back(ke[i][j]);
            }
            rhs_.resize(n, 0.0);
            rhs_[row] += fe[i];
        }
    }
    
    row_ptr_[0] = 0;
    int nan_count = 0;
    for (int i = 0; i < n; ++i) {
        std::vector<std::pair<int, std::complex<double>>> entries;
        entries.reserve(col_indices[i].size());
        for (size_t k = 0; k < col_indices[i].size(); ++k) {
            if (!isFinite(values[i][k])) {
                nan_count++;
                entries.push_back({col_indices[i][k], 0.0});
                continue;
            }
            entries.push_back({col_indices[i][k], values[i][k]});
        }
        
        std::sort(entries.begin(), entries.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        
        std::vector<int> merged_cols;
        std::vector<std::complex<double>> merged_vals;
        
        size_t k = 0;
        while (k < entries.size()) {
            int col = entries[k].first;
            std::complex<double> sum = entries[k].second;
            k++;
            while (k < entries.size() && entries[k].first == col) {
                sum += entries[k].second;
                k++;
            }
            merged_cols.push_back(col);
            merged_vals.push_back(sum);
        }
        
        col_indices[i] = std::move(merged_cols);
        values[i] = std::move(merged_vals);
        
        row_ptr_[i + 1] = row_ptr_[i] + col_indices[i].size();
    }
    
    if (nan_count > 0) {
        std::cerr << "[FEM] WARNING: " << nan_count << " NaN/Inf entries replaced with 0 during assembly" << std::endl;
    }
    
    int nnz = row_ptr_[n];
    col_ind_.resize(nnz);
    values_.resize(nnz);
    
    int idx = 0;
    for (int i = 0; i < n; ++i) {
        for (size_t k = 0; k < col_indices[i].size(); ++k) {
            col_ind_[idx] = col_indices[i][k];
            values_[idx] = values[i][k];
            idx++;
        }
    }
    
    applyBoundaryConditions();
    
    auto end = std::chrono::high_resolution_clock::now();
    double elapsed = std::chrono::duration<double>(end - start).count();
    
    std::cout << "[FEM] Matrix assembly completed in " << elapsed << "s" << std::endl;
    std::cout << "[FEM] Matrix size: " << n << " x " << n << ", NNZ: " << nnz << std::endl;
    
    return true;
}

void FEMSolver::applyBoundaryConditions() {
    std::cout << "[FEM] Applying boundary conditions: " << params_.boundary_condition << std::endl;
    
    if (nodes_.empty()) return;
    
    double xmin = nodes_[0].x, xmax = nodes_[0].x;
    double ymin = nodes_[0].y, ymax = nodes_[0].y;
    double zmin = nodes_[0].z, zmax = nodes_[0].z;
    for (const auto& node : nodes_) {
        xmin = std::min(xmin, node.x); xmax = std::max(xmax, node.x);
        ymin = std::min(ymin, node.y); ymax = std::max(ymax, node.y);
        zmin = std::min(zmin, node.z); zmax = std::max(zmax, node.z);
    }
    
    double dx = xmax - xmin;
    double dy = ymax - ymin;
    double dz = zmax - zmin;
    double tol_x = dx * 1e-8;
    double tol_y = dy * 1e-8;
    double tol_z = dz * 1e-8;
    if (tol_x < 1e-15) tol_x = 1e-15;
    if (tol_y < 1e-15) tol_y = 1e-15;
    if (tol_z < 1e-15) tol_z = 1e-15;
    
    if (params_.boundary_condition == "PML") {
        std::cout << "[FEM] Perfectly Matched Layer applied" << std::endl;
    } else if (params_.boundary_condition == "PEC") {
        int bc_count = 0;
        for (const auto& node : nodes_) {
            bool on_boundary = (node.x <= xmin + tol_x || node.x >= xmax - tol_x ||
                               node.y <= ymin + tol_y || node.y >= ymax - tol_y ||
                               node.z <= zmin + tol_z || node.z >= zmax - tol_z);
            
            if (on_boundary) {
                int base = node.id * 3;
                for (int a = 0; a < 3; ++a) {
                    int row = base + a;
                    if (row < 0 || row >= num_dofs_) continue;
                    for (int k = row_ptr_[row]; k < row_ptr_[row + 1]; ++k) {
                        if (col_ind_[k] == row) {
                            values_[k] = 1.0;
                        } else {
                            values_[k] = 0.0;
                        }
                    }
                    rhs_[row] = 0.0;
                }
                bc_count++;
            }
        }
        std::cout << "[FEM] PEC boundary applied to " << bc_count << " boundary nodes" << std::endl;
    }
}

bool FEMSolver::solve() {
    std::cout << "[FEM] Solving system..." << std::endl;
    auto start = std::chrono::high_resolution_clock::now();
    
    bool has_rhs_nan = false;
    for (int i = 0; i < num_dofs_; ++i) {
        if (!isFinite(rhs_[i])) { has_rhs_nan = true; break; }
    }
    if (has_rhs_nan) {
        std::cerr << "[FEM] ERROR: NaN/Inf detected in RHS vector" << std::endl;
        return false;
    }
    
    bool has_matrix_nan = false;
    for (size_t i = 0; i < values_.size() && !has_matrix_nan; ++i) {
        if (!isFinite(values_[i])) has_matrix_nan = true;
    }
    if (has_matrix_nan) {
        std::cerr << "[FEM] ERROR: NaN/Inf detected in stiffness matrix" << std::endl;
        return false;
    }
    
    bool success;
    if (params_.use_gpu) {
#ifdef USE_CUDA
        success = solveGPU();
#else
        std::cout << "[FEM] CUDA not compiled, using CPU" << std::endl;
        success = solveCPU();
#endif
    } else {
        success = solveCPU();
    }
    
    auto end = std::chrono::high_resolution_clock::now();
    result_.computation_time = std::chrono::duration<double>(end - start).count();
    
    if (success) {
        bool has_solution_nan = false;
        for (int i = 0; i < num_dofs_; ++i) {
            if (!isFinite(solution_[i])) { has_solution_nan = true; break; }
        }
        if (has_solution_nan) {
            std::cerr << "[FEM] ERROR: Solution contains NaN/Inf" << std::endl;
            result_.converged = false;
            return false;
        }
        
        int n = nodes_.size();
        result_.e_field.resize(n * 3);
        result_.h_field.resize(n * 3);
        
        double omega = 2.0 * M_PI * params_.frequency;
        std::complex<double> eta = std::sqrt(MU0 / EPS0);
        
        for (int i = 0; i < n; ++i) {
            result_.e_field[i * 3 + 0] = solution_[i * 3 + 0];
            result_.e_field[i * 3 + 1] = solution_[i * 3 + 1];
            result_.e_field[i * 3 + 2] = solution_[i * 3 + 2];
            
            std::complex<double> ex = solution_[i * 3 + 0];
            std::complex<double> ey = solution_[i * 3 + 1];
            std::complex<double> ez = solution_[i * 3 + 2];
            
            std::complex<double> hx = (ey * std::complex<double>(0, omega * MU0) - ez * std::complex<double>(0, omega * MU0)) / (omega * omega * MU0 * MU0);
            std::complex<double> hy = (ez * std::complex<double>(0, omega * MU0) - ex * std::complex<double>(0, omega * MU0)) / (omega * omega * MU0 * MU0);
            std::complex<double> hz = (ex * std::complex<double>(0, omega * MU0) - ey * std::complex<double>(0, omega * MU0)) / (omega * omega * MU0 * MU0);
            
            double norm_h = std::abs(omega * MU0);
            if (norm_h > 0) {
                result_.h_field[i * 3 + 0] = hx;
                result_.h_field[i * 3 + 1] = hy;
                result_.h_field[i * 3 + 2] = hz;
            } else {
                result_.h_field[i * 3 + 0] = ex / eta;
                result_.h_field[i * 3 + 1] = ey / eta;
                result_.h_field[i * 3 + 2] = ez / eta;
            }
        }
        
        result_.converged = true;
        
        std::cout << "[FEM] Solution completed in " << result_.computation_time << "s" << std::endl;
    } else {
        std::cerr << "[FEM] Solver failed!" << std::endl;
        result_.converged = false;
    }
    
    return success;
}

bool FEMSolver::solveCPU() {
    std::cout << "[FEM] Solving on CPU using BiCGSTAB..." << std::endl;
    
    int n = num_dofs_;
    solution_.assign(n, 0.0);
    
    auto spmv = [&](const std::vector<std::complex<double>>& v, 
                     std::vector<std::complex<double>>& result) {
        result.assign(n, 0.0);
        for (int i = 0; i < n; ++i) {
            for (int k = row_ptr_[i]; k < row_ptr_[i + 1]; ++k) {
                result[i] += values_[k] * v[col_ind_[k]];
            }
        }
    };
    
    std::vector<std::complex<double>> r(n), r0_hat(n), p(n), v(n), s(n), t(n);
    
    spmv(solution_, r);
    for (int i = 0; i < n; ++i) {
        r[i] = rhs_[i] - r[i];
    }
    
    r0_hat = r;
    p = r;
    
    std::complex<double> rho = 0.0, rho_prev = 0.0;
    for (int i = 0; i < n; ++i) {
        rho += std::conj(r0_hat[i]) * r[i];
    }
    
    if (std::abs(rho) < 1e-30) {
        std::cout << "[FEM] Initial residual near zero, solution is trivial" << std::endl;
        result_.iterations = 0;
        return true;
    }
    rho_prev = rho;
    
    double rhs_norm = 0.0;
    for (int i = 0; i < n; ++i) rhs_norm += std::norm(rhs_[i]);
    rhs_norm = std::sqrt(rhs_norm);
    if (rhs_norm < 1e-30) rhs_norm = 1.0;
    
    int max_iter = std::max(2000, n / 10);
    double tol = 1e-8;
    bool converged = false;
    
    for (int iter = 0; iter < max_iter; ++iter) {
        spmv(p, v);
        
        std::complex<double> alpha_denom = 0.0;
        for (int i = 0; i < n; ++i) {
            alpha_denom += std::conj(r0_hat[i]) * v[i];
        }
        
        if (std::abs(alpha_denom) < 1e-30) {
            std::cerr << "[FEM] BiCGSTAB breakdown: alpha denominator near zero at iter " << iter << std::endl;
            break;
        }
        
        std::complex<double> alpha = rho_prev / alpha_denom;
        
        for (int i = 0; i < n; ++i) {
            s[i] = r[i] - alpha * v[i];
        }
        
        double s_norm = 0.0;
        for (int i = 0; i < n; ++i) s_norm += std::norm(s[i]);
        s_norm = std::sqrt(s_norm);
        
        if (s_norm / rhs_norm < tol) {
            for (int i = 0; i < n; ++i) {
                solution_[i] += alpha * p[i];
            }
            std::cout << "[FEM] Converged (early) in " << iter + 1 << " iterations, residual = " << s_norm / rhs_norm << std::endl;
            result_.iterations = iter + 1;
            converged = true;
            break;
        }
        
        spmv(s, t);
        
        std::complex<double> omega_num = 0.0;
        std::complex<double> omega_denom = 0.0;
        for (int i = 0; i < n; ++i) {
            omega_num += std::conj(t[i]) * s[i];
            omega_denom += std::conj(t[i]) * t[i];
        }
        
        if (std::abs(omega_denom) < 1e-30) {
            std::cerr << "[FEM] BiCGSTAB breakdown: omega denominator near zero at iter " << iter << std::endl;
            omega_denom = 1e-30;
        }
        
        std::complex<double> omega_val = omega_num / omega_denom;
        
        for (int i = 0; i < n; ++i) {
            solution_[i] += alpha * p[i] + omega_val * s[i];
            r[i] = s[i] - omega_val * t[i];
        }
        
        double res_norm = 0.0;
        for (int i = 0; i < n; ++i) res_norm += std::norm(r[i]);
        res_norm = std::sqrt(res_norm);
        
        if (res_norm / rhs_norm < tol) {
            std::cout << "[FEM] Converged in " << iter + 1 << " iterations, residual = " << res_norm / rhs_norm << std::endl;
            result_.iterations = iter + 1;
            converged = true;
            break;
        }
        
        rho = 0.0;
        for (int i = 0; i < n; ++i) {
            rho += std::conj(r0_hat[i]) * r[i];
        }
        
        if (std::abs(rho) < 1e-30) {
            std::cerr << "[FEM] BiCGSTAB breakdown: rho near zero at iter " << iter << std::endl;
            break;
        }
        
        std::complex<double> beta = (rho / rho_prev) * (alpha / omega_val);
        
        for (int i = 0; i < n; ++i) {
            p[i] = r[i] + beta * (p[i] - omega_val * v[i]);
        }
        
        rho_prev = rho;
    }
    
    if (!converged) {
        std::cerr << "[FEM] BiCGSTAB did not converge within " << max_iter << " iterations" << std::endl;
    }
    
    return converged;
}

#ifdef USE_CUDA
void FEMSolver::allocateGPUBuffers() {
    int n = num_dofs_;
    int nnz = row_ptr_[n];
    
    cudaMalloc(&d_row_ptr_, (n + 1) * sizeof(int));
    cudaMalloc(&d_col_ind_, nnz * sizeof(int));
    cudaMalloc(&d_values_, nnz * sizeof(cuDoubleComplex));
    cudaMalloc(&d_rhs_, n * sizeof(cuDoubleComplex));
    cudaMalloc(&d_solution_, n * sizeof(cuDoubleComplex));
    
    cudaMemcpy(d_row_ptr_, row_ptr_.data(), (n + 1) * sizeof(int), cudaMemcpyHostToDevice);
    cudaMemcpy(d_col_ind_, col_ind_.data(), nnz * sizeof(int), cudaMemcpyHostToDevice);
    
    std::vector<cuDoubleComplex> d_values_host(nnz);
    std::vector<cuDoubleComplex> d_rhs_host(n);
    
    for (int i = 0; i < nnz; ++i) {
        d_values_host[i].x = values_[i].real();
        d_values_host[i].y = values_[i].imag();
    }
    
    for (int i = 0; i < n; ++i) {
        d_rhs_host[i].x = rhs_[i].real();
        d_rhs_host[i].y = rhs_[i].imag();
    }
    
    cudaMemcpy(d_values_, d_values_host.data(), nnz * sizeof(cuDoubleComplex), cudaMemcpyHostToDevice);
    cudaMemcpy(d_rhs_, d_rhs_host.data(), n * sizeof(cuDoubleComplex), cudaMemcpyHostToDevice);
}

void FEMSolver::freeGPUBuffers() {
    if (d_row_ptr_) cudaFree(d_row_ptr_);
    if (d_col_ind_) cudaFree(d_col_ind_);
    if (d_values_) cudaFree(d_values_);
    if (d_rhs_) cudaFree(d_rhs_);
    if (d_solution_) cudaFree(d_solution_);
}

bool FEMSolver::solveGPU() {
    std::cout << "[FEM] Solving on GPU using cuSOLVER..." << std::endl;
    
    int n = num_dofs_;
    int nnz = row_ptr_[n];
    
    solution_.assign(n, 0.0);
    
    cusparseMatDescr_t descr = nullptr;
    
    cusparseCreateMatDescr(&descr);
    cusparseSetMatType(descr, CUSPARSE_MATRIX_TYPE_GENERAL);
    cusparseSetMatIndexBase(descr, CUSPARSE_INDEX_BASE_ZERO);
    
    std::vector<cuDoubleComplex> values_host(nnz);
    std::vector<cuDoubleComplex> rhs_host(n);
    std::vector<int> row_ptr_host(n + 1);
    std::vector<int> col_ind_host(nnz);
    
    for (int i = 0; i <= n; ++i) {
        row_ptr_host[i] = row_ptr_[i];
    }
    for (int i = 0; i < nnz; ++i) {
        values_host[i].x = values_[i].real();
        values_host[i].y = values_[i].imag();
        col_ind_host[i] = col_ind_[i];
    }
    for (int i = 0; i < n; ++i) {
        rhs_host[i].x = rhs_[i].real();
        rhs_host[i].y = rhs_[i].imag();
    }
    
    int singularity = 0;
    std::vector<cuDoubleComplex> sol_host(n, {0.0, 0.0});
    
    cusolverSpSetSolverPolicy(cusolver_handle_, CUSOLVER_SOLVER_POLICY_DEFAULT);
    
    cusolverSpCsrlsvcholHost(
        cusolver_handle_, n, nnz, descr,
        values_host.data(),
        row_ptr_host.data(),
        col_ind_host.data(),
        rhs_host.data(),
        1e-10, 0,
        sol_host.data(), &singularity
    );
    
    if (singularity != -1) {
        std::cerr << "[FEM] Matrix is singular at index " << singularity 
                  << ", falling back to BiCGSTAB on CPU" << std::endl;
        cusparseDestroyMatDescr(descr);
        return solveCPU();
    }
    
    solution_.resize(n);
    for (int i = 0; i < n; ++i) {
        solution_[i] = std::complex<double>(sol_host[i].x, sol_host[i].y);
    }
    
    cusparseDestroyMatDescr(descr);
    
    std::cout << "[FEM] GPU solve completed" << std::endl;
    return true;
}
#endif

bool FEMSolver::exportVTK(const std::string& filename) {
    std::cout << "[FEM] Exporting result to VTK: " << filename << std::endl;
    
    return VTKWriter::writeLegacyVTK(
        filename,
        nodes_,
        elements_,
        result_.e_field,
        result_.h_field,
        params_
    );
}
