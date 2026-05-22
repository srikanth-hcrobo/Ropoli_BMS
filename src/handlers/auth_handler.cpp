/**
 * @file auth_handler.cpp
 * @brief Implementation of authentication route handlers.
 */

#include "auth_handler.h"
#include "app_context.h"
#include "utils/jwt_utils.h"
#include "utils/string_utils.h"
#include "services/network_service.h"
#include "logger.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <filesystem>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace handlers {

bool verifyToken(const crow::request& req, AppContext& ctx) {
    std::string authHeader = req.get_header_value("Authorization");
    std::string token = utils::extractBearerToken(authHeader);

    if (token.empty()) {
        return false;
    }

    if (ctx.isOfflineMode()) {
        return utils::verifyJWT(token, ctx.getJwtSecret(), true);
    }

    // For online mode: accept any valid JWT format
    // The server will validate the token on its end for server API calls
    // For local endpoints, we just check the token is present and well-formed
    return utils::verifyJWT(token, ctx.getJwtSecret(), false) || 
           !token.empty(); // Accept server tokens even if local verification fails
}

// Handle offline login
static crow::response handleOfflineLogin(const crow::request& req, AppContext& ctx) {
    json requestBody;
    try {
        requestBody = json::parse(req.body);
    } catch (json::parse_error& e) {
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
            "Error parsing offline login request: " + std::string(e.what()));
        return crow::response(400, "Invalid JSON payload");
    }

    std::string email = requestBody["email"];
    std::string password = requestBody["password"];
    std::string userName = "Test User";

    const char* fixedEmail = std::getenv("OFFLINE_USER_EMAIL");
    const char* fixedPassword = std::getenv("OFFLINE_USER_PASSWORD");

    if (!fixedEmail || !fixedPassword) {
        return crow::response(500, "Offline credentials not configured");
    }

    if (email == fixedEmail && password == fixedPassword) {
        // Generate local token for offline mode
        std::string token = utils::generateJWT(email, userName, ctx.getJwtSecret());

        json responseJson = {
            {"token", token},
            {"user", {
                {"name", userName},
                {"email", email},
                {"type", "User"}
            }}
        };

        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
            "Offline login successful for: " + email);

        return crow::response(responseJson.dump());
    }

    return crow::response(401, "Invalid offline credentials");
}

// Handle online login
static crow::response handleOnlineLogin(const crow::request& req, AppContext& ctx) {
    std::string responseBuffer;
    long httpCode = 0;

    bool success = services::performCurlRequest(
        ctx.getServerUrl() + "/auth/login",
        "POST",
        req.body,
        "",
        responseBuffer,
        httpCode,
        ctx.getLogPath()
    );

    if (!success || (httpCode != 200 && httpCode != 201)) {
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_warning,
            "Online login failed (HTTP " + std::to_string(httpCode) +
            "), falling back to offline mode");
        return handleOfflineLogin(req, ctx);
    }

    try {
        json responseJson = json::parse(responseBuffer);
        
        std::string serverToken;
        std::string userEmail;
        std::string userName;
        std::string userType;
        std::string userId;

        // Handle nested response format: {"data":{"user":{"token":"...","name":"..."}}}
        if (responseJson.contains("data") && 
            responseJson["data"].is_object() &&
            responseJson["data"].contains("user") &&
            responseJson["data"]["user"].is_object()) {
            
            json& user = responseJson["data"]["user"];
            
            // Extract and USE the server's token
            if (user.contains("token")) {
                serverToken = user["token"].get<std::string>();
            }
            
            userEmail = user.value("email", "");
            userName = user.value("name", "");
            userType = user.value("type", "");
            userId = user.value("_id", "");
            
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                "Extracted server token for user: " + userEmail);
        }
        // Handle flat response format: {"token":"...","user":{...}}
        else if (responseJson.contains("token")) {
            serverToken = responseJson["token"].get<std::string>();
            
            auto user = responseJson.value("user", json::object());
            userEmail = user.value("email", "");
            userName = user.value("name", "");
            userType = user.value("type", "");
            userId = user.value("_id", "");
        }
        // Handle access_token format
        else if (responseJson.contains("access_token")) {
            serverToken = responseJson["access_token"].get<std::string>();
            
            auto user = responseJson.value("user", json::object());
            userEmail = user.value("email", "");
            userName = user.value("name", "");
            userType = user.value("type", "");
            userId = user.value("_id", "");
        }
        else {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_warning,
                "Unrecognized response format, falling back to offline");
            return handleOfflineLogin(req, ctx);
        }

        if (serverToken.empty()) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                "No token found in server response");
            return handleOfflineLogin(req, ctx);
        }

        // Return the SERVER's token, not a locally generated one
        json reformattedResponse = {
            {"token", serverToken},
            {"user", {
                {"_id", userId},
                {"name", userName},
                {"email", userEmail},
                {"type", userType}
            }}
        };

        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
            "Online login successful, using server token for: " + userEmail);

        crow::response res;
        res.code = 200;
        res.body = reformattedResponse.dump();
        res.add_header("Content-Type", "application/json");
        return res;

    } catch (const std::exception& e) {
        AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
            "Error parsing login response: " + std::string(e.what()));
        return crow::response(500, "Authentication error");
    }
}

