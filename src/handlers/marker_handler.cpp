/**
 * @file marker_handler.cpp
 * @brief Implementation of marker management route handlers.
 */

#include "marker_handler.h"
#include "auth_handler.h"
#include "app_context.h"
#include "services/s3_service.h"
#include "services/network_service.h"
#include "services/data_service.h"
#include "utils/string_utils.h"
#include "utils/file_utils.h"
#include "utils/validation_utils.h"
#include "ILocationProvider.hpp"
#include "CameraSensor.hpp"
#include "LidarSensor.hpp"
#include "VnSensor.hpp"
#include "logger.h"
#include <nlohmann/json.hpp>
#include <opencv2/imgcodecs.hpp>
#include <fstream>
#include <filesystem>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <cerrno>
#include <cmath>
#include <random>
#include <iomanip>
#include <set>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace handlers {

// Static variables for save synchronization
static std::mutex saveMutex;
static std::condition_variable saveCondition;
static bool saveRequested = false;
static std::chrono::steady_clock::time_point saveTimestamp;

// Helper function for case-insensitive string comparison
static std::string toLower(const std::string& s) {
    std::string result = s;
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c){ return std::tolower(c); });
    return result;
}

// Generate MongoDB ObjectId format (12 bytes, 24 hex chars) 
std::string generateMongoObjectId() {
    unsigned char oid[12];

    // 4-byte timestamp (seconds since epoch)
    uint32_t timestamp = static_cast<uint32_t>(std::time(nullptr));
    oid[0] = (timestamp >> 24) & 0xFF;
    oid[1] = (timestamp >> 16) & 0xFF;
    oid[2] = (timestamp >> 8) & 0xFF;
    oid[3] = timestamp & 0xFF;

    // 5-byte random
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> dis(0, 255);
    for (int i = 4; i < 9; i++) {
        oid[i] = static_cast<unsigned char>(dis(gen));
    }

    // 3-byte counter (incrementing)
    static uint32_t counter = dis(gen);
    counter++;
    oid[9] = (counter >> 16) & 0xFF;
    oid[10] = (counter >> 8) & 0xFF;
    oid[11] = counter & 0xFF;

    // Convert to hex string
    std::stringstream ss;
    ss << std::hex << std::setfill('0');
    for (int i = 0; i < 12; i++) {
        ss << std::setw(2) << static_cast<int>(oid[i]);
    }

    return ss.str();
}

// Helper function to resolve server project ID from local project ID
static std::string resolveServerProjectId(const std::string& projectId, AppContext& ctx) {
    fs::path ropoliPath = fs::absolute(::utils::getBasePath() + "/ropoli_data.json");

    if (!fs::exists(ropoliPath)) {
        return projectId;
    }

    try {
        std::ifstream ifs(ropoliPath);
        if (ifs.is_open() && ifs.peek() != std::ifstream::traits_type::eof()) {
            json ropoliRoot;
            ifs >> ropoliRoot;
            ifs.close();

            if (ropoliRoot.contains(projectId) &&
                ropoliRoot[projectId].is_object() &&
                ropoliRoot[projectId].contains("synced_to") &&
                !ropoliRoot[projectId]["synced_to"].is_null() &&
                ropoliRoot[projectId]["synced_to"].is_string()) {
                std::string serverProjectId = ropoliRoot[projectId]["synced_to"].get<std::string>();
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                    "Resolved local project " + projectId + " to server ID " + serverProjectId);
                return serverProjectId;
            }
        }
    } catch (const std::exception& e) {
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_warning,
            "Error resolving server project ID: " + std::string(e.what()));
    }

    return projectId;
}

// Get fallback palettes for a project (all markers) 
crow::response getFallbackPalettes(const crow::request& req, const std::string& projectId, AppContext& ctx) {
    // Parse query parameters
    std::string limitStr = req.url_params.get("limit") ? req.url_params.get("limit") : "500";
    int limit = std::stoi(limitStr);

    // In offline mode, read from local JSON file
    fs::path ropoliPath = fs::absolute(::utils::getBasePath() + "/ropoli_data.json");
    json ropoliRoot = json::object();

    bool fileExists = false;
    if (fs::exists(ropoliPath)) {
        std::ifstream ifs(ropoliPath);
        if (ifs.is_open() && ifs.peek() != std::ifstream::traits_type::eof()) {
            try {
                ifs >> ropoliRoot;
                fileExists = true;
            } catch (json::parse_error& e) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                    "Error parsing ropoli_data.json: " + std::string(e.what()));
            }
            ifs.close();
        }
    }

    json formattedMarkers = json::array();

    // Find the actual project_id to use (could be either a direct match or a synced version)
    std::string effectiveProjectId = projectId;

    // Check if this is a MongoDB ID that was synced from a local project
    if (fileExists) {
        for (auto& [localId, projectData] : ropoliRoot.items()) {
            if (projectData.is_object() && projectData.contains("synced_to") &&
                projectData["synced_to"] == projectId) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                    "Found local project " + localId + " synced to server ID " + projectId);
                effectiveProjectId = localId;
                break;
            }
        }

        // If the requested ID is not found directly, check if it's a local ID with a server sync
        if (!ropoliRoot.contains(projectId) && ropoliRoot.contains(effectiveProjectId) &&
            ropoliRoot[effectiveProjectId].is_object() && ropoliRoot[effectiveProjectId].contains("synced_to")) {
            std::string serverProjectId = ropoliRoot[effectiveProjectId]["synced_to"];

            if (ropoliRoot.contains(serverProjectId) &&
                ropoliRoot[serverProjectId].is_object() &&
                ropoliRoot[serverProjectId].contains("markers")) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                    "Using synced server version " + serverProjectId + " for local project " + projectId);
                effectiveProjectId = serverProjectId;
            }
        }
    }

    // Only try to access project data if the file existed and was parsed
    if (fileExists && ropoliRoot.contains(effectiveProjectId)) {
        if (ropoliRoot[effectiveProjectId].contains("markers") && ropoliRoot[effectiveProjectId]["markers"].is_array()) {
            json& markers = ropoliRoot[effectiveProjectId]["markers"];

            int count = 0;
            for (const auto& marker : markers) {
                if (count >= limit) break;

                // Skip the project-level marker
                if (marker.contains("uid") && marker["uid"] == effectiveProjectId) {
                    continue;
                }

                json formattedMarker = marker;

                if (!formattedMarker.contains("uid")) {
                    continue;
                }

                if (!formattedMarker.contains("project_id")) {
                    formattedMarker["project_id"] = projectId;
                } else {
                    formattedMarker["project_id"] = projectId;
                }

                if (!formattedMarker.contains("name")) {
                    formattedMarker["name"] = formattedMarker["uid"];
                }

                if (!formattedMarker.contains("location") || !formattedMarker["location"].is_object()) {
                    formattedMarker["location"] = {
                        {"type", "Point"},
                        {"coordinates", json::array({0.0, 0.0})}
                    };
                } else if (!formattedMarker["location"].contains("coordinates")) {
                    formattedMarker["location"]["coordinates"] = json::array({0.0, 0.0});
                }

                if (!formattedMarker.contains("attributes")) {
                    formattedMarker["attributes"] = json::object();
                }

                if (!formattedMarker.contains("attachments")) {
                    formattedMarker["attachments"] = json::array();
                }

                if (!formattedMarker.contains("verification_status")) {
                    formattedMarker["verification_status"] = "Pending";
                }

                formattedMarkers.push_back(formattedMarker);
                count++;
            }
        }
    }

    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
        "Returning " + std::to_string(formattedMarkers.size()) + " markers from local storage for project " + projectId);

    return crow::response(formattedMarkers.dump());
}

