/**
 * @file tiledownloader.cpp
 * @brief Implementation of the tile downloader functionality.
 */

 #include "tiledownloader.h"
 #include <filesystem>
 #include <iostream>
 #include <fstream>
 #include <cmath>
 #include <thread>
 #include <algorithm>
 #include <chrono>
 #include "logger.h"
 
 // cURL option constants
 constexpr long REQUEST_TIMEOUT_SECONDS     = 30L;
 constexpr long CONNECTION_TIMEOUT_SECONDS  = 10L;
 constexpr long ENABLE_NOSIGNAL             = 1L;
 constexpr long ENABLE_FOLLOWLOCATION       = 1L;
 constexpr long MAX_REDIRECTS               = 3L;
 
 static std::string getLogPath() {
    static std::string logPath;
    if (logPath.empty()) {
        logPath = "/mnt/data/ropoli/BMS_files";
    }
    return logPath;
} 
 namespace fs = std::filesystem;
 
 // Callback function for CURL to write data to a file
 static size_t writeToFile(void* ptr, size_t size, size_t nmemb, FILE* stream) {
     size_t written = fwrite(ptr, size, nmemb, stream);
     return written;
 }
 
 TileDownloader::TileDownloader(const std::string& mapboxToken, const std::string& basePath)
     : mapboxToken(mapboxToken), basePath(basePath), cancelled(false) {
     // Initialize cURL globally
     curl_global_init(CURL_GLOBAL_ALL);
 }
 
 TileDownloader::~TileDownloader() {
     // Clean up cURL
     curl_global_cleanup();
 }
 
 void TileDownloader::latLonToTile(double lat, double lon, int zoom, int& x, int& y) {
    // Ensure coordinates are within valid ranges
    lat = std::max(-85.05112878, std::min(85.05112878, lat));
    lon = std::max(-180.0, std::min(180.0, lon));
    
    double n = pow(2.0, zoom);
    
    // Convert longitude to tile X
    x = static_cast<int>(floor((lon + 180.0) / 360.0 * n));
    
    // Convert latitude to tile Y using Web Mercator projection
    double latRad = lat * M_PI / 180.0;
    double mercatorY = log(tan(latRad) + 1.0 / cos(latRad));
    y = static_cast<int>(floor((1.0 - mercatorY / M_PI) / 2.0 * n));
    
    // Coordinates are within valid bounds
    int maxTile = static_cast<int>(n) - 1;
    x = std::max(0, std::min(maxTile, x));
    y = std::max(0, std::min(maxTile, y));
 }
 
 bool TileDownloader::downloadTile(const std::string& url, const std::string& outputPath) {
    if (this->cancelled) {
        return false;
    }
    
    // Create parent directories if they don't exist
    fs::path path(outputPath);
    fs::create_directories(path.parent_path());
    
    // Check if tile already exists and is valid
    if (fs::exists(outputPath)) {
        std::uintmax_t fileSize = fs::file_size(outputPath);
        if (fileSize > 0 && fileSize < 5 * 1024 * 1024) { // Valid size range
            return true; // Skip download if already exists
        }
        // Remove invalid file
        fs::remove(outputPath);
    }
    
    // Initialize cURL
    CURL* curl = curl_easy_init();
    if (!curl) {
        AppLogger::getInstance(getLogPath()).logMessage(log_error, 
            "Failed to initialize cURL");
        return false;
    }
    
    // Set cURL options
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeToFile);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, REQUEST_TIMEOUT_SECONDS);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, CONNECTION_TIMEOUT_SECONDS);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, ENABLE_NOSIGNAL);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, ENABLE_FOLLOWLOCATION);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, MAX_REDIRECTS);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "RopoliOfflineMapDownloader/1.0");
    
    int maxRetries = 3;
    int retryCount = 0;
    CURLcode res = CURLE_FAILED_INIT;
    bool success = false;
    long lastHttpCode = 0;
    
    while (retryCount < maxRetries && !this->cancelled) {
        // Open the file for writing (truncates if exists)
        FILE* file = fopen(outputPath.c_str(), "wb");
        if (!file) {
            AppLogger::getInstance(getLogPath()).logMessage(log_error, 
                "Failed to open file for writing: " + outputPath);
            curl_easy_cleanup(curl);
            return false;
        }
        
        // Set the file as the write target
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, file);
        
        // Perform the request
        res = curl_easy_perform(curl);
        
        // Close the file after each attempt
        fclose(file);
        
        if (res == CURLE_OK) {
            // Check HTTP response code
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &lastHttpCode);
            
            if (lastHttpCode == 200) {
                success = true;
                break; // Success
            } else if (lastHttpCode == 404) {
                // Tile doesn't exist on server
                AppLogger::getInstance(getLogPath()).logMessage(log_warning, 
                    "Tile not found (404): " + url);
                break;
            } else if (lastHttpCode == 401 || lastHttpCode == 403) {
                // Authentication/Authorization error - log only once
                if (retryCount == 0) {
                    AppLogger::getInstance(getLogPath()).logMessage(log_error, 
                        "Authentication failed (HTTP " + std::to_string(lastHttpCode) + 
                        ") for tile. Check Mapbox token. URL: " + url);
                }
                break; // Don't retry auth errors
            } else {
                // Other HTTP error
                AppLogger::getInstance(getLogPath()).logMessage(log_warning, 
                    "HTTP " + std::to_string(lastHttpCode) + " for tile: " + url);
            }
        } else {
            // cURL error
            AppLogger::getInstance(getLogPath()).logMessage(log_warning, 
                "cURL error: " + std::string(curl_easy_strerror(res)) + " for tile: " + url);
        }
        
        retryCount++;
        if (retryCount < maxRetries && !this->cancelled && 
            lastHttpCode != 401 && lastHttpCode != 403 && lastHttpCode != 404) {
            // Remove the potentially corrupted file before retry
            fs::remove(outputPath);
            
            // Wait before retry with exponential backoff
            std::this_thread::sleep_for(std::chrono::milliseconds(500 * retryCount));
        }
    }
    
    // Clean up
    curl_easy_cleanup(curl);
    
    // Validate the downloaded file
    if (success && res == CURLE_OK) {
        if (fs::exists(outputPath)) {
            std::uintmax_t fileSize = fs::file_size(outputPath);
            if (fileSize > 0 && fileSize < 5 * 1024 * 1024) {
                return true; // Success
            }
        }
    }
    
    // Delete invalid file
    if (fs::exists(outputPath)) {
        fs::remove(outputPath);
    }
    
    if (!this->cancelled && !success) {
        // Better error message
        std::string errorMsg = "Failed to download tile after " + std::to_string(retryCount) + " attempts";
        if (res == CURLE_OK && lastHttpCode != 200) {
            errorMsg += " (HTTP " + std::to_string(lastHttpCode) + ")";
        } else if (res != CURLE_OK) {
            errorMsg += ": " + std::string(curl_easy_strerror(res));
        }
        AppLogger::getInstance(getLogPath()).logMessage(log_error, errorMsg);
    }
    
    return false;
 }
 
 int TileDownloader::estimateTileCount(const json& bounds, int minZoom, int maxZoom) {
     double minLon = bounds[0][0].get<double>();
     double minLat = bounds[0][1].get<double>();
     double maxLon = bounds[1][0].get<double>();
     double maxLat = bounds[1][1].get<double>();
     
     int totalTiles = 0;
     
     for (int zoom = minZoom; zoom <= maxZoom; zoom++) {
         int minX, minY, maxX, maxY;
         
         // Convert bounds to tile coordinates
         TileDownloader::latLonToTile(minLat, minLon, zoom, minX, minY);
         TileDownloader::latLonToTile(maxLat, maxLon, zoom, maxX, maxY);
         
         // Swap if needed (because Y coordinate increases from top to bottom)
         if (minY > maxY) std::swap(minY, maxY);
         
         // Calculate the number of tiles at this zoom level
         int tilesX = maxX - minX + 1;
         int tilesY = maxY - minY + 1;
         totalTiles += tilesX * tilesY;
     }
     
     return totalTiles;
 }
 
 void TileDownloader::cancelDownload() {
     this->cancelled = true;
 }
 
 bool TileDownloader::downloadTiles(
     const std::string& mapId,
     const std::string& style,
     const json& bounds,
     int minZoom,
     int maxZoom,
     std::function<void(int, int, float)> progressCallback
 ) {
     // Reset the cancelled flag
     this->cancelled = false;

     if (this->mapboxToken.empty()) {
        AppLogger::getInstance(getLogPath()).logMessage(
            log_error,
            "Mapbox token is empty. Aborting tile download."
        );
        return false;
     }
     
     // Extract bounds with a buffer
     const double BUFFER_DEGREES = 0.001; // ~111 meters at equator
     double minLon = bounds[0][0].get<double>() - BUFFER_DEGREES;
     double minLat = bounds[0][1].get<double>() - BUFFER_DEGREES;
     double maxLon = bounds[1][0].get<double>() + BUFFER_DEGREES;
     double maxLat = bounds[1][1].get<double>() + BUFFER_DEGREES;
    
     // Ensure bounds are within valid ranges
     minLon = std::max(-180.0, minLon);
     maxLon = std::min(180.0, maxLon);
     minLat = std::max(-85.05112878, minLat);
     maxLat = std::min(85.05112878, maxLat);
     
     // Create the base directory for this map if it doesn't exist
     fs::path mapDir = fs::path(this->basePath) / mapId;
     fs::create_directories(mapDir);
     
     // Estimate the total number of tiles
     int totalTiles = estimateTileCount(bounds, minZoom, maxZoom);
     int downloadedTiles = 0;
     
     // Log the start of the download
     AppLogger::getInstance(getLogPath()).logMessage(log_info, 
         "Starting to download " + std::to_string(totalTiles) + " tiles for map " + mapId);
     
     // For each zoom level
     for (int zoom = minZoom; zoom <= maxZoom && !this->cancelled; zoom++) {
         int minX, minY, maxX, maxY;
         
         // Convert bounds to tile coordinates
         latLonToTile(minLat, minLon, zoom, minX, minY);
         latLonToTile(maxLat, maxLon, zoom, maxX, maxY);
         
         // Swap if needed (because Y coordinate increases from top to bottom)
         if (minY > maxY) std::swap(minY, maxY);
         
         // For each tile
         for (int x = minX; x <= maxX && !this->cancelled; x++) {
             for (int y = minY; y <= maxY && !this->cancelled; y++) {
                 // Construct the tile URL
                 std::string tileUrl;
                 if (style == "satellite-v9") {
                    tileUrl = "https://api.mapbox.com/v4/mapbox.satellite/" + 
                            std::to_string(zoom) + "/" + std::to_string(x) + "/" + 
                            std::to_string(y) + ".png?access_token=" + this->mapboxToken;
                 } else {
                    tileUrl = "https://api.mapbox.com/styles/v1/mapbox/" + style + 
                            "/tiles/256/" + std::to_string(zoom) + "/" + 
                            std::to_string(x) + "/" + std::to_string(y) + 
                            "@2x?access_token=" + this->mapboxToken;
                 }
                 
                 // Construct the output path
                 std::string outputPath = (mapDir / std::to_string(zoom) / 
                                          std::to_string(x) / 
                                          (std::to_string(y) + ".png")).string();
                 
                 // Download the tile
                 bool success = downloadTile(tileUrl, outputPath);
                 
                 // Update progress
                 downloadedTiles++;
                 float progress = static_cast<float>(downloadedTiles) / totalTiles;
                 
                 // Report progress via callback
                 progressCallback(downloadedTiles, totalTiles, progress * 100.0f);
                 
                 // Log progress every 10 tiles to avoid excessive logging
                 if (downloadedTiles % 10 == 0 || downloadedTiles == totalTiles) {
                     AppLogger::getInstance(getLogPath()).logMessage(log_info, 
                         "Downloaded " + std::to_string(downloadedTiles) + "/" + 
                         std::to_string(totalTiles) + " tiles (" + 
                         std::to_string(static_cast<int>(progress * 100)) + "%)");
                 }
                 
                 // Add a small delay to avoid overwhelming the server
                 std::this_thread::sleep_for(std::chrono::milliseconds(20));
             }
         }
     }
     
     // Check if the download was cancelled
     if (this->cancelled) {
         AppLogger::getInstance(getLogPath()).logMessage(log_warning, 
             "Tile download cancelled for map " + mapId);
         return false;
     }
     
     // Log the completion
     AppLogger::getInstance(getLogPath()).logMessage(log_info, 
         "Completed downloading " + std::to_string(downloadedTiles) + " tiles for map " + mapId);
     
     return true;
 }
