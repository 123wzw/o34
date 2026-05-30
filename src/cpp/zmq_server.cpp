#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <complex>
#include <chrono>
#include <cstdlib>
#include <cmath>
#include <algorithm>

#include "../include/zmq_server.h"
#include "../include/fem_solver.h"

ZMQServer::ZMQServer(const std::string& address)
    : address_(address), 
      running_(false),
      virtual_time_(0.0),
      last_real_time_(0.0),
      total_active_weight_(0.0) {
    stats_.total_received = 0;
    stats_.total_completed = 0;
    stats_.total_service_time = 0.0;
}

ZMQServer::~ZMQServer() {
    stop();
}

bool ZMQServer::start() {
    if (running_.load()) {
        std::cout << "[ZMQ] Server already running" << std::endl;
        return true;
    }
    
    running_.store(true);
    last_real_time_ = std::chrono::duration<double>(
        std::chrono::high_resolution_clock::now().time_since_epoch()
    ).count();
    
    receiver_thread_ = std::thread(&ZMQServer::run, this);
    worker_thread_ = std::thread(&ZMQServer::workerLoop, this);
    
    std::cout << "[ZMQ] Server starting on " << address_ << std::endl;
    std::cout << "[ZMQ] Priority weights: critical=10, high=5, normal=2, low=1" << std::endl;
    return true;
}

void ZMQServer::stop() {
    if (running_.load()) {
        running_.store(false);
        queue_cv_.notify_all();
        
        if (receiver_thread_.joinable()) {
            receiver_thread_.join();
        }
        if (worker_thread_.joinable()) {
            worker_thread_.join();
        }
        std::cout << "[ZMQ] Server stopped" << std::endl;
    }
}

double ZMQServer::getPriorityWeight(const std::string& priority) const {
    for (int i = 0; i < 4; ++i) {
        if (priority == PRIORITY_NAMES[i]) {
            return DEFAULT_WEIGHTS[i];
        }
    }
    return DEFAULT_WEIGHTS[2];
}

double ZMQServer::calculateEstimatedService(const json& req) const {
    int nx = req.value("grid_size_x", 10);
    int ny = req.value("grid_size_y", 10);
    int nz = req.value("grid_size_z", 10);
    bool use_gpu = req.value("use_gpu", false);
    
    if (nx > 0 && ny > 0 && nz > 0) {
        int num_elements = std::max(1, (nx - 1) * (ny - 1) * (nz - 1));
        double base_time = std::max(1.0, num_elements * 1e-5);
        double gpu_factor = use_gpu ? 0.3 : 1.0;
        return base_time * gpu_factor;
    }
    return 5.0;
}

double ZMQServer::applyAging(SimTask& task, double now) {
    double wait_time = now - task.arrival_time;
    if (wait_time > AGING_THRESHOLD) {
        double aging_factor = 1.0 + (wait_time - AGING_THRESHOLD) * 0.01;
        double effective_weight = task.weight * aging_factor;
        double old_finish = task.virtual_finish;
        task.virtual_finish = task.arrival_time + 
            (old_finish - task.arrival_time) * (task.weight / effective_weight);
        
        if (aging_factor > 1.1) {
            std::cout << "[ZMQ] Aging task " << task.task_id.substr(0, 8) 
                      << ": wait=" << wait_time << "s, aging_factor=" << aging_factor 
                      << ", weight=" << task.weight << "->" << effective_weight << std::endl;
        }
        return effective_weight;
    }
    return task.weight;
}

void ZMQServer::updateVirtualTime(double real_elapsed) {
    if (real_elapsed > 0 && total_active_weight_ > 0) {
        virtual_time_ += real_elapsed / total_active_weight_;
    }
}

