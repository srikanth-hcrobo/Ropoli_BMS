/**
 * @file usbbackup.h
 * @brief Header file for USB backup functionality.
 */

#ifndef USBBACKUP_H
#define USBBACKUP_H

#include <string>
#include <vector>
#include <map>
#include <mutex>
#include <chrono>
#include <nlohmann/json.hpp>
#include "crow_all.h"

using json = nlohmann::json;

/**
 * @brief Structure representing a backup job.
 */
struct BackupJob {
    std::string id;
    std::vector<std::string> projects;
    std::string mountpoint;
    bool cancelled;
    bool completed;
    bool error;
    std::string errorMessage;
    std::string currentProject;
    int currentProjectIndex;
    double currentProgress;
    double overallProgress;
    long long startTime;
    long long totalSize;
    long long processedSize;
    std::vector<std::string> details;
};

/**
 * @brief Class for managing USB backup operations.
 */
class USBBackupManager {
public:
    /**
     * @brief Get the singleton instance of the backup manager.
     * @return Reference to the singleton instance.
     */
    static USBBackupManager& getInstance();

    /**
     * @brief Initialize the backup manager.
     * @param logPath Path to log directory.
     */
    void initialize(const std::string& logPath, std::mutex* usbMutex = nullptr);

    /**
     * @brief Register routes with the Crow application.
     * @param app Pointer to the Crow application.
     */
    void registerRoutes(crow::SimpleApp* app);

    /**
     * @brief List available USB drives.
     * @param req The HTTP request.
     * @return JSON response with drive information.
     */
    crow::response listUsbDrives(const crow::request& req);

    /**
     * @brief Mount a USB drive.
     * @param req The HTTP request.
     * @return JSON response with mount status.
     */
    crow::response mountUsbDrive(const crow::request& req);

    /**
     * @brief Unmount a USB drive.
     * @param req The HTTP request.
     * @return JSON response with unmount status.
     */
    crow::response unmountUsbDrive(const crow::request& req);

    /**
     * @brief Get projects with their sizes.
     * @param req The HTTP request.
     * @return JSON response with project information.
     */
    crow::response getProjectsSize(const crow::request& req);

    /**
     * @brief Start a backup operation.
     * @param req The HTTP request.
     * @return JSON response with backup job information.
     */
    crow::response startBackup(const crow::request& req);

    /**
     * @brief Get the progress of a backup operation.
     * @param req The HTTP request.
     * @return JSON response with backup progress.
     */
    crow::response backupProgress(const crow::request& req);

    /**
     * @brief Cancel a backup operation.
     * @param req The HTTP request.
     * @return JSON response with cancellation status.
     */
    crow::response cancelBackup(const crow::request& req);

private:
    USBBackupManager() = default;
    ~USBBackupManager() = default;
    std::mutex* globalUsbMutex = nullptr; /*!< Pointer to global USB mutex */
    std::chrono::steady_clock::time_point lastUsbScan;
    static constexpr auto USB_SCAN_COOLDOWN = std::chrono::seconds(2);
    
    bool waitForUsbStability(int timeoutMs = 500);

    // Prevent copying and assignment
    USBBackupManager(const USBBackupManager&) = delete;
    USBBackupManager& operator=(const USBBackupManager&) = delete;

    /**
     * @brief Perform the backup operation in a separate thread.
     * @param backupId ID of the backup job.
     */
    void performBackup(const std::string& backupId);

    /**
     * @brief Calculate the size of a folder.
     * @param path Path to the folder.
     * @return Size in bytes.
     */
    long long calculateFolderSize(const std::string& path);

    /**
     * @brief Generate a unique backup ID.
     * @return The generated ID.
     */
    std::string generateBackupId();

    /**
     * @brief Get the folder name from a path.
     * @param path The full path.
     * @return The folder name.
     */
    std::string getFolderName(const std::string& path);

    /**
     * @brief Get the current time as an ISO string.
     * @return The current time in ISO format.
     */
    std::string getCurrentISOTime();

    /**
     * @brief Verify JWT token for authentication.
     * @param req The HTTP request.
     * @return True if the token is valid, false otherwise.
     */
    bool verifyToken(const crow::request& req);

    /**
     * @brief Clean up stale mount points.
     */
    void cleanupStaleMountPoints();

    /**
     * @brief Execute a command and capture its output.
     * @param command The command to execute.
     * @return The command output as a string.
     * @throws std::runtime_error if command execution fails.
     */
    std::string executeCommandAndCapture(const std::string& command);

    /**
     * @brief Remove whitespace from a string.
     * @param str The input string.
     * @return String with whitespace removed.
     */
    std::string trimWhitespace(const std::string& str);

    /**
     * @brief Check if a block device is removable (USB).
     * @param deviceName The device name (e.g., "sdb").
     * @return True if the device is removable, false otherwise.
     */
    bool isDeviceRemovable(const std::string& deviceName);

    /**
     * @brief Get available space for a mounted device.
     * @param mountpoint The mount point path.
     * @return Available space in bytes, 0 if error.
     */
    long long getDeviceAvailableSpace(const std::string& mountpoint);

    /**
     * @brief Create JSON device information from lsblk output.
     * @param device JSON object from lsblk containing device info.
     * @param isPartition Whether this is a partition or main device.
     * @return JSON object with standardized device information.
     */
    json createDeviceInfo(const json& device, bool isPartition = false);

    /**
     * @brief Process child partitions of a device.
     * @param device JSON object containing device with potential children.
     * @param drivesInfo JSON array to append partition info to.
     */
    void processPartitions(const json& device, json& drivesInfo);

    /**
     * @brief Get block devices using lsblk command.
     * @return JSON object containing block device information.
     * @throws std::runtime_error if lsblk command fails.
     */
    json getBlockDevices();

    /**
     * @brief Filter block devices to find USB devices.
     * @param blockDevices JSON object from lsblk output.
     * @return JSON array containing only USB devices and their partitions.
     */
    json filterUsbDevices(const json& blockDevices);

    std::string logPath; /*!< Path to log directory. */
    std::map<std::string, BackupJob> backupJobs; /*!< Map of active backup jobs. */
    std::mutex backupJobsMutex; /*!< Mutex for synchronizing access to backup jobs. */
};

#endif // USBBACKUP_H