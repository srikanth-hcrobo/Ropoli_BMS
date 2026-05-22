/**
 * @file usbbackup.cpp
 * @brief Implementation of USB backup functionality.
 */

#include "usbbackup.h"
#include "app_context.h"
#include "logger.h"
#include <iostream>
#include <fstream>
#include <filesystem>
#include <memory>
#include <array>
#include <regex>
#include <cstdio>
#include <random>
#include <thread>
#include <sstream>
#include <thread>
#include "jwt-cpp/jwt.h"
std::atomic<bool> camera_connected{false};

namespace fs = std::filesystem;

extern std::string getCurrentISOTime();

namespace {
    int pipe_closer(FILE* fp) {
        return pclose(fp);
    }
}

static std::string getLogPath() {
    return "/mnt/data/ropoli/BMS_files";
}

std::string getUsername() {
    return "root";
}

std::string getMediaPath() {
    return "/media/root";
}

static constexpr auto BEARER_PREFIX = "Bearer ";
static constexpr auto JWT_ISSUER = "ropoli_server";
static constexpr auto PROJECTS_JSON_PATH = "/usr/share/ropoli/web/projects.json";
static constexpr auto BACKUP_DIR_NAME = "Ropoli_Backup";
static constexpr int COMMAND_BUFFER_SIZE = 4096;
static constexpr int SMALL_BUFFER_SIZE = 128;

USBBackupManager& USBBackupManager::getInstance() {
    static USBBackupManager instance;
    return instance;
}

void USBBackupManager::initialize(const std::string& logPath, std::mutex* usbMutex) {
    this->logPath = logPath;
    this->globalUsbMutex = usbMutex;
    this->lastUsbScan = std::chrono::steady_clock::now() - USB_SCAN_COOLDOWN;
}

bool USBBackupManager::waitForUsbStability(int timeoutMs) {
    extern std::atomic<bool> camera_connected;
    
    if (camera_connected.load() && timeoutMs < 500) {
        // Enforce minimum 500ms wait when camera is connected
        AppLogger::getInstance(logPath).logMessage(log_info, 
            "Camera connected, extending USB stability wait from " + 
            std::to_string(timeoutMs) + "ms to 500ms");
        timeoutMs = 500;
    }
    
    // Brief pause to let USB operations settle
    std::this_thread::sleep_for(std::chrono::milliseconds(timeoutMs));
    return true;
}

void USBBackupManager::registerRoutes(crow::SimpleApp* app) {
    CROW_ROUTE((*app), "/list-usb-drives")
    .methods("GET"_method)
    ([this](const crow::request& req) {
        return this->listUsbDrives(req);
    });

    CROW_ROUTE((*app), "/mount-usb-drive")
    .methods("POST"_method)
    ([this](const crow::request& req) {
        return this->mountUsbDrive(req);
    });

    CROW_ROUTE((*app), "/unmount-usb-drive")
    .methods("POST"_method)
    ([this](const crow::request& req) {
        return this->unmountUsbDrive(req);
    });

    CROW_ROUTE((*app), "/get-projects-size")
    .methods("GET"_method)
    ([this](const crow::request& req) {
        return this->getProjectsSize(req);
    });

    CROW_ROUTE((*app), "/start-backup")
    .methods("POST"_method)
    ([this](const crow::request& req) {
        return this->startBackup(req);
    });

    CROW_ROUTE((*app), "/backup-progress")
    .methods("GET"_method)
    ([this](const crow::request& req) {
        return this->backupProgress(req);
    });

    CROW_ROUTE((*app), "/cancel-backup")
    .methods("POST"_method)
    ([this](const crow::request& req) {
        return this->cancelBackup(req);
    });
}

std::string USBBackupManager::executeCommandAndCapture(const std::string& command) {
    // ionice to reduce I/O impact
    std::string safeCommand = "ionice -c3 nice -n 10 " + command;
    
    std::array<char, COMMAND_BUFFER_SIZE> buffer;
    std::string result;
    
    std::unique_ptr<FILE, decltype(&pipe_closer)> pipe(popen(safeCommand.c_str(), "r"), pipe_closer);
    if (!pipe) {
        throw std::runtime_error("Failed to execute command: " + command);
    }
    
    while (fgets(buffer.data(), buffer.size(), pipe.get()) != nullptr) {
        result += buffer.data();
    }
    
    return result;
}

std::string USBBackupManager::trimWhitespace(const std::string& str) {
    std::string result = str;
    result.erase(std::remove_if(result.begin(), result.end(), 
                                [](unsigned char c) { return std::isspace(c); }), 
                result.end());
    return result;
}

bool USBBackupManager::isDeviceRemovable(const std::string& deviceName) {
    try {
        std::string checkRemovableCmd = "cat /sys/block/" + deviceName + "/removable";
        std::string removableResult = executeCommandAndCapture(checkRemovableCmd);
        return trimWhitespace(removableResult) == "1";
    } catch (const std::exception& e) {
        return false;
    }
}

long long USBBackupManager::getDeviceAvailableSpace(const std::string& mountpoint) {
    if (mountpoint.empty()) {
        return 0;
    }
    
    try {
        // Verify mount point exists and is mounted
        std::string checkCmd = "mountpoint -q \"" + mountpoint + "\" 2>/dev/null";
        if (system(checkCmd.c_str()) != 0) {
            return 0; // Not mounted
        }
        
        std::string dfCmd = "df -B1 --output=avail \"" + mountpoint + "\" 2>/dev/null | tail -n1";
        std::string dfResult = executeCommandAndCapture(dfCmd);
        
        std::string cleaned = trimWhitespace(dfResult);
        if (!cleaned.empty() && cleaned.find_first_not_of("0123456789") == std::string::npos) {
            return std::stoll(cleaned);
        }
    } catch (const std::exception& e) {
        AppLogger::getInstance(logPath).logMessage(log_warning, 
            "Failed to get available space for " + mountpoint + ": " + e.what());
    }
    return 0;
}

