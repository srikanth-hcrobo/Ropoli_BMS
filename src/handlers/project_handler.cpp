/**
 * @file project_handler.cpp
 * @brief Implementation of project management route handlers.
 */

#include "project_handler.h"
#include "auth_handler.h"
#include "app_context.h"
#include "services/network_service.h"
#include "services/sync_service.h"
#include "services/s3_service.h"
#include "services/data_service.h"
#include "utils/string_utils.h"
#include "utils/file_utils.h"
#include "utils/validation_utils.h"
#include "logger.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <set>
#include <map>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace handlers {

// Helper function to get projects.json path (Yocto)
static fs::path getProjectsJsonPath() {
    // Yocto path
    fs::path yoctoPath = "/usr/share/ropoli/web/projects.json";
    if (fs::exists(yoctoPath.parent_path())) {
        return yoctoPath;
    }
    // Fallback for development
    return fs::absolute("../web/projects.json");
}

// Helper function to get projects directory path (Yocto)
static fs::path getProjectsDirPath() {
    // Yocto path
    fs::path yoctoPath = "/usr/share/ropoli/web/projects";
    if (fs::exists(yoctoPath.parent_path())) {
        return yoctoPath;
    }
    // Fallback for development
    return fs::absolute("../web/projects");
}

crow::response handleOfflineProjectsList(AppContext& ctx) {
    fs::path projectsPath = getProjectsJsonPath();
    json projectsData;

    if (fs::exists(projectsPath)) {
        try {
            std::ifstream fileStream(projectsPath);
            if (fileStream.is_open()) {
                fileStream >> projectsData;
                fileStream.close();
            }
        } catch (const std::exception& e) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                "Error reading projects file: " + std::string(e.what()));
            projectsData = {{"projects", json::array()}};
        }
    } else {
        projectsData = {{"projects", json::array()}};
    }

    json formattedProjects = json::array();
    if (projectsData.contains("projects") && projectsData["projects"].is_array()) {
        for (const auto& project : projectsData["projects"]) {
            formattedProjects.push_back({
                {"_id", project.value("_id", project.value("name", ""))},
                {"name", project.value("name", "")},
                {"type", project.value("type", "delivery")},
                {"boundary", project.value("boundary", json::object())},
                {"createdAt", project.value("createdAt", "")},
                {"updatedAt", project.value("updatedAt", "")}
            });
        }
    }

    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
        "Returning " + std::to_string(formattedProjects.size()) + " projects from local storage");

    return crow::response(formattedProjects.dump());
}

