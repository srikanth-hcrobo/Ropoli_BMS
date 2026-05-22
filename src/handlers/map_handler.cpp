/**
 * @file map_handler.cpp
 * @brief Implementation of map download route handlers.
 */

#include "map_handler.h"
#include "auth_handler.h"
#include "app_context.h"
#include "tiledownloader.h"
#include "utils/validation_utils.h"
#include "utils/string_utils.h"
#include "utils/jwt_utils.h"
#include "logger.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <filesystem>
#include <limits>
#include <thread>
#include <map>
#include <mutex>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace handlers {

// Track active downloads
static std::map<std::string, std::shared_ptr<TileDownloader>> downloaders;
static std::map<std::string, bool> downloadCancelFlags;
static std::mutex downloadMapMutex;

// For progress tracking
static std::map<std::string, std::future<bool>> downloadTasks;
static std::map<std::string, TileDownloader*> downloadInstances;
static std::mutex downloadTasksMutex;

// Helper function to get offline maps directory (Yocto path)
static fs::path getOfflineMapsDir() {
    // Check for Yocto path first
    fs::path yoctoPath = "/usr/share/ropoli/web/offline-maps";
    if (fs::exists(yoctoPath) || fs::create_directories(yoctoPath)) {
        return yoctoPath;
    }
    // Fallback to relative path for development
    return fs::absolute("../web/offline-maps");
}

json getOfflineMaps(AppContext& ctx) {
    json offlineMaps = json::array();
    
    try {
        fs::path offlineMapsDir = getOfflineMapsDir();
        
        for (const auto& entry : fs::directory_iterator(offlineMapsDir)) {
            if (entry.path().extension() == ".json") {
                std::ifstream file(entry.path());
                if (file.is_open()) {
                    json mapData;
                    file >> mapData;
                    offlineMaps.push_back(mapData);
                    file.close();
                }
            }
        }
    } catch (const std::exception& e) {
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
            "Error listing offline maps: " + std::string(e.what()));
    }
    
    return offlineMaps;
}

