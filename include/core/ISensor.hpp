// ISensor.hpp
// Abstract sensor interface used by SensorManager.

#pragma once

#include <chrono>
#include <filesystem>
#include <string>

namespace bms
{

// Base interface that all sensors must implement.
// SensorManager interacts with sensors only through this interface.
class ISensor
{
public:
    virtual ~ISensor() = default;

    virtual const std::string& name() const = 0;
    virtual bool connect() = 0;
    virtual bool startLogging() = 0;
    virtual void poll() = 0;
    virtual void stopLogging() = 0;
    virtual void disconnect() = 0;
    virtual std::size_t bytesLogged() const = 0;
    virtual bool isConnected() const = 0;
    virtual bool isLogging()   const = 0;
};

} // namespace bms