crow::response handleOnlineProjectsList(const std::string& token, AppContext& ctx) {
    std::string url = ctx.getServerUrl() + "/users/projects";
    std::string responseBuffer;
    long httpCode = 0;

    bool success = services::performCurlRequest(
        url, "GET", "", token, responseBuffer, httpCode, ctx.getLogPath());

    if (!success || httpCode != 200) {
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_warning,
            "Online projects fetch failed with code: " + std::to_string(httpCode) +
            ", falling back to offline mode");
        return handleOfflineProjectsList(ctx);
    }

    try {
        json apiResponse = json::parse(responseBuffer);

        if (apiResponse.contains("data") && apiResponse["data"].is_array()) {
            // Save projects locally for offline use
            json localFormat = {{"projects", json::array()}};

            for (const auto& project : apiResponse["data"]) {
                localFormat["projects"].push_back({
                    {"_id", project.value("_id", "")},
                    {"name", project.value("name", "")},
                    {"type", project.value("type", "delivery")},
                    {"boundary", project.value("boundary", json::object())},
                    {"createdAt", project.value("createdAt", "")},
                    {"updatedAt", project.value("updatedAt", "")}
                });
            }

            // Merge with local offline projects
            fs::path projectsPath = getProjectsJsonPath();
            json existingProjects = {{"projects", json::array()}};

            if (fs::exists(projectsPath)) {
                try {
                    std::ifstream inFile(projectsPath);
                    if (inFile.is_open()) {
                        inFile >> existingProjects;
                        inFile.close();
                    }
                } catch (...) {}
            }

            // Load ropoli_data.json to check sync mappings
            fs::path ropoliPath = fs::absolute(::utils::getBasePath() + "/ropoli_data.json");
            json ropoliData;
            bool hasRopoliData = false;

            if (fs::exists(ropoliPath)) {
                try {
                    std::ifstream ropoliFile(ropoliPath);
                    if (ropoliFile.is_open() && ropoliFile.peek() != std::ifstream::traits_type::eof()) {
                        ropoliFile >> ropoliData;
                        hasRopoliData = true;
                    }
                    ropoliFile.close();
                } catch (...) {}
            }

            // Create map of server project IDs
            std::map<std::string, bool> serverIds;
            for (const auto& project : localFormat["projects"]) {
                if (project.contains("_id")) {
                    serverIds[project["_id"].get<std::string>()] = true;
                }
            }

            // Add local-only projects (checking synced_to mappings)
            if (existingProjects.contains("projects")) {
                for (const auto& localProject : existingProjects["projects"]) {
                    std::string localId = localProject.value("_id", "");
                    if (localId.empty()) continue;
                    
                    // Skip if already in server list
                    if (serverIds.find(localId) != serverIds.end()) continue;
                    
                    // Check if this local project was synced to a server project
                    bool isSynced = false;
                    if (hasRopoliData && ropoliData.contains(localId) &&
                        ropoliData[localId].is_object() &&
                        ropoliData[localId].contains("synced_to") &&
                        !ropoliData[localId]["synced_to"].is_null() &&
                        ropoliData[localId]["synced_to"].is_string()) {
                        std::string syncedServerId = ropoliData[localId]["synced_to"].get<std::string>();
                        if (serverIds.find(syncedServerId) != serverIds.end()) {
                            isSynced = true;
                            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                                "Skipping local project " + localId + " - already synced to " + syncedServerId);
                        }
                    }
                    
                    if (!isSynced) {
                        localFormat["projects"].push_back(localProject);
                    }
                }
            }

            // Save merged list
            std::ofstream outFile(projectsPath);
            if (outFile.is_open()) {
                outFile << localFormat.dump(4);
                outFile.close();
            }

            return crow::response(apiResponse["data"].dump());
        }

        return crow::response("[]");
    } catch (const json::parse_error& e) {
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
            "Error parsing API response: " + std::string(e.what()));
        return crow::response("[]");
    }
}

crow::response createProject(const std::string& projectName,
                             const std::string& projectType,
                             const nlohmann::json& boundary,
                             AppContext& ctx) {
    // Generate unique project ID
    std::string projectId = "proj_" + std::to_string(
        std::chrono::system_clock::now().time_since_epoch().count());

    fs::path projectsPath = getProjectsJsonPath();
    json projectsData = {{"projects", json::array()}};

    // Read existing projects
    if (fs::exists(projectsPath)) {
        try {
            std::ifstream fileStream(projectsPath);
            if (fileStream.is_open()) {
                fileStream >> projectsData;
                fileStream.close();
            }
        } catch (...) {}
    }

    // Check for duplicate names (case-insensitive)
    std::string lowerName = utils::toLower(projectName);
    if (projectsData.contains("projects") && projectsData["projects"].is_array()) {
        for (const auto& project : projectsData["projects"]) {
            if (project.contains("name") &&
                utils::toLower(project["name"].get<std::string>()) == lowerName) {
                return crow::response(409, "{\"error\": \"Project already exists\"}");
            }
        }
    }

    // Create new project
    json newProject = {
        {"_id", projectId},
        {"name", projectName},
        {"type", projectType},
        {"boundary", json::object()},
        {"createdAt", utils::getCurrentISOTime()},
        {"updatedAt", utils::getCurrentISOTime()}
    };

    projectsData["projects"].push_back(newProject);

    // Save file
    std::ofstream outFile(projectsPath);
    if (!outFile.is_open()) {
        return crow::response(500, "Failed to save project");
    }
    outFile << projectsData.dump(4);
    outFile.close();

    // Create project directory
    fs::path projectDir = getProjectsDirPath() / projectId;
    fs::create_directories(projectDir);

    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
        "Created project: " + projectName + " with ID: " + projectId);

    crow::response res;
    res.code = 201;
    res.body = newProject.dump();
    res.add_header("Content-Type", "application/json");
    return res;
}