crow::response startMapDownload(const std::string& name,
                                 const json& coordinates,
                                 int minZoom,
                                 int maxZoom,
                                 const std::string& style,
                                 AppContext& ctx) {
    // Validate zoom levels 
    if (minZoom < 0 || minZoom > 22 || maxZoom < minZoom || maxZoom > 22) {
        return crow::response(400, "Invalid zoom levels. Must be between 0-22 and min <= max");
    }
    
    // Validate coordinates array 
    if (coordinates.size() < 3) {
        return crow::response(400, "Polygon must have at least 3 coordinates");
    }
    
    // Generate unique map ID
    std::string mapId = "map_" + std::to_string(
        std::chrono::system_clock::now().time_since_epoch().count());
    
    // Calculate bounds from coordinates
    double minLon = std::numeric_limits<double>::max();
    double minLat = std::numeric_limits<double>::max();
    double maxLon = std::numeric_limits<double>::lowest();
    double maxLat = std::numeric_limits<double>::lowest();
    
    for (const auto& coord : coordinates) {
        double lon = coord[0];
        double lat = coord[1];
        
        minLon = std::min(minLon, lon);
        minLat = std::min(minLat, lat);
        maxLon = std::max(maxLon, lon);
        maxLat = std::max(maxLat, lat);
    }
    
    // Validate bounds 
    if (minLon >= maxLon || minLat >= maxLat) {
        return crow::response(400, "Invalid bounds calculated from coordinates");
    }
    
    // Create bounds in format expected by TileDownloader 
    json bounds = json::array({
        json::array({minLon, minLat}),  // southwest
        json::array({maxLon, maxLat})   // northeast
    });
    
    // Calculate total tiles and validate 
    int totalTiles = TileDownloader::estimateTileCount(bounds, minZoom, maxZoom);
    
    // Add validation for total tiles 
    if (totalTiles > 100000) {
        return crow::response(400, "Selected area is too large. Please select a smaller region (max 100,000 tiles).");
    }
    
    if (totalTiles == 0) {
        return crow::response(400, "Invalid region selected. No tiles to download.");
    }
    
    // Create metadata for the offline map  format
    json metadata = {
        {"id", mapId},
        {"name", name},
        {"coordinates", coordinates},
        {"bounds", bounds},
        {"minZoom", minZoom},
        {"maxZoom", maxZoom},
        {"style", style},
        {"createdAt", utils::getCurrentISOTime()},
        {"status", "preparing"},
        {"totalTiles", totalTiles},
        {"estimatedSize", totalTiles * 15}
    };
    
    // Create directory for storing offline map metadata (Yocto path)
    fs::path offlineMapsDir = getOfflineMapsDir();
    
    // Create directory for this specific offline map
    fs::path mapDir = offlineMapsDir / mapId;
    if (!fs::exists(mapDir)) {
        fs::create_directories(mapDir);
    }
    
    // Save metadata to a file
    {
        std::ofstream metadataFile(offlineMapsDir / (mapId + ".json"));
        if (!metadataFile.is_open()) {
            return crow::response(500, "Failed to save offline map metadata");
        }
        metadataFile << metadata.dump(4);
        metadataFile.close();
    }
    
    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info, 
        "Created offline map: " + name + " (ID: " + mapId + ")");
    
    // Create the downloader in a separate thread 
    std::string mapboxTokenCopy = ctx.getMapboxToken();
    std::string logPath = ctx.getLogPath();
    
    std::thread([mapId, style, bounds, minZoom, maxZoom, offlineMapsDir, mapboxTokenCopy, totalTiles, logPath]() {
        try {
            // Mark this download as not canceled
            {
                std::lock_guard<std::mutex> lock(downloadMapMutex);
                downloadCancelFlags[mapId] = false;
            }
            
            // Create the downloader
            auto downloader = std::make_shared<TileDownloader>(mapboxTokenCopy, offlineMapsDir.string());
            
            // Store the downloader
            {
                std::lock_guard<std::mutex> lock(downloadMapMutex);
                if (downloadCancelFlags[mapId]) {
                    AppLogger::getInstance(logPath).logMessage(log_info, 
                        "Download was canceled before it started: " + mapId);
                    return;
                }
                downloaders[mapId] = downloader;
            }
            
            // Update status to downloading
            {
                fs::path metadataPath = offlineMapsDir / (mapId + ".json");
                try {
                    std::ifstream metadataFile(metadataPath);
                    json metadata;
                    metadataFile >> metadata;
                    metadataFile.close();
                    
                    metadata["status"] = "downloading";
                    metadata["downloadProgress"] = 0;
                    metadata["downloadedTiles"] = 0;
                    metadata["totalTiles"] = totalTiles;
                    
                    std::ofstream outFile(metadataPath);
                    outFile << metadata.dump(4);
                    outFile.close();
                } catch (const std::exception& e) {
                    AppLogger::getInstance(logPath).logMessage(log_error, 
                        "Error updating metadata: " + std::string(e.what()));
                }
            }
            
            // Use a static mutex for metadata updates (like original uses mtx)
            static std::mutex metadataMutex;
            
            bool success = downloader->downloadTiles(
                mapId, 
                style, 
                bounds, 
                minZoom, 
                maxZoom, 
                [mapId, offlineMapsDir, logPath, &metadataMutex](int downloaded, int total, float progress) {
                    // Check if canceled
                    {
                        std::lock_guard<std::mutex> lock(downloadMapMutex);
                        if (downloadCancelFlags[mapId]) {
                            return;
                        }
                    }
                    
                    // Update the metadata with the current progress
                    try {
                        std::lock_guard<std::mutex> metadataLock(metadataMutex);
                        fs::path metadataPath = offlineMapsDir / (mapId + ".json");
                        std::ifstream metadataFile(metadataPath);
                        json metadata;
                        metadataFile >> metadata;
                        metadataFile.close();
                        
                        metadata["downloadProgress"] = progress;
                        metadata["downloadedTiles"] = downloaded;
                        metadata["totalTiles"] = total;
                        metadata["status"] = progress < 100.0f ? "downloading" : "completed";
                        
                        std::ofstream outFile(metadataPath);
                        outFile << metadata.dump(4);
                        outFile.close();
                    } catch (const std::exception& e) {
                        AppLogger::getInstance(logPath).logMessage(log_error, 
                            "Error updating metadata: " + std::string(e.what()));
                    }
                }
            );
            
            // Clean up after download finishes (success or failure)  status values
            std::string finalStatus = success ? "completed" : "failed";
            
            try {
                std::lock_guard<std::mutex> metadataLock(metadataMutex);
                fs::path metadataPath = offlineMapsDir / (mapId + ".json");
                std::ifstream metadataFile(metadataPath);
                json metadata;
                metadataFile >> metadata;
                metadataFile.close();
                
                metadata["status"] = finalStatus;
                
                std::ofstream outFile(metadataPath);
                outFile << metadata.dump(4);
                outFile.close();
            } catch (const std::exception& e) {
                AppLogger::getInstance(logPath).logMessage(log_error, 
                    "Error updating metadata: " + std::string(e.what()));
            }
            
            // Clean up the downloader
            {
                std::lock_guard<std::mutex> lock(downloadMapMutex);
                downloaders.erase(mapId);
                downloadCancelFlags.erase(mapId);
            }
            
            AppLogger::getInstance(logPath).logMessage(log_info, 
                "Download " + finalStatus + " for map: " + mapId);
            
        } catch (const std::exception& e) {
            AppLogger::getInstance(logPath).logMessage(log_error, 
                "Exception in download thread: " + std::string(e.what()));
            
            static std::mutex metadataMutex;
            try {
                std::lock_guard<std::mutex> metadataLock(metadataMutex);
                fs::path metadataPath = offlineMapsDir / (mapId + ".json");
                std::ifstream metadataFile(metadataPath);
                json metadata;
                metadataFile >> metadata;
                metadataFile.close();
                
                metadata["status"] = "failed";
                metadata["error"] = std::string(e.what());
                
                std::ofstream outFile(metadataPath);
                outFile << metadata.dump(4);
                outFile.close();
            } catch (...) {
                // Ignore nested exceptions
            }
            
            // Clean up the downloader
            {
                std::lock_guard<std::mutex> lock(downloadMapMutex);
                downloaders.erase(mapId);
                downloadCancelFlags.erase(mapId);
            }
        }
    }).detach();
    
    return crow::response(metadata.dump());
}

