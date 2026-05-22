// VnSensor.hpp
// VectorNav VN-200 IMU/GNSS sensor wrapper.
// GPS polling is always on. Binary recording is on-demand per save.

#pragma once

#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>

#include "ISensor.hpp"
#include "ILocationProvider.hpp"
#include "vectornav/Interface/Sensor.hpp"
#include "vectornav/SimpleLogger.hpp"
#include "vectornav/TemplateLibrary/ByteBuffer.hpp"
#include "vectornav/Interface/Stream.hpp"

namespace bms
{

// Configuration for a VectorNav sensor.
struct VnSensorConfig
{
    std::string           port;
    std::size_t           bufferBytes  = 1024 * 8;
};

// Manages a VectorNav VN-200 sensor.
// Provides always-on GPS data via ILocationProvider.
// Binary recording to file is started/stopped separately per save.
class VnSensor final : public ISensor, public ILocationProvider
{
public:
    explicit VnSensor(VnSensorConfig config);
    ~VnSensor() override;

    VnSensor(const VnSensor&)            = delete;
    VnSensor& operator=(const VnSensor&) = delete;

    // ISensor interface
    const std::string& name()        const override { return name_; }
    bool               isConnected() const override { return connected_; }
    bool               isLogging()   const override { return logging_; }
    std::size_t        bytesLogged() const override;

    bool connect()      override;
    bool startLogging() override;
    void poll()         override;
    void stopLogging()  override;
    void disconnect()   override;

    // On-demand binary recording for /save.
    bool startRecording(const std::filesystem::path& logPath);
    void stopRecording();
    bool isRecording() const;

    const std::string& modelNumber() const { return modelNumber_; }

    // ILocationProvider interface
    double getLatitude()      const override;
    double getLongitude()     const override;
    double getHeading()       const override;
    int    getSatellites()    const override;
    bool   hasValidFix()      const override;
    double getPoleLatitude()  const override;
    double getPoleLongitude() const override;
    std::chrono::steady_clock::time_point getFixTimestamp() const override;

private:
    void parseLatestPacket();

    VnSensorConfig                           config_;
    std::string                              name_;
    VN::ByteBuffer                           byteBuffer_;
    VN::Sensor                               sensor_;
    std::string                              modelNumber_;
    bool                                     connected_{false};
    bool                                     logging_  {false};

    // On-demand recording state.
    std::unique_ptr<VN::Logger::SimpleLogger> logger_;
    mutable std::mutex                                recordMutex_;
    bool                                      recording_{false};

    // GPS data (updated by parseLatestPacket, read by handlers).
    mutable std::mutex dataMutex_;
    double latitude_      {0.0};
    double longitude_     {0.0};
    double heading_       {0.0};
    double poleLatitude_  {0.0};
    double poleLongitude_ {0.0};
    int    satellites_    {0};
    bool   validFix_      {false};
    std::chrono::steady_clock::time_point lastFixTime_{};
    std::chrono::steady_clock::time_point lastParseTime_{};
    static constexpr auto PARSE_INTERVAL = std::chrono::milliseconds(200);

    // Pole offset constants (distance from GPS antenna to pole tip).
    static constexpr double POLE_OFFSET_FEET   = 17.0;
    static constexpr double EARTH_RADIUS_FEET  = 20902900.0;
    static constexpr double DEG_TO_RAD_        = 3.14159265358979323846 / 180.0;
    static constexpr double RAD_TO_DEG_        = 180.0 / 3.14159265358979323846;
};

} // namespace bms