/**
 * @file logger.cpp
 * @brief The logger which runs the whole show of the logging any logging issues this is where you look.
 */

#include "logger.h"
#include <filesystem>
#include <vector>
#include <algorithm>
#include <zlib.h>

namespace fs = std::filesystem;

static constexpr size_t MAX_LOG_SIZE = 10 * 1024 * 1024; // 10MB
static constexpr int MAX_LOG_FILES = 10; // Keep 10 rotated logs

/*!
 * \brief Compresses a file using zlib.
 * 
 * This function compresses the input file and writes it to the output path.
 * 
 * \param inputPath Path to the input file to compress.
 * \param outputPath Path where the compressed file will be written.
 * \return true if compression was successful, false otherwise.
 */
bool compressFile(const std::string& inputPath, const std::string& outputPath) {
    std::ifstream input(inputPath, std::ios::binary);
    if (!input.is_open()) {
        return false;
    }
    
    gzFile output = gzopen(outputPath.c_str(), "wb");
    if (!output) {
        return false;
    }
    
    char buffer[8192];
    while (input.read(buffer, sizeof(buffer)) || input.gcount() > 0) {
        if (gzwrite(output, buffer, static_cast<unsigned int>(input.gcount())) == 0) {
            gzclose(output);
            return false;
        }
    }
    
    gzclose(output);
    return true;
}

/*!
 * \brief Gets the current date and time.
 * 
 * This function returns the current date and time formatted as a string in the form YYYY-MM-DDTHH:MM:SSZ.
 * 
 * \return A string representing the current date and time.
 */
std::string currentDateTime() {
    auto now = std::chrono::system_clock::now();
    auto in_time_t = std::chrono::system_clock::to_time_t(now);

    std::tm buf;
    localtime_r(&in_time_t, &buf);

    std::ostringstream ss;
    ss << std::put_time(&buf, "%Y-%m-%dT%H:%M:%SZ");
    return ss.str();
}

/*!
 * \brief Gets the current date and time in filename-safe format.
 * 
 * This function returns the current date and time formatted as a string suitable for filenames.
 * 
 * \return A string representing the current date and time safe for filenames.
 */
std::string currentDateTimeForFilename() {
    auto now = std::chrono::system_clock::now();
    auto in_time_t = std::chrono::system_clock::to_time_t(now);

    std::tm buf;
    localtime_r(&in_time_t, &buf);

    std::ostringstream ss;
    ss << std::put_time(&buf, "%Y-%m-%d_%H-%M-%S");
    return ss.str();
}

/*!
 * \brief Constructor for AppLogger class.
 * 
 * Initializes a new instance of the AppLogger class and opens the log file in append mode.
 * 
 * \param folderPath The path to the folder where the log file will be created.
 * 
 * \throw std::runtime_error if the log file cannot be opened.
 */
AppLogger::AppLogger(const std::string &folderPath) : logFolder(folderPath) {
    // logs subdir for archives
    fs::create_directories(folderPath + "/logs");
    
    logStream.open(folderPath + "/log.txt", std::ios::app);
    if (!logStream.is_open()) {
        throw std::runtime_error("Unable to open the log file");
    }
}

/*!
 * \brief Destructor for AppLogger class.
 * 
 * Closes the log file if it is open.
 */
AppLogger::~AppLogger() {
    if (logStream.is_open()) {
        logStream.close();
    }
}

/*!
 * \brief Gets the singleton instance of the AppLogger class.
 * 
 * This function returns a reference to the singleton instance of the AppLogger class,
 * initializing it with the provided folder path if necessary.
 * 
 * \param folderPath The path to the folder where the log file will be created.
 * 
 * \return A reference to the singleton AppLogger instance.
 */
AppLogger& AppLogger::getInstance(const std::string &folderPath) {
    static AppLogger loggerInstance(folderPath);
    return loggerInstance;
}

/*!
 * \brief Checks if log rotation is needed and performs it.
 * 
 * This function checks the current log file size and rotates it if it exceeds MAX_LOG_SIZE.
 */
