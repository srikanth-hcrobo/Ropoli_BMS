/**
 * @file static_handler.cpp
 * @brief Implementation of static file serving handlers.
 */

#include "static_handler.h"
#include "app_context.h"
#include "logger.h"
#include "utils/jwt_utils.h"
#include <fstream>
#include <sstream>
#include <filesystem>
#include <unordered_map>
#include <jwt-cpp/jwt.h>

namespace fs = std::filesystem;

namespace handlers {

// Helper function to get web directory path (Yocto)
static fs::path getWebDirPath() {
    // Yocto path
    fs::path yoctoPath = "/usr/share/ropoli/web";
    if (fs::exists(yoctoPath) && fs::is_directory(yoctoPath)) {
        return yoctoPath;
    }
    // Fallback for development
    return fs::absolute("../web");
}

std::string getMimeType(const std::string& path) {
    static const std::unordered_map<std::string, std::string> mimeTypes = {
        {".html", "text/html"},
        {".htm", "text/html"},
        {".css", "text/css"},
        {".js", "application/javascript"},
        {".json", "application/json"},
        {".png", "image/png"},
        {".jpg", "image/jpeg"},
        {".jpeg", "image/jpeg"},
        {".gif", "image/gif"},
        {".svg", "image/svg+xml"},
        {".ico", "image/x-icon"},
        {".woff", "font/woff"},
        {".woff2", "font/woff2"},
        {".ttf", "font/ttf"},
        {".txt", "text/plain"},
        {".xml", "application/xml"},
        {".pdf", "application/pdf"}
    };
    
    size_t dotPos = path.find_last_of('.');
    if (dotPos != std::string::npos) {
        std::string ext = path.substr(dotPos);
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        
        auto it = mimeTypes.find(ext);
        if (it != mimeTypes.end()) {
            return it->second;
        }
    }
    
    return "application/octet-stream";
}

void registerStaticRoutes(crow::SimpleApp& app, AppContext& ctx) {
    
    fs::path webDir = getWebDirPath();
    
    // Index.html
    CROW_ROUTE(app, "/index.html")
    ([&ctx, webDir]() {
        std::string filePath = (webDir / "index.html").string();
        std::ifstream fileStream(filePath);
        
        if (!fileStream.is_open()) {
            return crow::response(404, "Page not found");
        }
        
        std::stringstream buffer;
        buffer << fileStream.rdbuf();
        
        crow::response res;
        res.body = buffer.str();
        res.code = 200;
        res.add_header("Content-Type", "text/html");
        return res;
    });
    
    // Map download page
    CROW_ROUTE(app, "/map-download")
    .methods("GET"_method)
    ([&ctx, webDir](const crow::request& req) {
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info, "Received request for /map-download");
        
        // Extract and validate token
        bool isAuthorized = false;
        
        // Check query param token
        std::string token;
        if (req.url_params.get("token")) {
            token = req.url_params.get("token");
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info, "Token found in query parameter");
        }
        // Or check Authorization header
        else {
            std::string authHeader = req.get_header_value("Authorization");
            if (!authHeader.empty() && authHeader.find("Bearer ") == 0) {
                token = authHeader.substr(7);
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info, "Token found in Authorization header");
            }
        }
        
        // Validate token if we found one
        if (!token.empty()) {
            try {
                auto decoded = jwt::decode(token);
                
                // If in offline mode, verify token using local secret
                if (ctx.isOfflineMode()) {
                    try {
                        jwt::verify()
                            .allow_algorithm(jwt::algorithm::hs256{ctx.getJwtSecret()})
                            .with_issuer("ropoli_server")
                            .verify(decoded);
                        
                        isAuthorized = true;
                    } catch (const std::exception& e) {
                        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_warning, 
                            "Token verification failed: " + std::string(e.what()));
                    }
                } else {
                    // Basic validation without verifying signature (online mode)
                    if (decoded.has_expires_at()) {
                        auto exp = decoded.get_expires_at();
                        auto now = std::chrono::system_clock::now();
                        if (exp > now) {
                            isAuthorized = true;
                        } else {
                            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_warning, "Token expired");
                        }
                    } else {
                        // No expiration, accept the token
                        isAuthorized = true;
                    }
                }
            } catch (const std::exception& e) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_warning, 
                    "Token decode failed: " + std::string(e.what()));
            }
        }
        
        if (!isAuthorized) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_warning, "Authorization failed for /map-download, redirecting to /login");
            crow::response res(302);
            res.add_header("Location", "/login");
            res.end();
            return res;
        }
        
        // Resolve file path
        std::string filePath = (webDir / "map-download.html").string();
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info, "Attempting to open file: " + filePath);
        
        // Open the file
        std::ifstream fileStream(filePath);
        if (!fileStream.is_open()) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error, "Failed to open map-download.html at path: " + filePath);
            return crow::response(404, "<h1>Error</h1><p>Map download page not found at: " + filePath + "</p>");
        }
        
        // Read file content
        std::stringstream buffer;
        buffer << fileStream.rdbuf();
        fileStream.close();
        
        crow::response res;
        res.body = buffer.str();
        res.code = 200;
        res.add_header("Content-Type", "text/html");
        
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info, "Successfully served map-download.html");
        
        return res;
    });
    
    // Project page
    CROW_ROUTE(app, "/project/<string>")
    ([&ctx, webDir](const crow::request& req, std::string projectId) {
        std::string filePath = (webDir / "project.html").string();
        std::ifstream fileStream(filePath);
        
        if (!fileStream.is_open()) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error, 
                "Failed to open project.html");
            return crow::response(404, "Project page not found");
        }
        
        std::stringstream buffer;
        buffer << fileStream.rdbuf();
        
        crow::response res;
        res.body = buffer.str();
        res.code = 200;
        res.add_header("Content-Type", "text/html");
        return res;
    });
    
    // Serve static web assets
    CROW_ROUTE(app, "/web/<path>")
    ([&ctx, webDir](const crow::request&, std::string path) {
        // Security: prevent directory traversal
        if (path.find("..") != std::string::npos) {
            return crow::response(403, "Forbidden");
        }
        
        std::string filePath = (webDir / path).string();
        
        // Check if file exists
        if (!fs::exists(filePath) || !fs::is_regular_file(filePath)) {
            return crow::response(404, "File not found");
        }
        
        // Read file
        std::ifstream fileStream(filePath, std::ios::binary);
        if (!fileStream.is_open()) {
            return crow::response(500, "Failed to read file");
        }
        
        std::stringstream buffer;
        buffer << fileStream.rdbuf();
        
        crow::response res;
        res.body = buffer.str();
        res.code = 200;
        res.add_header("Content-Type", getMimeType(path));
        res.add_header("Cache-Control", "public, max-age=3600");
        return res;
    });
    
}

void registerCatchAllRoute(crow::SimpleApp& app) {
    // Redirect any unknown path to /login
    // WARNING: This MUST be called after all other routes are registered
    CROW_ROUTE(app, "/<path>")
    ([](const crow::request&, std::string) {
        crow::response r(302);
        r.add_header("Location", "/login");
        return r;
    });
}

} // namespace handlers
