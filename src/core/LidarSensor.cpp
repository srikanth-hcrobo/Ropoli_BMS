// LidarSensor.cpp
// Hesai LiDAR sensor implementation.
// SDK runs continuously. Pcap recording is per-save.

#include "LidarSensor.hpp"

#include <pcap.h>
#include <arpa/inet.h>
#include <cstring>
#include <functional>
#include <iostream>
#include <thread>

namespace bms
{

// Parses a dotted-decimal IP string into a 4-byte array.
static std::array<uint8_t, 4> parseIp(const std::string& ip)
{
    std::array<uint8_t, 4> out{};
    std::istringstream ss(ip);
    std::string tok;
    for (int i = 0; i < 4 && std::getline(ss, tok, '.'); ++i)
        out[i] = static_cast<uint8_t>(std::stoi(tok));
    return out;
}

// Parses a colon-separated MAC string into a 6-byte array.
static std::array<uint8_t, 6> parseMac(const std::string& mac)
{
    std::array<uint8_t, 6> out{};
    for (int i = 0; i < 6; ++i)
        out[i] = static_cast<uint8_t>(std::stoi(mac.substr(i * 3, 2), nullptr, 16));
    return out;
}

// Lifecycle

LidarSensor::LidarSensor(LidarConfig config)
    : config_(std::move(config))
    , name_("Lidar@" + config_.deviceIp)
    , pcapDead_(nullptr, pcap_close)
    , pcapDumper_(nullptr, pcap_dump_close)
{}

LidarSensor::~LidarSensor()
{
    if (recording_)  stopRecording();
    if (logging_)    stopLogging();
    if (connected_)  disconnect();
}

// Connect

bool LidarSensor::connect()
{
    if (connected_) return true;

    // Verify the LiDAR is reachable via PTC.
    auto ptc = std::make_shared<hesai::lidar::PtcClient>(
        config_.deviceIp, config_.ptcPort, false);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    if (!ptc->IsOpen()) {
        std::cerr << "[" << name_ << "] Cannot reach LiDAR at "
                  << config_.deviceIp << "\n";
        return false;
    }

    // Configure the Hesai SDK driver parameters.
    hesai::lidar::DriverParam param;
    param.input_param.source_type        = hesai::lidar::DATA_FROM_LIDAR;
    param.input_param.device_ip_address  = config_.deviceIp;
    param.input_param.udp_port           = config_.udpPort;
    param.input_param.ptc_port           = config_.ptcPort;
    param.decoder_param.socket_buffer_size = 262144000;

    if (config_.useGpsTime) {
        ptc->SetDesIpandPort("255.255.255.255", config_.udpPort, config_.gpsPort);
    }

    if (!lidar_.Init(param)) {
        std::cerr << "[" << name_ << "] SDK Init failed.\n";
        return false;
    }

    // Register the callback that writes received packets to pcap when recording.
    using namespace std::placeholders;
    lidar_.RegRecvCallback(
        std::bind(&LidarSensor::packetCallback, this, _1, _2));

    connected_ = true;
    std::cout << "[" << name_ << "] Connected.\n";
    return true;
}

// Start receiving packets (no pcap yet).

bool LidarSensor::startLogging()
{
    if (!connected_) {
        std::cerr << "[" << name_ << "] Cannot start: not connected.\n";
        return false;
    }

    logging_ = true;
    lidar_.Start();

    std::cout << "[" << name_ << "] Receiving packets.\n";
    return true;
}

// Hesai SDK is callback-driven, nothing to actively poll.

void LidarSensor::poll()
{
    if (!logging_) return;
}

// Stop receiving packets.

void LidarSensor::stopLogging()
{
    if (!logging_) return;
    if (recording_) stopRecording();

    lidar_.Stop();
    logging_ = false;
    std::cout << "[" << name_ << "] Stopped.\n";
}

// Disconnect

void LidarSensor::disconnect()
{
    if (!connected_) return;
    if (logging_) stopLogging();

    connected_ = false;
    std::cout << "[" << name_ << "] Disconnected.\n";
}

// On-demand pcap recording.

bool LidarSensor::startRecording(const std::filesystem::path& logPath)
{
    if (recording_) {
        std::cerr << "[" << name_ << "] Already recording.\n";
        return false;
    }
    if (!connected_ || !logging_) {
        std::cerr << "[" << name_ << "] Cannot record: not running.\n";
        return false;
    }

    std::filesystem::create_directories(logPath.parent_path());

    if (!setupPcapHandles(logPath)) return false;

    bytesWritten_ = 0;
    recording_ = true;
    std::cout << "[" << name_ << "] Recording -> " << logPath << "\n";
    return true;
}

void LidarSensor::stopRecording()
{
    if (!recording_) return;
    recording_ = false;

    // Flush and release pcap handles under lock.
    {
        std::lock_guard<std::mutex> lock(writerMutex_);
        if (pcapDumper_) pcap_dump_flush(pcapDumper_.get());
        pcapDumper_.reset();
        pcapDead_.reset();
    }

    std::cout << "[" << name_ << "] Recording stopped | Bytes: " << bytesWritten_ << "\n";
}

bool LidarSensor::isRecording() const
{
    return recording_;
}

// Pcap setup

bool LidarSensor::setupPcapHandles(const std::filesystem::path& logPath)
{
    pcap_t* pd = pcap_open_dead(DLT_EN10MB, MAX_PACKET_SIZE);
    if (!pd) {
        std::cerr << "[" << name_ << "] pcap_open_dead failed.\n";
        return false;
    }

    pcap_dumper_t* dm = pcap_dump_open(pd, logPath.c_str());
    if (!dm) {
        pcap_close(pd);
        std::cerr << "[" << name_ << "] pcap_dump_open failed.\n";
        return false;
    }

    std::lock_guard<std::mutex> lock(writerMutex_);
    pcapDead_.reset(pd);
    pcapDumper_.reset(dm);
    return true;
}

// Packet callback - wraps raw UDP payloads with headers and writes to pcap.

void LidarSensor::packetCallback(const hesai::lidar::UdpFrame_t& frame,
                                  double timestamp)
{
    if (!recording_) return;

    const auto srcIp  = parseIp(config_.deviceIp);
    const auto srcMac = parseMac(config_.sourceMac);

    // Build all packets for this frame before acquiring the write lock.
    std::vector<std::pair<struct pcap_pkthdr, std::vector<uint8_t>>> batch;
    batch.reserve(frame.size());

    for (const auto& pkt : frame) {
        if (!pkt.buffer || pkt.packet_len == 0 ||
            pkt.packet_len > MAX_PACKET_SIZE - PACKET_HEADER_SIZE)
            continue;

        const uint32_t totalLen = PACKET_HEADER_SIZE + pkt.packet_len;

        struct pcap_pkthdr hdr{};
        hdr.ts.tv_sec  = static_cast<time_t>(timestamp);
        hdr.ts.tv_usec = static_cast<suseconds_t>(
            (timestamp - hdr.ts.tv_sec) * 1'000'000);
        hdr.caplen = totalLen;
        hdr.len    = totalLen;

        std::vector<uint8_t> buf(totalLen, 0);

        // Ethernet header
        std::fill_n(buf.data(), 6, 0xFF);                       // dst MAC broadcast
        std::memcpy(buf.data() + 6, srcMac.data(), 6);          // src MAC
        buf[12] = 0x08; buf[13] = 0x00;                         // EtherType IPv4

        // IP header
        buf[14] = 0x45;                                          // version + IHL
        uint16_t ipLen = htons(20 + 8 + pkt.packet_len);
        std::memcpy(&buf[16], &ipLen, 2);
        buf[20] = 0x40;                                          // Don't Fragment
        buf[22] = 0x40;                                          // TTL 64
        buf[23] = 17;                                            // protocol: UDP
        std::memcpy(buf.data() + 26, srcIp.data(), 4);           // src IP
        std::fill_n(buf.data() + 30, 4, 0xFF);                   // dst IP broadcast

        // UDP header
        uint16_t sp = htons(config_.sourcePort);
        uint16_t dp = htons(config_.udpPort);
        uint16_t ul = htons(8 + pkt.packet_len);
        std::memcpy(&buf[34], &sp, 2);
        std::memcpy(&buf[36], &dp, 2);
        std::memcpy(&buf[38], &ul, 2);

        // UDP payload
        std::memcpy(buf.data() + PACKET_HEADER_SIZE,
                     pkt.buffer, pkt.packet_len);

        batch.emplace_back(hdr, std::move(buf));
    }

    if (batch.empty()) return;

    // Write all packets in one lock acquisition.
    std::lock_guard<std::mutex> lock(writerMutex_);
    if (!pcapDumper_ || !recording_) return;

    for (auto& [h, d] : batch) {
        pcap_dump(reinterpret_cast<u_char*>(pcapDumper_.get()),
                  &h, d.data());
        bytesWritten_ += h.caplen;
    }
}

} // namespace bms