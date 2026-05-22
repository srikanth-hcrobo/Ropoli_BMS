/**
 * @file map_handler.h
 * @brief Map download route handlers.
 */

#ifndef MAP_HANDLER_H
#define MAP_HANDLER_H

#include "crow_all.h"

class AppContext;

namespace handlers {

/**
 * @brief Registers map routes with the Crow application.
 * @param app Reference to the Crow application.
 * @param ctx Reference to the application context.
 */
void registerMapRoutes(crow::SimpleApp& app, AppContext& ctx);

} // namespace handlers

#endif // MAP_HANDLER_H
