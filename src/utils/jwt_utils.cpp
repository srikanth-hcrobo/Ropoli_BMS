/**
 * @file jwt_utils.cpp
 * @brief Implementation of JWT utility functions.
 */

#include "jwt_utils.h"
#include "jwt-cpp/jwt.h"
#include <iostream>

namespace utils {

std::string generateJWT(const std::string& email, 
                        const std::string& name,
                        const std::string& secret,
                        int expiryHours) {
    auto now = std::chrono::system_clock::now();
    auto exp = std::chrono::system_clock::to_time_t(now + std::chrono::hours(expiryHours));

    auto token = jwt::create()
        .set_issuer("ropoli_server")
        .set_subject(email)
        .set_payload_claim("name", jwt::claim(std::string(name)))
        .set_expires_at(std::chrono::system_clock::from_time_t(exp))
        .sign(jwt::algorithm::hs256{secret});

    return token;
}

bool verifyJWT(const std::string& token, 
               const std::string& secret,
               bool offlineMode) {
    try {
        auto decoded = jwt::decode(token);
        
        if (offlineMode) {
            // In offline mode, verify token using local secret
            jwt::verify()
                .allow_algorithm(jwt::algorithm::hs256{secret})
                .with_issuer("ropoli_server")
                .verify(decoded);
            return true;
        } else {
            // In online mode, just validate structure and expiration
            if (decoded.has_expires_at()) {
                auto exp = decoded.get_expires_at();
                auto now = std::chrono::system_clock::now();
                if (exp < now) {
                    return false; // Token expired
                }
            }
            return true; // Accept well-formed token in online mode
        }
    } catch (const std::exception&) {
        return false;
    }
}

bool isTokenExpired(const std::string& token) {
    try {
        auto decoded = jwt::decode(token);
        if (decoded.has_expires_at()) {
            auto exp = decoded.get_expires_at();
            auto now = std::chrono::system_clock::now();
            return exp < now;
        }
        return false; // No expiration = not expired
    } catch (const std::exception&) {
        return true; // Invalid token = treat as expired
    }
}

std::string extractBearerToken(const std::string& authHeader) {
    const std::string bearerPrefix = "Bearer ";
    if (authHeader.empty() || authHeader.find(bearerPrefix) != 0) {
        return "";
    }
    return authHeader.substr(bearerPrefix.length());
}

} // namespace utils
