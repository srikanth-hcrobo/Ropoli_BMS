/**
 * @file maintenance.cpp
 * @brief Implementation of storage management and maintenance for Yocto Embedded
 */

#include "maintenance.h"
#include "logger.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <ctime>
#include <chrono>
#include <algorithm>
#include <vector>
#include <cstdlib>

using json = nlohmann::json;
namespace fs = std::filesystem;

static constexpr double HIGH_USAGE_GB = 4.0;
static constexpr double MEDIUM_USAGE_GB = 3.0;
static constexpr double LOW_USAGE_GB = 1.5;
static constexpr int HIGH_USAGE_CLEANUP_DAYS = 14;
static constexpr int MEDIUM_USAGE_CLEANUP_DAYS = 30;
static constexpr int DEFAULT_CLEANUP_DAYS = 45;
static constexpr int MAINTENANCE_INTERVAL_DAYS = 7;


MaintenanceManager& MaintenanceManager::getInstance(const std::string& logPath) {
    static MaintenanceManager instance(logPath);
    return instance;
}

MaintenanceManager::MaintenanceManager(const std::string& logPath) 
    : m_logPath(logPath),
      m_ropoliFilesPath("/mnt/data/ropoli/BMS_files"),
      m_homeDirectory("/mnt/data/ropoli"),
      m_projectPath("/mnt/data/ropoli/Up_Web/Ropoli_Headless"),
      m_maintenanceScriptPath("/usr/bin/ropoli-maintenance"),
      m_lastMaintenanceFile("/mnt/data/ropoli/BMS_files/.last_maintenance") {
    
    // Create directories
    fs::create_directories(m_ropoliFilesPath + "/logs");
    fs::create_directories(m_ropoliFilesPath + "/images");
    fs::create_directories(m_ropoliFilesPath + "/captures");
}

bool MaintenanceManager::shouldRunMaintenance() {
    try {
        if (!fs::exists(m_lastMaintenanceFile)) {
            return true;
        }
        
        std::ifstream ifs(m_lastMaintenanceFile);
        if (!ifs.is_open()) {
            return true;
        }
        
        std::time_t lastRun;
        ifs >> lastRun;
        ifs.close();
        
        auto now = std::chrono::system_clock::now();
        auto currentTime = std::chrono::system_clock::to_time_t(now);
        double daysDiff = std::difftime(currentTime, lastRun) / (60 * 60 * 24);
        
        std::uintmax_t totalSize = getDirectorySize(m_ropoliFilesPath);
        double totalGB = totalSize / (1024.0 * 1024.0 * 1024.0);
        
        if (totalGB > HIGH_USAGE_GB) {
            AppLogger::getInstance(m_logPath).logMessage(log_info, 
                "Maintenance needed due to high storage usage: " + std::to_string(totalGB) + "GB");
            return true;
        }
        
        if (daysDiff >= MAINTENANCE_INTERVAL_DAYS) {
            AppLogger::getInstance(m_logPath).logMessage(log_info, 
                "Maintenance needed due to time interval");
            return true;
        }
        
        return false;
        
    } catch (const std::exception& e) {
        AppLogger::getInstance(m_logPath).logMessage(log_error, 
            "Error checking maintenance conditions: " + std::string(e.what()));
        return false;
    }
}

void MaintenanceManager::updateMaintenanceTimestamp() {
    try {
        fs::create_directories(fs::path(m_lastMaintenanceFile).parent_path());
        
        auto now = std::chrono::system_clock::now();
        auto currentTime = std::chrono::system_clock::to_time_t(now);
        
        std::ofstream ofs(m_lastMaintenanceFile);
        if (ofs.is_open()) {
            ofs << currentTime;
            ofs.close();
        }
    } catch (const std::exception& e) {
        AppLogger::getInstance(m_logPath).logMessage(log_error, 
            "Error updating maintenance timestamp: " + std::string(e.what()));
    }
}

std::uintmax_t MaintenanceManager::getDirectorySize(const std::string& path) {
    std::uintmax_t totalSize = 0;
    try {
        if (fs::exists(path) && fs::is_directory(path)) {
            for (const auto& entry : fs::recursive_directory_iterator(path, 
                fs::directory_options::skip_permission_denied)) {
                if (fs::is_regular_file(entry.path())) {
                    try {
                        totalSize += fs::file_size(entry.path());
                    } catch (...) {
                        continue;
                    }
                }
            }
        }
    } catch (const std::exception& e) {
        AppLogger::getInstance(m_logPath).logMessage(log_warning, 
            "Error calculating directory size: " + std::string(e.what()));
    }
    return totalSize;
}

