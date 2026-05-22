/**
 * @file file_utils.cpp
 * @brief Implementation of file utility functions.
 */

#include "file_utils.h"
#include <fstream>
#include <mutex>
#include <cstdlib>
#include <filesystem>

namespace fs = std::filesystem;

namespace utils {

// Mutex for thread-safe file operations
static std::mutex fileMutex;

std::string getBasePath() {
    static std::string basePath;
    if (basePath.empty()) {
        // Check for Yocto embedded environment first
        if (fs::exists("/mnt/data/ropoli/BMS_files")) {
            basePath = "/mnt/data/ropoli/BMS_files";
        } else {
            // Fallback to original Ubuntu behavior for development
            const char* homeDir = std::getenv("HOME");
            if (homeDir) {
                basePath = std::string(homeDir) + "/Desktop/BMS_files";
            } else {
                basePath = "/tmp/BMS_files";
            }
        }
    }
    return basePath;
}

std::string safeReadFile(const std::string& filePath, std::string& errorMsg) {
    try {
        // Check if file exists and has content
        if (!fs::exists(filePath)) {
            errorMsg = "File does not exist: " + filePath;
            return "";
        }
        
        std::uintmax_t fileSize = fs::file_size(filePath);
        if (fileSize <= 0) {
            errorMsg = "File is empty (0 bytes): " + filePath;
            return "";
        }
        
        // Use mutex to ensure thread-safe file operations
        std::lock_guard<std::mutex> lock(fileMutex);
        
        // Open file at end to get size
        std::ifstream file(filePath, std::ios::binary | std::ios::ate);
        if (!file.is_open()) {
            errorMsg = "Failed to open file: " + filePath;
            return "";
        }
        
        // Verify size again
        std::streamsize size = file.tellg();
        if (size <= 0) {
            file.close();
            errorMsg = "File became empty after opening: " + filePath;
            return "";
        }
        
        // Read file contents
        file.seekg(0, std::ios::beg);
        std::string buffer(size, ' ');
        if (!file.read(&buffer[0], size)) {
            file.close();
            errorMsg = "Failed to read file: " + filePath;
            return "";
        }
        
        file.close();
        return buffer;
    } catch (const std::exception& e) {
        errorMsg = std::string("Exception reading file: ") + e.what();
        return "";
    }
}

bool safeWriteFile(const std::string& filePath, const std::string& data, std::string& errorMsg) {
    try {
        // Ensure parent directory exists
        fs::path path(filePath);
        if (path.has_parent_path() && !fs::exists(path.parent_path())) {
            fs::create_directories(path.parent_path());
        }
        
        // Use mutex for thread-safe operations
        std::lock_guard<std::mutex> lock(fileMutex);
        
        // Write to temporary file first for atomic operation
        std::string tempPath = filePath + ".tmp";
        std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
        if (!file.is_open()) {
            errorMsg = "Failed to open file for writing: " + filePath;
            return false;
        }
        
        file.write(data.c_str(), data.size());
        if (!file.good()) {
            file.close();
            fs::remove(tempPath);
            errorMsg = "Failed to write data to file: " + filePath;
            return false;
        }
        
        file.close();
        
        // Rename temp file to target (atomic on most systems)
        fs::rename(tempPath, filePath);
        
        return true;
    } catch (const std::exception& e) {
        errorMsg = std::string("Exception writing file: ") + e.what();
        return false;
    }
}

bool ensureDirectory(const std::string& path) {
    try {
        if (!fs::exists(path)) {
            return fs::create_directories(path);
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

std::uintmax_t getFileSize(const std::string& path) {
    try {
        if (fs::exists(path) && fs::is_regular_file(path)) {
            return fs::file_size(path);
        }
    } catch (const std::exception&) {
        // Ignore errors
    }
    return 0;
}

} // namespace utils
