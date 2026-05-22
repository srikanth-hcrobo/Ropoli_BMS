/**
 * @file validation_utils.cpp
 * @brief Implementation of input validation utility functions.
 */

#include "validation_utils.h"
#include <algorithm>
#include <cctype>

namespace utils {

bool validateEmail(const std::string& email) {
    if (email.empty() || email.length() > 254) {
        return false;
    }
    
    // Simple email regex pattern
    static const std::regex emailPattern(
        R"([a-zA-Z0-9._%+-]+@[a-zA-Z0-9.-]+\.[a-zA-Z]{2,})"
    );
    
    return std::regex_match(email, emailPattern);
}

bool validateProjectId(const std::string& projectId) {
    if (projectId.empty() || projectId.length() > 100) {
        return false;
    }
    
    // Allow alphanumeric, underscore, hyphen
    for (char c : projectId) {
        if (!std::isalnum(c) && c != '_' && c != '-') {
            return false;
        }
    }
    
    return true;
}

bool validateCoordinates(double latitude, double longitude) {
    // Valid latitude: -90 to 90
    if (latitude < -90.0 || latitude > 90.0) {
        return false;
    }
    
    // Valid longitude: -180 to 180
    if (longitude < -180.0 || longitude > 180.0) {
        return false;
    }
    
    return true;
}

std::string sanitizeInput(const std::string& input) {
    std::string result;
    result.reserve(input.size());
    
    for (char c : input) {
        // Remove potentially dangerous characters
        switch (c) {
            case '<':
            case '>':
            case '"':
            case '\'':
            case '\\':
            case '\0':
                // Skip these characters
                break;
            default:
                // Keep printable ASCII and common UTF-8
                if (c >= 32 || c == '\t' || c == '\n' || c == '\r') {
                    result += c;
                }
                break;
        }
    }
    
    return result;
}

bool validateMarkerUid(const std::string& uid) {
    if (uid.empty() || uid.length() > 50) {
        return false;
    }
    
    // MongoDB ObjectId format: 24 hex characters
    // Or custom format: alphanumeric with underscores
    static const std::regex uidPattern(R"([a-fA-F0-9]{24}|[a-zA-Z0-9_-]+)");
    
    return std::regex_match(uid, uidPattern);
}

bool validateFilePath(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    
    // Check for directory traversal attacks
    if (path.find("..") != std::string::npos) {
        return false;
    }
    
    // Check for null bytes
    if (path.find('\0') != std::string::npos) {
        return false;
    }
    
    // Check for shell metacharacters
    static const std::string dangerous = "|;&$`";
    for (char c : dangerous) {
        if (path.find(c) != std::string::npos) {
            return false;
        }
    }
    
    return true;
}

bool validateZoomLevel(int zoom) {
    return zoom >= 0 && zoom <= 22;
}

} // namespace utils