int MaintenanceManager::calculateCleanupThreshold(double totalGB) {
    if (totalGB > HIGH_USAGE_GB) {
        return HIGH_USAGE_CLEANUP_DAYS;
    } else if (totalGB > MEDIUM_USAGE_GB) {
        return MEDIUM_USAGE_CLEANUP_DAYS;
    } else if (totalGB > LOW_USAGE_GB) {
        return DEFAULT_CLEANUP_DAYS;
    } else {
        return -1;
    }
}

bool MaintenanceManager::isSafeToCleanup(const std::string& projectId, const nlohmann::json& projectData) {
    if (projectId == "logs" || projectId == "." || projectId == ".." || 
        projectId.find("offline_") == 0 || projectId.find("backup_") == 0 ||
        projectId == "images" || projectId == "captures") {
        return false;
    }
    
    if (!projectData.contains("synced_to") || 
        projectData["synced_to"].is_null() ||
        projectData["synced_to"].get<std::string>().empty()) {
        return false;
    }
    
    return true;
}

void MaintenanceManager::ensureMaintenanceScript() {
    if (!fs::exists(m_maintenanceScriptPath)) {
        std::string scriptContent = 
            "#!/bin/bash\n"
            "LOG_DIR=\"/mnt/data/ropoli/BMS_files\"\n"
            "mkdir -p $LOG_DIR/logs\n"
            "find $LOG_DIR/logs -name \"*.log\" -type f -mtime +30 -delete 2>/dev/null\n"
            "find $LOG_DIR/logs -name \"*.gz\" -type f -mtime +90 -delete 2>/dev/null\n"
            "find $LOG_DIR/images -name \"*.JPG\" -o -name \"*.jpg\" -type f -mtime +30 -delete 2>/dev/null\n";
        
        std::ofstream ofs(m_maintenanceScriptPath);
        if (ofs.is_open()) {
            ofs << scriptContent;
            ofs.close();
            fs::permissions(m_maintenanceScriptPath, 
                fs::perms::owner_read | fs::perms::owner_write | fs::perms::owner_exec,
                fs::perm_options::add);
        }
    }
}

json MaintenanceManager::readRopoliData() {
    fs::path ropoliJsonPath = fs::path(m_ropoliFilesPath) / "ropoli_data.json";
    if (!fs::exists(ropoliJsonPath)) {
        return json{};
    }
    
    json ropoliData;
    std::ifstream ifs(ropoliJsonPath);
    if (ifs.is_open()) {
        try {
            ifs >> ropoliData;
            ifs.close();
        } catch (const json::parse_error& e) {
            AppLogger::getInstance(m_logPath).logMessage(log_error, 
                "Error parsing ropoli_data.json: " + std::string(e.what()));
            return json{};
        }
    }
    
    return ropoliData;
}

std::vector<std::string> MaintenanceManager::findProjectsToDelete(const json& ropoliData, int daysThreshold) {
    std::vector<std::string> projectsToDelete;
    auto cutoffTime = std::chrono::system_clock::now() - std::chrono::hours(24 * daysThreshold);
    
    for (const auto& entry : fs::directory_iterator(m_ropoliFilesPath)) {
        if (!fs::is_directory(entry.path())) continue;
        
        std::string projectId = entry.path().filename().string();
        
        if (!ropoliData.contains(projectId) || !isSafeToCleanup(projectId, ropoliData[projectId])) {
            continue;
        }
        
        try {
            auto fileTime = fs::last_write_time(entry.path());
            auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                fileTime - fs::file_time_type::clock::now() + std::chrono::system_clock::now()
            );
            
            if (sctp < cutoffTime) {
                projectsToDelete.push_back(projectId);
            }
        } catch (...) {
            continue;
        }
    }
    
    return projectsToDelete;
}

