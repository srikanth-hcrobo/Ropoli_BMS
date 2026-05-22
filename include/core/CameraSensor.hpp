// CameraSensor.hpp
// Sony camera sensor wrapper using the Camera Remote SDK.
// Streams live-view frames over ZMQ for the web frontend.

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <future>
#include <condition_variable>

#include "ISensor.hpp"
#include "CameraRemote_SDK.h"
#include "IDeviceCallback.h"
#include <opencv2/opencv.hpp>
#include <zmq.hpp>

namespace bms
{

// Configuration for a Sony camera sensor.
struct SonyCameraConfig
{
    int                   deviceIndex    = 0;
    std::filesystem::path logPath;
    bool                  enableLiveView = true;
    bool                  enableZmqStream = true;   // publish frames on ZMQ
    int                   zmqStreamPort   = 5555;
    bool                  saveFrames     = false;
};

// Manages a Sony camera via the CrSDK.
// Implements ISensor for lifecycle management and IDeviceCallback for SDK events.
class CameraSensor final : public ISensor,
                           public SCRSDK::IDeviceCallback
{
public:
    CameraSensor(SonyCameraConfig config,
                 SCRSDK::ICrCameraObjectInfo const* cameraInfo);
    ~CameraSensor() override;

    CameraSensor(const CameraSensor&)            = delete;
    CameraSensor& operator=(const CameraSensor&) = delete;

    // ISensor interface
    const std::string& name()        const override { return name_; }
    bool               isConnected() const override { return connected_; }
    bool               isLogging()   const override { return logging_; }
    std::size_t        bytesLogged() const override { return bytesLogged_; }

    bool connect()      override;
    bool startLogging() override;
    void poll()         override;
    void stopLogging()  override;
    void disconnect()   override;

    // Triggers autofocus and shutter release on a background thread.
    void captureImage();

    // Thread-safe copy of the latest decoded frame.
    cv::Mat getLatestFrameCopy() const;

    // Synchronous capture: fires shutter, waits for completion up to timeout.
    // Returns true if capture finished within timeout.
    bool captureImageSync(std::chrono::milliseconds timeout = std::chrono::milliseconds(3000));

    // Sets the directory where the CrSDK saves full-res captures.
    bool setSaveDirectory(const std::filesystem::path& dir);

    // Full-res capture: fires shutter, waits for the SDK to download the full-res
    // JPEG, then renames it to targetPath. Returns true on success.
    bool captureFullRes(const std::filesystem::path& targetPath,
                        std::chrono::milliseconds timeout = std::chrono::milliseconds(10000));

private:
    // IDeviceCallback overrides
    void OnConnected(SCRSDK::DeviceConnectionVersioin version) override;
    void OnDisconnected(CrInt32u error) override;
    void OnCompleteDownload(CrChar* filename, CrInt32u type) override;
    void OnError(CrInt32u error) override;
    void OnWarning(CrInt32u warning) override;
    void OnWarningExt(CrInt32u warning, CrInt32 p1, CrInt32 p2, CrInt32 p3) override;
    void OnLvPropertyChanged() override {}
    void OnLvPropertyChangedCodes(CrInt32u num, CrInt32u* codes) override {}
    void OnPropertyChanged() override {}
    void OnPropertyChangedCodes(CrInt32u num, CrInt32u* codes) override {}
    void OnNotifyMonitorUpdated(CrInt32u type, CrInt32u frameNo) override;
    // void OnNotifyContentsTransfer(CrInt32u notify, void* contentHandle, CrChar* filename) override {}

    // Fetches a single live-view JPEG frame from the camera.
    bool grabFrame(std::vector<CrInt8u>& outJpeg);

    // Writes a JPEG frame to disk with a sequential filename.
    bool saveFrame(const std::vector<CrInt8u>& jpeg);

    SonyCameraConfig              config_;
    std::string                   name_;
    SCRSDK::ICrCameraObjectInfo*  cameraInfo_   {nullptr};
    SCRSDK::CrDeviceHandle        deviceHandle_ {0};

    std::atomic<bool>        connected_     {false};
    std::atomic<bool>        logging_       {false};
    std::atomic<bool>        disconnecting_ {false};
    std::atomic<std::size_t> bytesLogged_   {0};
    std::uint32_t            frameCount_    {0};
    cv::Mat                  frame_;
    mutable std::mutex       frameMutex_;

    std::thread              captureThread_;
    std::chrono::steady_clock::time_point lastPublishTime_{};
    static constexpr auto PUBLISH_INTERVAL = std::chrono::milliseconds(33); // 30 FPS

    // Full-res download tracking
    std::mutex               downloadMutex_;
    std::condition_variable  downloadCv_;
    std::string              lastDownloadedPath_;
    bool                     downloadPending_ {false};

    // ZMQ streaming
    std::unique_ptr<zmq::context_t> zmqContext_;
    std::unique_ptr<zmq::socket_t>  zmqPublisher_;
    int resizedWidth_  = 1024;
    int resizedHeight_ = 750;
    cv::Mat resizedFrame_;

    // Connection promise
    std::mutex               connectMutex_;
    std::promise<void>*      connectPromise_ {nullptr};
    
    // Live view promise
    std::mutex               lvMutex_;
    std::promise<void>*      lvPromise_ {nullptr};
    int                      g_lvType {0};
};

} // namespace bms
