/**
 * @file maintenance_handler.h
 * @brief Maintenance route handlers.
 */

#ifndef MAINTENANCE_HANDLER_H
#define MAINTENANCE_HANDLER_H

#include "crow_all.h"

class AppContext;

namespace handlers {

/**
 * @brief Registers maintenance routes with the Crow application.
 * @param app Reference to the Crow application.
 * @param ctx Reference to the application context.
 */
void registerMaintenanceRoutes(crow::SimpleApp& app, AppContext& ctx);

} // namespace handlers

#endif // MAINTENANCE_HANDLER_H