json USBBackupManager::createDeviceInfo(const json& device, bool isPartition) {
    json deviceInfo;
    std::string devicePath = "/dev/" + device["name"].get<std::string>();
    
    deviceInfo["device"] = devicePath;
    deviceInfo["label"] = device.contains("label") && !device["label"].is_null() ? 
                         device["label"].get<std::string>() : "";
    deviceInfo["size"] = device.contains("size") && !device["size"].is_null() ? 
                        device["size"].get<std::string>() : "";
    deviceInfo["mounted"] = device.contains("mountpoint") && !device["mountpoint"].is_null() &&
                          !device["mountpoint"].get<std::string>().empty();
    deviceInfo["mountpoint"] = device.contains("mountpoint") && !device["mountpoint"].is_null() ? 
                              device["mountpoint"].get<std::string>() : "";
    deviceInfo["fstype"] = device["fstype"].get<std::string>();
    
    // Get available space if mounted
    if (deviceInfo["mounted"].get<bool>()) {
        std::string mountpoint = deviceInfo["mountpoint"].get<std::string>();
        deviceInfo["available"] = getDeviceAvailableSpace(mountpoint);
    }
    
    return deviceInfo;
}

void USBBackupManager::processPartitions(const json& device, json& drivesInfo) {
    if (!device.contains("children") || !device["children"].is_array()) {
        return;
    }
    
    for (auto& partition : device["children"]) {
        // Only include if it has a filesystem
        if (partition.contains("fstype") && !partition["fstype"].is_null() && 
            !partition["fstype"].get<std::string>().empty()) {
            json partInfo = createDeviceInfo(partition, true);
            drivesInfo.push_back(partInfo);
        }
    }
}

json USBBackupManager::getBlockDevices() {
    std::string cmd = "lsblk -J -o NAME,LABEL,SIZE,MOUNTPOINT,FSTYPE,VENDOR,MODEL";
    std::string result = executeCommandAndCapture(cmd);
    return json::parse(result);
}

json USBBackupManager::filterUsbDevices(const json& blockDevices) {
    json drivesInfo = json::array();
    
    if (!blockDevices.contains("blockdevices") || !blockDevices["blockdevices"].is_array()) {
        return drivesInfo;
    }
    
    for (auto& device : blockDevices["blockdevices"]) {
        std::string deviceName = device["name"];
        
        // Check if device is removable
        if (!isDeviceRemovable(deviceName)) {
            continue;
        }
        
        // If it has a filesystem, include it
        if (device.contains("fstype") && !device["fstype"].is_null() && 
            !device["fstype"].get<std::string>().empty()) {
            json driveInfo = createDeviceInfo(device, false);
            drivesInfo.push_back(driveInfo);
        }
        
        // Process partitions
        processPartitions(device, drivesInfo);
    }
    
    return drivesInfo;
}

bool USBBackupManager::verifyToken(const crow::request& req) {
    std::string authHeader = req.get_header_value("Authorization");
    if (authHeader.empty() || authHeader.find(BEARER_PREFIX) != 0) {
        return false;
    }

    // Remove "Bearer " prefix
    std::string token = authHeader.substr(strlen(BEARER_PREFIX));

    // Accept any valid JWT format (server or local)
    // Server validates its own tokens on server API calls
    try {
        auto decoded = jwt::decode(token);
        // Just check it's a valid JWT structure, don't verify signature
        // The server issued this token and will validate it for server calls
        return true;
    } catch (const std::exception& e) {
        AppLogger::getInstance(logPath).logMessage(log_warning, 
            "Invalid JWT format: " + std::string(e.what()));
        return false;
    }
}

crow::response USBBackupManager::listUsbDrives(const crow::request& req) {
    if (!verifyToken(req)) {
        return crow::response(401, "Unauthorized");
    }

    // Check camera status first
    extern std::atomic<bool> camera_connected;
    if (!camera_connected.load()) {
        AppLogger::getInstance(logPath).logMessage(log_warning, 
            "Camera disconnected, delaying USB scan for stability");
        std::this_thread::sleep_for(std::chrono::seconds(2));
    }
    
    // cooldown to prevent rapid scanning
    auto now = std::chrono::steady_clock::now();
    auto timeSinceLastScan = now - lastUsbScan;
    if (timeSinceLastScan < USB_SCAN_COOLDOWN) {
        auto waitTime = USB_SCAN_COOLDOWN - timeSinceLastScan;
        std::this_thread::sleep_for(waitTime);
    }

    // Trying to acquire mutex but not block
    std::unique_lock<std::mutex> lock;
    if (globalUsbMutex) {
        lock = std::unique_lock<std::mutex>(*globalUsbMutex, std::defer_lock);
        lock.lock(); // This will BLOCK until mutex is available
    }

    cleanupStaleMountPoints();
    waitForUsbStability(100); 
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    lastUsbScan = std::chrono::steady_clock::now();
    
    try {
        json blockDevices = getBlockDevices();
        json drivesInfo = filterUsbDevices(blockDevices);
        
        json response;
        response["drives"] = drivesInfo;
        
        return crow::response(response.dump());
    } catch (const std::exception& e) {
        AppLogger::getInstance(logPath).logMessage(log_error, "Error listing USB drives: " + std::string(e.what()));
        return crow::response(500, "Error listing USB drives: " + std::string(e.what()));
    }
}