void registerProjectRoutes(crow::SimpleApp& app, AppContext& ctx) {

    // Get projects list
    CROW_ROUTE(app, "/projects")
    .methods("GET"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }

        std::ifstream fileStream(getProjectsJsonPath().string());
        if (!fileStream.is_open()) {
            return crow::response(404, "Projects file not found");
        }

        std::stringstream buffer;
        buffer << fileStream.rdbuf();
        return crow::response(buffer.str());
    });

    // Create project (local)
    CROW_ROUTE(app, "/projects")
    .methods("POST"_method)
    ([&ctx](const crow::request& req) {
        try {
            json body = json::parse(req.body);
            std::string name = body["name"];
            std::string type = body.value("type", "default");
            json boundary = body.value("boundary", json::object());

            return createProject(name, type, boundary, ctx);
        } catch (const std::exception& e) {
            return crow::response(400, "Invalid request: " + std::string(e.what()));
        }
    });

    // Get user's projects (online/offline aware)
    CROW_ROUTE(app, "/users/projects")
    .methods("GET"_method)
    ([&ctx](const crow::request& req) {
        ctx.updateOfflineMode();

        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }

        std::string authHeader = req.get_header_value("Authorization");
        std::string token = authHeader.substr(7);

        if (ctx.isOfflineMode()) {
            return handleOfflineProjectsList(ctx);
        } else {
            return handleOnlineProjectsList(token, ctx);
        }
    });

    // Create user project
    CROW_ROUTE(app, "/users/project")
    .methods("POST"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }

        try {
            json body = json::parse(req.body);

            if (!body.contains("name") || !body.contains("type")) {
                return crow::response(400, "Missing required fields");
            }

            std::string name = body["name"];
            std::string type = body["type"];
            json boundary = body.value("boundary", json::object());

            if (ctx.isOfflineMode()) {
                auto response = createProject(name, type, boundary, ctx);

                // Mark for future sync
                if (response.code == 201) {
                    json projectData = json::parse(response.body);
                    ctx.getDataService()->markProjectNeedsSync(projectData["_id"]);
                }

                return response;
            } else {
                // Forward to server
                std::string authHeader = req.get_header_value("Authorization");
                std::string token = authHeader.substr(7);

                std::string responseBuffer;
                long httpCode = 0;

                bool success = services::performCurlRequest(
                    ctx.getServerUrl() + "/users/project",
                    "POST", req.body, token, responseBuffer, httpCode, ctx.getLogPath());

                if (success && (httpCode == 200 || httpCode == 201)) {
                    return crow::response(httpCode, responseBuffer);
                }

                // Fall back to local creation
                return createProject(name, type, boundary, ctx);
            }
        } catch (const std::exception& e) {
            return crow::response(400, "Invalid request: " + std::string(e.what()));
        }
    });

    // Check pending sync
    CROW_ROUTE(app, "/check-pending-sync")
    .methods("GET"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }

        services::SyncService syncService(
            ctx.getBasePath(), ctx.getServerUrl(), ctx.getLogPath(), ctx.getS3Config());

        auto pending = syncService.getPendingProjects();
        json response = {{"pending_count", static_cast<int>(pending.size())}};

        return crow::response(response.dump());
    });

    // Check pending sync details
    CROW_ROUTE(app, "/check-pending-sync-details")
    .methods("GET"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }

        services::SyncService syncService(
            ctx.getBasePath(), ctx.getServerUrl(), ctx.getLogPath(), ctx.getS3Config());

        json details = syncService.getPendingSyncDetails();
        return crow::response(details.dump());
    });

    // Sync offline projects
    CROW_ROUTE(app, "/sync-offline-projects")
    .methods("POST"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }

        // FIXED
        ctx.updateOfflineMode(true);

        if (ctx.isOfflineMode()) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                "Sync failed: Device is offline after network check");
            return crow::response(400, "{\"error\": \"Cannot sync while offline. Check network connection.\"}");
        }

        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
            "Starting sync-offline-projects (network confirmed online)");

        // Parse request body to get selected projects
        json requestBody;
        std::vector<std::string> selectedProjectIds;

        try {
            if (!req.body.empty()) {
                requestBody = json::parse(req.body);
                if (requestBody.contains("projects") && requestBody["projects"].is_array()) {
                    for (const auto& id : requestBody["projects"]) {
                        selectedProjectIds.push_back(id.get<std::string>());
                    }
                }
            }
        } catch (const std::exception& e) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_warning,
                "Error parsing request body: " + std::string(e.what()));
        }

        int successCount = 0;
        int failedCount = 0;
        json syncResults = json::array();

        std::string authHeader = req.get_header_value("Authorization");
        std::string token = authHeader.substr(7);

        // PART 1: Process ropoli_data.json projects with needs_sync flag
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
            "Part 1: Processing ropoli_data.json projects with needs_sync...");

        fs::path ropoliPath = fs::absolute(::utils::getBasePath() + "/ropoli_data.json");
        json ropoliRoot;

        if (fs::exists(ropoliPath)) {
            try {
                std::ifstream ropoliFile(ropoliPath);
                if (ropoliFile.is_open() && ropoliFile.peek() != std::ifstream::traits_type::eof()) {
                    ropoliFile >> ropoliRoot;
                    ropoliFile.close();

                    for (auto& [projectId, projectData] : ropoliRoot.items()) {
                        if (!projectData.is_object()) continue;
                        if (!projectData.value("needs_sync", false)) continue;

                        // Check if selected
                        if (!selectedProjectIds.empty()) {
                            bool isSelected = false;
                            for (const auto& selectedId : selectedProjectIds) {
                                if (selectedId == projectId) {
                                    isSelected = true;
                                    break;
                                }
                            }
                            if (!isSelected) continue;
                        }

                        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                            "Processing ropoli project: " + projectId);

                        json projectResult = {
                            {"project_id", projectId},
                            {"name", projectId},
                            {"status", "pending"}
                        };

                        try {
                            if (!projectData.contains("markers") ||
                                !projectData["markers"].is_array() ||
                                projectData["markers"].empty()) {
                                throw std::runtime_error("No markers to sync");
                            }

                            int markerCount = 0;
                            for (const auto& marker : projectData["markers"]) {
                                if (marker.contains("uid") && marker["uid"] != projectId) {
                                    markerCount++;
                                }
                            }

                            if (markerCount == 0) {
                                throw std::runtime_error("No valid markers to sync");
                            }

                            // STEP 1: Upload files to S3
                            int filesUploaded = 0;
                            int filesFailed = 0;
                            std::map<std::string, std::vector<std::string>> uploadedFileUrls;

                            fs::path projectFilesDir = fs::absolute(::utils::getBasePath() + "/" + projectId);

                            if (fs::exists(projectFilesDir)) {
                                for (auto& marker : projectData["markers"]) {
                                    if (!marker.contains("uid") || marker["uid"] == projectId) continue;

                                    std::string markerId = marker["uid"].get<std::string>();
                                    fs::path markerDir = projectFilesDir / markerId;

                                    if (!fs::exists(markerDir)) continue;

                                    std::vector<std::string> filesToUpload;
                                    try {
                                        for (const auto& fileEntry : fs::directory_iterator(markerDir)) {
                                            if (fs::is_regular_file(fileEntry)) {
                                                filesToUpload.push_back(fileEntry.path().string());
                                            }
                                        }
                                    } catch (...) { continue; }

                                    if (filesToUpload.empty()) continue;

                                    std::vector<std::string> thisMarkerUrls;

                                    for (const std::string& filePath : filesToUpload) {
                                        try {
                                            fs::path fp(filePath);
                                            std::string fileName = fp.filename().string();
                                            std::string s3Key = projectId + "/" + markerId + "/" + fileName;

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
                                        } catch (...) {
                                            filesFailed++;
                                        }
                                    }

                                    if (!thisMarkerUrls.empty()) {
                                        uploadedFileUrls[markerId] = thisMarkerUrls;
                                    }
                                }
                            }

                            // STEP 2: Update marker attachments with verified S3 URLs
                            for (auto& marker : projectData["markers"]) {
                                if (!marker.contains("uid")) continue;
                                std::string markerId = marker["uid"].get<std::string>();

                                if (uploadedFileUrls.find(markerId) != uploadedFileUrls.end()) {
                                    // Organize files by timestamp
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
                                        else if (url.find("_pointcloud.pcd") != std::string::npos) {
                                            // Legacy PCD files from before sensor migration.
                                            size_t pcdPos = filename.find("_pointcloud.pcd");
                                            if (pcdPos != std::string::npos) {
                                                std::string timestamp = filename.substr(0, pcdPos);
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

                                    // Build attachments - skip orphaned PCDs
                                    json newAttachments = json::array();

                                    for (const auto& [timestamp, urls] : captureMap) {
                                        const std::string& imageUrl = urls.first;
                                        const std::string& pcdUrl = urls.second;

                                        if (!imageUrl.empty() && !pcdUrl.empty()) {
                                            newAttachments.push_back(json::array({imageUrl, pcdUrl}));
                                        } else if (!imageUrl.empty()) {
                                            newAttachments.push_back(json::array({imageUrl, nullptr}));
                                        }
                                        // Skip orphaned PCDs (no image)
                                    }

                                    for (const std::string& imgUrl : standaloneImages) {
                                        newAttachments.push_back(json::array({imgUrl, nullptr}));
                                    }

                                    // Deduplicate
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

                            // Save updated ropoli_data.json
                            try {
                                std::ofstream ropoliOutFile(ropoliPath);
                                ropoliOutFile << ropoliRoot.dump(4);
                                ropoliOutFile.close();
                            } catch (...) {}

                            // STEP 3: Determine server project ID and send to server
                            std::string serverProjectId = projectId;
                            bool isLocalId = (projectId.find("proj_") == 0 || projectId.length() != 24);

                            if (isLocalId) {
                                if (projectData.contains("synced_to") &&
                                    !projectData["synced_to"].is_null() &&
                                    projectData["synced_to"].is_string()) {
                                    serverProjectId = projectData["synced_to"].get<std::string>();
                                    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                                        "Using existing server project ID: " + serverProjectId);
                                } else {
                                    // FIXED: Create project on server first
                                    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                                        "Creating project on server for: " + projectId);

                                    // Get project name from projects.json
                                    std::string projectName = projectId;
                                    fs::path projectsJsonPath = getProjectsJsonPath();
                                    if (fs::exists(projectsJsonPath)) {
                                        try {
                                            std::ifstream pFile(projectsJsonPath);
                                            json projectsJsonData;
                                            pFile >> projectsJsonData;
                                            pFile.close();
                                            
                                            if (projectsJsonData.contains("projects")) {
                                                for (const auto& p : projectsJsonData["projects"]) {
                                                    if (p.contains("_id") && p["_id"] == projectId) {
                                                        projectName = p.value("name", projectId);
                                                        break;
                                                    }
                                                }
                                            }
                                        } catch (...) {}
                                    }

                                    json projectPayload = {
                                        {"name", projectName},
                                        {"type", projectData.value("type", "delivery")},
                                        {"boundary", projectData.value("boundary", json::object())}
                                    };

                                    std::string createResponse;
                                    long createHttpCode = 0;
                                    bool createSuccess = services::performCurlRequest(
                                        ctx.getServerUrl() + "/users/project",
                                        "POST", projectPayload.dump(), token, createResponse, createHttpCode, ctx.getLogPath());

                                    if (!createSuccess || (createHttpCode != 200 && createHttpCode != 201)) {
                                        throw std::runtime_error("Failed to create project on server: HTTP " + std::to_string(createHttpCode));
                                    }

                                    try {
                                        json createJson = json::parse(createResponse);
                                        if (createJson.contains("data") && createJson["data"].contains("_id")) {
                                            serverProjectId = createJson["data"]["_id"].get<std::string>();
                                        } else if (createJson.contains("_id")) {
                                            serverProjectId = createJson["_id"].get<std::string>();
                                        }
                                    } catch (const std::exception& parseErr) {
                                        throw std::runtime_error("Failed to parse server response");
                                    }

                                    if (serverProjectId.empty() || serverProjectId == projectId) {
                                        throw std::runtime_error("Server did not return valid project ID");
                                    }

                                    // Store the mapping
                                    projectData["synced_to"] = serverProjectId;
                                    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                                        "Created server project with ID: " + serverProjectId);
                                }
                            }

                            json palettePayload = {
                                {"data", json::array()},
                                {"delete", json::array()}
                            };

                            for (const auto& marker : projectData["markers"]) {
                                if (marker.contains("uid") && marker["uid"] != projectId) {
                                    json markerCopy = marker;
                                    markerCopy["project_id"] = serverProjectId;
                                    palettePayload["data"].push_back(markerCopy);
                                }
                            }

                            std::string url = ctx.getServerUrl() + "/users/palettes/" + serverProjectId;
                            std::string responseBuffer;
                            long httpCode = 0;

                            bool success = services::performCurlRequest(
                                url, "POST", palettePayload.dump(), token, responseBuffer, httpCode, ctx.getLogPath());

                            if (success && httpCode == 200) {
                                // Clear needs_sync flag
                                projectData["needs_sync"] = false;
                                projectData["last_synced"] = ::utils::getCurrentISOTime();

                                std::ofstream ropoliOutFile(ropoliPath);
                                ropoliOutFile << ropoliRoot.dump(4);
                                ropoliOutFile.close();

                                projectResult["status"] = "completed";
                                projectResult["markers_count"] = markerCount;
                                projectResult["files_uploaded"] = filesUploaded;
                                successCount++;

                                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                                    "Successfully synced project: " + projectId + " -> " + serverProjectId);
                            } else {
                                throw std::runtime_error("Metadata sync failed: HTTP " + std::to_string(httpCode));
                            }

                        } catch (const std::exception& e) {
                            projectResult["status"] = "failed";
                            projectResult["error"] = e.what();
                            failedCount++;

                            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                                "Failed to sync project " + projectId + ": " + std::string(e.what()));
                        }

                        syncResults.push_back(projectResult);
                    }
                }
            } catch (const std::exception& e) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                    "Error processing ropoli_data.json: " + std::string(e.what()));
            }
        }

        // PART 2: Process offline_projects_pending.json
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
            "Part 2: Processing offline_projects_pending.json...");

        fs::path pendingPath = fs::absolute(::utils::getBasePath() + "/offline_projects_pending.json");

        if (fs::exists(pendingPath)) {
            json pendingProjects;

            try {
                std::ifstream pendingFile(pendingPath);
                pendingFile >> pendingProjects;
                pendingFile.close();

                if (pendingProjects.contains("pending_projects") &&
                    pendingProjects["pending_projects"].is_array()) {

                    for (auto& project : pendingProjects["pending_projects"]) {
                        if (!selectedProjectIds.empty()) {
                            bool isSelected = false;
                            std::string projId = project["project_id"];
                            for (const auto& selectedId : selectedProjectIds) {
                                if (selectedId == projId) {
                                    isSelected = true;
                                    break;
                                }
                            }
                            if (!isSelected) continue;
                        }

                        if (project.value("sync_status", "pending") == "completed") continue;

                        std::string projId = project["project_id"];
                        std::string projectName = project["name"];

                        json projectResult = {
                            {"project_id", projId},
                            {"name", projectName},
                            {"status", "pending"}
                        };

                        try {
                            // Read project details from projects.json
                            fs::path projectsPath = getProjectsJsonPath();
                            json projectsData;
                            std::ifstream projectsFile(projectsPath);
                            projectsFile >> projectsData;
                            projectsFile.close();

                            json projectDetails;
                            bool foundProject = false;

                            for (const auto& p : projectsData["projects"]) {
                                if (p["_id"] == projId) {
                                    projectDetails = p;
                                    foundProject = true;
                                    break;
                                }
                            }

                            if (!foundProject) {
                                throw std::runtime_error("Project not found in local storage");
                            }

                            // Create project on server
                            std::string projectUrl = ctx.getServerUrl() + "/users/project";
                            std::string responseBuffer;
                            long httpCode = 0;

                            json serverProjectData = {
                                {"name", projectName},
                                {"type", projectDetails.value("type", "delivery")},
                                {"boundary", projectDetails.value("boundary", json::object())}
                            };

                            bool success = services::performCurlRequest(
                                projectUrl, "POST", serverProjectData.dump(), token, responseBuffer, httpCode, ctx.getLogPath());

                            if (!success || httpCode != 200) {
                                throw std::runtime_error("Failed to create project on server: HTTP " + std::to_string(httpCode));
                            }

                            // Parse response to get server-assigned project ID
                            json serverResponse = json::parse(responseBuffer);
                            std::string serverProjectId = "";

                            if (serverResponse.contains("_id")) {
                                serverProjectId = serverResponse["_id"].get<std::string>();
                            } else if (serverResponse.contains("data") &&
                                    serverResponse["data"].is_object() &&
                                    serverResponse["data"].contains("_id")) {
                                serverProjectId = serverResponse["data"]["_id"].get<std::string>();
                            }

                            if (serverProjectId.empty()) {
                                throw std::runtime_error("Could not get server project ID from response");
                            }

                            projectResult["server_project_id"] = serverProjectId;

                            // Update pending project status
                            project["sync_status"] = "completed";
                            project["last_sync_attempt"] = ::utils::getCurrentISOTime();
                            project["sync_attempts"] = project.value("sync_attempts", 0) + 1;
                            project["server_project_id"] = serverProjectId;

                            // Also update ropoli_data.json with synced_to mapping
                            if (ropoliRoot.contains(projId)) {
                                ropoliRoot[projId]["synced_to"] = serverProjectId;
                                std::ofstream ropoliOutFile(ropoliPath);
                                ropoliOutFile << ropoliRoot.dump(4);
                                ropoliOutFile.close();
                            }

                            projectResult["status"] = "completed";
                            successCount++;

                            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                                "Successfully synced offline project: " + projId + " -> " + serverProjectId);

                        } catch (const std::exception& e) {
                            project["sync_status"] = "failed";
                            project["last_sync_attempt"] = ::utils::getCurrentISOTime();
                            project["sync_attempts"] = project.value("sync_attempts", 0) + 1;
                            project["last_error"] = e.what();

                            projectResult["status"] = "failed";
                            projectResult["error"] = e.what();
                            failedCount++;

                            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                                "Failed to sync offline project " + projId + ": " + std::string(e.what()));
                        }

                        syncResults.push_back(projectResult);
                    }

                    // Update pending projects file
                    std::ofstream outFile(pendingPath);
                    outFile << pendingProjects.dump(4);
                    outFile.close();
                }
            } catch (const std::exception& e) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                    "Error processing offline_projects_pending.json: " + std::string(e.what()));
            }
        }

        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
            "Sync complete: " + std::to_string(successCount) + " succeeded, " +
            std::to_string(failedCount) + " failed");

        json result = {
            {"success", successCount},
            {"failed", failedCount},
            {"results", syncResults}
        };

        return crow::response(result.dump());
    });
}

} // namespace handlers
