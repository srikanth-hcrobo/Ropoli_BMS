/**
 * @file main.cpp
 * @brief Entry point for Ropoli Headless application.
 * 
 * This file handles initialization and route registration.
 */

#include <iostream>
#include <csignal>
#include <ctime>
#include <cstdlib>
#include <thread>
#include <aws/core/Aws.h>
#include <curl/curl.h>

#include "crow_all.h"
#include "app_context.h"
#include "logger.h"
#include "maintenance.h"
#include "usbbackup.h"

// Handlers
#include "handlers/auth_handler.h"
#include "handlers/static_handler.h"
#include "handlers/gps_handler.h"
#include "handlers/maintenance_handler.h"
#include "handlers/project_handler.h"
#include "handlers/marker_handler.h"
#include "handlers/map_handler.h"
#include "handlers/misc_handler.h"



std::unique_ptr<crow::SimpleApp> app;
std::thread server_thread;
std::mutex globalUsbOperationMutex;

std::string getCurrentISOTime() {
    auto now = std::chrono::system_clock::now();
    auto time_t_now = std::chrono::system_clock::to_time_t(now);
    
    struct tm tm_buf;
    gmtime_r(&time_t_now, &tm_buf);
    
    char buffer[30];
    strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%S.000Z", &tm_buf);
    
    return std::string(buffer);
}

/**
 * @brief Signal handler for graceful shutdown.
 */
void signal_handler(int signal) {
    if (signal == SIGINT || signal == SIGTERM) {
        auto& ctx = AppContext::getInstance();
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info, 
            "Received signal, shutting down...");
        
        ctx.setRunning(false);
        
        if (app) {
            app->stop();
        }
    }
}

/**
 * @brief Runs the HTTP server.
 */
void run_server() {
    auto& ctx = AppContext::getInstance();
    
    app = std::make_unique<crow::SimpleApp>();
    
    // Register all route handlers
    handlers::registerAuthRoutes(*app, ctx);
    handlers::registerStaticRoutes(*app, ctx);
    handlers::registerGpsRoutes(*app, ctx);
    handlers::registerMaintenanceRoutes(*app, ctx);
    handlers::registerProjectRoutes(*app, ctx);
    handlers::registerMarkerRoutes(*app, ctx);
    handlers::registerMapRoutes(*app, ctx);
    handlers::registerMiscRoutes(*app, ctx);
    
    // Register USB backup routes
    USBBackupManager::getInstance().registerRoutes(app.get());
    
    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info, 
        "Starting server on port 9090");
    app->port(9090).concurrency(4).run();
    
    ctx.setRunning(false);
    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info, "Server stopped");
}

/**
 * @brief Main entry point.
 */
int main() {
    // Initialize AWS SDK
    Aws::SDKOptions awsOptions;
    Aws::InitAPI(awsOptions);
    
    // Initialize CURL
    curl_global_init(CURL_GLOBAL_ALL);
    
    // Load environment variables from system config
    AppContext::loadEnvFromFile("/etc/ropoli/BMS.env");
    
    // Initialize application context
    auto& ctx = AppContext::getInstance();
    if (!ctx.initialize()) {
        std::cerr << "Failed to initialize application context" << std::endl;
        Aws::ShutdownAPI(awsOptions);
        curl_global_cleanup();
        return -1;
    }
    
    // Set up signal handlers
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);
    
    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info, "Application started");
    
    // Start maintenance thread
    std::thread maintenanceThread([&ctx]() {
        std::this_thread::sleep_for(std::chrono::seconds(30));
        MaintenanceManager::getInstance(ctx.getLogPath()).performStartupMaintenance();
    });
    maintenanceThread.detach();
    
    // Initialize USB backup manager
    USBBackupManager::getInstance().initialize(ctx.getLogPath(), &globalUsbOperationMutex);
    
    // Start the HTTP server
    server_thread = std::thread(run_server);
    
    // Wait for server thread
    if (server_thread.joinable()) {
        server_thread.join();
    }
    
    // Cleanup
    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info, "Application exiting");
    ctx.cleanup();
    
    Aws::ShutdownAPI(awsOptions);
    curl_global_cleanup();
    
    return 0;
}
