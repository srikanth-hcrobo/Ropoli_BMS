/**
 * @file auth_handler.h
 * @brief Authentication route handlers.
 */

#ifndef AUTH_HANDLER_H
#define AUTH_HANDLER_H

#include "crow_all.h"

class AppContext;

namespace handlers {

/**
 * @brief Registers authentication routes with the Crow application.
 * @param app Reference to the Crow application.
 * @param ctx Reference to the application context.
 */
void registerAuthRoutes(crow::SimpleApp& app, AppContext& ctx);

/**
 * @brief Verifies a request's authentication token.
 * @param req The HTTP request.
 * @param ctx The application context.
 * @return true if token is valid, false otherwise.
 */
bool verifyToken(const crow::request& req, AppContext& ctx);

} // namespace handlers

#endif // AUTH_HANDLER_H