crow::response cancelMapDownload(const std::string& mapId, AppContext& ctx) {
    std::shared_ptr<TileDownloader> downloader;
    bool found = false;
    
    // First mark as cancelled and get the downloader if it exists
    {
        std::lock_guard<std::mutex> lock(downloadMapMutex);
        downloadCancelFlags[mapId] = true;
        auto it = downloaders.find(mapId);
        if (it != downloaders.end()) {
            downloader = it->second;
            found = true;
        }
    }
    
    if (!found) {
        // Mark as cancelled in metadata even if no active download 
        try {
            fs::path metadataPath = getOfflineMapsDir() / (mapId + ".json");
            if (fs::exists(metadataPath)) {
                static std::mutex metadataMutex;
                std::lock_guard<std::mutex> metadataLock(metadataMutex);
                std::ifstream metadataFile(metadataPath);
                if (metadataFile.is_open()) {
                    json metadata;
                    metadataFile >> metadata;
                    metadataFile.close();
                    
                    if (metadata["status"] == "downloading" || metadata["status"] == "preparing") {
                        metadata["status"] = "cancelled";
                        
                        std::ofstream outFile(metadataPath);
                        outFile << metadata.dump(4);
                        outFile.close();
                    }
                }
            }
        } catch (const std::exception& e) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error, 
                "Error updating metadata during cancel: " + std::string(e.what()));
        }
        
        return crow::response(200, "Download marked as cancelled");
    }
    
    // Cancel the download outside the lock
    if (downloader) {
        downloader->cancelDownload();
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info, 
            "Cancelled download for map: " + mapId);
    }
    
    return crow::response(200, "Download cancellation requested");
}

