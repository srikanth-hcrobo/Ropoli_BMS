/**
 * @file maintenance.h
 * @brief Header file for storage management and maintenance
 */

#ifndef MAINTENANCE_H
#define MAINTENANCE_H

#include <string>
#include <chrono>
#include <vector>
#include <nlohmann/json.hpp>

/**
 * @class MaintenanceManager
 * @brief Storage management and cleanup operations
 */
class MaintenanceManager {
public:
    /**
     * @brief Get the singleton instance of MaintenanceManager
     * @param logPath Path to the log directory
     * @return Reference to the MaintenanceManager instance
     */
    static MaintenanceManager& getInstance(const std::string& logPath);

    /**
     * @brief Performs startup maintenance if needed
     * 
     * Checks storage conditions and runs maintenance if:
     * - Storage usage exceeds 1.5GB
     * - Available space less than 5GB  
     * - More than 7 days since last run
     */
    void performStartupMaintenance();

    /**
     * @brief Forces maintenance to run regardless of conditions
     */
    void forceMaintenanceRun();

    /**
     * @brief Checks if maintenance should run based on conditions
     * @return true if maintenance should run, false otherwise
     */
    bool shouldRunMaintenance();

    /**
     * @brief Gets storage usage statistics
     * @return JSON-like string with storage information
     */
    std::string getStorageStats();

private:
    /**
     * @brief Private constructor for singleton pattern
     * @param logPath Path to the log directory
     */
    explicit MaintenanceManager(const std::string& logPath);

    /**
     * @brief Perform cleanup of old synced projects
     */
    void performProjectCleanup();

    /**
     * @brief Updates the last maintenance run timestamp
     */
    void updateMaintenanceTimestamp();

    /**
     * @brief Ensures maintenance shell script exists
     */
    void ensureMaintenanceScript();

    /**
     * @brief Calculates appropriate cleanup threshold based on storage usage
     * @param totalGB Current total storage usage in GB
     * @return Number of days threshold for cleanup
     */
    int calculateCleanupThreshold(double totalGB);

    /**
     * @brief Gets directory size in bytes
     * @param path Directory path to measure
     * @return Size in bytes
     */
    std::uintmax_t getDirectorySize(const std::string& path);

    /**
     * @brief Validates if a directory is safe to clean up
     * @param projectId Project ID to validate
     * @param projectData JSON data for the project
     * @return true if safe to clean up, false otherwise
     */
    bool isSafeToCleanup(const std::string& projectId, const nlohmann::json& projectData);

    /**
     * @brief Reads and parses the ropoli_data.json file
     * @return JSON object containing project data, empty JSON on error
     */
    nlohmann::json readRopoliData();

    /**
     * @brief Finds projects that meet deletion criteria
     * @param ropoliData JSON object with project data
     * @param daysThreshold Age threshold in days for cleanup
     * @return Vector of project IDs to delete
     */
    std::vector<std::string> findProjectsToDelete(const nlohmann::json& ropoliData, int daysThreshold);

    /**
     * @brief Deletes old projects and logs results
     * @param projectsToDelete Vector of project IDs to delete
     * @param daysThreshold Age threshold used for logging
     * @param totalSize Reference to total size (updated after deletions)
     */
    void deleteOldProjects(const std::vector<std::string>& projectsToDelete, int daysThreshold, std::uintmax_t& totalSize);

    /**
     * @brief Runs the system log maintenance script
     */
    void runSystemLogMaintenance();

    std::string m_logPath;                    /**< Path to log directory */
    std::string m_ropoliFilesPath;           /**< Path to BMS_files directory */
    std::string m_lastMaintenanceFile;       /**< Path to last maintenance timestamp file */
    std::string m_homeDirectory;             /**< User's home directory */
    std::string m_projectPath;               /**< Path to Ropoli_Headless project */
    std::string m_maintenanceScriptPath;     /**< Path to maintenance.sh script */
    
    static constexpr size_t MAX_STORAGE_BYTES = 2ULL * 1024 * 1024 * 1024;  /**< 2GB max storage */
    static constexpr size_t HIGH_STORAGE_BYTES = 1536ULL * 1024 * 1024;     /**< 1.5GB high storage */
    static constexpr std::uintmax_t MIN_FREE_SPACE = 5ULL * 1024 * 1024 * 1024; /**< 5GB min free space */
    static constexpr int DEFAULT_CLEANUP_DAYS = 45;                         /**< Default cleanup threshold */
    static constexpr int MAINTENANCE_INTERVAL_DAYS = 7;                     /**< Run maintenance every 7 days */
};

#endif // MAINTENANCE_H