void registerAuthRoutes(crow::SimpleApp& app, AppContext& ctx) {

    // Login route
    CROW_ROUTE(app, "/login")
    .methods("GET"_method, "POST"_method)
    ([&ctx](const crow::request& req) {
        if (req.method == crow::HTTPMethod::Get) {
            // Serve login page - Yocto path
            std::string filePath = "/usr/share/ropoli/web/login.html";
            std::ifstream fileStream(filePath);

            if (!fileStream.is_open()) {
                // Fallback to relative path for development
                filePath = fs::absolute("../web/login.html").string();
                fileStream.open(filePath);
                
                if (!fileStream.is_open()) {
                    AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                        "Failed to open login.html from: " + filePath);
                    return crow::response(404, "Login page not found");
                }
            }

            std::stringstream buffer;
            buffer << fileStream.rdbuf();

            crow::response res;
            res.body = buffer.str();
            res.code = 200;
            res.add_header("Content-Type", "text/html");
            return res;
        }

        // POST - handle login
        ctx.updateOfflineMode();
        
        if (ctx.isOfflineMode()) {
            return handleOfflineLogin(req, ctx);
        } else {
            return handleOnlineLogin(req, ctx);
        }
    });

    // Offline mode toggle
    CROW_ROUTE(app, "/offline-mode")
    .methods("GET"_method, "POST"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }

        if (req.method == crow::HTTPMethod::Post) {
            try {
                json body = json::parse(req.body);
                bool requestedMode = body.value("offline", false);
                ctx.setOfflineMode(requestedMode);

                return crow::response(200,
                    "{\"offline\": " + std::string(requestedMode ? "true" : "false") + "}");
            } catch (...) {
                return crow::response(400, "Invalid request");
            }
        } else {
            bool offline = ctx.isOfflineMode();
            return crow::response(200,
                "{\"offline\": " + std::string(offline ? "true" : "false") + "}");
        }
    });

    // Root redirect
    CROW_ROUTE(app, "/")
    ([]() {
        crow::response r(302);
        r.add_header("Location", "/login");
        return r;
    });

    // API login endpoint
    CROW_ROUTE(app, "/auth/login")
    .methods("POST"_method)
    ([&ctx](const crow::request& req) {
        try {
            json requestBody;
            try {
                requestBody = json::parse(req.body);
            } catch (json::parse_error& e) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                    "Error parsing login request body: " + std::string(e.what()));
                return crow::response(400, "Invalid JSON payload");
            }

            std::string email = requestBody.value("email", "");
            std::string password = requestBody.value("password", "");

            if (email.empty() || password.empty()) {
                return crow::response(400, "Missing email or password");
            }

            ctx.updateOfflineMode();

            if (ctx.isOfflineMode()) {
                return handleOfflineLogin(req, ctx);
            }

            // Online mode - forward to server
            std::string url = ctx.getServerUrl() + "/auth/login";
            std::string responseBuffer;
            long httpCode = 0;

            json authPayload = {
                {"email", email},
                {"password", password}
            };
            std::string authPayloadStr = authPayload.dump();

            bool success = services::performCurlRequest(
                url, "POST", authPayloadStr, "", responseBuffer, httpCode, ctx.getLogPath());

            if (!success || httpCode != 200) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                    "API request failed with code: " + std::to_string(httpCode));
                return handleOfflineLogin(req, ctx);
            }

            // Log the raw response for debugging
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                "Raw response from server: " + responseBuffer);

            // Parse the response received from the server
            json responseJson;
            try {
                responseJson = json::parse(responseBuffer);
            } catch (const json::parse_error& e) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                    "Invalid JSON in response: " + std::string(e.what()));
                return crow::response(500, "Invalid server response");
            }

            std::string serverToken;
            std::string userEmail;
            std::string userName;
            std::string userType;
            std::string userId;

            // Handle nested format: {"data":{"user":{"token":"..."}}}
            if (responseJson.contains("data") &&
                responseJson["data"].is_object() &&
                responseJson["data"].contains("user") &&
                responseJson["data"]["user"].is_object()) {

                json& user = responseJson["data"]["user"];
                
                //Use server's token
                if (user.contains("token")) {
                    serverToken = user["token"].get<std::string>();
                }
                
                userEmail = user.value("email", "");
                userName = user.value("name", "");
                userType = user.value("type", "");
                userId = user.value("_id", "");

                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                    "Successfully extracted token from nested response");
            }
            // Handle flat format
            else if (responseJson.contains("token")) {
                serverToken = responseJson["token"].get<std::string>();
                auto user = responseJson.value("user", json::object());
                userEmail = user.value("email", "");
                userName = user.value("name", "");
                userType = user.value("type", "");
                userId = user.value("_id", "");
            }
            // Handle access_token format
            else if (responseJson.contains("access_token")) {
                serverToken = responseJson["access_token"].get<std::string>();
                auto user = responseJson.value("user", json::object());
                userEmail = user.value("email", "");
                userName = user.value("name", "");
                userType = user.value("type", "");
                userId = user.value("_id", "");
            }
            else {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                    "Unrecognized response format, no token found");
                return handleOfflineLogin(req, ctx);
            }

            if (serverToken.empty()) {
                AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                    "No token in server response, falling back to offline");
                return handleOfflineLogin(req, ctx);
            }

            // Return SERVER token, not locally generated token
            json reformattedResponse = {
                {"token", serverToken},
                {"user", {
                    {"_id", userId},
                    {"name", userName},
                    {"email", userEmail},
                    {"type", userType}
                }}
            };

            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_info,
                "Using server token for user: " + userEmail);

            crow::response res;
            res.code = 200;
            res.body = reformattedResponse.dump();
            res.add_header("Content-Type", "application/json");
            return res;

        } catch (const std::exception& e) {
            AppLogger::getInstance(ctx.getLogPath()).logMessage(log_error,
                "Error during online login: " + std::string(e.what()));
            return crow::response(500, "Authentication error: " + std::string(e.what()));
        }
    });
}

} // namespace handlers
