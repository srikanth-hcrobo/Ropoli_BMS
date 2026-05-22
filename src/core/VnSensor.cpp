// VnSensor.cpp
// VectorNav VN-200 sensor implementation.
// GPS polling runs continuously. Binary recording is per-save.

#include "VnSensor.hpp"
#include <cmath>
#include <iostream>
#include "vectornav/Interface/Errors.hpp"
#include "vectornav/Interface/Registers.hpp"
#include "vectornav/Interface/Stream.hpp"

namespace bms
{

VnSensor::VnSensor(VnSensorConfig config)
    : config_(std::move(config))
    , name_("VN200@" + config_.port)
    , byteBuffer_(config_.bufferBytes)
{}

VnSensor::~VnSensor()
{
    if (recording_)  stopRecording();
    if (logging_)    stopLogging();
    if (connected_)  disconnect();
}

bool VnSensor::connect()
{
    VN::Error err = sensor_.autoConnect(config_.port);
    if (err != VN::Error::None)
    {
        std::cerr << "[" << name_ << "] Connect error: " << err << "\n";
        return false;
    }

    VN::Registers::System::Model modelReg;
    err = sensor_.readRegister(&modelReg);
    if (err != VN::Error::None)
    {
        std::cerr << "[" << name_ << "] readRegister error: " << err << "\n";
        sensor_.disconnect();
        return false;
    }

    modelNumber_ = modelReg.model;
    connected_   = true;
    std::cout << "[" << name_ << "] Connected | Model: " << modelNumber_
              << " | Baud: " << static_cast<int>(sensor_.connectedBaudRate().value()) << "\n";
    return true;
}

bool VnSensor::startLogging()
{
    if (!connected_)
    {
        std::cerr << "[" << name_ << "] Cannot start logging: not connected.\n";
        return false;
    }

    logging_ = true;
    std::cout << "[" << name_ << "] GPS polling started.\n";
    return true;
}

void VnSensor::poll()
{
    if (!logging_) return;
    auto err = sensor_.getNextAsyncError();
    if (err)
        std::cerr << "[" << name_ << "] Async error: " << err->error << "\n";
    parseLatestPacket();
}

void VnSensor::stopLogging()
{
    if (!logging_) return;
    if (recording_) stopRecording();
    logging_ = false;
    std::cout << "[" << name_ << "] GPS polling stopped.\n";
}

void VnSensor::disconnect()
{
    if (!connected_) return;
    if (recording_) stopRecording();
    sensor_.disconnect();
    connected_ = false;
    std::cout << "[" << name_ << "] Disconnected.\n";
}

std::size_t VnSensor::bytesLogged() const
{
    std::lock_guard<std::mutex> lock(recordMutex_);
    return logger_ ? logger_->numBytesLogged() : 0;
}

bool VnSensor::startRecording(const std::filesystem::path& logPath)
{
    std::lock_guard<std::mutex> lock(recordMutex_);

    if (recording_) {
        std::cerr << "[" << name_ << "] Already recording.\n";
        return false;
    }
    if (!connected_) {
        std::cerr << "[" << name_ << "] Cannot record: not connected.\n";
        return false;
    }

    logger_ = std::make_unique<VN::Logger::SimpleLogger>(byteBuffer_, logPath.string());
    sensor_.registerReceivedByteBuffer(&byteBuffer_);

    if (logger_->start())
    {
        std::cerr << "[" << name_ << "] Failed to open: " << logPath << "\n";
        sensor_.deregisterReceivedByteBuffer();
        logger_.reset();
        return false;
    }

    recording_ = true;
    std::cout << "[" << name_ << "] Recording -> " << logPath << "\n";
    return true;
}

void VnSensor::stopRecording()
{
    std::lock_guard<std::mutex> lock(recordMutex_);

    if (!recording_) return;

    logger_->stop();
    sensor_.deregisterReceivedByteBuffer();

    std::cout << "[" << name_ << "] Recording stopped | Bytes: " << logger_->numBytesLogged() << "\n";

    logger_.reset();
    recording_ = false;
}

bool VnSensor::isRecording() const
{
    std::lock_guard<std::mutex> lock(recordMutex_);
    return recording_;
}

// GPS data parsing (throttled to 200ms).

void VnSensor::parseLatestPacket()
{
    auto now = std::chrono::steady_clock::now();
    if (now - lastParseTime_ < PARSE_INTERVAL) return;
    lastParseTime_ = now;

    VN::Registers::GNSS::GnssSolLla posReg;
    VN::Registers::Attitude::YawPitchRoll attReg;

    std::lock_guard<std::mutex> lock(dataMutex_);

    if (sensor_.readRegister(&posReg) == VN::Error::None) {
        latitude_   = posReg.gnss1Lat;
        longitude_  = posReg.gnss1Lon;
        satellites_ = static_cast<int>(posReg.gnss1NumSats);
        validFix_   = (posReg.gnss1Fix >= VN::Registers::GNSS::GnssSolLla::Gnss1Fix::Fix2D);
        if (validFix_) {
            lastFixTime_ = now;
        }
    }

    if (sensor_.readRegister(&attReg) == VN::Error::None) {
        heading_ = attReg.yaw;
    }

    // Compute pole offset (17ft along heading from GPS antenna to pole tip).
    // Only when we have enough satellites for a reliable heading.
    if (satellites_ > 7 && validFix_ &&
        (std::fabs(latitude_) > 0.001 || std::fabs(longitude_) > 0.001)) {
        double latRad = latitude_ * DEG_TO_RAD_;
        double hdgRad = heading_  * DEG_TO_RAD_;
        poleLatitude_  = latitude_  + (POLE_OFFSET_FEET / EARTH_RADIUS_FEET) * std::cos(hdgRad) * RAD_TO_DEG_;
        poleLongitude_ = longitude_ + (POLE_OFFSET_FEET / (EARTH_RADIUS_FEET * std::cos(latRad))) * std::sin(hdgRad) * RAD_TO_DEG_;

        // Sanity check.
        if (!std::isfinite(poleLatitude_) || !std::isfinite(poleLongitude_) ||
            poleLatitude_ < -90.0 || poleLatitude_ > 90.0 ||
            poleLongitude_ < -180.0 || poleLongitude_ > 180.0) {
            poleLatitude_  = latitude_;
            poleLongitude_ = longitude_;
        }
    } else {
        poleLatitude_  = latitude_;
        poleLongitude_ = longitude_;
    }
}

// ILocationProvider implementation.

double VnSensor::getLatitude()      const { std::lock_guard<std::mutex> l(dataMutex_); return latitude_; }
double VnSensor::getLongitude()     const { std::lock_guard<std::mutex> l(dataMutex_); return longitude_; }
double VnSensor::getHeading()       const { std::lock_guard<std::mutex> l(dataMutex_); return heading_; }
int    VnSensor::getSatellites()    const { std::lock_guard<std::mutex> l(dataMutex_); return satellites_; }
bool   VnSensor::hasValidFix()      const { std::lock_guard<std::mutex> l(dataMutex_); return validFix_; }
double VnSensor::getPoleLatitude()  const { std::lock_guard<std::mutex> l(dataMutex_); return poleLatitude_; }
double VnSensor::getPoleLongitude() const { std::lock_guard<std::mutex> l(dataMutex_); return poleLongitude_; }

std::chrono::steady_clock::time_point VnSensor::getFixTimestamp() const
{
    std::lock_guard<std::mutex> l(dataMutex_);
    return lastFixTime_;
}

} // namespace bms