crow::response USBBackupManager::mountUsbDrive(const crow::request& req) {
    if (!verifyToken(req)) {
        return crow::response(401, "Unauthorized");
    }

    try {
        json requestBody = json::parse(req.body);
        
        if (!requestBody.contains("device")) {
            return crow::response(400, "Missing device parameter");
        }
        
        std::string device = requestBody["device"];
        
        // Check if device name is valid - prevent command injection
        if (device.find("..") != std::string::npos || 
            device.find(";") != std::string::npos || 
            device.find("&") != std::string::npos || 
            device.find("|") != std::string::npos) {
            return crow::response(400, "Invalid device name");
        }

        // Trying to acquire mutex but not block
        std::unique_lock<std::mutex> lock;
        if (globalUsbMutex) {
            lock = std::unique_lock<std::mutex>(*globalUsbMutex, std::defer_lock);
            lock.lock(); // This will BLOCK until mutex is available
        }
        
        // Add stability check
        // Check if device path might affect camera
        if (device.find("video") != std::string::npos || 
            device.find("basler") != std::string::npos) {
            return crow::response(400, "Cannot mount camera device");
        }

        // Ensure camera is stable before mount operation
        extern std::atomic<bool> camera_connected;
        if (camera_connected.load()) {
            // Wait longer for USB stability when camera is connected
            AppLogger::getInstance(logPath).logMessage(log_info, 
                "Camera connected, using extended USB stability delay");
            waitForUsbStability(500);
        } else {
            // Standard stability delay when camera not connected
            waitForUsbStability(200);
        }
        
        // Check current mount status
        std::string checkCmd = "lsblk -rno MOUNTPOINT " + device + " 2>/dev/null | head -1";
        std::string currentMount = trimWhitespace(executeCommandAndCapture(checkCmd));
        
        if (!currentMount.empty()) {
            // Already mounted - return success with the FIRST mount point
            json response;
            response["success"] = true;
            response["message"] = "Drive is already mounted";
            response["mountpoint"] = currentMount;
            
            AppLogger::getInstance(logPath).logMessage(log_info, 
                "Drive already mounted at: " + currentMount);
            
            return crow::response(response.dump());
        }
        
        // Try udisksctl mount
        std::string mountCmd = "udisksctl mount -b " + device + " --no-user-interaction 2>&1";
        std::string mountResult = executeCommandAndCapture(mountCmd);
        
        // Check if it mentions already mounted
        if (mountResult.find("already mounted") != std::string::npos) {
            // Extract the FIRST mountpoint mentioned
            std::regex mountpointRegex("at [`']([^'`]+)[`']");
            std::smatch matches;
            
            if (std::regex_search(mountResult, matches, mountpointRegex) && matches.size() > 1) {
                json response;
                response["success"] = true;
                response["message"] = "Drive is already mounted";
                response["mountpoint"] = matches[1].str();
                
                return crow::response(response.dump());
            }
        }
        
        // Check for successful mount
        if (mountResult.find("Mounted") != std::string::npos && 
            mountResult.find("Error") == std::string::npos) {
            // Extract mountpoint
            std::regex mountpointRegex("at [`']([^'`]+)[`']");
            std::smatch matches;
            
            std::string mountpoint;
            if (std::regex_search(mountResult, matches, mountpointRegex) && matches.size() > 1) {
                mountpoint = matches[1].str();
            } else {
                // Fallback: get from lsblk
                std::string getMountCmd = "lsblk -rno MOUNTPOINT " + device + " 2>/dev/null | head -1";
                mountpoint = trimWhitespace(executeCommandAndCapture(getMountCmd));
            }
            
            if (!mountpoint.empty()) {
                json response;
                response["success"] = true;
                response["message"] = "Drive mounted successfully";
                response["mountpoint"] = mountpoint;
                
                return crow::response(response.dump());
            }
        }
        
        // Final failure
        throw std::runtime_error("Mount failed: " + mountResult);
        
    } catch (const std::exception& e) {
        AppLogger::getInstance(logPath).logMessage(log_error, 
            "Error mounting USB drive: " + std::string(e.what()));
        
        json response;
        response["success"] = false;
        response["message"] = std::string(e.what());
        
        return crow::response(500, response.dump());
    }
}

crow::response USBBackupManager::unmountUsbDrive(const crow::request& req) {
    if (!verifyToken(req)) {
        return crow::response(401, "Unauthorized");
    }

    try {
        json requestBody = json::parse(req.body);
        
        if (!requestBody.contains("mountpoint")) {
            return crow::response(400, "Missing mountpoint parameter");
        }
        
        std::string mountpoint = requestBody["mountpoint"];
        
        // Check if mountpoint is valid - prevent command injection
        if (mountpoint.find("..") != std::string::npos || 
            mountpoint.find(";") != std::string::npos || 
            mountpoint.find("&") != std::string::npos || 
            mountpoint.find("|") != std::string::npos) {
            return crow::response(400, "Invalid mountpoint");
        }
        
        std::unique_lock<std::mutex> lock;
        if (globalUsbMutex) {
            lock = std::unique_lock<std::mutex>(*globalUsbMutex, std::defer_lock);
            lock.lock(); // This will BLOCK until mutex is available
        }

        // First check if actually mounted
        std::string checkCmd = "mountpoint -q \"" + mountpoint + "\" 2>/dev/null";
        int checkResult = system(checkCmd.c_str());
        
        if (checkResult != 0) {
            // Not mounted, return success
            json response;
            response["success"] = true;
            response["message"] = "Drive is not mounted";
            
            AppLogger::getInstance(logPath).logMessage(log_info, 
                "Drive already unmounted: " + mountpoint);
            
            return crow::response(response.dump());
        }
        
        // Sync first
        system("sync");

        waitForUsbStability(200);
        
        // Get the actual device for this mountpoint
        std::string findDeviceCmd = "findmnt -n -o SOURCE \"" + mountpoint + "\" 2>/dev/null";
        std::string device = trimWhitespace(executeCommandAndCapture(findDeviceCmd));
        
        bool unmounted = false;
        
        // Try udisksctl with device if we found it
        if (!device.empty()) {
            // Redirect stderr
            std::string udisksCmd = "udisksctl unmount -b " + device + " --no-user-interaction 2>/dev/null";
            int status = system(udisksCmd.c_str());
            
            if (status == 0) {
                unmounted = true;
            }
        }
        
        // If still mounted, try umount directly
        if (!unmounted) {
            // Check if still mounted before trying
            checkResult = system(checkCmd.c_str());
            if (checkResult == 0) {
                // Still mounted, try umount
                std::string umountCmd = "umount \"" + mountpoint + "\" 2>/dev/null";
                int status = system(umountCmd.c_str());
                
                if (status != 0) {
                    // Try with sudo as last resort
                    umountCmd = "sudo umount \"" + mountpoint + "\" 2>/dev/null";
                    status = system(umountCmd.c_str());
                }
            }
        }
        
        // Final check
        checkResult = system(checkCmd.c_str());
        if (checkResult != 0) {
            // Successfully unmounted
            json response;
            response["success"] = true;
            response["message"] = "Drive unmounted successfully";
            
            AppLogger::getInstance(logPath).logMessage(log_info, 
                "USB drive unmounted: " + mountpoint);
            
            return crow::response(response.dump());
        } else {
            // Still mounted
            throw std::runtime_error("Failed to unmount drive");
        }
        
    } catch (const std::exception& e) {
        AppLogger::getInstance(logPath).logMessage(log_error, 
            "Error unmounting USB drive: " + std::string(e.what()));
        
        json response;
        response["success"] = false;
        response["message"] = "Failed to unmount drive: " + std::string(e.what());
        
        return crow::response(500, response.dump());
    }
}