void MaintenanceManager::deleteOldProjects(const std::vector<std::string>& projectsToDelete, int daysThreshold, std::uintmax_t& totalSize) {
    int deletedCount = 0;
    std::uintmax_t freedSpace = 0;
    
    for (const std::string& projectId : projectsToDelete) {
        try {
            fs::path projectPath = fs::path(m_ropoliFilesPath) / projectId;
            
            if (!fs::exists(projectPath)) continue;
            
            std::uintmax_t projectSize = getDirectorySize(projectPath.string());
            
            AppLogger::getInstance(m_logPath).logMessage(log_info, 
                "Deleting old project: " + projectId + 
                " (Size: " + std::to_string(projectSize / (1024*1024)) + "MB)");
            
            fs::remove_all(projectPath);
            
            deletedCount++;
            freedSpace += projectSize;
            
            if (totalSize > projectSize) {
                totalSize -= projectSize;
            }
            
            double totalGB = totalSize / (1024.0 * 1024.0 * 1024.0);
            if (totalGB < HIGH_USAGE_GB) {
                break;
            }
        } catch (const std::exception& e) {
            AppLogger::getInstance(m_logPath).logMessage(log_error, 
                "Error deleting project: " + projectId + " - " + std::string(e.what()));
        }
    }
    
    if (deletedCount > 0) {
        AppLogger::getInstance(m_logPath).logMessage(log_info, 
            "Cleanup: Deleted " + std::to_string(deletedCount) + 
            " projects, freed " + std::to_string(freedSpace / (1024*1024)) + "MB");
    }
}

void MaintenanceManager::runSystemLogMaintenance() {
    ensureMaintenanceScript();
    
    if (fs::exists(m_maintenanceScriptPath)) {
        std::string command = "bash \"" + m_maintenanceScriptPath + "\"";
        std::system(command.c_str());
    }
}

void MaintenanceManager::performProjectCleanup() {
    try {
        ensureMaintenanceScript();
        
        std::uintmax_t totalSize = getDirectorySize(m_ropoliFilesPath);
        double totalGB = totalSize / (1024.0 * 1024.0 * 1024.0);
        
        AppLogger::getInstance(m_logPath).logMessage(log_info, 
            "Storage check: " + std::to_string(totalGB) + "GB used");
        
        int daysThreshold = calculateCleanupThreshold(totalGB);
        
        if (daysThreshold < 0) {
            AppLogger::getInstance(m_logPath).logMessage(log_info, 
                "Storage usage low, skipping cleanup");
            return;
        }
        
        json ropoliData = readRopoliData();
        if (ropoliData.empty()) {
            return;
        }
        
        std::vector<std::string> projectsToDelete = findProjectsToDelete(ropoliData, daysThreshold);
        deleteOldProjects(projectsToDelete, daysThreshold, totalSize);
        runSystemLogMaintenance();
        
    } catch (const std::exception& e) {
        AppLogger::getInstance(m_logPath).logMessage(log_error, 
            "Error during cleanup: " + std::string(e.what()));
    }
}

void MaintenanceManager::performStartupMaintenance() {
    if (!shouldRunMaintenance()) {
        return;
    }
    
    try {
        performProjectCleanup();
        updateMaintenanceTimestamp();
    } catch (const std::exception& e) {
        AppLogger::getInstance(m_logPath).logMessage(log_error, 
            "Maintenance error: " + std::string(e.what()));
    }
}

void MaintenanceManager::forceMaintenanceRun() {
    try {
        performProjectCleanup();
        updateMaintenanceTimestamp();
    } catch (const std::exception& e) {
        AppLogger::getInstance(m_logPath).logMessage(log_error, 
            "Forced maintenance error: " + std::string(e.what()));
    }
}

std::string MaintenanceManager::getStorageStats() {
    try {
        std::uintmax_t totalSize = getDirectorySize(m_ropoliFilesPath);
        double totalGB = totalSize / (1024.0 * 1024.0 * 1024.0);
        
        fs::space_info si = fs::space(m_ropoliFilesPath);
        double availableGB = si.available / (1024.0 * 1024.0 * 1024.0);
        
        int projectCount = 0;
        int syncedProjectCount = 0;
        
        fs::path ropoliJsonPath = fs::path(m_ropoliFilesPath) / "ropoli_data.json";
        if (fs::exists(ropoliJsonPath)) {
            std::ifstream ifs(ropoliJsonPath);
            json ropoliData;
            if (ifs.is_open()) {
                try {
                    ifs >> ropoliData;
                    for (auto& [projectId, projectData] : ropoliData.items()) {
                        if (projectData.is_object()) {
                            projectCount++;
                            if (projectData.contains("synced_to") && !projectData["synced_to"].is_null()) {
                                syncedProjectCount++;
                            }
                        }
                    }
                } catch (...) {}
                ifs.close();
            }
        }
        
        json stats = {
            {"total_size_gb", std::round(totalGB * 100.0) / 100.0},
            {"available_gb", std::round(availableGB * 100.0) / 100.0},
            {"project_count", projectCount},
            {"synced_project_count", syncedProjectCount}
        };
        
        return stats.dump();
        
    } catch (const std::exception& e) {
        json errorStats = {{"error", std::string(e.what())}};
        return errorStats.dump();
    }
}