crow::response getMapDownloadProgress(const std::string& mapId, AppContext& ctx) {
    // Check if there's an active download for this map 
    std::lock_guard<std::mutex> lock(downloadTasksMutex);
    if (downloadTasks.find(mapId) == downloadTasks.end()) {
        return crow::response(404, "No active download found for this map");
    }
    
    // Return the current status
    json response = {
        {"status", "downloading"},
        {"mapId", mapId}
    };
    
    return crow::response(response.dump());
}

crow::response deleteOfflineMap(const std::string& mapId, AppContext& ctx) {
    try {
        fs::path offlineMapsDir = getOfflineMapsDir();
        
        // Delete metadata file
        fs::path metadataPath = offlineMapsDir / (mapId + ".json");
        if (!fs::exists(metadataPath)) {
            return crow::response(404, "Offline map not found");
        }
        
        // Read the map name for logging
        std::ifstream metadataFile(metadataPath);
        std::string mapName = "unknown";
        if (metadataFile.is_open()) {
            json metadata;
            metadataFile >> metadata;
            if (metadata.contains("name")) {
                mapName = metadata["name"];
            }
            metadataFile.close();
        }
        
        // Delete the metadata file
        fs::remove(metadataPath);
        
        // Delete the map directory with all tiles
        fs::path mapDir = offlineMapsDir / mapId;
        if (fs::exists(mapDir)) {
            fs::remove_all(mapDir);
        }
        
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info, 
            "Deleted offline map: " + mapName + " (ID: " + mapId + ")");
        
        return crow::response(200, "Offline map deleted successfully");
    } catch (const std::exception& e) {
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error, 
            "Error deleting offline map: " + std::string(e.what()));
        return crow::response(500, "Error deleting offline map: " + std::string(e.what()));
    }
}