void AppLogger::checkAndRotate() {
    std::string logPath = logFolder + "/log.txt";
    
    try {
        if (!fs::exists(logPath)) {
            return;
        }
        
        size_t fileSize = fs::file_size(logPath);
        if (fileSize >= MAX_LOG_SIZE) {
            // Close current log
            if (logStream.is_open()) {
                logStream.close();
            }
            
            // Generate timestamp for archived log
            std::string timestamp = currentDateTimeForFilename();
            std::string archivePath = logFolder + "/logs/log_" + timestamp + ".txt";
            
            // Move current log to archive
            fs::rename(logPath, archivePath);
            
            // Compress the archived log using zlib
            std::string compressedPath = archivePath + ".gz";
            if (compressFile(archivePath, compressedPath)) {
                // Remove the uncompressed file after successful compression
                fs::remove(archivePath);
            }
            
            // Open new log file
            logStream.open(logPath, std::ios::app);
            logStream << currentDateTime() << "   INFO  : Log rotated (size limit reached)" << std::endl;
            
            // Clean up old logs
            cleanupOldLogs();
        }
    } catch (const std::exception& e) {
        // If rotation fails- reopen the log file and continue
        if (!logStream.is_open()) {
            logStream.open(logPath, std::ios::app);
        }
        // Log the rotation failure
        if (logStream.is_open()) {
            logStream << currentDateTime() << "   ERROR  : Log rotation failed - " 
                    << e.what() << std::endl;
            logStream.flush();
        }
    }
}

/*!
 * \brief Cleans up old log files.
 * 
 * This function removes old archived logs, keeping only the most recent MAX_LOG_FILES.
 */
void AppLogger::cleanupOldLogs() {
    try {
        fs::path logsDir = fs::path(logFolder) / "logs";
        if (!fs::exists(logsDir)) {
            return;
        }
        
        // Collect all log files
        std::vector<std::pair<fs::path, fs::file_time_type>> logFiles;
        
        for (const auto& entry : fs::directory_iterator(logsDir)) {
            if (entry.is_regular_file() && entry.path().extension() == ".gz") {
                logFiles.push_back({entry.path(), fs::last_write_time(entry.path())});
            }
        }
        
        // Sort by modification time - new first
        std::sort(logFiles.begin(), logFiles.end(), 
                  [](const auto& a, const auto& b) {
                      return a.second > b.second;
                  });
        
        // Delete older logs
        if (logFiles.size() > MAX_LOG_FILES) {
            for (size_t i = MAX_LOG_FILES; i < logFiles.size(); ++i) {
                fs::remove(logFiles[i].first);
            }
        }
        
        // Delete logs older than 60 days
        auto cutoffTime = fs::file_time_type::clock::now() - std::chrono::hours(24 * 60);
        for (const auto& [path, modTime] : logFiles) {
            if (modTime < cutoffTime) {
                fs::remove(path);
            }
        }
    } catch (const std::exception& e) {
        // cleanup fails, loging
        if (logStream.is_open()) {
            logStream << currentDateTime() << "   ERROR  : Failed to clean up old logs - " 
                      << e.what() << std::endl;
        }
    }
}

/*!
 * \brief Logs a message to the log file.
 * 
 * This function logs a message to the log file with the specified log level.
 * It uses a mutex to ensure thread safety while writing to the log file.
 * 
 * \param level The log level (info, warning, error).
 * \param message The message to log.
 */
void AppLogger::logMessage(const int level, const std::string &message) {
    std::lock_guard<std::mutex> lock(logMutex);
    
    checkAndRotate();
    
    if (level == LogLevel::log_info) {
        logStream << currentDateTime() << "   INFO  : " << message << std::endl;
    }
    else if (level == LogLevel::log_warning) {
        logStream << currentDateTime() << "   WARNING  : " << message << std::endl;
    }
    else if (level == LogLevel::log_error) {
        logStream << currentDateTime() << "   ERROR  : " << message << std::endl;
    }
    
    // Flush - ensure data is written
    logStream.flush();
}
