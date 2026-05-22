// SensorManager.cpp
// Coordinates sensor lifecycle: connect, poll, stop, disconnect.

#include "SensorManager.hpp"

#include <iostream>
#include <thread>

namespace bms
{

void SensorManager::setCameraSensor(std::unique_ptr<CameraSensor> sensor)
{
    camera_ = std::move(sensor);
}

void SensorManager::setLidarSensor(std::unique_ptr<LidarSensor> sensor)
{
    lidar_ = std::move(sensor);
}

void SensorManager::setVnSensor(std::unique_ptr<VnSensor> sensor)
{
    vn_ = std::move(sensor);
}

void SensorManager::addSensor(std::unique_ptr<ISensor> sensor)
{
    extraSensors_.push_back(std::move(sensor));
}

// Typed accessors.

CameraSensor* SensorManager::getCamera()
{
    return camera_.get();
}

LidarSensor* SensorManager::getLidar()
{
    return lidar_.get();
}

VnSensor* SensorManager::getVn()
{
    return vn_.get();
}

ILocationProvider* SensorManager::getLocationProvider()
{
    return vn_.get();
}

void SensorManager::requestStop()
{
    running_ = false;
}

// Headless mode: connect all sensors, start background polling.

void SensorManager::connect()
{
    if (camera_) {
        if (camera_->connect()) camera_->startLogging();
    }
    if (vn_) {
        if (vn_->connect()) vn_->startLogging();
    }
    if (lidar_) {
        if (lidar_->connect()) lidar_->startLogging();
    }
    for (auto& s : extraSensors_) {
        if (s->connect()) s->startLogging();
    }

    running_ = true;
    bgPollThread_ = std::thread(&SensorManager::runBackgroundSensors, this);
}

void SensorManager::stopAll()
{
    running_ = false;

    // Join background thread before touching sensors.
    if (bgPollThread_.joinable()) bgPollThread_.join();

    if (camera_) {
        camera_->stopLogging();
        camera_->disconnect();
    }
    if (lidar_) {
        lidar_->stopLogging();
        lidar_->disconnect();
    }
    if (vn_) {
        vn_->stopLogging();
        vn_->disconnect();
    }
    for (auto& s : extraSensors_) {
        s->stopLogging();
        s->disconnect();
    }
}

// Background thread polls non-camera sensors.

void SensorManager::runBackgroundSensors()
{
    while (running_) {
        if (camera_ && camera_->isLogging()) camera_->poll();
        if (lidar_  && lidar_->isLogging())  lidar_->poll();
        if (vn_     && vn_->isLogging())     vn_->poll();

        for (auto& s : extraSensors_)
            if (s->isLogging()) s->poll();

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

// Standalone mode (BMS_Logger app).

int SensorManager::run(std::chrono::seconds duration)
{
    if (!camera_ && !lidar_ && !vn_ && extraSensors_.empty()) {
        std::cerr << "[SensorManager] No sensors configured.\n";
        return -1;
    }

    int failures = 0;

    if (camera_) { if (!camera_->connect()) ++failures; }
    if (lidar_)  { if (!lidar_->connect())  ++failures; }
    if (vn_)     { if (!vn_->connect())     ++failures; }
    for (auto& s : extraSensors_)
        if (!s->connect()) ++failures;

    if (camera_ && camera_->isConnected()) camera_->startLogging();
    if (lidar_  && lidar_->isConnected())  lidar_->startLogging();
    if (vn_     && vn_->isConnected())     vn_->startLogging();
    for (auto& s : extraSensors_)
        if (s->isConnected()) s->startLogging();

    running_ = true;
    auto deadline = std::chrono::steady_clock::now() + duration;

    std::thread worker;
    if (lidar_ || vn_ || !extraSensors_.empty()) {
        worker = std::thread(&SensorManager::runBackgroundSensors, this);
    }

    std::cout << "[SensorManager] Running for " << duration.count()
              << "s... Press 'q' to quit.\n";
    while (running_ && std::chrono::steady_clock::now() < deadline) {
        if (camera_ && camera_->isLogging()) {
            camera_->poll();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    running_ = false;

    if (worker.joinable()) worker.join();

    if (camera_) { camera_->stopLogging(); camera_->disconnect(); }
    if (lidar_)  { lidar_->stopLogging();  lidar_->disconnect();  }
    if (vn_)     { vn_->stopLogging();     vn_->disconnect();     }
    for (auto& s : extraSensors_) {
        s->stopLogging(); s->disconnect();
    }

    std::size_t total = (camera_ ? 1 : 0) + (lidar_ ? 1 : 0) + (vn_ ? 1 : 0) + extraSensors_.size();
    std::size_t logged = 0;
    if (camera_ && camera_->bytesLogged() > 0) ++logged;
    if (lidar_  && lidar_->bytesLogged()  > 0) ++logged;
    if (vn_     && vn_->bytesLogged()     > 0) ++logged;
    for (const auto& s : extraSensors_)
        if (s->bytesLogged() > 0) ++logged;

    std::cout << "[SensorManager] Done. " << logged << "/" << total
              << " sensor(s) logged data.\n";
    return failures;
}

} // namespace bms