crow::response USBBackupManager::getProjectsSize(const crow::request& req) {
    if (!verifyToken(req)) {
        return crow::response(401, "Unauthorized");
    }

    try {
        // Read the ropoli_data.json file
        fs::path ropoliPath = fs::absolute(getLogPath() + "/ropoli_data.json");
        json ropoliData;
        
        AppLogger::getInstance(logPath).logMessage(log_info, 
            "Reading ropoli data from: " + ropoliPath.string());
        
        if (fs::exists(ropoliPath)) {
            std::ifstream ifs(ropoliPath);
            if (ifs.is_open()) {
                ifs >> ropoliData;
                AppLogger::getInstance(logPath).logMessage(log_info, 
                    "Successfully read ropoli_data.json with " + 
                    std::to_string(ropoliData.size()) + " entries");
            } else {
                AppLogger::getInstance(logPath).logMessage(log_error, 
                    "Failed to open ropoli_data.json");
            }
        } else {
            AppLogger::getInstance(logPath).logMessage(log_warning, 
                "ropoli_data.json does not exist at: " + ropoliPath.string());
        }
        
        // Read projects.json file
        fs::path projectsPath;
        json projectsData;
        
        // Try primary location first
        projectsPath = fs::absolute(PROJECTS_JSON_PATH);
        if (!fs::exists(projectsPath)) {
            // Try alternate location in log path
            projectsPath = fs::absolute(getLogPath() + "/projects.json");
            if (!fs::exists(projectsPath)) {
                // Try web directory relative to binary
                projectsPath = fs::absolute("./web/projects.json");
            }
        }
        
        AppLogger::getInstance(logPath).logMessage(log_info, 
            "Reading projects data from: " + projectsPath.string());
        
        if (fs::exists(projectsPath)) {
            std::ifstream ifs(projectsPath);
            if (ifs.is_open()) {
                ifs >> projectsData;
                AppLogger::getInstance(logPath).logMessage(log_info, 
                    "Successfully read projects.json with " + 
                    std::to_string(projectsData.contains("projects") ? projectsData["projects"].size() : 0) + 
                    " projects");
            } else {
                AppLogger::getInstance(logPath).logMessage(log_error, 
                    "Failed to open projects.json at: " + projectsPath.string());
            }
        } else {
            AppLogger::getInstance(logPath).logMessage(log_warning, 
                "projects.json not found at any expected location");
        }
        
        // Create a map of project IDs to user given project name
        std::map<std::string, std::string> projectNames;
        
        if (projectsData.contains("projects") && projectsData["projects"].is_array()) {
            for (const auto& project : projectsData["projects"]) {
                if (project.contains("_id") && project.contains("name")) {
                    std::string id = project["_id"];
                    std::string name = project["name"];
                    projectNames[id] = name;
                    AppLogger::getInstance(logPath).logMessage(log_info, 
                        "Mapped project ID " + id + " to name: " + name);
                }
            }
        }
        
        // Get size of each project
        json response;
        json projectsList = json::array();
        
        // Scanning BMS_files directory for all projects
        fs::path ropoliFilesDir = fs::absolute(getLogPath());
        
        if (fs::exists(ropoliFilesDir) && fs::is_directory(ropoliFilesDir)) {
            for (const auto& entry : fs::directory_iterator(ropoliFilesDir)) {
                if (fs::is_directory(entry.path())) {
                    std::string projectId = entry.path().filename().string();
                    
                    if (projectId == "logs" || projectId == "." || projectId == ".." || 
                        projectId.find("offline_") == 0 || projectId.find("backup_") == 0) {
                        continue;
                    }
                    
                    if (ropoliData.contains(projectId) && ropoliData[projectId].is_object() && 
                        ropoliData[projectId].contains("synced_to")) {
                        continue;
                    }
                    
                    // Calculate project size
                    long long size = calculateFolderSize(entry.path().string());
                    std::string projectName = projectId;
                    
                    // Check the projectNames map from projects.json
                    if (projectNames.find(projectId) != projectNames.end()) {
                        projectName = projectNames[projectId];
                        AppLogger::getInstance(logPath).logMessage(log_info, 
                            "Found name in projects.json for " + projectId + ": " + projectName);
                    }
                    // If not found, check ropoli_data.json
                    else if (ropoliData.contains(projectId) && ropoliData[projectId].is_object()) {
                        // Check for "name" field in ropoli_data
                        if (ropoliData[projectId].contains("name") && ropoliData[projectId]["name"].is_string()) {
                            projectName = ropoliData[projectId]["name"];
                            AppLogger::getInstance(logPath).logMessage(log_info, 
                                "Found name in ropoli_data for " + projectId + ": " + projectName);
                        }
                        // Also check for "project_name" field (alternate naming)
                        else if (ropoliData[projectId].contains("project_name") && ropoliData[projectId]["project_name"].is_string()) {
                            projectName = ropoliData[projectId]["project_name"];
                            AppLogger::getInstance(logPath).logMessage(log_info, 
                                "Found project_name in ropoli_data for " + projectId + ": " + projectName);
                        }
                    }
                    // For MongoDB ObjectId format (24 hex chars), check if it's in projectNames with or without "proj_" prefix
                    else if (projectId.length() == 24 && projectId.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos) {
                        // Try with "proj_" prefix
                        std::string projPrefixed = "proj_" + projectId;
                        if (projectNames.find(projPrefixed) != projectNames.end()) {
                            projectName = projectNames[projPrefixed];
                            AppLogger::getInstance(logPath).logMessage(log_info, 
                                "Found name for MongoDB ID with proj_ prefix: " + projectName);
                        }
                        // Try without prefix in projectNames
                        else if (projectNames.find(projectId) != projectNames.end()) {
                            projectName = projectNames[projectId];
                        }
                    }
                    // For local projects with "proj_" prefix, try to find without prefix
                    else if (projectId.find("proj_") == 0) {
                        std::string withoutPrefix = projectId.substr(5);  // Remove "proj_" prefix
                        if (projectNames.find(withoutPrefix) != projectNames.end()) {
                            projectName = projectNames[withoutPrefix];
                            AppLogger::getInstance(logPath).logMessage(log_info, 
                                "Found name for proj_ prefixed ID: " + projectName);
                        }
                    }
                    
                    // Log warning if user-given name not found
                    if (projectName == projectId) {
                        AppLogger::getInstance(logPath).logMessage(log_warning, 
                            "Could not find user-given name for project: " + projectId + ", using ID as name");
                    }
                    
                    // Add to response
                    json projectInfo;
                    projectInfo["id"] = projectId;
                    projectInfo["name"] = projectName;
                    projectInfo["size"] = size;
                    
                    AppLogger::getInstance(logPath).logMessage(log_info, 
                        "Found project: " + projectId + " (Name: " + projectName + 
                        ", Size: " + std::to_string(size) + " bytes)");
                    
                    projectsList.push_back(projectInfo);
                }
            }
        } else {
            AppLogger::getInstance(logPath).logMessage(log_error, 
                "Ropoli files directory does not exist or is not accessible: " + ropoliFilesDir.string());
        }
        
        response["projects"] = projectsList;
        
        return crow::response(response.dump());
    } catch (const std::exception& e) {
        AppLogger::getInstance(logPath).logMessage(log_error, "Error getting projects size: " + std::string(e.what()));
        return crow::response(500, "Error getting projects size: " + std::string(e.what()));
    }
}

