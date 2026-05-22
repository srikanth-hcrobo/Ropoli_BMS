// SensorManager.hpp
// Coordinates startup, polling, and shutdown of all sensors.

#pragma once

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

#include "ISensor.hpp"
#include "ILocationProvider.hpp"
#include "CameraSensor.hpp"
#include "LidarSensor.hpp"
#include "VnSensor.hpp"

namespace bms
{

// Manages the lifecycle of all registered sensors.
// Camera runs on the main thread (or is polled externally in headless mode).
// All other sensors run on a background worker thread.
class SensorManager
{
public:
    SensorManager() = default;

    void setCameraSensor(std::unique_ptr<CameraSensor> sensor);
    void setLidarSensor(std::unique_ptr<LidarSensor> sensor);
    void setVnSensor(std::unique_ptr<VnSensor> sensor);
    void addSensor(std::unique_ptr<ISensor> sensor);

    // Typed accessors for handlers via AppContext.
    CameraSensor*       getCamera();
    LidarSensor*        getLidar();
    VnSensor*           getVn();
    ILocationProvider*  getLocationProvider();

    // Connects all sensors and starts them without entering the poll loop.
    // Background poll thread is joinable (joined in stopAll).
    void connect();

    // Stops all sensors and joins the background thread.
    void stopAll();

    // Standalone mode: connects, polls for duration, then stops everything.
    int run(std::chrono::seconds duration);

    void requestStop();

private:
    void runBackgroundSensors();

    std::unique_ptr<CameraSensor>         camera_;
    std::unique_ptr<LidarSensor>          lidar_;
    std::unique_ptr<VnSensor>             vn_;
    std::vector<std::unique_ptr<ISensor>> extraSensors_;
    std::atomic<bool>                     running_{false};
    std::thread                           bgPollThread_;
};

} // namespace bms