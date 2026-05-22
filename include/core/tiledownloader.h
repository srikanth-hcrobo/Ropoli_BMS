/**
 * @file tiledownloader.h
 * @brief Header file for the tile downloader functionality.
 */

 #ifndef TILE_DOWNLOADER_H
 #define TILE_DOWNLOADER_H
 
 #include <string>
 #include <vector>
 #include <cmath>
 #include <thread>
 #include <mutex>
 #include <atomic>
 #include <curl/curl.h>
 #include <nlohmann/json.hpp>
 
 using json = nlohmann::json;
 
 /**
  * @class TileDownloader
  * @brief Class for downloading map tiles for offline use.
  */
 class TileDownloader {
 public:
     /**
      * @brief Constructor for TileDownloader.
      * @param mapboxToken The Mapbox API token.
      * @param basePath The base path for storing offline maps.
      */
     TileDownloader(const std::string& mapboxToken, const std::string& basePath);
     
     /**
      * @brief Destructor for TileDownloader.
      */
     ~TileDownloader();
     
     /**
      * @brief Download map tiles for a region.
      * @param mapId The ID of the map.
      * @param style The map style (e.g., streets-v11, satellite-v9).
      * @param bounds The bounds of the region [[minLon, minLat], [maxLon, maxLat]].
      * @param minZoom The minimum zoom level.
      * @param maxZoom The maximum zoom level.
      * @param progressCallback A callback function to report download progress.
      * @return True if the download was successful, false otherwise.
      */
     bool downloadTiles(
         const std::string& mapId,
         const std::string& style,
         const json& bounds,
         int minZoom,
         int maxZoom,
         std::function<void(int, int, float)> progressCallback
     );
     
     /**
      * @brief Cancel the current download.
      */
     void cancelDownload();
     
     /**
      * @brief Get the estimated number of tiles for a region.
      * @param bounds The bounds of the region [[minLon, minLat], [maxLon, maxLat]].
      * @param minZoom The minimum zoom level.
      * @param maxZoom The maximum zoom level.
      * @return The estimated number of tiles.
      */
     static int estimateTileCount(const json& bounds, int minZoom, int maxZoom);
     
 private:
     /**
      * @brief Convert latitude/longitude to tile coordinates.
      * @param lat The latitude.
      * @param lon The longitude.
      * @param zoom The zoom level.
      * @param x The output x tile coordinate.
      * @param y The output y tile coordinate.
      */
     static void latLonToTile(double lat, double lon, int zoom, int& x, int& y);
     
     /**
      * @brief Download a single tile.
      * @param url The URL of the tile.
      * @param outputPath The path to save the tile.
      * @return True if the download was successful, false otherwise.
      */
     bool downloadTile(const std::string& url, const std::string& outputPath);
     
     std::string mapboxToken;
     std::string basePath;
     std::atomic<bool> cancelled;
     std::mutex downloadMutex;
 };
 
 #endif // TILE_DOWNLOADER_H