/**
 * @file gps_handler.h
 * @brief GPS route handlers.
 */

#ifndef GPS_HANDLER_H
#define GPS_HANDLER_H

#include "crow_all.h"

class AppContext;

namespace handlers {

/**
 * @brief Registers GPS routes with the Crow application.
 * @param app Reference to the Crow application.
 * @param ctx Reference to the application context.
 */
void registerGpsRoutes(crow::SimpleApp& app, AppContext& ctx);

} // namespace handlers

#endif // GPS_HANDLER_H