SimTask ZMQServer::getNextTask() {
    std::unique_lock<std::mutex> lock(queue_mutex_);
    
    while (running_.load() && ready_queue_.empty()) {
        queue_cv_.wait_for(lock, std::chrono::milliseconds(100));
    }
    
    if (!running_.load() && ready_queue_.empty()) {
        return SimTask{};
    }
    
    double now = std::chrono::duration<double>(
        std::chrono::high_resolution_clock::now().time_since_epoch()
    ).count();
    double real_elapsed = now - last_real_time_;
    last_real_time_ = now;
    
    updateVirtualTime(real_elapsed);
    
    std::vector<SimTask> temp_tasks;
    double max_aging_effect = 0.0;
    bool needs_reheap = false;
    
    while (!ready_queue_.empty()) {
        SimTask task = ready_queue_.top();
        ready_queue_.pop();
        
        double effective_w = applyAging(task, now);
        if (effective_w > task.weight) {
            needs_reheap = true;
            max_aging_effect = std::max(max_aging_effect, effective_w / task.weight);
        }
        
        temp_tasks.push_back(task);
    }
    
    for (const auto& task : temp_tasks) {
        ready_queue_.push(task);
    }
    
    if (needs_reheap) {
        std::cout << "[ZMQ] Aging applied, max factor=" << max_aging_effect << std::endl;
    }
    
    SimTask task = ready_queue_.top();
    ready_queue_.pop();
    
    total_active_weight_ = 0.0;
    std::priority_queue<SimTask, std::vector<SimTask>, TaskCompare> temp_q = ready_queue_;
    while (!temp_q.empty()) {
        total_active_weight_ += temp_q.top().weight;
        temp_q.pop();
    }
    
    task.virtual_finish = virtual_time_ + task.estimated_service / task.weight;
    
    active_tasks_[task.task_id] = task;
    
    return task;
}

void ZMQServer::run() {
    zmq::context_t context(1);
    zmq::socket_t socket(context, ZMQ_REP);
    
    try {
        socket.bind(address_);
        std::cout << "[ZMQ] Receiver bound to " << address_ << std::endl;
    } catch (const zmq::error_t& e) {
        std::cerr << "[ZMQ] Failed to bind: " << e.what() << std::endl;
        return;
    }
    
    while (running_.load()) {
        try {
            zmq::message_t request;
            zmq::recv_result_t result = socket.recv(request, zmq::recv_flags::dontwait);
            
            if (!result) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }
            
            std::string request_str(static_cast<char*>(request.data()), request.size());
            
            std::string response;
            try {
                json req = json::parse(request_str);
                std::string type = req.value("type", "");
                
                if (type == "simulation") {
                    stats_.total_received++;
                    
                    std::string priority = req.value("priority", "normal");
                    double weight = req.value("weight", -1.0);
                    if (weight <= 0) {
                        weight = getPriorityWeight(priority);
                    }
                    
                    if (ready_queue_.size() >= MAX_QUEUE_SIZE) {
                        response = json({
                            {"status", "error"},
                            {"message", "Queue full, max capacity reached (" + std::to_string(MAX_QUEUE_SIZE) + ")"}
                        }).dump();
                    } else {
                        std::string task_id = req.value("task_id", 
                            "zmq-" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()));
                        
                        double now = std::chrono::duration<double>(
                            std::chrono::high_resolution_clock::now().time_since_epoch()
                        ).count();
                        
                        SimTask sim_task;
                        sim_task.task_id = task_id;
                        sim_task.json_request = request_str;
                        sim_task.priority = priority;
                        sim_task.weight = weight;
                        sim_task.user_id = req.value("user_id", "");
                        sim_task.arrival_time = now;
                        sim_task.estimated_service = calculateEstimatedService(req);
                        sim_task.virtual_finish = virtual_time_ + sim_task.estimated_service / weight;
                        
                        {
                            std::lock_guard<std::mutex> lock(queue_mutex_);
                            ready_queue_.push(sim_task);
                            total_active_weight_ += weight;
                            stats_.priority_counts[priority]++;
                        }
                        
                        queue_cv_.notify_one();
                        
                        response = json({
                            {"status", "queued"},
                            {"task_id", task_id},
                            {"priority", priority},
                            {"weight", weight},
                            {"queue_position", ready_queue_.size()},
                            {"estimated_service", sim_task.estimated_service}
                        }).dump();
                        
                        std::cout << "[ZMQ] Task " << task_id.substr(0, 8) 
                                  << " queued: priority=" << priority 
                                  << ", weight=" << weight
                                  << ", estimated=" << sim_task.estimated_service << "s"
                                  << ", vfinish=" << sim_task.virtual_finish << std::endl;
                    }
                } else if (type == "ping") {
                    response = json({{"status", "ok"}, {"message", "pong"}}).dump();
                } else if (type == "status") {
                    json status_resp = getQueueStatus();
                    response = status_resp.dump();
                } else {
                    response = json({
                        {"status", "error"},
                        {"message", "Unknown request type: " + type}
                    }).dump();
                }
                
            } catch (const json::exception& e) {
                response = json({
                    {"status", "error"},
                    {"message", "Invalid JSON: " + std::string(e.what())}
                }).dump();
            }
            
            zmq::message_t reply(response.size());
            memcpy(reply.data(), response.c_str(), response.size());
            socket.send(reply, zmq::send_flags::none);
            
        } catch (const zmq::error_t& e) {
            if (e.num() != EINTR) {
                std::cerr << "[ZMQ] Error: " << e.what() << std::endl;
            }
        } catch (const std::exception& e) {
            std::cerr << "[ZMQ] Exception: " << e.what() << std::endl;
            
            json error_response = {
                {"status", "error"},
                {"message", e.what()}
            };
            std::string error_str = error_response.dump();
            
            zmq::message_t reply(error_str.size());
            memcpy(reply.data(), error_str.c_str(), error_str.size());
            socket.send(reply, zmq::send_flags::none);
        }
    }
    
    socket.close();
    context.close();
}

