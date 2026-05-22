/**
 * @file maintenance_handler.cpp
 * @brief Implementation of maintenance route handlers.
 */

#include "maintenance_handler.h"
#include "auth_handler.h"
#include "app_context.h"
#include "maintenance.h"
#include <thread>

namespace handlers {

void registerMaintenanceRoutes(crow::SimpleApp& app, AppContext& ctx) {
    
    // Get maintenance status
    CROW_ROUTE(app, "/maintenance/status")
    .methods("GET"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }
        
        std::string stats = MaintenanceManager::getInstance(ctx.getLogPath()).getStorageStats();
        return crow::response(stats);
    });
    
    // Force maintenance run
    CROW_ROUTE(app, "/maintenance/force")
    .methods("POST"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }
        
        // Run maintenance in background thread
        std::string logPath = ctx.getLogPath();
        std::thread([logPath]() { 
            MaintenanceManager::getInstance(logPath).forceMaintenanceRun();
        }).detach();
        
        return crow::response(200, "Maintenance started");
    });
}

} // namespace handlers
