#ifndef ZMQ_SERVER_H
#define ZMQ_SERVER_H

#include <string>
#include <thread>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <queue>
#include <unordered_map>
#include <chrono>
#include <zmq.hpp>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

struct SimTask {
    std::string task_id;
    std::string json_request;
    std::string priority;
    double weight;
    std::string user_id;
    double virtual_finish;
    double arrival_time;
    double estimated_service;
};

struct TaskCompare {
    bool operator()(const SimTask& a, const SimTask& b) {
        return a.virtual_finish > b.virtual_finish;
    }
};

struct QueueStats {
    size_t total_received;
    size_t total_completed;
    double total_service_time;
    std::unordered_map<std::string, size_t> priority_counts;
    std::unordered_map<std::string, double> priority_service_time;
};

class ZMQServer {
public:
    ZMQServer(const std::string& address = "tcp://*:5555");
    ~ZMQServer();
    
    bool start();
    void stop();
    bool isRunning() const { return running_.load(); }
    
    void setSimulationCallback(
        std::function<std::string(const std::string&)> callback) {
        simulation_callback_ = std::move(callback);
    }
    
    json getQueueStatus() const;
    
private:
    static constexpr double DEFAULT_WEIGHTS[4] = {10.0, 5.0, 2.0, 1.0};
    static constexpr const char* PRIORITY_NAMES[4] = {"critical", "high", "normal", "low"};
    static constexpr double AGING_THRESHOLD = 60.0;
    static constexpr int MAX_QUEUE_SIZE = 1000;
    
    void run();
    void workerLoop();
    std::string handleRequest(const std::string& request);
    std::string processSimulationTask(const std::string& json_request);
    
    double getPriorityWeight(const std::string& priority) const;
    double calculateEstimatedService(const json& req) const;
    double applyAging(SimTask& task, double now);
    SimTask getNextTask();
    void updateVirtualTime(double real_elapsed);
    
    std::string address_;
    std::atomic<bool> running_;
    std::thread receiver_thread_;
    std::thread worker_thread_;
    
    mutable std::mutex queue_mutex_;
    std::condition_variable queue_cv_;
    
    std::priority_queue<SimTask, std::vector<SimTask>, TaskCompare> ready_queue_;
    std::unordered_map<std::string, SimTask> active_tasks_;
    
    double virtual_time_;
    double last_real_time_;
    double total_active_weight_;
    
    QueueStats stats_;
    
    std::function<std::string(const std::string&)> simulation_callback_;
};

#endif
