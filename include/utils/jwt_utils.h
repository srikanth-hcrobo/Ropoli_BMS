/**
 * @file jwt_utils.h
 * @brief JWT (JSON Web Token) utility functions for authentication.
 */

#ifndef JWT_UTILS_H
#define JWT_UTILS_H

#include <string>
#include <chrono>

// Forward declaration to avoid including heavy jwt-cpp header
namespace crow {
    class request;
}

namespace utils {

/**
 * @brief Generates a JWT token for authentication.
 * 
 * @param email User's email address.
 * @param name User's display name.
 * @param secret The secret key for signing.
 * @param expiryHours Token validity duration in hours (default: 20).
 * @return The signed JWT token string.
 */
std::string generateJWT(const std::string& email, 
                        const std::string& name,
                        const std::string& secret,
                        int expiryHours = 20);

/**
 * @brief Verifies a JWT token.
 * 
 * @param token The JWT token to verify.
 * @param secret The secret key used for verification.
 * @param offlineMode Whether to use stricter offline verification.
 * @return true if token is valid, false otherwise.
 */
bool verifyJWT(const std::string& token, 
               const std::string& secret,
               bool offlineMode);

/**
 * @brief Checks if a JWT token has expired.
 * 
 * @param token The JWT token to check.
 * @return true if token is expired, false otherwise.
 */
bool isTokenExpired(const std::string& token);

/**
 * @brief Extracts the token from an Authorization header.
 * 
 * @param authHeader The Authorization header value.
 * @return The token string, or empty string if invalid format.
 */
std::string extractBearerToken(const std::string& authHeader);

} // namespace utils

#endif // JWT_UTILS_H
