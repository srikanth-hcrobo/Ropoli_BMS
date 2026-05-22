/**
 * @file misc_handler.h
 * @brief Miscellaneous route handlers (status, config, etc).
 */

#ifndef MISC_HANDLER_H
#define MISC_HANDLER_H

#include "crow_all.h"

class AppContext;

namespace handlers {

/**
 * @brief Registers miscellaneous routes with the Crow application.
 * @param app Reference to the Crow application.
 * @param ctx Reference to the application context.
 */
void registerMiscRoutes(crow::SimpleApp& app, AppContext& ctx);

} // namespace handlers

#endif // MISC_HANDLER_H
