/**
 * @file sync_service.cpp
 * @brief Implementation of sync service with full S3 upload support.
 */

#include "sync_service.h"
#include "network_service.h"
#include "s3_service.h"
#include "file_utils.h"
#include "string_utils.h"
#include <fstream>
#include <filesystem>
#include <chrono>
#include <ctime>
#include <set>
#include <algorithm>

#ifdef HAS_LOGGER
#include "logger.h"
#endif

namespace fs = std::filesystem;

namespace services {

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

SyncService::SyncService(const std::string& basePath, 
                         const std::string& serverUrl,
                         const std::string& logPath,
                         const S3Config& s3Config)
    : m_basePath(basePath), m_serverUrl(serverUrl), m_logPath(logPath), m_s3Config(s3Config) {
}

json SyncService::readPendingProjectsFile() {
    fs::path pendingPath = fs::absolute(m_basePath + "/offline_projects_pending.json");
    
    if (!fs::exists(pendingPath)) {
        return json::array();
    }
    
    try {
        std::ifstream file(pendingPath);
        if (file.is_open() && file.peek() != std::ifstream::traits_type::eof()) {
            json data;
            file >> data;
            return data;
        }
    } catch (const std::exception& e) {
#ifdef HAS_LOGGER
        AppLogger::getInstance(m_logPath).logMessage(log_warning,
            "Error reading pending projects: " + std::string(e.what()));
#endif
    }
    
    return json::array();
}

bool SyncService::writePendingProjectsFile(const json& data) {
    fs::path pendingPath = fs::absolute(m_basePath + "/offline_projects_pending.json");
    
    try {
        std::ofstream file(pendingPath);
        if (file.is_open()) {
            file << data.dump(4);
            return true;
        }
    } catch (const std::exception& e) {
#ifdef HAS_LOGGER
        AppLogger::getInstance(m_logPath).logMessage(log_error,
            "Error writing pending projects: " + std::string(e.what()));
#endif
    }
    
    return false;
}

std::vector<PendingSyncProject> SyncService::getPendingProjects() {
    std::vector<PendingSyncProject> result;
    
    // Read ropoli_data.json for project info
    fs::path ropoliPath = fs::absolute(m_basePath + "/ropoli_data.json");
    
    if (!fs::exists(ropoliPath)) {
        return result;
    }
    
    try {
        std::ifstream file(ropoliPath);
        if (!file.is_open()) return result;
        
        json ropoliData;
        file >> ropoliData;
        
        for (auto& [projectId, projectData] : ropoliData.items()) {
            if (!projectData.is_object()) continue;
            
            bool needsSync = projectData.value("needs_sync", false);
            bool alreadySynced = projectData.contains("synced_to") && 
                                 !projectData["synced_to"].is_null();
            
            // Project needs sync if marked or has unsynced markers
            if (needsSync || !alreadySynced) {
                PendingSyncProject project;
                project.localId = projectId;
                project.name = projectData.value("name", projectId);
                project.needsSync = needsSync;
                project.lastModified = projectData.value("last_modified", "");
                
                // Count markers
                if (projectData.contains("markers") && projectData["markers"].is_array()) {
                    project.markerCount = projectData["markers"].size();
                } else {
                    project.markerCount = 0;
                }
                
                result.push_back(project);
            }
        }
    } catch (const std::exception& e) {
#ifdef HAS_LOGGER
        AppLogger::getInstance(m_logPath).logMessage(log_error,
            "Error getting pending projects: " + std::string(e.what()));
#endif
    }
    
    return result;
}

bool SyncService::projectNeedsSync(const std::string& projectId) {
    fs::path ropoliPath = fs::absolute(m_basePath + "/ropoli_data.json");
    
    try {
        std::ifstream file(ropoliPath);
        if (!file.is_open()) return false;
        
        json ropoliData;
        file >> ropoliData;
        
        if (ropoliData.contains(projectId)) {
            return ropoliData[projectId].value("needs_sync", false);
        }
    } catch (...) {}
    
    return false;
}

json SyncService::getPendingSyncDetails() {
    json result = {{"projects", json::array()}};
    
    auto pending = getPendingProjects();
    
    for (const auto& project : pending) {
        result["projects"].push_back({
            {"project_id", project.localId},
            {"name", project.name},
            {"marker_count", project.markerCount},
            {"sync_attempts", 0},
            {"last_error", ""}
        });
    }
    
    return result;
}

std::string SyncService::createServerProject(const json& projectData, 
                                             const std::string& token) {
    std::string url = m_serverUrl + "/users/project";
    std::string responseBuffer;
    long httpCode = 0;
    
    json payload = {
        {"name", projectData.value("name", "Untitled")},
        {"type", projectData.value("type", "delivery")},
        {"boundary", projectData.value("boundary", json::object())}
    };
    
    bool success = performCurlRequest(url, "POST", payload.dump(), token, 
                                      responseBuffer, httpCode, m_logPath);
    
    if (success && (httpCode == 200 || httpCode == 201)) {
        try {
            json response = json::parse(responseBuffer);
            
            // Handle nested response format
            if (response.contains("data") && response["data"].contains("_id")) {
                return response["data"]["_id"].get<std::string>();
            } else if (response.contains("_id")) {
                return response["_id"].get<std::string>();
            }
        } catch (...) {}
    }
    
#ifdef HAS_LOGGER
    AppLogger::getInstance(m_logPath).logMessage(log_error,
        "Failed to create server project: HTTP " + std::to_string(httpCode));
#endif
    
    return "";
}

bool SyncService::uploadMarkerToServer(const json& marker,
                                       const std::string& serverProjectId,
                                       const std::string& token) {
    std::string url = m_serverUrl + "/users/palette";
    std::string responseBuffer;
    long httpCode = 0;
    
    // Prepare marker payload
    json payload = marker;
    payload["project_id"] = serverProjectId;
    
    bool success = performCurlRequest(url, "POST", payload.dump(), token,
                                      responseBuffer, httpCode, m_logPath);
    
    return success && (httpCode == 200 || httpCode == 201);
}

void SyncService::uploadProjectFilesToS3(const std::string& projectId,
                                         json& projectData,
                                         std::map<std::string, std::vector<std::string>>& uploadedFileUrls,
                                         int& filesUploaded,
                                         int& filesFailed) {
    fs::path projectFilesDir = fs::absolute(m_basePath + "/" + projectId);
    
    if (!fs::exists(projectFilesDir)) {
#ifdef HAS_LOGGER
        AppLogger::getInstance(m_logPath).logMessage(log_info,
            "  No local files directory (files may already be on S3)");
#endif
        return;
    }
    
#ifdef HAS_LOGGER
    AppLogger::getInstance(m_logPath).logMessage(log_info,
        "  Uploading files from: " + projectFilesDir.string());
#endif
    
    if (!projectData.contains("markers") || !projectData["markers"].is_array()) {
        return;
    }
    
    for (auto& marker : projectData["markers"]) {
        if (!marker.contains("uid") || marker["uid"] == projectId) {
            continue;
        }
        
        std::string markerId = marker["uid"].get<std::string>();
        std::string markerName = marker.value("name", markerId);
        fs::path markerDir = projectFilesDir / markerId;
        
        if (!fs::exists(markerDir)) {
#ifdef HAS_LOGGER
            AppLogger::getInstance(m_logPath).logMessage(log_info,
                "    Marker " + markerName + ": No local files");
#endif
            continue;
        }
        
        // Collect files to upload
        std::vector<std::string> filesToUpload;
        
        try {
            for (const auto& fileEntry : fs::directory_iterator(markerDir)) {
                if (fs::is_regular_file(fileEntry)) {
                    filesToUpload.push_back(fileEntry.path().string());
                }
            }
        } catch (const fs::filesystem_error& e) {
#ifdef HAS_LOGGER
            AppLogger::getInstance(m_logPath).logMessage(log_warning,
                "    Error scanning directory: " + std::string(e.what()));
#endif
            continue;
        }
        
        if (filesToUpload.empty()) {
#ifdef HAS_LOGGER
            AppLogger::getInstance(m_logPath).logMessage(log_info,
                "    Marker " + markerName + ": No files to upload");
#endif
            continue;
        }
        
#ifdef HAS_LOGGER
        AppLogger::getInstance(m_logPath).logMessage(log_info,
            "    Marker " + markerName + ": " + std::to_string(filesToUpload.size()) + " files");
#endif
        
        std::vector<std::string> thisMarkerUrls;
        
        // Upload each file
        for (const std::string& filePath : filesToUpload) {
            try {
                fs::path fp(filePath);
                std::string fileName = fp.filename().string();
                std::string s3Key = projectId + "/" + markerId + "/" + fileName;
                
                // Read file
                std::string errorMsg;
                std::string fileData = ::utils::safeReadFile(filePath, errorMsg);
                
                if (fileData.empty()) {
#ifdef HAS_LOGGER
                    AppLogger::getInstance(m_logPath).logMessage(log_warning,
                        "      ✗ " + fileName + ": " + errorMsg);
#endif
                    filesFailed++;
                    continue;
                }
                
                // Upload to S3
                std::string s3Url = uploadToS3(s3Key, fileData, m_s3Config, m_logPath);
                
                if (!s3Url.empty()) {
                    filesUploaded++;
                    thisMarkerUrls.push_back(s3Url);
#ifdef HAS_LOGGER
                    AppLogger::getInstance(m_logPath).logMessage(log_info,
                        "      ✓ " + fileName + " → S3");
#endif
                } else {
                    filesFailed++;
#ifdef HAS_LOGGER
                    AppLogger::getInstance(m_logPath).logMessage(log_error,
                        "      ✗ " + fileName + ": Upload failed");
#endif
                }
            } catch (const std::exception& e) {
#ifdef HAS_LOGGER
                AppLogger::getInstance(m_logPath).logMessage(log_error,
                    "      ✗ Exception: " + std::string(e.what()));
#endif
                filesFailed++;
            }
        }
        
        if (!thisMarkerUrls.empty()) {
            uploadedFileUrls[markerId] = thisMarkerUrls;
        }
    }
}

json SyncService::organizeAttachments(const std::vector<std::string>& uploadedUrls) {
    // Pass 1: Organize files by timestamp
    std::map<std::string, std::pair<std::string, std::string>> captureMap;
    std::vector<std::string> standaloneImages;
    
    for (const std::string& url : uploadedUrls) {
        size_t lastSlash = url.find_last_of('/');
        std::string filename = (lastSlash != std::string::npos) 
            ? url.substr(lastSlash + 1) 
            : url;
        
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
    
    // Pass 2: Build attachments from organized data
    json newAttachments = json::array();
    
    for (const auto& [timestamp, urls] : captureMap) {
        const std::string& imageUrl = urls.first;
        const std::string& pcdUrl = urls.second;
        
        if (!imageUrl.empty() && !pcdUrl.empty()) {
            // Complete pair
            newAttachments.push_back(json::array({imageUrl, pcdUrl}));
        }
        else if (!imageUrl.empty() && pcdUrl.empty()) {
            // Image only
            newAttachments.push_back(json::array({imageUrl, nullptr}));
        }
        else if (imageUrl.empty() && !pcdUrl.empty()) {
            // Skip orphaned PCD (no image)
#ifdef HAS_LOGGER
            AppLogger::getInstance(m_logPath).logMessage(log_warning,
                "SKIPPING orphaned PCD (no image): " + timestamp);
#endif
        }
    }
    
    // Add standalone images
    for (const std::string& imgUrl : standaloneImages) {
        newAttachments.push_back(json::array({imgUrl, nullptr}));
    }
    
    return newAttachments;
}

void SyncService::updateMarkerAttachments(json& marker, 
                                          const std::vector<std::string>& uploadedUrls) {
    json newAttachments = organizeAttachments(uploadedUrls);
    
    // Keep existing attachments that weren't just uploaded
    if (marker.contains("attachments") && marker["attachments"].is_array()) {
        for (const auto& existingAtt : marker["attachments"]) {
            if (existingAtt.is_array() && existingAtt.size() >= 1 && 
                existingAtt[0].is_string()) {
                std::string existingUrl = existingAtt[0].get<std::string>();
                if (existingUrl.find(m_s3Config.baseUrl) == 0) {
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

    // Deduplicate before saving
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

SyncResult SyncService::syncProjectToServer(const std::string& projectId, 
                                            const std::string& token) {
    SyncResult result;
    result.success = false;
    result.markersSynced = 0;
    result.markersFailed = 0;
    result.filesUploaded = 0;
    result.filesFailed = 0;
    
    // Read project data
    fs::path ropoliPath = fs::absolute(m_basePath + "/ropoli_data.json");
    json ropoliData;
    
    try {
        std::ifstream file(ropoliPath);
        if (!file.is_open()) {
            result.message = "Cannot read project data";
            return result;
        }
        file >> ropoliData;
    } catch (const std::exception& e) {
        result.message = "Error reading project data: " + std::string(e.what());
        return result;
    }
    
    if (!ropoliData.contains(projectId)) {
        result.message = "Project not found";
        return result;
    }
    
    json& projectData = ropoliData[projectId];
    
    // Determine server project ID
    // - If projectId is already a MongoDB ObjectID (24 hex chars), use it directly
    // - If projectId is a local ID (e.g., proj_*) check synced_to or create on server
    std::string serverProjectId = projectId;
    bool isLocalId = (projectId.find("proj_") == 0 || projectId.length() != 24);
    
    if (isLocalId) {
        if (projectData.contains("synced_to") && !projectData["synced_to"].is_null()) {
            serverProjectId = projectData["synced_to"].get<std::string>();
        } else {
            // Create new project on server
            serverProjectId = createServerProject(projectData, token);
            if (serverProjectId.empty()) {
                result.message = "Failed to create project on server";
                return result;
            }
            // Store the mapping
            projectData["synced_to"] = serverProjectId;
        }
    }
    
    result.serverProjectId = serverProjectId;
    
    // STEP 1: Upload files to S3
    std::map<std::string, std::vector<std::string>> uploadedFileUrls;
    uploadProjectFilesToS3(projectId, projectData, uploadedFileUrls, 
                           result.filesUploaded, result.filesFailed);
    
    // STEP 2: Update marker attachments with verified S3 URLs
    if (projectData.contains("markers") && projectData["markers"].is_array()) {
        for (auto& marker : projectData["markers"]) {
            if (!marker.contains("uid")) continue;
            
            std::string markerId = marker["uid"].get<std::string>();
            
            if (uploadedFileUrls.find(markerId) != uploadedFileUrls.end()) {
                updateMarkerAttachments(marker, uploadedFileUrls[markerId]);
            }
        }
    }
    
    // Save updated ropoli_data.json
    try {
        std::ofstream ropoliFile(ropoliPath);
        ropoliFile << ropoliData.dump(4);
        ropoliFile.close();
#ifdef HAS_LOGGER
        AppLogger::getInstance(m_logPath).logMessage(log_info, "  ✓ Updated ropoli_data.json");
#endif
    } catch (const std::exception& e) {
#ifdef HAS_LOGGER
        AppLogger::getInstance(m_logPath).logMessage(log_error,
            "  ✗ Failed to update ropoli_data.json: " + std::string(e.what()));
#endif
    }
    
    // STEP 3: Send to server
    json palettePayload = {
        {"data", json::array()},
        {"delete", json::array()}
    };
    
    if (projectData.contains("markers") && projectData["markers"].is_array()) {
        for (const auto& marker : projectData["markers"]) {
            if (marker.contains("uid") && marker["uid"] != projectId) {
                palettePayload["data"].push_back(marker);
                result.markersSynced++;
            }
        }
    }
    
    std::string url = m_serverUrl + "/users/palettes/" + serverProjectId;
    std::string responseBuffer;
    long httpCode = 0;
    
    bool success = performCurlRequest(
        url, "POST", palettePayload.dump(), token, responseBuffer, httpCode, m_logPath);
    
    if (success && httpCode == 200) {
#ifdef HAS_LOGGER
        AppLogger::getInstance(m_logPath).logMessage(log_info,
            "  ✓ Metadata synced successfully");
#endif
        
        // STEP 4: Clear needs_sync flag and set last_synced
        markProjectSynced(projectId, serverProjectId);
        
        result.success = true;
        result.message = "Synced " + std::to_string(result.markersSynced) + " markers, " +
                        std::to_string(result.filesUploaded) + " files";
    } else {
        result.message = "Metadata sync failed: HTTP " + std::to_string(httpCode);
        result.markersFailed = result.markersSynced;
        result.markersSynced = 0;
    }
    
    return result;
}

int SyncService::syncMarkers(const std::string& projectId,
                             const std::string& serverProjectId,
                             const std::string& token) {
    fs::path ropoliPath = fs::absolute(m_basePath + "/ropoli_data.json");
    int synced = 0;
    
    try {
        std::ifstream file(ropoliPath);
        if (!file.is_open()) return 0;
        
        json ropoliData;
        file >> ropoliData;
        
        if (!ropoliData.contains(projectId)) return 0;
        
        json& projectData = ropoliData[projectId];
        if (!projectData.contains("markers") || !projectData["markers"].is_array()) {
            return 0;
        }
        
        for (const auto& marker : projectData["markers"]) {
            if (uploadMarkerToServer(marker, serverProjectId, token)) {
                synced++;
            }
        }
    } catch (...) {}
    
    return synced;
}

bool SyncService::markProjectSynced(const std::string& localProjectId,
                                    const std::string& serverProjectId) {
    fs::path ropoliPath = fs::absolute(m_basePath + "/ropoli_data.json");
    
    try {
        // Read current data
        json ropoliData;
        std::ifstream inFile(ropoliPath);
        if (inFile.is_open()) {
            inFile >> ropoliData;
            inFile.close();
        }
        
        // Update sync info
        if (!ropoliData.contains(localProjectId)) {
            ropoliData[localProjectId] = json::object();
        }
        
        ropoliData[localProjectId]["synced_to"] = serverProjectId;
        ropoliData[localProjectId]["needs_sync"] = false;
        ropoliData[localProjectId]["last_synced"] = ::utils::getCurrentISOTime();
        
        // Write back
        std::ofstream outFile(ropoliPath);
        if (outFile.is_open()) {
            outFile << ropoliData.dump(4);
            return true;
        }
    } catch (const std::exception& e) {
#ifdef HAS_LOGGER
        AppLogger::getInstance(m_logPath).logMessage(log_error,
            "Error marking project synced: " + std::string(e.what()));
#endif
    }
    
    return false;
}

void SyncService::processOfflinePendingProjects(const std::string& token,
                                                const std::vector<std::string>& selectedProjectIds,
                                                int& successCount,
                                                int& failedCount,
                                                json& syncResults) {
    fs::path pendingPath = fs::absolute(m_basePath + "/offline_projects_pending.json");
    
    if (!fs::exists(pendingPath)) {
#ifdef HAS_LOGGER
        AppLogger::getInstance(m_logPath).logMessage(log_info,
            "  No offline_projects_pending.json found");
#endif
        return;
    }
    
    json pendingProjects;
    
    try {
        std::ifstream pendingFile(pendingPath);
        pendingFile >> pendingProjects;
        pendingFile.close();
        
        if (!pendingProjects.contains("pending_projects") || 
            !pendingProjects["pending_projects"].is_array()) {
            return;
        }
        
        for (auto& project : pendingProjects["pending_projects"]) {
            std::string projectId = project["project_id"];
            
            // Skip if not in selected list
            if (!selectedProjectIds.empty()) {
                bool isSelected = false;
                for (const auto& selectedId : selectedProjectIds) {
                    if (selectedId == projectId) {
                        isSelected = true;
                        break;
                    }
                }
                if (!isSelected) {
                    continue;
                }
            }
            
            // Skip already completed projects
            if (project.value("sync_status", "pending") == "completed") {
                continue;
            }
            
            std::string projectName = project["name"];
            
#ifdef HAS_LOGGER
            AppLogger::getInstance(m_logPath).logMessage(log_info,
                "Processing offline project: " + projectName + " [" + projectId + "]");
#endif
            
            json projectResult = {
                {"project_id", projectId},
                {"name", projectName},
                {"status", "pending"}
            };
            
            try {
                // Read project details from projects.json (using Yocto path)
                fs::path projectsPath = getProjectsJsonPath();
                json projectsData;
                std::ifstream projectsFile(projectsPath);
                projectsFile >> projectsData;
                projectsFile.close();
                
                // Find this project's data
                json projectData;
                bool foundProject = false;
                
                for (const auto& p : projectsData["projects"]) {
                    if (p["_id"] == projectId) {
                        projectData = p;
                        foundProject = true;
                        break;
                    }
                }
                
                if (!foundProject) {
                    throw std::runtime_error("Project not found in local storage");
                }
                
                // Create project on the server
                std::string serverProjectId = createServerProject(projectData, token);
                
                if (serverProjectId.empty()) {
                    throw std::runtime_error("Failed to create project on server");
                }
                
#ifdef HAS_LOGGER
                AppLogger::getInstance(m_logPath).logMessage(log_info,
                    "  Server assigned ID: " + serverProjectId);
#endif
                
                projectResult["server_project_id"] = serverProjectId;
                
                // Mark as completed
                project["sync_status"] = "completed";
                project["last_sync_attempt"] = ::utils::getCurrentISOTime();
                project["sync_attempts"] = project.value("sync_attempts", 0) + 1;
                project["server_project_id"] = serverProjectId;
                
                projectResult["status"] = "completed";
                successCount++;
                
            } catch (const std::exception& e) {
                project["sync_status"] = "failed";
                project["last_sync_attempt"] = ::utils::getCurrentISOTime();
                project["sync_attempts"] = project.value("sync_attempts", 0) + 1;
                project["last_error"] = e.what();
                
                projectResult["status"] = "failed";
                projectResult["error"] = e.what();
                failedCount++;
                
#ifdef HAS_LOGGER
                AppLogger::getInstance(m_logPath).logMessage(log_error,
                    "✗ Failed to sync offline project: " + std::string(e.what()));
#endif
            }
            
            syncResults.push_back(projectResult);
        }
        
        // Update the pending projects file
        std::ofstream outFile(pendingPath);
        outFile << pendingProjects.dump(4);
        outFile.close();
        
    } catch (const std::exception& e) {
#ifdef HAS_LOGGER
        AppLogger::getInstance(m_logPath).logMessage(log_error,
            "Error processing offline_projects_pending.json: " + std::string(e.what()));
#endif
    }
}

json SyncService::syncAllPendingProjects(const std::string& token,
                                         const std::vector<std::string>& selectedProjectIds) {
    int successCount = 0;
    int failedCount = 0;
    json syncResults = json::array();
    
#ifdef HAS_LOGGER
    AppLogger::getInstance(m_logPath).logMessage(log_info,
        "Starting sync-offline-projects");
    AppLogger::getInstance(m_logPath).logMessage(log_info,
        "Part 1: Processing ropoli_data.json projects with needs_sync...");
#endif
    
    // PART 1: Process ropoli_data.json projects with needs_sync flag
    fs::path ropoliPath = fs::absolute(m_basePath + "/ropoli_data.json");
    json ropoliRoot;
    
    if (fs::exists(ropoliPath)) {
        try {
            std::ifstream ropoliFile(ropoliPath);
            if (ropoliFile.is_open() && ropoliFile.peek() != std::ifstream::traits_type::eof()) {
                ropoliFile >> ropoliRoot;
                ropoliFile.close();
                
                for (auto& [projectId, projectData] : ropoliRoot.items()) {
                    if (!projectData.is_object()) continue;
                    
                    // Skip if doesn't need sync
                    if (!projectData.value("needs_sync", false)) {
                        continue;
                    }
                    
                    // If specific projects selected, check if this one is selected
                    if (!selectedProjectIds.empty()) {
                        bool isSelected = false;
                        for (const auto& selectedId : selectedProjectIds) {
                            if (selectedId == projectId) {
                                isSelected = true;
                                break;
                            }
                        }
                        if (!isSelected) {
                            continue;
                        }
                    }
                    
#ifdef HAS_LOGGER
                    AppLogger::getInstance(m_logPath).logMessage(log_info,
                        "Processing ropoli project: " + projectId);
#endif
                    
                    json projectResult = {
                        {"project_id", projectId},
                        {"name", projectId},
                        {"status", "pending"}
                    };
                    
                    try {
                        // Check if project has markers
                        if (!projectData.contains("markers") || 
                            !projectData["markers"].is_array() ||
                            projectData["markers"].empty()) {
                            throw std::runtime_error("No markers to sync");
                        }
                        
                        // Count markers (skip project-level markers)
                        int markerCount = 0;
                        for (const auto& marker : projectData["markers"]) {
                            if (marker.contains("uid") && marker["uid"] != projectId) {
                                markerCount++;
                            }
                        }
                        
                        if (markerCount == 0) {
                            throw std::runtime_error("No valid markers to sync");
                        }
                        
#ifdef HAS_LOGGER
                        AppLogger::getInstance(m_logPath).logMessage(log_info,
                            "  Found " + std::to_string(markerCount) + " markers to sync");
#endif
                        
                        // Sync project with full S3 upload
                        SyncResult result = syncProjectToServer(projectId, token);
                        
                        if (result.success) {
                            projectResult["status"] = "completed";
                            projectResult["markers_count"] = result.markersSynced;
                            projectResult["files_uploaded"] = result.filesUploaded;
                            projectResult["files_failed"] = result.filesFailed;
                            successCount++;
                            
#ifdef HAS_LOGGER
                            AppLogger::getInstance(m_logPath).logMessage(log_info,
                                "✓ Successfully synced project: " + projectId);
#endif
                        } else {
                            throw std::runtime_error(result.message);
                        }
                        
                    } catch (const std::exception& e) {
                        projectResult["status"] = "failed";
                        projectResult["error"] = e.what();
                        failedCount++;
                        
#ifdef HAS_LOGGER
                        AppLogger::getInstance(m_logPath).logMessage(log_error,
                            "  ✗ Project sync failed: " + std::string(e.what()));
#endif
                    }
                    
                    syncResults.push_back(projectResult);
                }
            }
        } catch (const std::exception& e) {
#ifdef HAS_LOGGER
            AppLogger::getInstance(m_logPath).logMessage(log_error,
                "Error processing ropoli_data.json: " + std::string(e.what()));
#endif
        }
    } else {
#ifdef HAS_LOGGER
        AppLogger::getInstance(m_logPath).logMessage(log_info,
            "  No ropoli_data.json found");
#endif
    }
    
    // PART 2: Process offline_projects_pending.json
#ifdef HAS_LOGGER
    AppLogger::getInstance(m_logPath).logMessage(log_info,
        "Part 2: Processing offline_projects_pending.json...");
#endif
    
    processOfflinePendingProjects(token, selectedProjectIds, successCount, failedCount, syncResults);
    
    // Return results
#ifdef HAS_LOGGER
    AppLogger::getInstance(m_logPath).logMessage(log_info,
        "Sync complete: " + std::to_string(successCount) + " succeeded, " + 
        std::to_string(failedCount) + " failed");
#endif
    
    json result = {
        {"success", successCount},
        {"failed", failedCount},
        {"results", syncResults}
    };
    
    return result;
}

} // namespace services
