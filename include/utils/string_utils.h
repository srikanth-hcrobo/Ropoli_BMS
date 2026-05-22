/**
 * @file string_utils.h
 * @brief String utility functions for encoding, ID generation, and time formatting.
 */

#ifndef STRING_UTILS_H
#define STRING_UTILS_H

#include <string>
#include <algorithm>
#include <cctype>

namespace utils {

/**
 * @brief Decodes a base64 encoded string.
 * @param encoded_string The base64 encoded string to decode.
 * @return The decoded string.
 */
std::string base64Decode(const std::string& encoded_string);

/**
 * @brief Encodes a string to base64.
 * @param input The string to encode.
 * @return The base64 encoded string.
 */
std::string base64Encode(const std::string& input);

/**
 * @brief Generates a MongoDB-compatible ObjectId.
 * 
 * Generates a 24-character hex string following MongoDB ObjectId format:
 * - 4-byte timestamp
 * - 5-byte random value
 * - 3-byte incrementing counter
 * 
 * @return A 24-character hex string ObjectId.
 */
std::string generateMongoObjectId();

/**
 * @brief Gets the current time in ISO 8601 format.
 * @return Current time as "YYYY-MM-DDTHH:MM:SS.000Z".
 */
std::string getCurrentISOTime();

/**
 * @brief Converts a string to lowercase.
 * @param str The string to convert.
 * @return The lowercase version of the string.
 */
inline std::string toLower(const std::string& str) {
    std::string result = str;
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    return result;
}

/**
 * @brief Trims whitespace from both ends of a string.
 * @param str The string to trim.
 * @return The trimmed string.
 */
inline std::string trim(const std::string& str) {
    size_t first = str.find_first_not_of(" \t\n\r");
    if (first == std::string::npos) return "";
    size_t last = str.find_last_not_of(" \t\n\r");
    return str.substr(first, last - first + 1);
}

} // namespace utils

#endif // STRING_UTILS_H