crow::response USBBackupManager::startBackup(const crow::request& req) {
    if (!verifyToken(req)) {
        return crow::response(401, "Unauthorized");
    }

    try {
        json requestBody = json::parse(req.body);
        
        if (!requestBody.contains("projects") || !requestBody.contains("mountpoint")) {
            return crow::response(400, "Missing required parameters");
        }
        
        std::vector<std::string> projects;
        for (const auto& project : requestBody["projects"]) {
            projects.push_back(project.get<std::string>());
        }
        
        std::string mountpoint = requestBody["mountpoint"];
        
        // Check if mountpoint is valid
        if (mountpoint.find("..") != std::string::npos || 
            mountpoint.find(";") != std::string::npos || 
            mountpoint.find("&") != std::string::npos || 
            mountpoint.find("|") != std::string::npos) {
                json response;
                response["success"] = false;
                response["message"] = "Invalid mountpoint";
                return crow::response(400, response.dump());
            }
        
        // Create backup job
        std::string backupId = generateBackupId();
        
        BackupJob job;
        job.id = backupId;
        job.projects = projects;
        job.mountpoint = mountpoint;
        job.cancelled = false;
        job.completed = false;
        job.error = false;
        job.currentProject = "";
        job.currentProjectIndex = 0;
        job.currentProgress = 0;
        job.overallProgress = 0;
        
        // Create backup directory
        std::string backupDir = mountpoint + "/" + BACKUP_DIR_NAME;

        // Create directory first
        std::string mkdirCmd = "mkdir -p \"" + backupDir + "\"";
        int mkdirResult = system(mkdirCmd.c_str());

        if (mkdirResult != 0) {
            json response;
            response["success"] = false;
            response["message"] = "Failed to create backup directory";
            return crow::response(500, response.dump());
        }

        // Test write permissions before creating job
        std::string testFile = backupDir + "/.write_test";
        std::ofstream test(testFile);
        if (!test.is_open()) {
            json response;
            response["success"] = false;
            response["message"] = "Cannot write to USB drive. Please check permissions or if drive is full.";
            return crow::response(403, response.dump());
        }
        test.close();
        std::remove(testFile.c_str());
        
        // Store job
        {
            std::lock_guard<std::mutex> lock(backupJobsMutex);
            backupJobs[backupId] = job;
        }
        
        // Start backup thread
        std::thread(&USBBackupManager::performBackup, this, backupId).detach();
        
        json response;
        response["success"] = true;
        response["backupId"] = backupId;
        
        AppLogger::getInstance(logPath).logMessage(log_info, "Started backup: " + backupId);
        
        return crow::response(response.dump());
    } catch (const std::exception& e) {
        AppLogger::getInstance(logPath).logMessage(log_error, "Error starting backup: " + std::string(e.what()));
        
        json response;
        response["success"] = false;
        response["message"] = "Failed to start backup: " + std::string(e.what());
        
        return crow::response(500, response.dump());
    }
}