void ZMQServer::workerLoop() {
    std::cout << "[ZMQ] Worker thread started" << std::endl;
    
    while (running_.load()) {
        SimTask task = getNextTask();
        if (task.task_id.empty()) {
            continue;
        }
        
        double start_time = std::chrono::duration<double>(
            std::chrono::high_resolution_clock::now().time_since_epoch()
        ).count();
        
        std::cout << "[ZMQ] Worker executing task " << task.task_id.substr(0, 8) 
                  << " (priority=" << task.priority 
                  << ", weight=" << task.weight 
                  << ", wait=" << (start_time - task.arrival_time) << "s)" << std::endl;
        
        std::string result;
        if (simulation_callback_) {
            result = simulation_callback_(task.json_request);
        } else {
            result = processSimulationTask(task.json_request);
        }
        
        double end_time = std::chrono::duration<double>(
            std::chrono::high_resolution_clock::now().time_since_epoch()
        ).count();
        double service_time = end_time - start_time;
        
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            stats_.total_completed++;
            stats_.total_service_time += service_time;
            stats_.priority_service_time[task.priority] += service_time;
            active_tasks_.erase(task.task_id);
        }
        
        std::cout << "[ZMQ] Worker completed task " << task.task_id.substr(0, 8) 
                  << " in " << service_time << "s"
                  << ", priority=" << task.priority << std::endl;
    }
    
    std::cout << "[ZMQ] Worker thread stopped" << std::endl;
}

std::string ZMQServer::handleRequest(const std::string& request) {
    return "";
}

json ZMQServer::getQueueStatus() const {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    
    std::unordered_map<std::string, size_t> queued_counts = {
        {"critical", 0}, {"high", 0}, {"normal", 0}, {"low", 0}
    };
    
    double now = std::chrono::duration<double>(
        std::chrono::high_resolution_clock::now().time_since_epoch()
    ).count();
    
    std::unordered_map<std::string, double> avg_wait = {
        {"critical", 0.0}, {"high", 0.0}, {"normal", 0.0}, {"low", 0.0}
    };
    std::unordered_map<std::string, size_t> wait_counts = {
        {"critical", 0}, {"high", 0}, {"normal", 0}, {"low", 0}
    };
    
    double min_wait = std::numeric_limits<double>::max();
    double max_wait = 0.0;
    
    auto temp_q = ready_queue_;
    while (!temp_q.empty()) {
        const SimTask& t = temp_q.top();
        queued_counts[t.priority]++;
        double w = now - t.arrival_time;
        avg_wait[t.priority] += w;
        wait_counts[t.priority]++;
        min_wait = std::min(min_wait, w);
        max_wait = std::max(max_wait, w);
        temp_q.pop();
    }
    
    for (auto& [prio, total] : avg_wait) {
        if (wait_counts[prio] > 0) {
            total /= wait_counts[prio];
        }
    }
    
    std::unordered_map<std::string, json> fairness;
    double total_hist = stats_.total_service_time > 0 ? stats_.total_service_time : 1.0;
    double total_weight = DEFAULT_WEIGHTS[0] + DEFAULT_WEIGHTS[1] + DEFAULT_WEIGHTS[2] + DEFAULT_WEIGHTS[3];
    
    for (int i = 0; i < 4; ++i) {
        std::string prio = PRIORITY_NAMES[i];
        double actual = stats_.priority_service_time[prio] / total_hist;
        double ideal = DEFAULT_WEIGHTS[i] / total_weight;
        double fairness_idx = ideal > 0 ? actual / ideal : 0.0;
        
        fairness[prio] = {
            {"service_time", stats_.priority_service_time[prio]},
            {"count", stats_.priority_counts[prio]},
            {"actual_ratio", actual},
            {"ideal_ratio", ideal},
            {"fairness_index", fairness_idx}
        };
    }
    
    return {
        {"status", "ok"},
        {"running", true},
        {"scheduler", {
            {"virtual_time", virtual_time_},
            {"active_tasks", active_tasks_.size()},
            {"queued_tasks", ready_queue_.size()},
            {"total_received", stats_.total_received},
            {"total_completed", stats_.total_completed},
            {"total_service_time", stats_.total_service_time},
            {"cuda_visible_devices", std::getenv("CUDA_VISIBLE_DEVICES") ? std::getenv("CUDA_VISIBLE_DEVICES") : ""}
        }},
        {"queues", {
            {"by_priority", queued_counts},
            {"avg_wait_time", avg_wait},
            {"min_wait", min_wait == std::numeric_limits<double>::max() ? 0.0 : min_wait},
            {"max_wait", max_wait}
        }},
        {"fairness", fairness},
        {"weights", {
            {"critical", DEFAULT_WEIGHTS[0]},
            {"high", DEFAULT_WEIGHTS[1]},
            {"normal", DEFAULT_WEIGHTS[2]},
            {"low", DEFAULT_WEIGHTS[3]}
        }}
    };
}

