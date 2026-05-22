/**
 * @file file_utils.h
 * @brief File utility functions for safe reading and writing operations.
 */

#ifndef FILE_UTILS_H
#define FILE_UTILS_H

#include <string>
#include <filesystem>

namespace utils {

/**
 * @brief Safely reads a file with error handling and thread safety.
 * 
 * @param filePath Path to the file to read.
 * @param errorMsg Output parameter for error messages if read fails.
 * @return File contents as string, or empty string on failure.
 */
std::string safeReadFile(const std::string& filePath, std::string& errorMsg);

/**
 * @brief Safely writes data to a file with atomic write support.
 * 
 * @param filePath Path to the file to write.
 * @param data Data to write to the file.
 * @param errorMsg Output parameter for error messages if write fails.
 * @return true if write succeeded, false otherwise.
 */
bool safeWriteFile(const std::string& filePath, const std::string& data, std::string& errorMsg);

/**
 * @brief Ensures a directory exists, creating it if necessary.
 * 
 * @param path Path to the directory.
 * @return true if directory exists or was created, false on error.
 */
bool ensureDirectory(const std::string& path);

/**
 * @brief Gets the size of a file in bytes.
 * 
 * @param path Path to the file.
 * @return File size in bytes, or 0 if file doesn't exist.
 */
std::uintmax_t getFileSize(const std::string& path);

/**
 * @brief Checks if a file exists.
 * 
 * @param path Path to the file.
 * @return true if file exists, false otherwise.
 */
inline bool fileExists(const std::string& path) {
    return std::filesystem::exists(path);
}

/**
 * @brief Gets the base path for Ropoli files.
 * 
 * Returns path based on HOME environment variable:
 * - $HOME/Desktop/BMS_files if HOME is set
 * - /tmp/BMS_files as fallback
 * 
 * @return The base path for Ropoli files.
 */
std::string getBasePath();

} // namespace utils

#endif // FILE_UTILS_H