crow::response USBBackupManager::backupProgress(const crow::request& req) {
    if (!verifyToken(req)) {
        return crow::response(401, "Unauthorized");
    }

    try {
        std::string backupId = req.url_params.get("id") ? req.url_params.get("id") : "";
        
        if (backupId.empty()) {
            return crow::response(400, "Missing backup ID");
        }
        
        std::lock_guard<std::mutex> lock(backupJobsMutex);
        
        if (backupJobs.find(backupId) == backupJobs.end()) {
            return crow::response(404, "Backup job not found");
        }
        
        const BackupJob& job = backupJobs[backupId];
        
        json response;
        
        if (job.error) {
            response["status"] = "error";
            response["message"] = job.errorMessage;
            response["details"] = job.details;
        } else if (job.completed) {
            response["status"] = "completed";
            response["message"] = "Backup completed successfully";
            response["details"] = job.details;
        } else if (job.cancelled) {
            response["status"] = "cancelled";
            response["message"] = "Backup was cancelled";
        } else {
            response["status"] = "in_progress";
            response["currentProject"] = job.currentProject;
            response["currentProjectIndex"] = job.currentProjectIndex;
            response["totalProjects"] = job.projects.size();
            response["currentProgress"] = job.currentProgress;
            response["overallProgress"] = job.overallProgress;
            
            // Calculate estimated time remaining
            long long currentTime = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            long long elapsedTime = currentTime - job.startTime;
            
            if (elapsedTime > 0 && job.overallProgress > 0) {
                long long totalEstimatedTime = (elapsedTime * 100) / job.overallProgress;
                long long remainingTime = totalEstimatedTime - elapsedTime;
                
                response["timeRemaining"] = remainingTime;
            }
        }
        
        return crow::response(response.dump());
    } catch (const std::exception& e) {
        AppLogger::getInstance(logPath).logMessage(log_error, "Error getting backup progress: " + std::string(e.what()));
        return crow::response(500, "Error getting backup progress: " + std::string(e.what()));
    }
}

crow::response USBBackupManager::cancelBackup(const crow::request& req) {
    if (!verifyToken(req)) {
        return crow::response(401, "Unauthorized");
    }

    try {
        json requestBody = json::parse(req.body);
        
        if (!requestBody.contains("backupId")) {
            return crow::response(400, "Missing backup ID");
        }
        
        std::string backupId = requestBody["backupId"];
        
        std::lock_guard<std::mutex> lock(backupJobsMutex);
        
        if (backupJobs.find(backupId) == backupJobs.end()) {
            return crow::response(404, "{\"success\": false, \"message\": \"Backup job not found\"}");
        }
        
        backupJobs[backupId].cancelled = true;
        
        json response;
        response["success"] = true;
        response["message"] = "Backup cancellation requested";
        
        AppLogger::getInstance(logPath).logMessage(log_info, "Backup cancellation requested: " + backupId);
        
        return crow::response(response.dump());
    } catch (const std::exception& e) {
        AppLogger::getInstance(logPath).logMessage(log_error, "Error cancelling backup: " + std::string(e.what()));
        
        json response;
        response["success"] = false;
        response["message"] = "Failed to cancel backup: " + std::string(e.what());
        
        return crow::response(500, response.dump());
    }
}

