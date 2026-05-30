#include <iostream>
#include <string>
#include <cstdlib>
#include <csignal>

#include "../include/zmq_server.h"

ZMQServer* g_server = nullptr;

void signalHandler(int signal) {
    std::cout << "\nReceived signal " << signal << ", shutting down..." << std::endl;
    if (g_server) {
        g_server->stop();
    }
    exit(0);
}

int main(int argc, char* argv[]) {
    std::string address = "tcp://*:5555";
    bool use_gpu = false;
    int cuda_device = 0;
    
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--address" && i + 1 < argc) {
            address = argv[++i];
        } else if (arg == "--gpu") {
            use_gpu = true;
        } else if (arg == "--cuda-device" && i + 1 < argc) {
            cuda_device = std::atoi(argv[++i]);
        } else if (arg == "--help" || arg == "-h") {
            std::cout << "Usage: " << argv[0] << " [options]" << std::endl;
            std::cout << "Options:" << std::endl;
            std::cout << "  --address <addr>    ZMQ bind address (default: tcp://*:5555)" << std::endl;
            std::cout << "  --gpu               Enable GPU acceleration" << std::endl;
            std::cout << "  --cuda-device <id>  CUDA device ID (default: 0)" << std::endl;
            std::cout << "  --help, -h          Show this help" << std::endl;
            return 0;
        }
    }
    
    const char* cuda_env = std::getenv("CUDA_VISIBLE_DEVICES");
    if (cuda_env) {
        std::cout << "[Main] CUDA_VISIBLE_DEVICES=" << cuda_env << std::endl;
    }
    
    signal(SIGINT, signalHandler);
    signal(SIGTERM, signalHandler);
    
    std::cout << "========================================" << std::endl;
    std::cout << "  Metamaterial FEM Solver Server" << std::endl;
    std::cout << "========================================" << std::endl;
    std::cout << "Address: " << address << std::endl;
    std::cout << "GPU: " << (use_gpu ? "enabled" : "disabled") << std::endl;
    std::cout << "CUDA Device: " << cuda_device << std::endl;
    std::cout << "========================================" << std::endl;
    
    try {
        g_server = new ZMQServer(address);
        
        if (!g_server->start()) {
            std::cerr << "Failed to start server" << std::endl;
            return 1;
        }
        
        std::cout << "Server running. Press Ctrl+C to stop." << std::endl;
        
        while (g_server->isRunning()) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
        
    } catch (const std::exception& e) {
        std::cerr << "Exception: " << e.what() << std::endl;
        return 1;
    }
    
    delete g_server;
    return 0;
}