std::string ZMQServer::processSimulationTask(const std::string& json_request) {
    auto start_time = std::chrono::high_resolution_clock::now();
    
    json req = json::parse(json_request);
    
    std::cout << "[ZMQ] Processing simulation task..." << std::endl;
    
    SimulationParams params;
    params.frequency = req.value("frequency", 1e9);
    
    if (params.frequency <= 0 || !std::isfinite(params.frequency)) {
        json err_resp = {{"status", "error"}, {"message", "Invalid frequency: must be positive and finite"}};
        return err_resp.dump();
    }
    
    params.wavelength = 299792458.0 / params.frequency;
    params.num_time_steps = req.value("num_time_steps", 100);
    params.time_step = req.value("time_step", 1e-12);
    params.boundary_condition = req.value("boundary_condition", "PEC");
    params.use_gpu = req.value("use_gpu", false);
    params.cuda_device = req.value("cuda_device", 0);
    params.priority = req.value("priority", "normal");
    params.weight = req.value("weight", 2.0);
    params.user_id = req.value("user_id", "");
    
    std::vector<Node> nodes;
    if (req.contains("nodes")) {
        for (const auto& node_json : req["nodes"]) {
            Node node;
            node.x = node_json[0];
            node.y = node_json[1];
            node.z = node_json[2];
            node.id = nodes.size();
            nodes.push_back(node);
        }
    }
    
    std::vector<Element> elements;
    if (req.contains("elements")) {
        for (const auto& elem_json : req["elements"]) {
            Element elem;
            elem.node_ids = elem_json["nodes"].get<std::vector<int>>();
            elem.material_id = elem_json.value("material_id", 0);
            elem.id = elements.size();
            elements.push_back(elem);
        }
    }
    
    std::vector<Material> materials;
    if (req.contains("materials")) {
        for (const auto& mat_json : req["materials"]) {
            Material mat;
            mat.epsilon_r = mat_json.value("epsilon_r", 1.0);
            mat.mu_r = mat_json.value("mu_r", 1.0);
            mat.conductivity = mat_json.value("conductivity", 0.0);
            
            if (mat.epsilon_r <= 0 || !std::isfinite(mat.epsilon_r)) mat.epsilon_r = 1.0;
            if (mat.mu_r <= 0 || !std::isfinite(mat.mu_r)) mat.mu_r = 1.0;
            if (mat.conductivity < 0 || !std::isfinite(mat.conductivity)) mat.conductivity = 0.0;
            if (mat.conductivity > 1e7) {
                std::cerr << "[ZMQ] Warning: Clamping conductivity from " << mat.conductivity << " to 1e7" << std::endl;
                mat.conductivity = 1e7;
            }
            
            mat.id = materials.size();
            materials.push_back(mat);
        }
    }
    
    if (nodes.empty()) {
        int nx = req.value("grid_size_x", 10);
        int ny = req.value("grid_size_y", 10);
        int nz = req.value("grid_size_z", 10);
        double dx = req.value("cell_size", 0.01);
        
        std::cout << "[ZMQ] Generating structured grid: " << nx << "x" << ny << "x" << nz << std::endl;
        
        for (int k = 0; k < nz; ++k) {
            for (int j = 0; j < ny; ++j) {
                for (int i = 0; i < nx; ++i) {
                    Node node;
                    node.x = i * dx;
                    node.y = j * dx;
                    node.z = k * dx;
                    node.id = nodes.size();
                    nodes.push_back(node);
                }
            }
        }
        
        for (int k = 0; k < nz - 1; ++k) {
            for (int j = 0; j < ny - 1; ++j) {
                for (int i = 0; i < nx - 1; ++i) {
                    Element elem;
                    int n0 = k * nx * ny + j * nx + i;
                    int n1 = k * nx * ny + j * nx + i + 1;
                    int n2 = k * nx * ny + (j + 1) * nx + i;
                    int n3 = k * nx * ny + (j + 1) * nx + i + 1;
                    int n4 = (k + 1) * nx * ny + j * nx + i;
                    int n5 = (k + 1) * nx * ny + j * nx + i + 1;
                    int n6 = (k + 1) * nx * ny + (j + 1) * nx + i;
                    int n7 = (k + 1) * nx * ny + (j + 1) * nx + i + 1;
                    
                    elem.node_ids = {n0, n1, n2, n3, n4, n5, n6, n7};
                    elem.material_id = 0;
                    elem.id = elements.size();
                    elements.push_back(elem);
                }
            }
        }
        
        Material default_mat;
        default_mat.epsilon_r = 1.0;
        default_mat.mu_r = 1.0;
        default_mat.conductivity = 0.0;
        default_mat.id = 0;
        materials.push_back(default_mat);
    }
    
    std::cout << "[ZMQ] Mesh: " << nodes.size() << " nodes, " << elements.size() << " elements" << std::endl;
    
    FEMSolver solver;
    if (!solver.initialize(params)) {
        json err_resp = {{"status", "error"}, {"message", "Solver initialization failed"}};
        return err_resp.dump();
    }
    if (!solver.loadMesh(nodes, elements, materials)) {
        json err_resp = {{"status", "error"}, {"message", "Mesh loading failed"}};
        return err_resp.dump();
    }
    if (!solver.assembleStiffnessMatrix()) {
        json err_resp = {{"status", "error"}, {"message", "Matrix assembly failed - check mesh quality"}};
        return err_resp.dump();
    }
    if (!solver.solve()) {
        json err_resp = {{"status", "error"}, {"message", "Solver failed - system may be singular or ill-conditioned"}};
        return err_resp.dump();
    }
    
    std::string output_dir = req.value("output_dir", "output");
    std::string vtk_filename = output_dir + "/simulation_result_" + std::to_string(std::time(nullptr)) + ".vtk";
    solver.exportVTK(vtk_filename);
    
    const FEMResult& result = solver.getResult();
    
    auto end_time = std::chrono::high_resolution_clock::now();
    double total_time = std::chrono::duration<double>(end_time - start_time).count();
    
    json response = {
        {"status", "completed"},
        {"vtk_file", vtk_filename},
        {"num_nodes", nodes.size()},
        {"num_elements", elements.size()},
        {"computation_time", result.computation_time},
        {"total_time", total_time},
        {"converged", result.converged},
        {"iterations", result.iterations},
        {"frequency", params.frequency},
        {"wavelength", params.wavelength},
        {"use_gpu", params.use_gpu},
        {"priority", params.priority},
        {"weight", params.weight}
    };
    
    if (req.value("include_field_data", false)) {
        std::vector<double> e_magnitude;
        for (size_t i = 0; i < nodes.size(); ++i) {
            double ex = std::abs(result.e_field[i * 3 + 0]);
            double ey = std::abs(result.e_field[i * 3 + 1]);
            double ez = std::abs(result.e_field[i * 3 + 2]);
            e_magnitude.push_back(std::sqrt(ex*ex + ey*ey + ez*ez));
        }
        response["e_magnitude"] = e_magnitude;
        
        std::vector<double> h_magnitude;
        for (size_t i = 0; i < nodes.size(); ++i) {
            double hx = std::abs(result.h_field[i * 3 + 0]);
            double hy = std::abs(result.h_field[i * 3 + 1]);
            double hz = std::abs(result.h_field[i * 3 + 2]);
            h_magnitude.push_back(std::sqrt(hx*hx + hy*hy + hz*hz));
        }
        response["h_magnitude"] = h_magnitude;
    }
    
    std::cout << "[ZMQ] Simulation completed in " << total_time << "s" << std::endl;
    
    return response.dump();
}
