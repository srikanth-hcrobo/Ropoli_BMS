/**
 * @file network_service.h
 * @brief Network service for HTTP requests and connectivity checking.
 */

#ifndef NETWORK_SERVICE_H
#define NETWORK_SERVICE_H

#include <string>
#include <functional>

namespace services {

/**
 * @brief CURL write callback function type.
 */
using CurlWriteCallback = size_t(*)(char*, size_t, size_t, std::string*);

/**
 * @brief Default CURL write callback that appends data to a string.
 */
size_t curlWriteCallback(char* contents, size_t size, size_t nmemb, std::string* userp);

/**
 * @brief Performs an HTTP request using CURL.
 * 
 * @param url The URL to request.
 * @param method HTTP method ("GET", "POST", "PUT", "DELETE").
 * @param body Request body (for POST/PUT).
 * @param token Bearer token for authorization (empty for no auth).
 * @param responseData Output parameter for response body.
 * @param httpCode Output parameter for HTTP status code.
 * @param logPath Path for logging (optional).
 * @return true if request succeeded, false otherwise.
 */
bool performCurlRequest(const std::string& url, 
                        const std::string& method, 
                        const std::string& body,
                        const std::string& token,
                        std::string& responseData,
                        long& httpCode,
                        const std::string& logPath = "");

/**
 * @brief Checks if network is available by testing multiple endpoints.
 * 
 * @param serverUrl The primary server URL to check.
 * @return true if any network endpoint is reachable, false otherwise.
 */
bool isNetworkAvailable(const std::string& serverUrl);

/**
 * @brief Checks server health status.
 * 
 * @param serverUrl The server URL to check.
 * @return true if server responds with OK status, false otherwise.
 */
bool checkServerStatus(const std::string& serverUrl);

} // namespace services

#endif // NETWORK_SERVICE_H
