/**
 * @file static_handler.h
 * @brief Static file serving route handlers.
 */

#ifndef STATIC_HANDLER_H
#define STATIC_HANDLER_H

#include "crow_all.h"

class AppContext;

namespace handlers {

/**
 * @brief Registers static file routes with the Crow application.
 * @param app Reference to the Crow application.
 * @param ctx Reference to the application context.
 */
void registerStaticRoutes(crow::SimpleApp& app, AppContext& ctx);

/**
 * @brief Registers the catch-all redirect route.
 * 
 * This MUST be called after all other routes are registered.
 * The catch-all redirects unknown paths to /login.
 * 
 * @param app Reference to the Crow application.
 */
void registerCatchAllRoute(crow::SimpleApp& app);

/**
 * @brief Gets MIME type for a file based on extension.
 * @param path The file path.
 * @return The MIME type string.
 */
std::string getMimeType(const std::string& path);

} // namespace handlers

#endif // STATIC_HANDLER_H