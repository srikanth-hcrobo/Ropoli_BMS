// LidarSensor.hpp
// Hesai LiDAR sensor wrapper.
// SDK connection is always on. Pcap recording is on-demand per save.

#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "ISensor.hpp"
#include <Logger/include/logger.h>
#include <hesai_lidar_sdk.hpp>

// Forward declarations for libpcap types.
struct pcap;
typedef struct pcap pcap_t;
struct pcap_dumper;
typedef struct pcap_dumper pcap_dumper_t;

namespace bms
{

using LidarPoint = hesai::lidar::LidarPointXYZICRT;

// Configuration for a Hesai LiDAR sensor.
struct LidarConfig
{
    std::string           deviceIp   = "192.168.1.201";
    uint16_t              udpPort    = 2368;
    uint16_t              ptcPort    = 9347;
    std::string           sourceMac  = "00:0A:35:00:1E:53";
    uint16_t              sourcePort = 10000;
    bool                  useGpsTime = true;
    uint16_t              gpsPort    = 10110;
};

// Manages a Hesai LiDAR sensor.
// Receives UDP point cloud packets continuously.
// Pcap recording is started/stopped separately per save.
class LidarSensor final : public ISensor
{
public:
    explicit LidarSensor(LidarConfig config);
    ~LidarSensor() override;

    LidarSensor(const LidarSensor&)            = delete;
    LidarSensor& operator=(const LidarSensor&) = delete;

    // ISensor interface
    const std::string& name()        const override { return name_; }
    bool               isConnected() const override { return connected_; }
    bool               isLogging()   const override { return logging_; }
    std::size_t        bytesLogged() const override { return bytesWritten_; }

    bool connect()      override;
    bool startLogging() override;
    void poll()         override;
    void stopLogging()  override;
    void disconnect()   override;

    // On-demand pcap recording for /save.
    bool startRecording(const std::filesystem::path& logPath);
    void stopRecording();
    bool isRecording() const;

private:
    // Opens pcap dead handle and dump file for writing.
    bool setupPcapHandles(const std::filesystem::path& logPath);

    // Called by the Hesai SDK for each received UDP frame.
    void packetCallback(const hesai::lidar::UdpFrame_t& frame, double timestamp);

    static constexpr std::size_t MAX_PACKET_SIZE    = 65535;
    static constexpr std::size_t PACKET_HEADER_SIZE = 42;  // Ethernet + IP + UDP

    LidarConfig config_;
    std::string name_;

    hesai::lidar::HesaiLidarSdk<LidarPoint> lidar_;

    // Pcap file handles with custom deleters.
    std::unique_ptr<pcap_t,        void(*)(pcap_t*)>        pcapDead_;
    std::unique_ptr<pcap_dumper_t, void(*)(pcap_dumper_t*)> pcapDumper_;
    std::mutex                                               writerMutex_;

    std::atomic<std::size_t> bytesWritten_{0};
    bool connected_{false};
    bool logging_  {false};
    std::atomic<bool> recording_{false};
};

} // namespace bms