/**
 * @file marker_handler.h
 * @brief Marker management route handlers.
 */

#ifndef MARKER_HANDLER_H
#define MARKER_HANDLER_H

#include "crow_all.h"
#include <nlohmann/json.hpp>

class AppContext;

namespace handlers {

/**
 * @brief Registers marker routes with the Crow application.
 * @param app Reference to the Crow application.
 * @param ctx Reference to the application context.
 */
void registerMarkerRoutes(crow::SimpleApp& app, AppContext& ctx);

/**
 * @brief Captures camera and LiDAR data for a marker.
 * @param fileName Timestamp-based filename.
 * @param folderName Project folder name.
 * @param ctx Application context.
 * @return Response indicating success or failure.
 */
crow::response captureMarkerData(const std::string& fileName,
                                  const std::string& folderName,
                                  AppContext& ctx);

/**
 * @brief Uploads marker files to S3 in background.
 * @param imagePath Path to image file.
 * @param pcdPath Path to point cloud file.
 * @param folderName Project folder.
 * @param fileName Base filename.
 * @param ctx Application context.
 */
void uploadMarkerToS3Background(const std::string& imagePath,
                                 const std::string& pcdPath,
                                 const std::string& folderName,
                                 const std::string& fileName,
                                 AppContext& ctx);

/**
 * @brief Gets fallback palette from local storage.
 * @param paletteUid Palette UID.
 * @param ctx Application context.
 * @return Response with palette data.
 */
crow::response getFallbackPalette(const std::string& paletteUid, AppContext& ctx);

/**
 * @brief Updates local JSON file with marker data.
 * @param folderName Project folder name.
 * @param fileName Marker filename.
 * @param ctx Application context.
 */
void updateJsonFile(const std::string& folderName,
                    const std::string& fileName,
                    AppContext& ctx);

} // namespace handlers

#endif // MARKER_HANDLER_H
