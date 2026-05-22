/**
 * @file data_service.h
 * @brief Data service for JSON data operations.
 */

#ifndef DATA_SERVICE_H
#define DATA_SERVICE_H

#include <string>
#include <nlohmann/json.hpp>
#include <mutex>

namespace services {

using json = nlohmann::json;

/**
 * @brief Data service for managing ropoli_data.json and other local data.
 */
class DataService {
public:
    /**
     * @brief Constructs a DataService with the specified base path.
     * @param basePath Base path for data files.
     * @param logPath Path for logging.
     */
    explicit DataService(const std::string& basePath, const std::string& logPath = "");
    
    /**
     * @brief Reads the ropoli_data.json file.
     * @return The JSON data, or empty object on error.
     */
    json readRopoliData();
    
    /**
     * @brief Writes data to ropoli_data.json.
     * @param data The JSON data to write.
     * @return true on success, false on failure.
     */
    bool writeRopoliData(const json& data);
    
    /**
     * @brief Gets markers for a specific project.
     * @param projectId The project ID.
     * @return Array of markers, or empty array if not found.
     */
    json getMarkersByProject(const std::string& projectId);
    
    /**
     * @brief Updates or adds a marker in a project.
     * @param projectId The project ID.
     * @param marker The marker data.
     * @return true on success, false on failure.
     */
    bool updateMarker(const std::string& projectId, const json& marker);
    
    /**
     * @brief Deletes a marker from a project.
     * @param projectId The project ID.
     * @param markerId The marker UID to delete.
     * @return true if deleted, false if not found or error.
     */
    bool deleteMarker(const std::string& projectId, const std::string& markerId);
    
    /**
     * @brief Marks a project as needing sync.
     * @param projectId The project ID.
     * @return true on success, false on failure.
     */
    bool markProjectNeedsSync(const std::string& projectId);
    
    /**
     * @brief Clears the sync flag for a project.
     * @param projectId The project ID.
     * @return true on success, false on failure.
     */
    bool clearProjectSyncFlag(const std::string& projectId);
    
    /**
     * @brief Gets the synced server ID for a local project.
     * @param localProjectId The local project ID.
     * @return The server project ID, or empty string if not synced.
     */
    std::string getSyncedProjectId(const std::string& localProjectId);
    
    /**
     * @brief Gets the path to ropoli_data.json.
     * @return The file path.
     */
    std::string getRopoliDataPath() const { return m_ropoliDataPath; }

private:
    std::string m_basePath;
    std::string m_logPath;
    std::string m_ropoliDataPath;
    mutable std::mutex m_dataMutex;
};

} // namespace services

#endif // DATA_SERVICE_H