// Get fallback for single palette 
crow::response getFallbackPalette(const crow::request& req, const std::string& paletteUid, AppContext& ctx) {
    fs::path ropoliPath = fs::absolute(::utils::getBasePath() + "/ropoli_data.json");
    json ropoliRoot;

    std::ifstream ifs(ropoliPath);
    if (ifs.is_open() && ifs.peek() != EOF) {
        try {
            ifs >> ropoliRoot;
            ifs.close();
        } catch (json::parse_error& e) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
            "Error parsing ropoli_data.json in getFallbackPalette: " + std::string(e.what()));
            return crow::response(404, "Palette not found");
        }
    } else {
        return crow::response(404, "Palette not found");
    }

    // Search for the palette in all projects
    for (auto& [projectId, projectData] : ropoliRoot.items()) {
        if (!projectData.contains("markers") || !projectData["markers"].is_array()) {
            continue;
        }

        for (const auto& marker : projectData["markers"]) {
            if (marker.contains("uid") && marker["uid"] == paletteUid) {
                json formattedMarker = marker;
                if (!formattedMarker.contains("project_id")) {
                    formattedMarker["project_id"] = projectId;
                }

                if (!formattedMarker.contains("verification_status")) {
                    formattedMarker["verification_status"] = "Pending";
                }
                return crow::response(formattedMarker.dump());
            }
        }
    }
    return crow::response(404, "Palette not found");
}

// Pre-captured GPS snapshot for thread safety (no ctx& reference needed).
struct GpsSnapshot {
    double poleLat;
    double poleLon;
    int    satellites;
    bool   validFix;
};

void updateJsonFile(const std::string& folderName,
                    const std::string& fileName,
                    const std::string& s3BaseUrl,
                    const std::string& logPath,
                    const GpsSnapshot& gps) {
    fs::path ropoliPath = fs::absolute(::utils::getBasePath() + "/ropoli_data.json");
    json ropoliRoot;

    // Read existing data
    std::ifstream inFile(ropoliPath);
    if (inFile.peek() != std::ifstream::traits_type::eof()) {
        try {
            inFile >> ropoliRoot;
        } catch (...) {
            ropoliRoot = json::object();
        }
    }
    inFile.close();

    // Extract project ID from folder name
    std::string projectId = folderName;
    std::string markerId = "";

    size_t slashPos = folderName.find('/');
    if (slashPos != std::string::npos) {
        projectId = folderName.substr(0, slashPos);
        markerId = folderName.substr(slashPos + 1);
    }

    std::string imagePath = s3BaseUrl + folderName + "/" + fileName + "_maincamera.jpg";
    std::string pcapPath = s3BaseUrl + folderName + "/" + fileName + "_lidar.pcap";

    // Ensure project exists with markers array
    if (!ropoliRoot[projectId].contains("markers")) {
        ropoliRoot[projectId]["markers"] = json::array();
    }

    // Find existing marker or create new
    bool markerFound = false;
    double existingLat = 0.0;
    double existingLon = 0.0;

    for (auto& marker : ropoliRoot[projectId]["markers"]) {
        if (marker.contains("uid") && marker["uid"] == markerId) {
            // Add attachment to existing marker
            if (!marker.contains("attachments")) {
                marker["attachments"] = json::array();
            }
            marker["attachments"].push_back({imagePath, pcapPath});
            markerFound = true;

             // Get existing coordinates
            if (marker.contains("location") &&
                marker["location"].contains("coordinates") &&
                marker["location"]["coordinates"].is_array() &&
                marker["location"]["coordinates"].size() >= 2) {
                existingLon = marker["location"]["coordinates"][0];
                existingLat = marker["location"]["coordinates"][1];

                AppLogger::getInstance(logPath).logMessage(log_info,
                    "Found existing marker coordinates: " + std::to_string(existingLat) +
                    ", " + std::to_string(existingLon));
            }
            break;
        }
    }

    // Use pre-captured GPS data
    double poleLat = existingLat;
    double poleLon = existingLon;
    bool useGPS = false;

    if (gps.validFix) {
        if (gps.poleLat == -17 && gps.poleLon == 0) {
            AppLogger::getInstance(logPath).logMessage(log_warning,
                "Detected invalid [0, -17] coordinates pattern, ignoring GPS data");
        } else if (gps.poleLat != 0 || gps.poleLon != 0) {
            poleLat = gps.poleLat;
            poleLon = gps.poleLon;
            useGPS = true;
            AppLogger::getInstance(logPath).logMessage(log_info,
                "Using VN-200 coordinates (satellites: " + std::to_string(gps.satellites) + ")");
        } else {
            AppLogger::getInstance(logPath).logMessage(log_warning,
                "VN-200 returned zero coordinates, using existing marker position");
        }
    } else {
        AppLogger::getInstance(logPath).logMessage(log_warning,
            "No valid GPS fix available");
    }

    // Fallback to Atlanta
    if ((poleLat == 0 && poleLon == 0) || !std::isfinite(poleLat) || !std::isfinite(poleLon)) {
        if (existingLat == 0 && existingLon == 0) {
            poleLat = 33.7490;
            poleLon = -84.3880;
            AppLogger::getInstance(logPath).logMessage(log_warning,
                "No valid coordinates available, using default Atlanta location");
        } else {
            poleLat = existingLat;
            poleLon = existingLon;
            AppLogger::getInstance(logPath).logMessage(log_info,
                "Using existing marker coordinates: " + std::to_string(existingLat) +
                ", " + std::to_string(existingLon));
        }
    }

    if (!markerFound && !markerId.empty()) {
        std::string objectId = generateMongoObjectId();
        json newMarker = {
            {"_id", objectId},
            {"uid", markerId},
            {"name", markerId},
            {"project_id", projectId},
            {"location", {
                {"type", "Point"},
                {"coordinates", {poleLon, poleLat}}
            }},
            {"attributes", json::object()},
            {"attachments", json::array({{imagePath, pcapPath}})},
            {"verification_status", "Verified"},
            {"createdAt", ::utils::getCurrentISOTime()},
            {"updatedAt", ::utils::getCurrentISOTime()}
        };
        ropoliRoot[projectId]["markers"].push_back(newMarker);
    } else if (markerFound && useGPS) {
        for (auto& marker : ropoliRoot[projectId]["markers"]) {
            if (marker.contains("uid") && marker["uid"] == markerId) {
                marker["location"]["coordinates"][0] = poleLon;
                marker["location"]["coordinates"][1] = poleLat;
                break;
            }
        }
    }

    // Write updated data back to file
    std::ofstream outFile(ropoliPath);
    outFile << ropoliRoot.dump(4);
    outFile.close();
}

