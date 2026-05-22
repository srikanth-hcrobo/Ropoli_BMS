/**
 * @file logger.h
 * @brief The logger header.
 */

#pragma once

#include <fstream>
#include <string>
#include <mutex>
#include <chrono>
#include <iomanip>
#include <sstream>

/**
 * @enum LogLevel
 * @brief Enumeration for log message levels.
 *
 * This enumeration defines different levels of logging severity:
 * - log_info: Informational messages
 * - log_warning: Warning messages indicating potential issues
 * - log_error: Error messages indicating failures
 */
typedef enum {
    log_info = 0,    /**< Informational messages */
    log_warning = 1, /**< Warning messages indicating potential issues */
    log_error = 2,   /**< Error messages indicating failures */
} LogLevel;

/**
 * @class AppLogger
 * @brief A singleton logger class for logging messages to a file.
 *
 * This class provides a thread-safe mechanism for logging messages 
 * with different severity levels. It ensures that log messages are 
 * written to a specified log file.
 */
class AppLogger {
public:
    /**
     * @brief Gets the singleton instance of the AppLogger.
     *
     * @param folderPath Optional path to the folder where the log file will be created.
     * @return A reference to the AppLogger instance.
     */
    static AppLogger& getInstance(const std::string &folderPath = "");

    /**
     * @brief Logs a message to the log file.
     *
     * @param level The severity level of the log message.
     * @param message The log message to be written.
     */
    void logMessage(const int level, const std::string &message);

private:
    /**
     * @brief Private constructor for AppLogger.
     *
     * Initializes the AppLogger instance and opens the log file.
     *
     * @param folderPath The path to the folder where the log file will be created.
     */
    AppLogger(const std::string &folderPath);

    /**
     * @brief Destructor for AppLogger.
     *
     * Closes the log file stream.
     */
    ~AppLogger();

    std::ofstream logStream; /**< Output stream for writing log messages to a file */
    std::mutex logMutex;     /**< Mutex for thread-safe logging */

    std::string logFolder;   /**< Path to the log folder */
    
    /**
     * @brief Checks if log rotation is needed and performs it.
     */
    void checkAndRotate();
    
    /**
     * @brief Cleans up old log files.
     */
    void cleanupOldLogs();

    AppLogger(const AppLogger&) = delete;             /**< Deleted copy constructor */
    AppLogger& operator=(const AppLogger&) = delete;  /**< Deleted copy assignment operator */
};
