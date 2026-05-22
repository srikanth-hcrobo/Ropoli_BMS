// ILocationProvider.hpp
// Abstract interface for any sensor that provides GPS/GNSS positioning data.

#pragma once

#include <chrono>

namespace bms {

class ILocationProvider {
public:
    virtual ~ILocationProvider() = default;

    virtual double getLatitude()   const = 0;
    virtual double getLongitude()  const = 0;
    virtual double getHeading()    const = 0;
    virtual int    getSatellites() const = 0;
    virtual bool   hasValidFix()   const = 0;

    virtual double getPoleLatitude()  const = 0;
    virtual double getPoleLongitude() const = 0;

    virtual std::chrono::steady_clock::time_point getFixTimestamp() const = 0;
};

} // namespace bms