void registerMapRoutes(crow::SimpleApp& app, AppContext& ctx) {
    
    // Get mapbox token
    CROW_ROUTE(app, "/mapbox-token")
    .methods("GET"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }
        
        if (ctx.getMapboxToken().empty()) {
            return crow::response(404, "Mapbox token not configured");
        }
        
        json response = json::object();
        response["token"] = ctx.getMapboxToken();
        return crow::response(response.dump());
    });
    
    // List offline maps
    CROW_ROUTE(app, "/offline-map/list")
    .methods("GET"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }
        
        json maps = getOfflineMaps(ctx);
        return crow::response(maps.dump());
    });
    
    // Start map download
    CROW_ROUTE(app, "/offline-map/download")
    .methods("POST"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }
        
        try {
            json requestBody = json::parse(req.body);
            
            // Validate required fields 
            if (!requestBody.contains("name") || !requestBody.contains("coordinates") ||
                !requestBody.contains("minZoom") || !requestBody.contains("maxZoom") ||
                !requestBody.contains("style")) {
                return crow::response(400, "Missing required fields");
            }
            
            std::string name = requestBody["name"];
            json coordinates = requestBody["coordinates"];
            int minZoom = requestBody["minZoom"];
            int maxZoom = requestBody["maxZoom"];
            std::string style = requestBody["style"];
            
            return startMapDownload(name, coordinates, minZoom, maxZoom, style, ctx);
        } catch (const std::exception& e) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error, 
                "Error downloading offline map: " + std::string(e.what()));
            return crow::response(500, "Error downloading offline map: " + std::string(e.what()));
        }
    });
    
    // View offline map metadata
    CROW_ROUTE(app, "/offline-map/view/<string>")
    .methods("GET"_method)
    ([&ctx](const crow::request& req, std::string mapId) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }
        
        try {
            fs::path metadataPath = getOfflineMapsDir() / (mapId + ".json");
            if (!fs::exists(metadataPath)) {
                return crow::response(404, "Offline map not found");
            }
            
            std::ifstream metadataFile(metadataPath);
            if (!metadataFile.is_open()) {
                return crow::response(500, "Failed to read offline map metadata");
            }
            
            json metadata;
            metadataFile >> metadata;
            metadataFile.close();
            
            return crow::response(metadata.dump());
        } catch (const std::exception& e) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error, 
                "Error viewing offline map: " + std::string(e.what()));
            return crow::response(500, "Error viewing offline map: " + std::string(e.what()));
        }
    });
    
    // Cancel map download
    CROW_ROUTE(app, "/offline-map/download/cancel/<string>")
    .methods("POST"_method)
    ([&ctx](const crow::request& req, std::string mapId) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }
        
        return cancelMapDownload(mapId, ctx);
    });
    
    // Get download progress
    CROW_ROUTE(app, "/offline-map/download/progress/<string>")
    .methods("GET"_method)
    ([&ctx](const crow::request& req, std::string mapId) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }
        
        return getMapDownloadProgress(mapId, ctx);
    });
    
    // Delete offline map
    CROW_ROUTE(app, "/offline-map/delete/<string>")
    .methods("DELETE"_method)
    ([&ctx](const crow::request& req, std::string mapId) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }
        
        return deleteOfflineMap(mapId, ctx);
    });
    
    // Serve offline map tiles 
    CROW_ROUTE(app, "/offline-maps/<string>/<int>/<int>/<int>.png")
    ([&ctx](const crow::request& req, std::string mapId, int zoom, int x, int y) {
        // Transparent PNG fallback
        const unsigned char transparentPNG[] = {
            0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D,
            0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00,
            0x08, 0x06, 0x00, 0x00, 0x00, 0x5C, 0x72, 0xA8, 0x66, 0x00, 0x00, 0x00,
            0x0A, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0x00, 0x01, 0x00, 0x00,
            0x05, 0x00, 0x01, 0x0D, 0x0A, 0x2D, 0xB4, 0x00, 0x00, 0x00, 0x00, 0x49,
            0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82
        };
        
        try {
            // Security check 
            if (mapId.find("..") != std::string::npos || 
                mapId.find("/") != std::string::npos ||
                mapId.find("\\") != std::string::npos) {
                return crow::response(400, "Invalid map ID");
            }
            
            // Build the correct path using Yocto path
            fs::path basePath = getOfflineMapsDir();
            fs::path tilePath = basePath / mapId / std::to_string(zoom) / 
                            std::to_string(x) / (std::to_string(y) + ".png");
            
            // Ensure the path is within the allowed directory
            if (fs::exists(tilePath)) {
                std::string canonicalBase = fs::canonical(basePath).string();
                std::string canonicalTile = fs::canonical(tilePath).string();
                
                if (canonicalTile.find(canonicalBase) != 0) {
                    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_warning, 
                        "Attempted path traversal: " + tilePath.string());
                    return crow::response(403, "Access denied");
                }
            }
            
            // Check if file exists
            if (fs::exists(tilePath) && fs::is_regular_file(tilePath)) {
                std::ifstream file(tilePath, std::ios::binary);
                if (file.is_open()) {
                    // Read file content
                    file.seekg(0, std::ios::end);
                    size_t fileSize = file.tellg();
                    file.seekg(0, std::ios::beg);
                    
                    // Validate file size (5MB max)
                    if (fileSize == 0 || fileSize > 5 * 1024 * 1024) {
                        file.close();
                        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_warning, 
                            "Invalid tile size: " + std::to_string(fileSize) + " bytes");
                        crow::response res(std::string(reinterpret_cast<const char*>(transparentPNG), sizeof(transparentPNG)));
                        res.add_header("Content-Type", "image/png");
                        res.add_header("Cache-Control", "public, max-age=3600");
                        return res;
                    }
                    
                    std::vector<char> buffer(fileSize);
                    file.read(buffer.data(), fileSize);
                    file.close();
                    
                    crow::response res(std::string(buffer.begin(), buffer.end()));
                    res.add_header("Content-Type", "image/png");
                    res.add_header("Cache-Control", "public, max-age=86400"); // Cache for 24 hours
                    return res;
                }
            }
            
            // Return transparent tile as fallback with cache headers
            crow::response res(std::string(reinterpret_cast<const char*>(transparentPNG), sizeof(transparentPNG)));
            res.add_header("Content-Type", "image/png");
            res.add_header("Cache-Control", "public, max-age=3600");
            return res;
            
        } catch (const std::exception& e) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error, 
                "Error serving tile: " + std::string(e.what()));
            return crow::response(500, "Internal server error");
        }
    });
}

} // namespace handlers
