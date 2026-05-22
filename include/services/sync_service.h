/**
 * @file sync_service.h
 * @brief Sync service for offline/online project synchronization.
 */

#ifndef SYNC_SERVICE_H
#define SYNC_SERVICE_H

#include <string>
#include <vector>
#include <map>
#include <nlohmann/json.hpp>
#include "s3_service.h"

namespace services {

using json = nlohmann::json;

/**
 * @brief Result of a sync operation.
 */
struct SyncResult {
    bool success;
    std::string message;
    std::string serverProjectId;
    int markersSynced;
    int markersFailed;
    int filesUploaded;
    int filesFailed;
};

/**
 * @brief Information about a pending sync project.
 */
struct PendingSyncProject {
    std::string localId;
    std::string name;
    int markerCount;
    std::string lastModified;
    bool needsSync;
};

/**
 * @brief Sync service for managing offline/online data synchronization.
 */
class SyncService {
public:
    /**
     * @brief Constructs a SyncService.
     * @param basePath Base path for data files.
     * @param serverUrl Server URL for API calls.
     * @param logPath Path for logging.
     * @param s3Config S3 configuration for file uploads.
     */
    SyncService(const std::string& basePath, 
                const std::string& serverUrl,
                const std::string& logPath,
                const S3Config& s3Config);
    
    /**
     * @brief Syncs a project to the server.
     * @param projectId Local project ID.
     * @param token Authentication token.
     * @return SyncResult with details of the operation.
     */
    SyncResult syncProjectToServer(const std::string& projectId, 
                                   const std::string& token);
    
    /**
     * @brief Syncs all markers for a project.
     * @param projectId Local project ID.
     * @param serverProjectId Server project ID.
     * @param token Authentication token.
     * @return Number of markers successfully synced.
     */
    int syncMarkers(const std::string& projectId,
                    const std::string& serverProjectId,
                    const std::string& token);
    
    /**
     * @brief Marks a project as synced.
     * @param localProjectId Local project ID.
     * @param serverProjectId Server project ID.
     * @return true on success.
     */
    bool markProjectSynced(const std::string& localProjectId,
                           const std::string& serverProjectId);
    
    /**
     * @brief Gets list of projects pending sync.
     * @return Vector of pending project info.
     */
    std::vector<PendingSyncProject> getPendingProjects();
    
    /**
     * @brief Checks if a project needs syncing.
     * @param projectId Project ID to check.
     * @return true if project has unsynced changes.
     */
    bool projectNeedsSync(const std::string& projectId);
    
    /**
     * @brief Gets detailed pending sync information.
     * @return JSON with sync details.
     */
    json getPendingSyncDetails();
    
    /**
     * @brief Syncs all pending projects.
     * @param token Authentication token.
     * @param selectedProjectIds Optional list of specific projects to sync.
     * @return JSON with results for each project.
     */
    json syncAllPendingProjects(const std::string& token,
                                const std::vector<std::string>& selectedProjectIds = {});

private:
    std::string m_basePath;
    std::string m_serverUrl;
    std::string m_logPath;
    S3Config m_s3Config;
    
    /**
     * @brief Creates a project on the server.
     */
    std::string createServerProject(const json& projectData, 
                                    const std::string& token);
    
    /**
     * @brief Uploads a marker to the server.
     */
    bool uploadMarkerToServer(const json& marker,
                              const std::string& serverProjectId,
                              const std::string& token);
    
    /**
     * @brief Reads pending projects file.
     */
    json readPendingProjectsFile();
    
    /**
     * @brief Writes pending projects file.
     */
    bool writePendingProjectsFile(const json& data);
    
    /**
     * @brief Uploads all local files for a project to S3.
     * @param projectId Project ID.
     * @param projectData Project data with markers.
     * @param uploadedFileUrls Output map of marker ID to uploaded URLs.
     * @param filesUploaded Output count of uploaded files.
     * @param filesFailed Output count of failed uploads.
     */
    void uploadProjectFilesToS3(const std::string& projectId,
                                json& projectData,
                                std::map<std::string, std::vector<std::string>>& uploadedFileUrls,
                                int& filesUploaded,
                                int& filesFailed);
    
    /**
     * @brief Organizes uploaded URLs into attachment pairs (image + PCD).
     * @param uploadedUrls Vector of uploaded S3 URLs.
     * @return JSON array of attachment pairs.
     */
    json organizeAttachments(const std::vector<std::string>& uploadedUrls);
    
    /**
     * @brief Updates marker attachments with newly uploaded S3 URLs.
     * @param marker The marker to update.
     * @param uploadedUrls Uploaded URLs for this marker.
     */
    void updateMarkerAttachments(json& marker, 
                                 const std::vector<std::string>& uploadedUrls);
    
    /**
     * @brief Processes offline projects from offline_projects_pending.json.
     */
    void processOfflinePendingProjects(const std::string& token,
                                       const std::vector<std::string>& selectedProjectIds,
                                       int& successCount,
                                       int& failedCount,
                                       json& syncResults);
};

} // namespace services

#endif // SYNC_SERVICE_H
