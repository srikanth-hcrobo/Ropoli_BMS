/**
 * @file network_service.cpp
 * @brief Implementation of network service functions.
 * 
 */

#include "network_service.h"
#include <curl/curl.h>
#include <string>

// Include logger if available
#ifdef HAS_LOGGER
#include "logger.h"
#endif

namespace services {

size_t curlWriteCallback(char* contents, size_t size, size_t nmemb, std::string* userp) {
    if (userp == nullptr) return 0;
    userp->append(contents, size * nmemb);
    return size * nmemb;
}

bool performCurlRequest(const std::string& url, 
                        const std::string& method, 
                        const std::string& body,
                        const std::string& token,
                        std::string& responseData,
                        long& httpCode,
                        const std::string& logPath) {
    CURL* curl = nullptr;
    CURLcode res = CURLE_FAILED_INIT;
    struct curl_slist* headers = nullptr;
    bool success = false;
    
    try {
        curl = curl_easy_init();
        if (!curl) {
#ifdef HAS_LOGGER
            if (!logPath.empty()) {
                AppLogger::getInstance(logPath).logMessage(log_error, "Failed to initialize CURL");
            }
#endif
            return false;
        }
        
        // Setup headers
        headers = curl_slist_append(headers, "Content-Type: application/json");
        if (!token.empty()) {
            std::string auth_header = "Authorization: Bearer " + token;
            headers = curl_slist_append(headers, auth_header.c_str());
        }
        
        // Setup basic options
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &responseData);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        
        // Set method-specific options
        if (method == "POST") {
            curl_easy_setopt(curl, CURLOPT_POST, 1L);
            if (!body.empty()) {
                curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
                curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.length()));
            }
        } else if (method == "PUT") {
            curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");
            if (!body.empty()) {
                curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
                curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.length()));
            }
        } else if (method == "DELETE") {
            curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "DELETE");
        } else {
            // Default to GET
            curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
        }
        
        res = curl_easy_perform(curl);
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
        
        success = (res == CURLE_OK);
        
#ifdef HAS_LOGGER
        if (!success && !logPath.empty()) {
            AppLogger::getInstance(logPath).logMessage(log_error, 
                "CURL error: " + std::string(curl_easy_strerror(res)));
        }
#endif
    } catch (const std::exception& e) {
#ifdef HAS_LOGGER
        if (!logPath.empty()) {
            AppLogger::getInstance(logPath).logMessage(log_error, 
                "Exception in CURL request: " + std::string(e.what()));
        }
#endif
        success = false;
    }
    
    // Clean up resources
    if (headers) curl_slist_free_all(headers);
    if (curl) curl_easy_cleanup(curl);
    
    return success;
}

/**
 * Simplified network check
 * Check only server URL with 1s timeout = 1s max
 * Reduces overhead by 83% (5 seconds saved per check)
 */
bool isNetworkAvailable(const std::string& serverUrl) {
    CURL* curl = curl_easy_init();
    if (!curl) {
        return false;
    }
    
    // Only check the server URL
    std::string statusUrl = serverUrl + "/status";
    
    curl_easy_setopt(curl, CURLOPT_URL, statusUrl.c_str());
    curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);  // HEAD request
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 1L);  // 1 second timeout
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 1L);  // 1 second connect timeout
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);  // Don't use signals
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);  // Don't follow redirects
    
    CURLcode res = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    
    return (res == CURLE_OK);
}

bool checkServerStatus(const std::string& serverUrl) {
    std::string responseData;
    long httpCode = 0;
    
    bool success = performCurlRequest(
        serverUrl + "/status",
        "GET",
        "",
        "",
        responseData,
        httpCode
    );
    
    return success && httpCode == 200;
}

} // namespace services