void USBBackupManager::performBackup(const std::string& backupId) {
    std::lock_guard<std::mutex> lock(backupJobsMutex);
    
    if (backupJobs.find(backupId) == backupJobs.end()) {
        return;
    }
    
    BackupJob& job = backupJobs[backupId];

    extern std::atomic<bool> camera_connected;
    bool cameraWasConnected = camera_connected.load();

    AppLogger::getInstance(logPath).logMessage(log_info, 
        "Starting backup job " + backupId + " to " + job.mountpoint + 
        " (Camera connected: " + (cameraWasConnected ? "yes" : "no") + ")");
    
    try {
        // Calculate total size
        job.totalSize = 0;
        
        for (const auto& projectId : job.projects) {
            std::string projectPath = getLogPath() + "/" + projectId;
            job.totalSize += calculateFolderSize(projectPath);
        }
        
        job.processedSize = 0;
        job.startTime = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
            
        AppLogger::getInstance(logPath).logMessage(log_info, 
            "Starting backup of " + std::to_string(job.projects.size()) + 
            " projects, total size: " + std::to_string(job.totalSize) + " bytes");
    } catch (const std::exception& e) {
        job.error = true;
        job.errorMessage = "Failed to calculate total size: " + std::string(e.what());
        AppLogger::getInstance(logPath).logMessage(log_error, job.errorMessage);
        return;
    }
    
    // Release lock before starting the backup process
    lock.~lock_guard();
    
    // Process each project
    for (size_t i = 0; i < job.projects.size(); ++i) {
        // Check camera status before each project
        extern std::atomic<bool> camera_connected;
        if (!camera_connected.load()) {
            AppLogger::getInstance(logPath).logMessage(log_warning, 
                "Camera disconnected during backup, pausing for 5 seconds");
            std::this_thread::sleep_for(std::chrono::seconds(5));
            
            // Re-check after pause
            if (!camera_connected.load()) {
                AppLogger::getInstance(logPath).logMessage(log_error, 
                    "Camera still disconnected, aborting backup");
                {
                    std::lock_guard<std::mutex> lock(backupJobsMutex);
                    job.error = true;
                    job.errorMessage = "Backup aborted: Camera disconnected";
                }
                break;
            }
        }
        
        {
            std::lock_guard<std::mutex> lock(backupJobsMutex);
            if (job.cancelled) {
                break;
            }
            
            job.currentProject = job.projects[i];
            job.currentProjectIndex = i;
            job.currentProgress = 0;
        }
        
        const std::string& projectId = job.projects[i];
        std::string projectPath = getLogPath() + "/" + projectId;
        std::string targetPath = job.mountpoint + "/" + BACKUP_DIR_NAME + "/" + projectId;
        
        AppLogger::getInstance(logPath).logMessage(log_info, 
            "Backing up project " + std::to_string(i + 1) + "/" + 
            std::to_string(job.projects.size()) + ": " + projectId);
        
        // Create target directory
        std::string mkdirCmd = "mkdir -p \"" + targetPath + "\"";
        int mkdirResult = system(mkdirCmd.c_str());
        AppLogger::getInstance(logPath).logMessage(log_info, 
        "mkdir result for " + targetPath + ": " + std::to_string(mkdirResult));
        
        if (mkdirResult != 0) {
            std::lock_guard<std::mutex> lock(backupJobsMutex);
            job.error = true;
            job.errorMessage = "Failed to create target directory: " + targetPath;
            AppLogger::getInstance(logPath).logMessage(log_error, job.errorMessage);
            break;
        }
        
        // Copy files using rsync
        std::string rsyncCmd = "rsync -a --info=progress2 \"" + projectPath + "/\" \"" + targetPath + "/\" 2>&1";
        
        std::unique_ptr<FILE, decltype(&pipe_closer)> rsyncPipe(popen(rsyncCmd.c_str(), "r"), pipe_closer);
        if (!rsyncPipe) {
            std::lock_guard<std::mutex> lock(backupJobsMutex);
            job.error = true;
            job.errorMessage = "Failed to start rsync for project: " + projectId;
            AppLogger::getInstance(logPath).logMessage(log_error, job.errorMessage);
            break;
        }
        
        std::array<char, 1024> rsyncBuffer;
        long long projectSize = calculateFolderSize(projectPath);
        
        while (fgets(rsyncBuffer.data(), rsyncBuffer.size(), rsyncPipe.get()) != nullptr) {
            std::string line(rsyncBuffer.data());
            
            // Check if backup was cancelled
            {
                std::lock_guard<std::mutex> lock(backupJobsMutex);
                if (job.cancelled) {
                    break;
                }
            }
            
            // Extract progress info
            std::regex progressRegex("\\s*(\\d+)\\s+(\\d+)%\\s+([0-9.]+[A-Za-z]?)B/s\\s+([0-9:]+)");
            std::smatch matches;
            
            if (std::regex_search(line, matches, progressRegex) && matches.size() > 2) {
                std::string percentStr = matches[2].str();
                try {
                    double percent = std::stod(percentStr);
                    
                    std::lock_guard<std::mutex> lock(backupJobsMutex);
                    job.currentProgress = percent;
                    
                    // Calculate the current project's processed size
                    long long currentProjectProcessed = (projectSize * percent) / 100;
                    
                    // Calculate total processed size:
                    // Sum of all previously completed projects + current project's progress
                    long long totalProcessedSoFar = 0;
                    
                    // Add sizes of all previously completed projects
                    for (size_t j = 0; j < i; ++j) {
                        std::string prevProjectPath = getLogPath() + "/" + job.projects[j];
                        totalProcessedSoFar += calculateFolderSize(prevProjectPath);
                    }
                    
                    // Add current project's processed portion
                    totalProcessedSoFar += currentProjectProcessed;
                    
                    job.processedSize = totalProcessedSoFar;
                    job.overallProgress = (100.0 * job.processedSize) / job.totalSize;
                    
                    // Ensure progress doesn't exceed 100%
                    if (job.overallProgress > 100.0) {
                        job.overallProgress = 100.0;
                    }
                } catch (const std::exception& e) {
                    // Log parsing error but continue processing
                    AppLogger::getInstance(logPath).logMessage(log_warning, 
                        "Failed to parse rsync progress: " + std::string(e.what()) + 
                        " for line: " + line);
                }
            }
        }
        
        int rsyncStatus = WEXITSTATUS(pclose(rsyncPipe.release()));
        
        std::lock_guard<std::mutex> progressLock(backupJobsMutex);
        if (job.cancelled) {
            break;
        }
        
        if (rsyncStatus != 0) {
            job.error = true;
            job.errorMessage = "Failed to copy files for project: " + projectId + 
                             " (rsync exit code: " + std::to_string(rsyncStatus) + ")";
            AppLogger::getInstance(logPath).logMessage(log_error, job.errorMessage);
            break;
        }
        
        // Update progress after completing a project
        job.currentProgress = 100;
        
        // Recalculate total processed size (all completed projects including current)
        long long totalProcessed = 0;
        for (size_t j = 0; j <= i; ++j) {
            std::string completedProjectPath = getLogPath() + "/" + job.projects[j];
            totalProcessed += calculateFolderSize(completedProjectPath);
        }
        job.processedSize = totalProcessed;
        job.overallProgress = (100.0 * job.processedSize) / job.totalSize;
        
        // Ensure we don't exceed 100%
        if (job.overallProgress > 100.0) {
            job.overallProgress = 100.0;
        }
        
        job.details.push_back("Project '" + projectId + "' backed up successfully");
        
        AppLogger::getInstance(logPath).logMessage(log_info, 
            "Completed backup of project " + projectId + 
            " (Overall progress: " + std::to_string(job.overallProgress) + "%)");
    }
    
    std::lock_guard<std::mutex> finalLock(backupJobsMutex);
    
    if (!job.cancelled && !job.error) {
        job.completed = true;
        job.overallProgress = 100;
        
        // Copy the ropoli_data.json file to the backup
        std::string jsonSrcPath = getLogPath() + "/ropoli_data.json";
        std::string jsonDstPath = job.mountpoint + "/" + BACKUP_DIR_NAME + "/ropoli_data.json";
        
        std::string cpCmd = "cp \"" + jsonSrcPath + "\" \"" + jsonDstPath + "\" 2>&1";
        int cpResult = system(cpCmd.c_str());
        
        if (cpResult == 0) {
            job.details.push_back("Metadata file copied successfully");
            AppLogger::getInstance(logPath).logMessage(log_info, 
                "Successfully copied ropoli_data.json to backup");
        } else {
            job.details.push_back("Warning: Failed to copy metadata file");
            AppLogger::getInstance(logPath).logMessage(log_warning, 
                "Failed to copy ropoli_data.json to backup (exit code: " + 
                std::to_string(cpResult) + ")");
        }
        
        // Create or update a manifest file with backup info
        std::string manifestPath = job.mountpoint + "/" + BACKUP_DIR_NAME + "/backup_manifest.json";
        json manifest;

        // Read existing manifest if it exists
        if (fs::exists(manifestPath)) {
            try {
                std::ifstream existingManifest(manifestPath);
                existingManifest >> manifest;
                existingManifest.close();
            } catch (const std::exception& e) {
                // If reading fails, start new
                AppLogger::getInstance(logPath).logMessage(log_warning, 
                    "Failed to read existing manifest: " + std::string(e.what()) + 
                    ", creating new manifest");
                manifest = json::object();
            }
        }

        if (!manifest.contains("backups")) {
            manifest["backups"] = json::array();
        }

        // Add this backup session
        json thisBackup;
        thisBackup["backup_id"] = job.id;
        thisBackup["timestamp"] = getCurrentISOTime();
        thisBackup["projects"] = job.projects;
        thisBackup["total_size"] = job.totalSize;

        manifest["backups"].push_back(thisBackup);
        manifest["last_updated"] = getCurrentISOTime();
        manifest["total_backups"] = manifest["backups"].size();

        // Write updated manifest
        try {
            std::ofstream manifestFile(manifestPath);
            if (manifestFile.is_open()) {
                manifestFile << manifest.dump(4);
                manifestFile.close();
                job.details.push_back("Backup manifest updated");
                AppLogger::getInstance(logPath).logMessage(log_info, 
                    "Successfully updated backup manifest");
            } else {
                job.details.push_back("Warning: Failed to update backup manifest");
                AppLogger::getInstance(logPath).logMessage(log_warning, 
                    "Failed to open manifest file for writing");
            }
        } catch (const std::exception& e) {
            job.details.push_back("Warning: Failed to write backup manifest");
            AppLogger::getInstance(logPath).logMessage(log_error, 
                "Exception while writing manifest: " + std::string(e.what()));
        }
        
        AppLogger::getInstance(logPath).logMessage(log_info, 
            "Backup completed successfully. Total projects: " + 
            std::to_string(job.projects.size()) + 
            ", Total size: " + std::to_string(job.totalSize) + " bytes");
    } else if (job.cancelled) {
        AppLogger::getInstance(logPath).logMessage(log_info, 
            "Backup cancelled by user. Completed " + 
            std::to_string(job.currentProjectIndex) + " out of " + 
            std::to_string(job.projects.size()) + " projects");
    } else {
        AppLogger::getInstance(logPath).logMessage(log_error, 
            "Backup failed with error: " + job.errorMessage);
    }
}

