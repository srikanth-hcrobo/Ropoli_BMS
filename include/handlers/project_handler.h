/**
 * @file project_handler.h
 * @brief Project management route handlers.
 */

#ifndef PROJECT_HANDLER_H
#define PROJECT_HANDLER_H

#include "crow_all.h"
#include <nlohmann/json.hpp>

class AppContext;

namespace handlers {

/**
 * @brief Registers project routes with the Crow application.
 * @param app Reference to the Crow application.
 * @param ctx Reference to the application context.
 */
void registerProjectRoutes(crow::SimpleApp& app, AppContext& ctx);

/**
 * @brief Handles offline projects list request.
 * @param ctx Application context.
 * @return Response with local projects.
 */
crow::response handleOfflineProjectsList(AppContext& ctx);

/**
 * @brief Handles online projects list request.
 * @param token Authentication token.
 * @param ctx Application context.
 * @return Response with server projects.
 */
crow::response handleOnlineProjectsList(const std::string& token, AppContext& ctx);

/**
 * @brief Creates a new project.
 * @param projectName Project name.
 * @param projectType Project type.
 * @param boundary Project boundary.
 * @param ctx Application context.
 * @return Response with created project.
 */
crow::response createProject(const std::string& projectName,
                             const std::string& projectType,
                             const nlohmann::json& boundary,
                             AppContext& ctx);

} // namespace handlers

#endif // PROJECT_HANDLER_H
