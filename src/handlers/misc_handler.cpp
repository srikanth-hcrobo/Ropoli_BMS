/**
 * @file misc_handler.cpp
 * @brief Implementation of miscellaneous route handlers.
 */

#include "misc_handler.h"
#include "auth_handler.h"
#include "app_context.h"
#include "services/s3_service.h"
#include "utils/string_utils.h"
#include "CameraSensor.hpp"
#include "LidarSensor.hpp"
#include "ILocationProvider.hpp"
#include "logger.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace handlers {

// Helper function to get project_map_links.json path (Yocto)
static fs::path getProjectMapLinksPath() {
    // Yocto path
    fs::path yoctoPath = "/usr/share/ropoli/web/project_map_links.json";
    if (fs::exists(yoctoPath.parent_path())) {
        return yoctoPath;
    }
    // Fallback for development
    return fs::absolute("../web/project_map_links.json");
}

void registerMiscRoutes(crow::SimpleApp& app, AppContext& ctx) {
    
    // Health check / status endpoint
    CROW_ROUTE(app, "/status")
    .methods("GET"_method)
    ([&ctx]() {
        json response = {
            {"status",       "ok"},
            {"devicename",   "ropoli"},
            {"version",      "2.0"},
            {"camera",       ctx.getCamera()           && ctx.getCamera()->isConnected()           ? "ok" : "disconnected"},
            {"lidar_camera", ctx.getLidar()            && ctx.getLidar()->isConnected()            ? "ok" : "disconnected"},
            {"imu_gnss",     ctx.getLocationProvider() ? (ctx.getLocationProvider()->hasValidFix() ? "ok" : "no_fix") : "disconnected"}
        };

        return crow::response(response.dump());
    });
    
    // Return S3 config
    CROW_ROUTE(app, "/s3-config")
    .methods("GET"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }
        
        json response = {
            {"baseUrl", ctx.getS3BaseUrl()}
        };
        return crow::response(response.dump());
    });
    
    // Upload file (base64)
    CROW_ROUTE(app, "/uploadFile")
    .methods("POST"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }
        
        json body;
        try {
            body = json::parse(req.body);
        } catch (json::parse_error& e) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error, 
                "Error parsing uploadFile request: " + std::string(e.what()));
            return crow::response(400, "Invalid JSON payload");
        }
        
        if (!body.contains("fileName") || !body.contains("dataURL")) {
            return crow::response(400, "Missing fileName or dataURL field");
        }
        
        std::string fileName = body["fileName"].get<std::string>();
        std::string dataURL = body["dataURL"].get<std::string>();
        
        // Extract base64 data
        auto pos = dataURL.find(",");
        if (pos == std::string::npos) {
            return crow::response(400, "Invalid dataURL format");
        }
        std::string base64Part = dataURL.substr(pos + 1);
        
        // Decode base64
        std::string decoded = utils::base64Decode(base64Part);
        
        fs::path localDir = ctx.getBasePath() + "/test_upload";
        if (!fs::exists(localDir)) {
            fs::create_directories(localDir);
        }
        fs::path localPath = localDir / fileName;
        
        {
            std::ofstream ofs(localPath, std::ios::binary);
            ofs.write(decoded.data(), decoded.size());
            ofs.close();
        }
        
        // Upload to S3 if online
        std::string cloudUrl;
        if (!ctx.isOfflineMode()) {
            std::string key = "test_upload/" + fileName;
            cloudUrl = services::uploadToS3(key, decoded, ctx.getS3Config(), ctx.getLogPath());
        }
        
        json response;
        response["local"] = localPath.string();
        response["cloud"] = cloudUrl;
        
        return crow::response(response.dump());
    });
    
    // Upload temp image (multipart)
    CROW_ROUTE(app, "/upload-temp-image")
    .methods("POST"_method)
    ([&ctx](const crow::request& req) {
        try {
            // Parse multipart form data
            crow::multipart::message msg(req);
            
            // Get the image file
            auto image_part = msg.get_part_by_name("image");
            if (image_part.body.empty()) {
                crow::json::wvalue error;
                error["error"] = "No image file provided";
                return crow::response(400, error);
            }
            
            // Get metadata
            auto marker_id_part = msg.get_part_by_name("markerId");
            auto project_id_part = msg.get_part_by_name("projectId");
            
            std::string marker_id = marker_id_part.body;
            std::string project_id = project_id_part.body;
            
            // Extract filename from Content-Disposition header
            std::string filename = "uploaded_image.jpg";
            auto content_disposition = image_part.get_header_object("Content-Disposition");
            if (content_disposition.params.count("filename")) {
                filename = content_disposition.params["filename"];
            }
            
            // Create temp directory structure
            std::string temp_dir = "temp/" + project_id + "/" + marker_id + "/";
            fs::create_directories(temp_dir);
            
            // Save file to temp location
            std::string temp_path = temp_dir + filename;
            std::ofstream out(temp_path, std::ios::binary);
            out.write(image_part.body.data(), image_part.body.size());
            out.close();
            
            // Return temp path
            crow::json::wvalue response;
            response["tempPath"] = temp_path;
            response["fileName"] = filename;
            response["status"] = "success";
            
            return crow::response(200, response);
            
        } catch (const std::exception& e) {
            crow::json::wvalue error;
            error["error"] = std::string("Upload failed: ") + e.what();
            return crow::response(500, error);
        }
    });
    
    // Project-map link - Create/update
    CROW_ROUTE(app, "/project-map-link")
    .methods("POST"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }
        
        try {
            json requestBody = json::parse(req.body);
            
            std::string projectId = requestBody.value("project_id", "");
            std::string mapId = requestBody.value("map_id", "");
            
            if (projectId.empty() || mapId.empty()) {
                return crow::response(400, "Missing project_id or map_id");
            }
            
            // Load existing links using Yocto path
            fs::path linksPath = getProjectMapLinksPath();
            json links;
            
            if (fs::exists(linksPath)) {
                std::ifstream ifs(linksPath);
                if (ifs.is_open()) {
                    ifs >> links;
                    ifs.close();
                }
            }
            
            // Add/update link
            links[projectId] = {
                {"map_id", mapId},
                {"linked_at", utils::getCurrentISOTime()}
            };
            
            // Save links
            std::ofstream ofs(linksPath);
            ofs << links.dump(4);
            ofs.close();
            
            return crow::response(200, "Link saved");
            
        } catch (const std::exception& e) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error, 
                "Error saving project-map link: " + std::string(e.what()));
            return crow::response(500, "Internal error");
        }
    });
    
    // Project-map link - Get
    CROW_ROUTE(app, "/project-map-link/<string>")
    .methods("GET"_method)
    ([&ctx](const crow::request& req, std::string projectId) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }
        
        try {
            fs::path linksPath = getProjectMapLinksPath();
            
            if (!fs::exists(linksPath)) {
                return crow::response(404, "No links found");
            }
            
            std::ifstream ifs(linksPath);
            json links;
            ifs >> links;
            ifs.close();
            
            if (links.contains(projectId)) {
                return crow::response(links[projectId].dump());
            }
            
            return crow::response(404, "Link not found");
            
        } catch (const std::exception& e) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error, 
                "Error retrieving project-map link: " + std::string(e.what()));
            return crow::response(500, "Internal error");
        }
    });
}

} // namespace handlers