long long USBBackupManager::calculateFolderSize(const std::string& path) {
    if (!fs::exists(path)) {
        AppLogger::getInstance(logPath).logMessage(log_warning, 
            "Path does not exist for size calculation: " + path);
        return 0;
    }
    
    try {
        std::string duCmd = "du -sb \"" + path + "\" 2>&1";
        std::string duResult = executeCommandAndCapture(duCmd);

        if (duResult.find("cannot access") != std::string::npos || 
            duResult.find("No such file") != std::string::npos) {
            AppLogger::getInstance(logPath).logMessage(log_error, 
                "du command error for " + path + ": " + duResult);
            return 0;
        }
        
        size_t tabPos = duResult.find('\t');
        if (tabPos == std::string::npos) {
            AppLogger::getInstance(logPath).logMessage(log_error, 
                "Invalid du output format for " + path + ": " + duResult);
            return 0;
        }
        
        std::string sizeStr = duResult.substr(0, tabPos);
        
        long long size = std::stoll(sizeStr);
        AppLogger::getInstance(logPath).logMessage(log_info, 
            "Calculated size for " + path + ": " + std::to_string(size) + " bytes");
        return size;
    } catch (const std::exception& e) {
        AppLogger::getInstance(logPath).logMessage(log_error, 
            "Failed to calculate folder size for " + path + ": " + std::string(e.what()));
        return 0;
    }
}

std::string USBBackupManager::generateBackupId() {
    static const char alphanum[] =
        "0123456789"
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
        "abcdefghijklmnopqrstuvwxyz";
    
    std::string id = "backup_";
    
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> dis(0, sizeof(alphanum) - 2);
    
    for (int i = 0; i < 10; ++i) {
        id += alphanum[dis(gen)];
    }
    
    return id;
}

std::string USBBackupManager::getFolderName(const std::string& path) {
    auto pos = path.find_last_of('/');
    if (pos == std::string::npos) {
        return path;
    }
    return path.substr(pos + 1);
}

std::string USBBackupManager::getCurrentISOTime() {

    return ::getCurrentISOTime();
}

void USBBackupManager::cleanupStaleMountPoints() {
    // Only run when camera is stable
    extern std::atomic<bool> camera_connected;
    if (!camera_connected.load()) {
        AppLogger::getInstance(logPath).logMessage(log_info, 
            "Skipping mount cleanup while camera is disconnected");
        return;
    }
    
    try {
        fs::path mediaPath = getMediaPath();
        if (!fs::exists(mediaPath)) {
            return;
        }
        
        for (const auto& entry : fs::directory_iterator(mediaPath)) {
            if (fs::is_directory(entry.path())) {
                // Check if directory is empty and not currently mounted
                std::string checkMountCmd = "mountpoint -q \"" + entry.path().string() + "\" 2>/dev/null";
                int isMounted = system(checkMountCmd.c_str());
                
                if (isMounted != 0 && fs::is_empty(entry.path())) {
                    // Not mounted and empty, safe to remove
                    std::string rmCmd = "sudo rmdir \"" + entry.path().string() + "\" 2>/dev/null || true";
                    int rmResult = system(rmCmd.c_str());
                    if (rmResult == 0) {
                        AppLogger::getInstance(logPath).logMessage(log_info, 
                            "Cleaned up stale mount point: " + entry.path().string());
                    } else {
                        AppLogger::getInstance(logPath).logMessage(log_info, 
                            "Could not remove mount point (may still be in use): " + entry.path().string());
                    }
                }
            }
        }
    } catch (const std::exception& e) {
        AppLogger::getInstance(logPath).logMessage(log_warning, 
            "Error during mount point cleanup: " + std::string(e.what()));
    }
}
