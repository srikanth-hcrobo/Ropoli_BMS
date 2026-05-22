/**
 * @file gps_handler.cpp
 * @brief Implementation of GPS route handlers.
 */

#include "gps_handler.h"
#include "auth_handler.h"
#include "app_context.h"
#include "ILocationProvider.hpp"
#include <nlohmann/json.hpp>

using json = nlohmann::json;

namespace handlers {

void registerGpsRoutes(crow::SimpleApp& app, AppContext& ctx) {
    
    CROW_ROUTE(app, "/gps-stats")
    .methods("GET"_method)
    ([&ctx](const crow::request& req) {
        if (!verifyToken(req, ctx)) {
            return crow::response(401, "Unauthorized");
        }
        
        bms::ILocationProvider* loc = ctx.getLocationProvider();
        int satellites = loc ? loc->getSatellites() : 0;
        bool useOffset = satellites > 7;
        
        json response = {
            {"satellites", satellites},
            {"latitude", loc ? (useOffset ? loc->getPoleLatitude() : loc->getLatitude()) : 0.0},
            {"longitude", loc ? (useOffset ? loc->getPoleLongitude() : loc->getLongitude()) : 0.0},
            {"raw_latitude", loc ? loc->getLatitude() : 0.0},
            {"raw_longitude", loc ? loc->getLongitude() : 0.0},
            {"heading", loc ? loc->getHeading() : 0.0},
            {"quality", useOffset ? "good" : "poor"},
            {"using_offset", useOffset}
        };
        
        return crow::response(response.dump());
    });
}

} // namespace handlers