void registerMarkerRoutes(crow::SimpleApp& app, AppContext& ctx) {

    // Save route — timed sensor recording sequence.
    // t=0s: VN-200 bin recording starts
    // t=1s: LiDAR pcap recording starts
    // t=6s: Camera captures JPEG, then LiDAR stops, then VN-200 stops
    CROW_ROUTE(app, "/save")
    .methods("POST"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }

        json body;
        try {
            body = json::parse(req.body);
        } catch (json::parse_error& e) {
            return crow::response(400, "Invalid JSON");
        }

        std::string command = body["command"];
        std::string fileName = body["timestamp"];
        std::string folderName = body["folder"];

        if (command == "s") {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                "Save command received with fileName: " + fileName + " and folderName: " + folderName);

            // Log GPS state at moment of request.
            bms::ILocationProvider* loc = ctx.getLocationProvider();
            if (loc) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                    "VN-200 at save request - Satellites: " + std::to_string(loc->getSatellites()) +
                    ", Raw Lat: " + std::to_string(loc->getLatitude()) +
                    ", Raw Lon: " + std::to_string(loc->getLongitude()) +
                    ", Pole Lat: " + std::to_string(loc->getPoleLatitude()) +
                    ", Pole Lon: " + std::to_string(loc->getPoleLongitude()) +
                    ", Heading: " + std::to_string(loc->getHeading()) +
                    ", Valid Fix: " + (loc->hasValidFix() ? "YES" : "NO"));
            }

            // Check sensor availability before starting.
            auto* camera = ctx.getCamera();
            auto* lidar  = ctx.getLidar();
            auto* vn     = ctx.getVn();

            if (!camera || !camera->isConnected()) {
                return crow::response(400, "Camera disconnected");
            }
            if (!lidar || !lidar->isConnected()) {
                return crow::response(400, "LiDAR disconnected");
            }
            if (!vn || !vn->isConnected()) {
                return crow::response(400, "VN-200 disconnected");
            }

            std::lock_guard<std::mutex> lock(saveMutex);
            saveRequested = true;
            saveTimestamp = std::chrono::steady_clock::now();

            fs::path folderPath = ::utils::getBasePath() + "/" + folderName;
            if (!fs::exists(folderPath)) {
                fs::create_directories(folderPath);
            }
            std::replace(fileName.begin(), fileName.end(), ':', '_');
            std::string fullPath = (folderPath / fileName).string();

            // Capture values for background thread.
            std::string logPath = ctx.getLogPath();
            bool offlineMode = ctx.isOfflineMode();
            std::string s3BaseUrl = ctx.getS3BaseUrl();
            services::S3Config s3Config = ctx.getS3Config();

            // Snapshot GPS at moment of save request (before the 6s recording delay).
            GpsSnapshot gpsSnap{0.0, 0.0, 0, false};
            if (loc) {
                gpsSnap.validFix   = loc->hasValidFix();
                gpsSnap.satellites = loc->getSatellites();
                gpsSnap.poleLat    = loc->getPoleLatitude();
                gpsSnap.poleLon    = loc->getPoleLongitude();
            }

            // Run the timed recording sequence in background.
            std::thread([camera, lidar, vn, fullPath, folderName, fileName, logPath, offlineMode, s3BaseUrl, s3Config, gpsSnap]() {
                try {
                    std::string binPath  = fullPath + "_vn200.bin";
                    std::string pcapPath = fullPath + "_lidar.pcap";
                    std::string imagePath = fullPath + "_maincamera.jpg";

                    // t=0s: Start VN-200 binary recording.
                    if (!vn->startRecording(binPath)) {
                        AppLogger::getInstance(logPath).logMessage(log_error,
                            "Failed to start VN-200 recording");
                    }

                    // t=1s: Start LiDAR pcap recording.
                    std::this_thread::sleep_for(std::chrono::seconds(1));
                    if (!lidar->startRecording(pcapPath)) {
                        AppLogger::getInstance(logPath).logMessage(log_error,
                            "Failed to start LiDAR recording");
                    }

                    // t=6s: Capture full-res camera image.
                    std::this_thread::sleep_for(std::chrono::seconds(5));

                    if (!camera->captureFullRes(imagePath, std::chrono::milliseconds(30000))) {
                        AppLogger::getInstance(logPath).logMessage(log_warning,
                            "Full-res camera capture failed, falling back to live-view frame");
                        // Fallback: save live-view frame if full-res fails
                        cv::Mat frame = camera->getLatestFrameCopy();
                        if (!frame.empty()) {
                            cv::imwrite(imagePath, frame);
                        } else {
                            AppLogger::getInstance(logPath).logMessage(log_warning,
                                "Camera returned empty frame");
                        }
                    }

                    // Stop LiDAR recording.
                    lidar->stopRecording();

                    // Stop VN-200 recording.
                    vn->stopRecording();

                    // Verify files.
                    bool imageValid = fs::exists(imagePath) && fs::file_size(imagePath) > 0;
                    bool pcapValid  = fs::exists(pcapPath)  && fs::file_size(pcapPath)  > 0;
                    bool binValid   = fs::exists(binPath)   && fs::file_size(binPath)   > 0;

                    AppLogger::getInstance(logPath).logMessage(log_info,
                        "Save complete - Image: " + std::string(imageValid ? "OK" : "FAIL") +
                        ", PCAP: " + std::string(pcapValid ? "OK" : "FAIL") +
                        ", BIN: " + std::string(binValid ? "OK" : "FAIL"));

                    // Update JSON file with local paths.
                    updateJsonFile(folderName, fileName, s3BaseUrl, logPath, gpsSnap);

                    // Upload to S3 if online.
                    if (!offlineMode) {
                        try {
                            if (imageValid) {
                                std::string errorMsg;
                                std::string imageData = ::utils::safeReadFile(imagePath, errorMsg);
                                if (!imageData.empty()) {
                                    std::string imageKey = folderName + "/" + fileName + "_maincamera.jpg";
                                    services::uploadToS3(imageKey, imageData, s3Config, logPath);
                                }
                            }

                            if (pcapValid) {
                                std::string errorMsg;
                                std::string pcapData = ::utils::safeReadFile(pcapPath, errorMsg);
                                if (!pcapData.empty()) {
                                    std::string pcapKey = folderName + "/" + fileName + "_lidar.pcap";
                                    services::uploadToS3(pcapKey, pcapData, s3Config, logPath);
                                }
                            }

                            if (binValid) {
                                std::string errorMsg;
                                std::string binData = ::utils::safeReadFile(binPath, errorMsg);
                                if (!binData.empty()) {
                                    std::string binKey = folderName + "/" + fileName + "_vn200.bin";
                                    services::uploadToS3(binKey, binData, s3Config, logPath);
                                }
                            }

                            AppLogger::getInstance(logPath).logMessage(log_info,
                                "Background upload completed");
                        } catch (const std::exception& e) {
                            AppLogger::getInstance(logPath).logMessage(log_error,
                                "Failed to upload to S3: " + std::string(e.what()));
                        }
                    }

                } catch (const std::exception& e) {
                    AppLogger::getInstance(logPath).logMessage(log_error,
                        "Save sequence error: " + std::string(e.what()));
                }

                saveCondition.notify_all();
            }).detach();

            return crow::response(200, "Save initiated");
        }

        return crow::response(400, "Invalid command");
    });

    // Upload marker with attachments
    CROW_ROUTE(app, "/uploadMarker")
    .methods("POST"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }

        try {
            auto body = json::parse(req.body);

            if (!body.contains("project_id") || !body.contains("marker")) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                    "Missing required fields in uploadMarker request");
                return crow::response(400, "Missing fields in JSON");
            }

            std::string project_id = body["project_id"].get<std::string>();
            auto markerObj = body["marker"];
            std::string markerId = markerObj["id"].get<std::string>();

            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                "Processing uploadMarker for project: " + project_id + ", marker: " + markerId);

            // Check for synced project ID
            fs::path ropoliPath = fs::absolute(::utils::getBasePath() + "/ropoli_data.json");
            json ropoliRoot;
            bool fileExists = false;
            std::string serverProjectId = project_id;

            {
                std::ifstream ifs(ropoliPath);
                if (ifs.is_open() && ifs.peek() != EOF) {
                    try {
                        ifs >> ropoliRoot;
                        fileExists = true;
                    } catch (json::parse_error& e) {
                        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_warning,
                            "Error parsing ropoli_data.json: " + std::string(e.what()));
                    }
                    ifs.close();
                }
            }

            if (fileExists && ropoliRoot.contains(project_id) &&
                ropoliRoot[project_id].is_object() &&
                ropoliRoot[project_id].contains("synced_to")) {
                std::string syncedId = ropoliRoot[project_id]["synced_to"];
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                    "Found synced server ID " + syncedId + " for local project " + project_id);
                serverProjectId = syncedId;
            }

            std::string existingObjectId = "";
            bool isUpdate = false;

            // Check in local project
            if (ropoliRoot.contains(project_id) &&
                ropoliRoot[project_id].contains("markers") &&
                ropoliRoot[project_id]["markers"].is_array()) {
                for (const auto& existingMarker : ropoliRoot[project_id]["markers"]) {
                    if (existingMarker.contains("uid") && existingMarker["uid"] == markerId) {
                        if (existingMarker.contains("_id")) {
                            existingObjectId = existingMarker["_id"].get<std::string>();
                            isUpdate = true;
                        }
                        break;
                    }
                }
            }

            // Also check in synced project
            if (!isUpdate && !serverProjectId.empty() &&
                ropoliRoot.contains(serverProjectId) &&
                ropoliRoot[serverProjectId].contains("markers") &&
                ropoliRoot[serverProjectId]["markers"].is_array()) {
                for (const auto& existingMarker : ropoliRoot[serverProjectId]["markers"]) {
                    if (existingMarker.contains("uid") && existingMarker["uid"] == markerId) {
                        if (existingMarker.contains("_id")) {
                            existingObjectId = existingMarker["_id"].get<std::string>();
                            isUpdate = true;
                        }
                        break;
                    }
                }
            }

            // Prepare attachments array
            json attachmentUrls = json::array();

            // Process imagePaths from temp storage
            if (body.contains("imagePaths") && body["imagePaths"].is_array()) {
                auto imagePathsArr = body["imagePaths"];

                fs::path baseDir = ::utils::getBasePath();
                fs::path projDir = baseDir / project_id;
                fs::path markerDir = projDir / markerId;

                if (!fs::exists(markerDir)) {
                    try {
                        fs::create_directories(markerDir);
                    } catch (const fs::filesystem_error& e) {
                        return crow::response(500, "Failed to create storage directory");
                    }
                }

                int successCount = 0;
                int failCount = 0;

                for (auto& pathItem : imagePathsArr) {
                    std::string tempPath = pathItem.get<std::string>();
                    fs::path tempFilePath(tempPath);
                    std::string fileName = tempFilePath.filename().string();
                    fs::path finalPath = markerDir / fileName;

                    try {
                        if (!fs::exists(tempFilePath)) {
                            failCount++;
                            continue;
                        }

                        std::uintmax_t fileSize = fs::file_size(tempFilePath);
                        if (fileSize == 0) {
                            failCount++;
                            continue;
                        }

                        // Move file with cross-filesystem support 
                        bool moveSuccess = false;
                        try {
                            fs::rename(tempFilePath, finalPath);
                            moveSuccess = true;
                        } catch (const fs::filesystem_error& renameError) {
                            bool isCrossDevice = (renameError.code().value() == EXDEV) ||
                                (std::string(renameError.what()).find("cross-device") != std::string::npos) ||
                                (std::string(renameError.what()).find("Invalid cross-device link") != std::string::npos);

                            if (isCrossDevice) {
                                try {
                                    fs::copy_file(tempFilePath, finalPath, fs::copy_options::overwrite_existing);
                                    if (fs::exists(finalPath)) {
                                        std::uintmax_t copiedSize = fs::file_size(finalPath);
                                        if (copiedSize == fileSize) {
                                            fs::remove(tempFilePath);
                                            moveSuccess = true;
                                        }
                                    }
                                } catch (const std::exception& copyError) {
                                    throw;
                                }
                            } else {
                                throw;
                            }
                        }

                        if (!moveSuccess) {
                            failCount++;
                            continue;
                        }

                        // Upload to S3 if online
                        std::string s3Key = project_id + "/" + markerId + "/" + fileName;
                        std::string s3Url = ctx.getS3BaseUrl() + s3Key;

                        if (!ctx.isOfflineMode()) {
                            std::string errorMsg;
                            std::string fileData = ::utils::safeReadFile(finalPath.string(), errorMsg);
                            if (!fileData.empty()) {
                                services::uploadToS3(s3Key, fileData, ctx.getS3Config(), ctx.getLogPath());
                            }
                        }

                        json attachmentEntry = json::array({s3Url, nullptr});
                        attachmentUrls.push_back(attachmentEntry);
                        successCount++;

                    } catch (const std::exception& e) {
                        failCount++;
                    }
                }

                // Cleanup temp directory
                try {
                    fs::path tempDir = fs::path("temp") / project_id / markerId;
                    if (fs::exists(tempDir) && fs::is_empty(tempDir)) {
                        fs::remove(tempDir);
                        fs::path tempProjectDir = fs::path("temp") / project_id;
                        if (fs::exists(tempProjectDir) && fs::is_empty(tempProjectDir)) {
                            fs::remove(tempProjectDir);
                        }
                    }
                } catch (...) {}
            }
            // Fallback: Process base64 images
            else if (body.contains("images") && body["images"].is_array()) {
                auto imagesArr = body["images"];

                fs::path baseDir = ::utils::getBasePath();
                fs::path projDir = baseDir / project_id;
                fs::path markerDir = projDir / markerId;

                if (!fs::exists(markerDir)) {
                    fs::create_directories(markerDir);
                }

                for (auto& imgItem : imagesArr) {
                    try {
                        std::string fileName = imgItem["fileName"].get<std::string>();
                        std::string dataURL = imgItem["dataURL"].get<std::string>();

                        auto pos = dataURL.find(",");
                        if (pos == std::string::npos) continue;

                        std::string base64Part = dataURL.substr(pos + 1);
                        std::string decoded = ::utils::base64Decode(base64Part);
                        if (decoded.empty()) continue;

                        fs::path localPath = markerDir / fileName;
                        {
                            std::ofstream ofs(localPath, std::ios::binary);
                            ofs.write(decoded.data(), decoded.size());
                            ofs.close();
                        }

                        std::string s3Key = project_id + "/" + markerId + "/" + fileName;
                        std::string s3Url = ctx.getS3BaseUrl() + s3Key;

                        if (!ctx.isOfflineMode()) {
                            services::uploadToS3(s3Key, decoded, ctx.getS3Config(), ctx.getLogPath());
                        }

                        json attachmentEntry = json::array({s3Url, nullptr});
                        attachmentUrls.push_back(attachmentEntry);
                    } catch (...) {}
                }
            }

            // Process existing attachments
            if (body.contains("attachments") && body["attachments"].is_array()) {
                for (auto& attachment : body["attachments"]) {
                    if (attachment.is_array() && attachment.size() == 2) {
                        attachmentUrls.push_back(attachment);
                    }
                }
            }

            // Get coordinates
            double lat = markerObj["lat"].get<double>();
            double lng = markerObj["lng"].get<double>();
            double poleLat = lat;
            double poleLon = lng;
            bool useGPS = false;

            bms::ILocationProvider* loc = ctx.getLocationProvider();
            if (loc && loc->hasValidFix()) {
                double tempLat = loc->getPoleLatitude();
                double tempLon = loc->getPoleLongitude();

                if (!(tempLat == -17 && tempLon == 0) && (tempLat != 0 || tempLon != 0)) {
                    poleLat = tempLat;
                    poleLon = tempLon;
                    useGPS = true;
                }
            }

            if ((poleLat == 0 && poleLon == 0) || !std::isfinite(poleLat) || !std::isfinite(poleLon)) {
                if (lat == 0 && lng == 0) {
                    poleLat = 33.7490;
                    poleLon = -84.3880;
                    lat = poleLat;
                    lng = poleLon;
                }
            } else if (useGPS) {
                lat = poleLat;
                lng = poleLon;
            }

            std::string objectId = isUpdate ? existingObjectId : generateMongoObjectId();

            json newMarker = {
                {"_id", objectId},
                {"uid", markerId},
                {"name", markerObj["attributes"].value("poleName", markerId)},
                {"project_id", project_id},
                {"location", {
                    {"type", "Point"},
                    {"coordinates", {lng, lat}}
                }},
                {"attributes", markerObj["attributes"]},
                {"attachments", attachmentUrls},
                {"verification_status", "Verified"},
                {"createdAt", ::utils::getCurrentISOTime()},
                {"updatedAt", ::utils::getCurrentISOTime()}
            };

            if (markerObj.contains("cameraId")) {
                newMarker["cameraId"] = markerObj["cameraId"];
            } else {
                const char* envCameraId = std::getenv("cameraId");
                newMarker["cameraId"] = envCameraId ? envCameraId : "";
            }

            // Update local JSON
            {
                std::ifstream ifs(ropoliPath);
                if (ifs.is_open() && ifs.peek() != EOF) {
                    try {
                        ifs >> ropoliRoot;
                    } catch (...) {}
                }
            }

            if (!ropoliRoot[project_id].contains("markers") || !ropoliRoot[project_id]["markers"].is_array()) {
                ropoliRoot[project_id]["markers"] = json::array();
            }

            json& markersArr = ropoliRoot[project_id]["markers"];

            int existingIndex = -1;
            for (int i = 0; i < (int)markersArr.size(); i++) {
                if (markersArr[i]["uid"] == markerId) {
                    existingIndex = i;
                    break;
                }
            }

            if (existingIndex < 0) {
                markersArr.push_back(newMarker);
            } else {
                markersArr[existingIndex] = newMarker;
            }

            // Save and mark for sync
            ropoliRoot[project_id]["needs_sync"] = true;
            ropoliRoot[project_id]["last_modified"] = ::utils::getCurrentISOTime();

            std::ofstream ofs(ropoliPath);
            ofs << ropoliRoot.dump(4);
            ofs.close();

            // Update synced project too
            if (ropoliRoot.contains(project_id) &&
                ropoliRoot[project_id].is_object() &&
                ropoliRoot[project_id].contains("synced_to")) {
                std::string syncedId = ropoliRoot[project_id]["synced_to"];
                if (ropoliRoot.contains(syncedId)) {
                    json serverMarker = newMarker;
                    serverMarker["project_id"] = syncedId;

                    if (!ropoliRoot[syncedId].contains("markers")) {
                        ropoliRoot[syncedId]["markers"] = json::array();
                    }

                    json& syncedMarkersArr = ropoliRoot[syncedId]["markers"];
                    bool found = false;
                    for (auto& marker : syncedMarkersArr) {
                        if (marker["uid"] == markerId) {
                            marker = serverMarker;
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        syncedMarkersArr.push_back(serverMarker);
                    }

                    std::ofstream ofs2(ropoliPath);
                    ofs2 << ropoliRoot.dump(4);
                    ofs2.close();
                }
            }

            // Send to API if online
            if (!ctx.isOfflineMode()) {
                std::string authHeader = req.get_header_value("Authorization");
                std::string token = authHeader.substr(7);

                json serverMarker = newMarker;
                serverMarker["project_id"] = serverProjectId;

                std::string method = isUpdate ? "PUT" : "POST";
                std::string url = ctx.getServerUrl() + "/users/palette/" + serverProjectId;
                std::string responseBuffer;
                long httpCode = 0;

                bool success = services::performCurlRequest(url, method, serverMarker.dump(),
                    token, responseBuffer, httpCode, ctx.getLogPath());

                if (success && (httpCode == 200 || httpCode == 201)) {
                    ropoliRoot[project_id]["needs_sync"] = false;
                    ropoliRoot[project_id]["last_synced"] = ::utils::getCurrentISOTime();
                    std::ofstream ofsSync(ropoliPath);
                    ofsSync << ropoliRoot.dump(4);
                    ofsSync.close();
                }

                // Also try batch endpoint
                json batchPayload = {
                    {"data", json::array({serverMarker})},
                    {"delete", json::array()}
                };
                services::performCurlRequest(ctx.getServerUrl() + "/users/palettes/" + serverProjectId,
                    "POST", batchPayload.dump(), token, responseBuffer, httpCode, ctx.getLogPath());
            }

            return crow::response(200, "Marker " + markerId + " with " +
                std::to_string(attachmentUrls.size()) + " attachments " +
                (isUpdate ? "updated" : "created") + ".");

        } catch (const json::parse_error& e) {
            return crow::response(400, "Invalid JSON payload: " + std::string(e.what()));
        } catch (const std::exception& e) {
            return crow::response(500, "Internal server error: " + std::string(e.what()));
        }
    });

    // Get palettes for project
    CROW_ROUTE(app, "/users/palettes/<string>")
    .methods("GET"_method, "POST"_method)
    ([&ctx](const crow::request& req, std::string projectId) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }

        ctx.updateOfflineMode();

        // Parse query parameters
        std::string limitStr = req.url_params.get("limit") ? req.url_params.get("limit") : "30";
        int limit = std::stoi(limitStr);

        if (req.method == crow::HTTPMethod::Get) {
            if (ctx.isOfflineMode()) {
                // In offline mode, read from local JSON file 
                fs::path ropoliPath = fs::absolute(::utils::getBasePath() + "/ropoli_data.json");
                json ropoliRoot = json::object();

                bool fileExists = false;
                if (fs::exists(ropoliPath)) {
                    std::ifstream ifs(ropoliPath);
                    if (ifs.is_open() && ifs.peek() != std::ifstream::traits_type::eof()) {
                        try {
                            ifs >> ropoliRoot;
                            fileExists = true;
                        } catch (json::parse_error& e) {
                            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                                "Error parsing ropoli_data.json: " + std::string(e.what()));
                        }
                        ifs.close();
                    }
                }

                json formattedMarkers = json::array();

                if (fileExists && ropoliRoot.contains(projectId)) {
                    if (ropoliRoot[projectId].contains("markers") && ropoliRoot[projectId]["markers"].is_array()) {
                        json& markers = ropoliRoot[projectId]["markers"];

                        int count = 0;
                        for (const auto& marker : markers) {
                            if (count >= limit) break;

                            if (marker.contains("uid") && marker["uid"] == projectId) {
                                continue;
                            }

                            json formattedMarker = marker;

                            if (!formattedMarker.contains("uid")) continue;

                            if (!formattedMarker.contains("project_id")) {
                                formattedMarker["project_id"] = projectId;
                            }

                            if (!formattedMarker.contains("name")) {
                                formattedMarker["name"] = formattedMarker["uid"];
                            }

                            if (!formattedMarker.contains("location") || !formattedMarker["location"].is_object()) {
                                formattedMarker["location"] = {
                                    {"type", "Point"},
                                    {"coordinates", json::array({0.0, 0.0})}
                                };
                            }

                            if (!formattedMarker.contains("attributes")) {
                                formattedMarker["attributes"] = json::object();
                            }

                            if (!formattedMarker.contains("attachments")) {
                                formattedMarker["attachments"] = json::array();
                            }

                            if (!formattedMarker.contains("verification_status")) {
                                formattedMarker["verification_status"] = "Pending";
                            }

                            formattedMarkers.push_back(formattedMarker);
                            count++;
                        }
                    }
                }

                return crow::response(formattedMarkers.dump());
            } else {
                // Online mode - fetch from API and SAVE TO LOCAL STORAGE 
                try {
                    std::string authHeader = req.get_header_value("Authorization");
                    std::string token = authHeader.substr(7);

                    // Resolve server project ID for synced projects
                    std::string serverProjectId = resolveServerProjectId(projectId, ctx);

                    std::string url = ctx.getServerUrl() + "/users/palettes/" + serverProjectId + "?limit=" + limitStr;
                    std::string responseBuffer;
                    long httpCode = 0;

                    bool success = services::performCurlRequest(
                        url, "GET", "", token, responseBuffer, httpCode, ctx.getLogPath());

                    if (!success || httpCode != 200) {
                        return getFallbackPalettes(req, projectId, ctx);
                    }

                    // Parse and save to local storage
                    try {
                        json apiResponse = json::parse(responseBuffer);

                        json markersData;
                        if (apiResponse.is_array()) {
                            markersData = apiResponse;
                        } else if (apiResponse.contains("data") && apiResponse["data"].is_array()) {
                            markersData = apiResponse["data"];
                        } else {
                            return crow::response("[]");
                        }

                        // SAVE TO LOCAL STORAGE FOR OFFLINE USE 
                        try {
                            fs::path ropoliPath = fs::absolute(::utils::getBasePath() + "/ropoli_data.json");
                            json ropoliRoot;

                            if (fs::exists(ropoliPath)) {
                                std::ifstream ifs(ropoliPath);
                                if (ifs.is_open() && ifs.peek() != EOF) {
                                    ifs >> ropoliRoot;
                                }
                                ifs.close();
                            }

                            if (!ropoliRoot.contains(projectId)) {
                                ropoliRoot[projectId] = json::object();
                            }

                            ropoliRoot[projectId]["markers"] = markersData;

                            std::ofstream ofs(ropoliPath);
                            ofs << ropoliRoot.dump(4);
                            ofs.close();

                            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                                "Saved " + std::to_string(markersData.size()) + " markers from API to local storage");
                        } catch (const std::exception& e) {
                            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                                "Failed to save markers to local storage: " + std::string(e.what()));
                        }

                        return crow::response(markersData.dump());
                    } catch (const json::parse_error& e) {
                        return crow::response("[]");
                    }
                } catch (const std::exception& e) {
                    return getFallbackPalettes(req, projectId, ctx);
                }
            }
        } else {
            // POST - batch update
            json requestBody;
            try {
                requestBody = json::parse(req.body);
            } catch (json::parse_error& e) {
                return crow::response(400, "Invalid JSON payload");
            }

            if (!requestBody.contains("data") || !requestBody["data"].is_array()) {
                return crow::response(400, "Missing or invalid 'data' field");
            }

            json palettes = requestBody["data"];
            json deletePalettes = requestBody.value("delete", json::array());

            if (ctx.isOfflineMode()) {
                // FULL OFFLINE HANDLING 
                fs::path ropoliPath = fs::absolute(::utils::getBasePath() + "/ropoli_data.json");
                json ropoliRoot;

                std::ifstream ifs(ropoliPath);
                if (ifs.is_open() && ifs.peek() != EOF) {
                    try {
                        ifs >> ropoliRoot;
                    } catch (json::parse_error& e) {
                        ropoliRoot = json::object();
                    }
                    ifs.close();
                }

                if (!ropoliRoot.contains(projectId)) {
                    ropoliRoot[projectId] = {{"markers", json::array()}};
                }

                if (!ropoliRoot[projectId].contains("markers")) {
                    ropoliRoot[projectId]["markers"] = json::array();
                }

                // Handle deletes
                if (!deletePalettes.empty()) {
                    auto& markers = ropoliRoot[projectId]["markers"];
                    for (const auto& deleteUid : deletePalettes) {
                        std::string uidToDelete = deleteUid;
                        auto it = std::remove_if(markers.begin(), markers.end(),
                            [&uidToDelete](const json& marker) {
                                return marker.contains("uid") && marker["uid"] == uidToDelete;
                            });
                        if (it != markers.end()) {
                            markers.erase(it, markers.end());
                        }
                    }
                }

                // Handle new/updated palettes
                for (const auto& palette : palettes) {
                    if (!palette.contains("uid")) continue;

                    std::string uid = palette["uid"];

                    auto& markers = ropoliRoot[projectId]["markers"];
                    auto it = std::find_if(markers.begin(), markers.end(),
                        [&uid](const json& marker) {
                            return marker.contains("uid") && marker["uid"] == uid;
                        });

                    if (it != markers.end()) {
                        *it = palette;
                    } else {
                        markers.push_back(palette);
                    }

                    // Create directory for the palette
                    fs::path paletteDir = fs::absolute(::utils::getBasePath() + "/" + projectId + "/" + uid);
                    if (!fs::exists(paletteDir)) {
                        fs::create_directories(paletteDir);
                    }
                }

                // Mark as needing sync
                ropoliRoot[projectId]["needs_sync"] = true;

                std::ofstream ofs(ropoliPath);
                ofs << ropoliRoot.dump(4);
                ofs.close();

                return crow::response(200, "Palettes saved successfully");
            } else {
                // Online mode - send to server, fallback to local on failure
                std::string authHeader = req.get_header_value("Authorization");
                std::string token = authHeader.substr(7);

                // Resolve server project ID for synced projects
                std::string serverProjectId = resolveServerProjectId(projectId, ctx);

                std::string responseBuffer;
                long httpCode = 0;

                bool success = services::performCurlRequest(
                    ctx.getServerUrl() + "/users/palettes/" + serverProjectId,
                    "POST", req.body, token, responseBuffer, httpCode, ctx.getLogPath());

                if (!success || httpCode != 200) {
                    // Fall back to offline mode save 
                    fs::path ropoliPath = fs::absolute(::utils::getBasePath() + "/ropoli_data.json");
                    json ropoliRoot;

                    std::ifstream ifs(ropoliPath);
                    if (ifs.is_open() && ifs.peek() != EOF) {
                        try {
                            ifs >> ropoliRoot;
                        } catch (...) {
                            ropoliRoot = json::object();
                        }
                        ifs.close();
                    }

                    if (!ropoliRoot.contains(projectId)) {
                        ropoliRoot[projectId] = {{"markers", json::array()}};
                    }
                    if (!ropoliRoot[projectId].contains("markers")) {
                        ropoliRoot[projectId]["markers"] = json::array();
                    }

                    for (const auto& palette : palettes) {
                        if (!palette.contains("uid")) continue;
                        std::string uid = palette["uid"];

                        auto& markers = ropoliRoot[projectId]["markers"];
                        auto it = std::find_if(markers.begin(), markers.end(),
                            [&uid](const json& marker) {
                                return marker.contains("uid") && marker["uid"] == uid;
                            });

                        if (it != markers.end()) {
                            *it = palette;
                        } else {
                            markers.push_back(palette);
                        }
                    }

                    ropoliRoot[projectId]["needs_sync"] = true;

                    std::ofstream ofs(ropoliPath);
                    ofs << ropoliRoot.dump(4);
                    ofs.close();

                    return crow::response(200, "Palettes saved locally (API unavailable)");
                }

                return crow::response(httpCode, responseBuffer);
            }
        }
    });

    // Get single palette 
    CROW_ROUTE(app, "/users/palette/<string>")
    .methods("GET"_method)
    ([&ctx](const crow::request& req, std::string paletteUid) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }

        ctx.updateOfflineMode();

        if (ctx.isOfflineMode()) {
            return getFallbackPalette(req, paletteUid, ctx);
        } else {
            try {
                std::string authHeader = req.get_header_value("Authorization");
                std::string token = authHeader.substr(7);

                std::string url = ctx.getServerUrl() + "/users/palette/" + paletteUid;
                std::string responseBuffer;
                long httpCode = 0;

                bool success = services::performCurlRequest(
                    url, "GET", "", token, responseBuffer, httpCode, ctx.getLogPath());

                if (!success || httpCode != 200) {
                    return getFallbackPalette(req, paletteUid, ctx);
                }

                // Save to local storage 
                try {
                    json paletteData = json::parse(responseBuffer);

                    fs::path ropoliPath = fs::absolute(::utils::getBasePath() + "/ropoli_data.json");
                    json ropoliRoot;

                    if (fs::exists(ropoliPath)) {
                        std::ifstream ifs(ropoliPath);
                        if (ifs.is_open() && ifs.peek() != EOF) {
                            ifs >> ropoliRoot;
                        }
                        ifs.close();
                    }

                    std::string projectIdForPalette = paletteData.value("project_id", "unknown");

                    if (!ropoliRoot.contains(projectIdForPalette)) {
                        ropoliRoot[projectIdForPalette] = {{"markers", json::array()}};
                    } else if (!ropoliRoot[projectIdForPalette].contains("markers")) {
                        ropoliRoot[projectIdForPalette]["markers"] = json::array();
                    }

                    bool found = false;
                    for (auto& marker : ropoliRoot[projectIdForPalette]["markers"]) {
                        if (marker.contains("uid") && marker["uid"] == paletteUid) {
                            marker = paletteData;
                            found = true;
                            break;
                        }
                    }

                    if (!found) {
                        ropoliRoot[projectIdForPalette]["markers"].push_back(paletteData);
                    }

                    std::ofstream ofs(ropoliPath);
                    ofs << ropoliRoot.dump(4);
                    ofs.close();
                } catch (...) {}

                return crow::response(responseBuffer);
            } catch (const std::exception& e) {
                return getFallbackPalette(req, paletteUid, ctx);
            }
        }
    });

    // Upload project
    CROW_ROUTE(app, "/uploadProject")
    .methods("POST"_method)
    ([&ctx](const crow::request& req) {
        try {
            // Force fresh network check
            ctx.updateOfflineMode(true);
            bool offlineMode = ctx.isOfflineMode();

            if (!verifyToken(req, ctx)) {
                return crow::response(401, "Unauthorized");
            }

            // If offline, return success - data already saved locally
            if (offlineMode) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                    "Project upload request received in offline mode - data already saved locally");
                return crow::response(200, "Data is saved locally and will be synced when online");
            }

            // Parse JSON payload
            json body;
            try {
                body = json::parse(req.body);
            } catch (json::parse_error& e) {
                return crow::response(400, "Invalid JSON payload");
            }

            if (!body.contains("project_id")) {
                return crow::response(400, "Missing project_id field");
            }

            std::string project_id = body["project_id"].get<std::string>();

            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                "Starting project sync for: " + project_id);

            // Check if project exists and has data
            fs::path ropoliPath = fs::absolute(::utils::getBasePath() + "/ropoli_data.json");
            json ropoliRoot;
            bool hasData = false;

            try {
                std::ifstream ifs(ropoliPath);
                if (ifs.is_open() && ifs.peek() != EOF) {
                    ifs >> ropoliRoot;
                    hasData = ropoliRoot.contains(project_id) &&
                            ropoliRoot[project_id].contains("markers") &&
                            ropoliRoot[project_id]["markers"].is_array() &&
                            ropoliRoot[project_id]["markers"].size() > 0;
                }
                ifs.close();
            } catch (const std::exception& e) {
                return crow::response(500, "Error reading project data");
            }

            if (!hasData) {
                return crow::response(200, "No data to sync for this project");
            }

            // Get token for server requests
            std::string authHeader = req.get_header_value("Authorization");
            if (authHeader.empty() || authHeader.find("Bearer ") != 0) {
                return crow::response(401, "Missing or invalid authorization token");
            }
            std::string token = authHeader.substr(7);

            // STEP 1: Upload All Files To S3
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                "STEP 1: Uploading files to S3...");

            int filesUploaded = 0;
            int filesFailed = 0;
            int filesSkipped = 0;

            std::map<std::string, std::vector<std::string>> uploadedFileUrls;

            fs::path projectFilesDir = fs::absolute(::utils::getBasePath() + "/" + project_id);

            if (fs::exists(projectFilesDir)) {
                try {
                    for (auto& marker : ropoliRoot[project_id]["markers"]) {
                        if (!marker.contains("uid") || marker["uid"] == project_id) {
                            continue;
                        }

                        std::string markerId = marker["uid"].get<std::string>();
                        std::string markerName = marker.value("name", markerId);
                        fs::path markerDir = projectFilesDir / markerId;

                        if (!fs::exists(markerDir)) {
                            if (marker.contains("attachments") && marker["attachments"].is_array() &&
                                marker["attachments"].size() > 0) {
                                filesSkipped += marker["attachments"].size();
                            }
                            continue;
                        }

                        std::vector<std::string> filesToUpload;

                        try {
                            for (const auto& fileEntry : fs::directory_iterator(markerDir)) {
                                if (fs::is_regular_file(fileEntry.path())) {
                                    filesToUpload.push_back(fileEntry.path().string());
                                }
                            }
                        } catch (const fs::filesystem_error& e) {
                            continue;
                        }

                        if (filesToUpload.empty()) {
                            continue;
                        }

                        std::vector<std::string> thisMarkerUrls;

                        for (const std::string& filePath : filesToUpload) {
                            try {
                                fs::path fp(filePath);
                                std::string fileName = fp.filename().string();
                                std::string s3Key = project_id + "/" + markerId + "/" + fileName;

                                std::string errorMsg;
                                std::string fileData = ::utils::safeReadFile(filePath, errorMsg);

                                if (fileData.empty()) {
                                    filesFailed++;
                                    continue;
                                }

                                std::string s3Url = services::uploadToS3(s3Key, fileData,
                                    ctx.getS3Config(), ctx.getLogPath());

                                if (!s3Url.empty()) {
                                    filesUploaded++;
                                    thisMarkerUrls.push_back(s3Url);
                                } else {
                                    filesFailed++;
                                }
                            } catch (const std::exception& e) {
                                filesFailed++;
                            }
                        }

                        if (!thisMarkerUrls.empty()) {
                            uploadedFileUrls[markerId] = thisMarkerUrls;
                        }
                    }
                } catch (const std::exception& e) {
                    return crow::response(500, "File upload failed: " + std::string(e.what()));
                }
            }

            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                "File upload summary: " + std::to_string(filesUploaded) + " uploaded, " +
                std::to_string(filesFailed) + " failed, " + std::to_string(filesSkipped) + " skipped");

            if (filesFailed > 0 && filesUploaded == 0) {
                return crow::response(500, "File upload failed - metadata not updated. Please retry.");
            }

            // STEP 2: Update Metadata With Verified S3 URLs 
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                "STEP 2: Updating metadata with verified S3 URLs...");

            for (auto& marker : ropoliRoot[project_id]["markers"]) {
                if (!marker.contains("uid")) continue;

                std::string markerId = marker["uid"].get<std::string>();

                if (uploadedFileUrls.find(markerId) != uploadedFileUrls.end()) {
                    // Pass 1: Organize files by timestamp 
                    std::map<std::string, std::pair<std::string, std::string>> captureMap;
                    std::vector<std::string> standaloneImages;

                    for (const std::string& url : uploadedFileUrls[markerId]) {
                        size_t lastSlash = url.find_last_of('/');
                        std::string filename = (lastSlash != std::string::npos)
                            ? url.substr(lastSlash + 1) : url;

                        if (url.find("_lidar.pcap") != std::string::npos) {
                            size_t pcapPos = filename.find("_lidar.pcap");
                            if (pcapPos != std::string::npos) {
                                std::string timestamp = filename.substr(0, pcapPos);
                                captureMap[timestamp].second = url;
                            }
                        }
                        else if (url.find("_maincamera.jpg") != std::string::npos) {
                            size_t cameraPos = filename.find("_maincamera.jpg");
                            if (cameraPos != std::string::npos) {
                                std::string timestamp = filename.substr(0, cameraPos);
                                captureMap[timestamp].first = url;
                            }
                        }
                        else {
                            standaloneImages.push_back(url);
                        }
                    }

                    // Pass 2: Build attachments 
                    json newAttachments = json::array();
                    int completePairs = 0;
                    int orphanedPcaps = 0;

                    for (const auto& [timestamp, urls] : captureMap) {
                        const std::string& imageUrl = urls.first;
                        const std::string& pcapUrl = urls.second;

                        if (!imageUrl.empty() && !pcapUrl.empty()) {
                            newAttachments.push_back(json::array({imageUrl, pcapUrl}));
                            completePairs++;
                        }
                        else if (!imageUrl.empty() && pcapUrl.empty()) {
                            newAttachments.push_back(json::array({imageUrl, nullptr}));
                        }
                        else if (imageUrl.empty() && !pcapUrl.empty()) {
                            // SKIP ORPHANED PCAP 
                            orphanedPcaps++;
                            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                                "SKIPPING orphaned PCAP (no image): " + timestamp);
                        }
                    }

                    for (const std::string& imgUrl : standaloneImages) {
                        newAttachments.push_back(json::array({imgUrl, nullptr}));
                    }

                    // Keep existing attachments that weren't just uploaded
                    if (marker.contains("attachments") && marker["attachments"].is_array()) {
                        for (const auto& existingAtt : marker["attachments"]) {
                            if (existingAtt.is_array() && existingAtt.size() >= 1 &&
                                existingAtt[0].is_string()) {
                                std::string existingUrl = existingAtt[0].get<std::string>();
                                if (existingUrl.find(ctx.getS3BaseUrl()) == 0) {
                                    bool justUploaded = false;
                                    for (const auto& att : newAttachments) {
                                        if (att.is_array() && att.size() >= 1 && att[0] == existingUrl) {
                                            justUploaded = true;
                                            break;
                                        }
                                    }
                                    if (!justUploaded) {
                                        newAttachments.push_back(existingAtt);
                                    }
                                }
                            }
                        }
                    }

                    // DEDUPLICATE 
                    std::set<std::string> seen;
                    json deduplicatedAttachments = json::array();

                    for (const auto& att : newAttachments) {
                        if (att.is_array() && att.size() >= 2) {
                            std::string key = (att[0].is_string() ? att[0].get<std::string>() : "") +
                                            "|" +
                                            (att[1].is_string() ? att[1].get<std::string>() : "");

                            if (seen.find(key) == seen.end()) {
                                seen.insert(key);
                                deduplicatedAttachments.push_back(att);
                            }
                        }
                    }

                    marker["attachments"] = deduplicatedAttachments;
                }
            }

            // Save updated metadata locally
            try {
                std::ofstream ofs(ropoliPath);
                ofs << ropoliRoot.dump(4);
                ofs.close();
            } catch (const std::exception& e) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                    "Failed to save metadata locally: " + std::string(e.what()));
            }

            // STEP 3: Send Updated Metadata To Server
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                "STEP 3: Sending verified metadata to server...");

            json palettePayload = {
                {"data", json::array()},
                {"delete", json::array()}
            };

            int markerCount = 0;
            for (const auto& marker : ropoliRoot[project_id]["markers"]) {
                if (marker.contains("uid") && marker["uid"] == project_id) {
                    continue;
                }
                palettePayload["data"].push_back(marker);
                markerCount++;
            }

            if (markerCount == 0) {
                return crow::response(200, "No markers to sync");
            }

            // Determine if this is a server project or local project
            std::string serverProjectId = project_id;
            bool isLocalId = (project_id.find("proj_") == 0 || project_id.length() != 24);

            if (isLocalId) {
                // Check for existing synced_to mapping
                if (ropoliRoot[project_id].contains("synced_to") &&
                    !ropoliRoot[project_id]["synced_to"].is_null() &&
                    ropoliRoot[project_id]["synced_to"].is_string()) {
                    serverProjectId = ropoliRoot[project_id]["synced_to"].get<std::string>();
                    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                        "Using existing server project ID: " + serverProjectId);
                } else {
                    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                        "Creating project on server for local project: " + project_id);

                    // Get project name from projects.json
                    std::string projectName = project_id;
                    fs::path projectsJsonPath = fs::absolute("/usr/share/ropoli/web/projects.json");
                    if (fs::exists(projectsJsonPath)) {
                        try {
                            std::ifstream pFile(projectsJsonPath);
                            json projectsJsonData;
                            pFile >> projectsJsonData;
                            pFile.close();
                            
                            if (projectsJsonData.contains("projects")) {
                                for (const auto& p : projectsJsonData["projects"]) {
                                    if (p.contains("_id") && p["_id"] == project_id) {
                                        projectName = p.value("name", project_id);
                                        break;
                                    }
                                }
                            }
                        } catch (...) {}
                    }

                    json projectPayload = {
                        {"name", projectName},
                        {"type", ropoliRoot[project_id].value("type", "delivery")},
                        {"boundary", ropoliRoot[project_id].value("boundary", json::object())}
                    };

                    std::string createResponse;
                    long createHttpCode = 0;
                    bool createSuccess = services::performCurlRequest(
                        ctx.getServerUrl() + "/users/project",
                        "POST", projectPayload.dump(), token, createResponse, createHttpCode, ctx.getLogPath());

                    if (!createSuccess || (createHttpCode != 200 && createHttpCode != 201)) {
                        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                            "Failed to create project on server: HTTP " + std::to_string(createHttpCode));
                        
                        // Mark for future sync and return partial success
                        ropoliRoot[project_id]["needs_sync"] = true;
                        ropoliRoot[project_id]["last_modified"] = ::utils::getCurrentISOTime();
                        std::ofstream ofs(ropoliPath);
                        ofs << ropoliRoot.dump(4);
                        ofs.close();

                        std::string resultMessage = "Files uploaded to S3!\n\n"
                            "Files uploaded: " + std::to_string(filesUploaded) + "\n" +
                            "Files failed: " + std::to_string(filesFailed) + "\n\n" +
                            "Note: Failed to create project on server. Use 'Save Projects' to retry sync.";

                        return crow::response(200, resultMessage);
                    }

                    try {
                        json createJson = json::parse(createResponse);
                        if (createJson.contains("data") && createJson["data"].contains("_id")) {
                            serverProjectId = createJson["data"]["_id"].get<std::string>();
                        } else if (createJson.contains("_id")) {
                            serverProjectId = createJson["_id"].get<std::string>();
                        }
                    } catch (const std::exception& e) {
                        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                            "Failed to parse server response: " + std::string(e.what()));
                        return crow::response(500, "Failed to parse server response");
                    }

                    if (serverProjectId.empty() || serverProjectId == project_id) {
                        return crow::response(500, "Server did not return valid project ID");
                    }

                    // Store the mapping
                    ropoliRoot[project_id]["synced_to"] = serverProjectId;
                    
                    // Save immediately
                    std::ofstream ofs(ropoliPath);
                    ofs << ropoliRoot.dump(4);
                    ofs.close();

                    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                        "Created server project: " + serverProjectId + " for local: " + project_id);
                }
            } else {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                    "Project ID is already a server ID: " + project_id);
            }

            // Update project_id in all markers to use server ID
            for (auto& markerData : palettePayload["data"]) {
                markerData["project_id"] = serverProjectId;
            }

            std::string url = ctx.getServerUrl() + "/users/palettes/" + serverProjectId;
            std::string responseBuffer;
            long httpCode = 0;

            bool metadataSuccess = services::performCurlRequest(
                url, "POST", palettePayload.dump(), token, responseBuffer, httpCode, ctx.getLogPath());

            if (!metadataSuccess || httpCode != 200) {
                return crow::response(500, "Metadata sync failed (HTTP " +
                    std::to_string(httpCode) + "). Files are on S3 but server not updated. Please retry.");
            }

            // STEP 4: Clear needs_sync flag 
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                "STEP 4: Marking project as synced...");

            try {
                ropoliRoot[project_id]["needs_sync"] = false;
                ropoliRoot[project_id]["last_synced"] = ::utils::getCurrentISOTime();

                std::ofstream ofs(ropoliPath);
                ofs << ropoliRoot.dump(4);
                ofs.close();
            } catch (const std::exception& e) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_warning,
                    "Failed to update needs_sync flag: " + std::string(e.what()));
            }

            std::string resultMessage = "Sync successful!\n\n"
                "Files uploaded: " + std::to_string(filesUploaded) + "\n" +
                "Files failed: " + std::to_string(filesFailed) + "\n" +
                "Files skipped (already on S3): " + std::to_string(filesSkipped) + "\n" +
                "Markers synced: " + std::to_string(markerCount);

            return crow::response(200, resultMessage);

        } catch (const std::exception& e) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                "FATAL ERROR: " + std::string(e.what()));
            return crow::response(500, "Internal server error: " + std::string(e.what()));
        }
    });
}

} // namespace handlers
