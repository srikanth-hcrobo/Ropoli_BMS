/**
 * @file data_service.cpp
 * @brief Implementation of data service functions.
 */

#include "data_service.h"
#include <fstream>
#include <filesystem>

#ifdef HAS_LOGGER
#include "logger.h"
#endif

namespace fs = std::filesystem;

namespace services {

DataService::DataService(const std::string& basePath, const std::string& logPath)
    : m_basePath(basePath), m_logPath(logPath) {
    m_ropoliDataPath = basePath + "/ropoli_data.json";
}

json DataService::readRopoliData() {
    std::lock_guard<std::mutex> lock(m_dataMutex);
    
    try {
        if (!fs::exists(m_ropoliDataPath)) {
            return json::object();
        }
        
        std::ifstream ifs(m_ropoliDataPath);
        if (!ifs.is_open() || ifs.peek() == std::ifstream::traits_type::eof()) {
            return json::object();
        }
        
        json data;
        ifs >> data;
        return data;
    } catch (const json::parse_error& e) {
#ifdef HAS_LOGGER
        if (!m_logPath.empty()) {
            AppLogger::getInstance(m_logPath).logMessage(log_error, 
                "Error parsing ropoli_data.json: " + std::string(e.what()));
        }
#endif
        return json::object();
    } catch (const std::exception& e) {
#ifdef HAS_LOGGER
        if (!m_logPath.empty()) {
            AppLogger::getInstance(m_logPath).logMessage(log_error, 
                "Error reading ropoli_data.json: " + std::string(e.what()));
        }
#endif
        return json::object();
    }
}

bool DataService::writeRopoliData(const json& data) {
    std::lock_guard<std::mutex> lock(m_dataMutex);
    
    try {
        // Ensure directory exists
        fs::path path(m_ropoliDataPath);
        if (!fs::exists(path.parent_path())) {
            fs::create_directories(path.parent_path());
        }
        
        // Write to temp file first
        std::string tempPath = m_ropoliDataPath + ".tmp";
        std::ofstream ofs(tempPath);
        if (!ofs.is_open()) {
#ifdef HAS_LOGGER
            if (!m_logPath.empty()) {
                AppLogger::getInstance(m_logPath).logMessage(log_error, 
                    "Failed to open ropoli_data.json for writing");
            }
#endif
            return false;
        }
        
        ofs << data.dump(4);
        ofs.close();
        
        // Atomic rename
        fs::rename(tempPath, m_ropoliDataPath);
        return true;
    } catch (const std::exception& e) {
#ifdef HAS_LOGGER
        if (!m_logPath.empty()) {
            AppLogger::getInstance(m_logPath).logMessage(log_error, 
                "Error writing ropoli_data.json: " + std::string(e.what()));
        }
#endif
        return false;
    }
}

json DataService::getMarkersByProject(const std::string& projectId) {
    json data = readRopoliData();
    
    if (data.contains(projectId) && 
        data[projectId].is_object() && 
        data[projectId].contains("markers") && 
        data[projectId]["markers"].is_array()) {
        return data[projectId]["markers"];
    }
    
    return json::array();
}

bool DataService::updateMarker(const std::string& projectId, const json& marker) {
    if (!marker.contains("uid")) {
        return false;
    }
    
    std::string markerId = marker["uid"].get<std::string>();
    json data = readRopoliData();
    
    // Ensure project exists with markers array
    if (!data.contains(projectId)) {
        data[projectId] = json::object();
    }
    if (!data[projectId].contains("markers") || !data[projectId]["markers"].is_array()) {
        data[projectId]["markers"] = json::array();
    }
    
    // Find and update or add marker
    json& markers = data[projectId]["markers"];
    bool found = false;
    
    for (auto& m : markers) {
        if (m.contains("uid") && m["uid"] == markerId) {
            m = marker;
            found = true;
            break;
        }
    }
    
    if (!found) {
        markers.push_back(marker);
    }
    
    return writeRopoliData(data);
}

bool DataService::deleteMarker(const std::string& projectId, const std::string& markerId) {
    json data = readRopoliData();
    
    if (!data.contains(projectId) || 
        !data[projectId].contains("markers") || 
        !data[projectId]["markers"].is_array()) {
        return false;
    }
    
    json& markers = data[projectId]["markers"];
    auto it = std::remove_if(markers.begin(), markers.end(),
        [&markerId](const json& m) {
            return m.contains("uid") && m["uid"] == markerId;
        });
    
    if (it == markers.end()) {
        return false; // Not found
    }
    
    markers.erase(it, markers.end());
    return writeRopoliData(data);
}

bool DataService::markProjectNeedsSync(const std::string& projectId) {
    json data = readRopoliData();
    
    if (!data.contains(projectId)) {
        data[projectId] = json::object();
    }
    
    data[projectId]["needs_sync"] = true;
    
    // Add timestamp
    auto now = std::chrono::system_clock::now();
    auto time_t_now = std::chrono::system_clock::to_time_t(now);
    struct tm tm_buf;
    gmtime_r(&time_t_now, &tm_buf);
    char buffer[30];
    strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%S.000Z", &tm_buf);
    data[projectId]["last_modified"] = std::string(buffer);
    
    return writeRopoliData(data);
}

bool DataService::clearProjectSyncFlag(const std::string& projectId) {
    json data = readRopoliData();
    
    if (!data.contains(projectId)) {
        return false;
    }
    
    data[projectId]["needs_sync"] = false;
    
    // Add sync timestamp
    auto now = std::chrono::system_clock::now();
    auto time_t_now = std::chrono::system_clock::to_time_t(now);
    struct tm tm_buf;
    gmtime_r(&time_t_now, &tm_buf);
    char buffer[30];
    strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%S.000Z", &tm_buf);
    data[projectId]["last_synced"] = std::string(buffer);
    
    return writeRopoliData(data);
}

std::string DataService::getSyncedProjectId(const std::string& localProjectId) {
    json data = readRopoliData();
    
    if (data.contains(localProjectId) && 
        data[localProjectId].is_object() && 
        data[localProjectId].contains("synced_to") &&
        !data[localProjectId]["synced_to"].is_null()) {
        return data[localProjectId]["synced_to"].get<std::string>();
    }
    
    return "";
}

} // namespace services
