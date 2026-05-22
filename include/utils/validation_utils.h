/**
 * @file validation_utils.h
 * @brief Input validation utility functions.
 */

#ifndef VALIDATION_UTILS_H
#define VALIDATION_UTILS_H

#include <string>
#include <regex>

namespace utils {

/**
 * @brief Validates an email address format.
 * @param email The email string to validate.
 * @return true if valid email format, false otherwise.
 */
bool validateEmail(const std::string& email);

/**
 * @brief Validates a project ID format.
 * @param projectId The project ID to validate.
 * @return true if valid, false otherwise.
 */
bool validateProjectId(const std::string& projectId);

/**
 * @brief Validates GPS coordinates.
 * @param latitude Latitude value (-90 to 90).
 * @param longitude Longitude value (-180 to 180).
 * @return true if coordinates are valid, false otherwise.
 */
bool validateCoordinates(double latitude, double longitude);

/**
 * @brief Sanitizes input string to prevent injection attacks.
 * @param input The input string to sanitize.
 * @return Sanitized string.
 */
std::string sanitizeInput(const std::string& input);

/**
 * @brief Validates a marker UID format.
 * @param uid The UID string to validate.
 * @return true if valid UID format, false otherwise.
 */
bool validateMarkerUid(const std::string& uid);

/**
 * @brief Validates a file path for safety.
 * @param path The path to validate.
 * @return true if path is safe (no traversal attacks), false otherwise.
 */
bool validateFilePath(const std::string& path);

/**
 * @brief Validates zoom level for map tiles.
 * @param zoom The zoom level to validate.
 * @return true if zoom is valid (0-22), false otherwise.
 */
bool validateZoomLevel(int zoom);

} // namespace utils

#endif // VALIDATION_UTILS_H
