// CameraSensor.cpp
// Sony camera sensor implementation.

#include "CameraSensor.hpp"

#include <chrono>
#include <fstream>
#include <future>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <thread>
#include <cstring>

namespace SDK = SCRSDK;

// Declared in usbbackup.cpp — kept in sync for USB backup camera checks.
extern std::atomic<bool> camera_connected;

namespace bms
{

CameraSensor::CameraSensor(SonyCameraConfig              config,
                           SDK::ICrCameraObjectInfo const* cameraInfo)
    : config_(std::move(config))
    , cameraInfo_(const_cast<SDK::ICrCameraObjectInfo*>(cameraInfo))
{
    std::cout << "[CameraSensor] Constructor called" << std::endl;
    
    // Extract the camera model string
    std::string model;
    const char* cm = cameraInfo_->GetModel();
    if (cm) model = cm;
    
    name_ = "SonyCamera" + std::to_string(config_.deviceIndex);
    if (!model.empty()) name_ += "(" + model + ")";
    
    std::cout << "[CameraSensor] Camera name: " << name_ << std::endl;
}

CameraSensor::~CameraSensor()
{
    if (logging_)   stopLogging();
    if (connected_) disconnect();
}

bool CameraSensor::connect()
{
    std::cout << "[CameraSensor] connect() called" << std::endl;
    
    if (connected_) {
        std::cout << "[CameraSensor] Already connected" << std::endl;
        return true;
    }

    std::cout << "[CameraSensor] Calling SDK::Connect..." << std::endl;
    
    std::promise<void> eventPromise;
    std::future<void> eventFuture = eventPromise.get_future();
    
    {
        std::lock_guard<std::mutex> lock(connectMutex_);
        connectPromise_ = &eventPromise;
    }
    
    auto err = SDK::Connect(cameraInfo_, this, &deviceHandle_,
                            SDK::CrSdkControlMode_Remote,
                            SDK::CrReconnecting_ON);
    
    if (CR_FAILED(err)) {
        std::cerr << "[" << name_ << "] Connect failed: 0x"
                  << std::hex << err << std::dec << "\n";
        return false;
    }
    
    std::cout << "[CameraSensor] Connect returned, waiting for OnConnected..." << std::endl;
    
    auto status = eventFuture.wait_for(std::chrono::seconds(10));
    if (status != std::future_status::ready) {
        std::cerr << "[" << name_ << "] Timed out waiting for connection.\n";
        return false;
    }
    
    try {
        eventFuture.get();
    } catch (const std::exception& e) {
        std::cerr << "[" << name_ << "] Connection failed: " << e.what() << "\n";
        return false;
    }
    
    std::cout << "[CameraSensor] OnConnected received!" << std::endl;
    
    // Set live view type (CRITICAL - matches camera_daemon)
    g_lvType = 0;

    // Enable live view if configured
    if (config_.enableLiveView) {
        std::cout << "[CameraSensor] Enabling live view..." << std::endl;
        SDK::SetDeviceSetting(deviceHandle_, SDK::Setting_Key_EnableLiveView,
                              static_cast<CrInt32u>(SDK::CrDeviceSetting_Enable));
    }

    // Set the download destination for captured images
    if (!config_.logPath.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(config_.logPath, ec);
        std::string spath = config_.logPath.string();

        auto saveErr = SDK::SetSaveInfo(deviceHandle_,
            const_cast<CrChar*>(spath.c_str()),
            const_cast<CrChar*>("DSC"), -1);
        if (CR_FAILED(saveErr)) {
            std::cerr << "[" << name_ << "] SetSaveInfo failed: 0x"
                      << std::hex << saveErr << std::dec << "\n";
        } else {
            std::cout << "[CameraSensor] Save directory set to: " << spath << std::endl;
        }
    }

    std::cout << "[" << name_ << "] Connected.\n";
    return true;
}

bool CameraSensor::startLogging()
{
    std::cout << "[CameraSensor] startLogging() called" << std::endl;
    
    if (!connected_) {
        std::cerr << "[CameraSensor] Cannot start logging - not connected" << std::endl;
        return false;
    }
    
    if (logging_) {
        std::cout << "[CameraSensor] Already logging" << std::endl;
        return true;
    }

    // Set up ZMQ publisher for live-view streaming
    if (config_.enableZmqStream) {
        std::cout << "[CameraSensor] Setting up ZMQ publisher on port " << config_.zmqStreamPort << std::endl;
        try {
            zmqContext_   = std::make_unique<zmq::context_t>(1);
            zmqPublisher_ = std::make_unique<zmq::socket_t>(*zmqContext_, ZMQ_PUB);
            zmqPublisher_->bind("tcp://*:" + std::to_string(config_.zmqStreamPort));
            std::cout << "[" << name_ << "] ZMQ streaming on port " << config_.zmqStreamPort << "\n";
        } catch (const zmq::error_t& e) {
            std::cerr << "[" << name_ << "] ZMQ init failed: " << e.what() << "\n";
        }
    }

    frameCount_  = 0;
    bytesLogged_ = 0;
    logging_     = true;
    std::cout << "[" << name_ << "] Streaming started.\n";
    return true;
}

void CameraSensor::poll()
{
    if (!logging_ || !connected_) return;

    // Use promise to wait for new frame (like camera_daemon)
    std::promise<void> lvPromise;
    std::future<void> lvFuture = lvPromise.get_future();
    
    {
        std::lock_guard<std::mutex> lock(lvMutex_);
        lvPromise_ = &lvPromise;
    }
    
    auto status = lvFuture.wait_for(std::chrono::milliseconds(500));
    if (status != std::future_status::ready) return;
    
    try {
        lvFuture.get();
    } catch (...) {
        return;
    }

    // Grab the latest live-view frame as JPEG
    std::vector<CrInt8u> jpeg;
    if (!grabFrame(jpeg)) return;

    // Decode JPEG into an OpenCV matrix
    cv::Mat decoded = cv::imdecode(jpeg, cv::IMREAD_COLOR);
    if (decoded.empty()) return;
    {
        std::lock_guard<std::mutex> lock(frameMutex_);
        frame_ = decoded;
    }

    // Publish resized frame over ZMQ at throttled rate
    if (config_.enableZmqStream && zmqPublisher_) {
        auto now = std::chrono::steady_clock::now();
        if (now - lastPublishTime_ >= PUBLISH_INTERVAL) {
            cv::resize(decoded, resizedFrame_, cv::Size(resizedWidth_, resizedHeight_));

            int leftMargin = resizedWidth_ * 0.3;
            int topMargin  = resizedHeight_ * 0.1;
            cv::rectangle(resizedFrame_,
                        cv::Point(leftMargin, topMargin),
                        cv::Point(resizedWidth_ - leftMargin, resizedHeight_ - topMargin),
                        cv::Scalar(255, 0, 0), 2);

            std::vector<uchar> buffer;
            std::vector<int> params = {cv::IMWRITE_JPEG_QUALITY, 90};
            cv::imencode(".jpg", resizedFrame_, buffer, params);

            try {
                zmqPublisher_->send(zmq::str_buffer("camera"), zmq::send_flags::sndmore);
                zmqPublisher_->send(zmq::message_t(buffer.data(), buffer.size()), zmq::send_flags::none);
            } catch (const zmq::error_t& e) {
                std::cerr << "[" << name_ << "] ZMQ publish error: " << e.what() << "\n";
            }

            lastPublishTime_ = now;
        }
    }

    bytesLogged_ += jpeg.size();

    if (config_.saveFrames) {
        saveFrame(jpeg);
    }

    ++frameCount_;
}

void CameraSensor::stopLogging()
{
    if (!logging_) return;
    logging_ = false;

    // Clean up ZMQ resources
    if (zmqPublisher_) {
        try { zmqPublisher_->close(); } catch (...) {}
        zmqPublisher_.reset();
    }
    if (zmqContext_) {
        zmqContext_.reset();
    }

    std::cout << "[" << name_ << "] Stopped | Frames: " << frameCount_
              << " | Bytes: " << bytesLogged_.load() << "\n";
}

void CameraSensor::disconnect()
{
    if (deviceHandle_ == 0) return;
    if (logging_) stopLogging();

    // Wait for any in-flight capture to finish.
    if (captureThread_.joinable()) captureThread_.join();

    disconnecting_ = true;
    SDK::Disconnect(deviceHandle_);
    SDK::ReleaseDevice(deviceHandle_);
    deviceHandle_ = 0;
    connected_ = false;
    disconnecting_ = false;
    std::cout << "[" << name_ << "] Disconnected.\n";
}

// IDeviceCallback implementation

void CameraSensor::OnConnected(SDK::DeviceConnectionVersioin) {
    std::cout << "[CameraSensor] OnConnected callback triggered!" << std::endl;
    connected_ = true;
    camera_connected.store(true);
    
    std::lock_guard<std::mutex> lock(connectMutex_);
    if (connectPromise_) {
        connectPromise_->set_value();
        connectPromise_ = nullptr;
    }
}

void CameraSensor::OnDisconnected(CrInt32u error)
{
    std::cout << "[CameraSensor] OnDisconnected callback, error: 0x" 
              << std::hex << error << std::dec << std::endl;
    connected_ = false;
    logging_   = false;
    camera_connected.store(false);
    if (!disconnecting_) {
        std::cerr << "[" << name_ << "] Lost connection (0x"
                  << std::hex << error << std::dec << ")\n";
    }
}

void CameraSensor::OnCompleteDownload(CrChar* filename, CrInt32u /*type*/)
{
    std::cout << "[CameraSensor] OnCompleteDownload: " << filename << std::endl;
    
    std::string fn(filename);
    std::cout << "[" << name_ << "] Captured: " << fn << "\n";

    {
        std::lock_guard<std::mutex> lock(downloadMutex_);
        lastDownloadedPath_ = fn;
        downloadPending_ = false;
    }
    downloadCv_.notify_all();
}

void CameraSensor::OnError(CrInt32u error)
{
    std::cerr << "[" << name_ << "] Error: 0x" << std::hex << error << std::dec << "\n";
}

void CameraSensor::OnWarning(CrInt32u warning)
{
    if (warning == SDK::CrWarning_Connect_Reconnecting) {
        std::cout << "[CameraSensor] Reconnecting to camera..." << std::endl;
        return;
    }
    std::cerr << "[" << name_ << "] Warning: 0x" << std::hex << warning << std::dec << "\n";
}

void CameraSensor::OnWarningExt(CrInt32u warning, CrInt32 p1, CrInt32 p2, CrInt32 p3)
{
    std::cerr << "[" << name_ << "] WarningExt: 0x" << std::hex << warning << std::dec
              << " (" << p1 << "," << p2 << "," << p3 << ")\n";
}

// CRITICAL: This callback receives live view frames
void CameraSensor::OnNotifyMonitorUpdated(CrInt32u type, CrInt32u frameNo)
{
    if (type == g_lvType) {
        std::lock_guard<std::mutex> lock(lvMutex_);
        if (lvPromise_) {
            lvPromise_->set_value();
            lvPromise_ = nullptr;
        }
    }
}

// Capture functions

void CameraSensor::captureImage()
{
    if (!connected_) {
        std::cerr << "[" << name_ << "] Not connected.\n";
        return;
    }

    if (captureThread_.joinable()) captureThread_.join();

    captureThread_ = std::thread([this]() {
        SDK::SendCommand(deviceHandle_, SDK::CrCommandId_Release, SDK::CrCommandParam_Down);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        SDK::SendCommand(deviceHandle_, SDK::CrCommandId_Release, SDK::CrCommandParam_Up);
        std::cout << "[" << name_ << "] Shutter fired.\n";
    });
}

cv::Mat CameraSensor::getLatestFrameCopy() const
{
    std::lock_guard<std::mutex> lock(frameMutex_);
    return frame_.clone();
}

bool CameraSensor::captureImageSync(std::chrono::milliseconds timeout)
{
    if (!connected_) {
        std::cerr << "[" << name_ << "] captureImageSync: not connected.\n";
        return false;
    }

    if (captureThread_.joinable()) captureThread_.join();

    std::promise<void> done;
    std::future<void> fut = done.get_future();

    captureThread_ = std::thread([this, &done]() {
        SDK::SendCommand(deviceHandle_, SDK::CrCommandId_Release, SDK::CrCommandParam_Down);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        SDK::SendCommand(deviceHandle_, SDK::CrCommandId_Release, SDK::CrCommandParam_Up);
        std::cout << "[" << name_ << "] Shutter fired.\n";
        done.set_value();
    });

    if (fut.wait_for(timeout) == std::future_status::timeout) {
        std::cerr << "[" << name_ << "] captureImageSync: timed out.\n";
        return false;
    }

    if (captureThread_.joinable()) captureThread_.join();
    return true;
}

// Helpers

bool CameraSensor::grabFrame(std::vector<CrInt8u>& outJpeg)
{
    outJpeg.clear();

    SDK::CrImageInfo info;
    if (CR_FAILED(SDK::GetLiveViewImageInfo(deviceHandle_, &info))) return false;

    CrInt32u bufSize = info.GetBufferSize();
    if (bufSize < 1) return false;

    std::vector<CrInt8u> buf(bufSize);
    SDK::CrImageDataBlock block;
    block.SetSize(bufSize);
    block.SetData(buf.data());

    if (CR_FAILED(SDK::GetLiveViewImage(deviceHandle_, &block))) return false;

    CrInt32u imgSize = block.GetImageSize();
    if (imgSize == 0) return false;

    outJpeg.assign(block.GetImageData(), block.GetImageData() + imgSize);
    return true;
}

bool CameraSensor::saveFrame(const std::vector<CrInt8u>& jpeg)
{
    std::ostringstream oss;
    oss << "frame_" << std::setw(6) << std::setfill('0') << frameCount_ << ".jpg";

    std::ofstream ofs(config_.logPath / oss.str(), std::ios::binary);
    if (!ofs) return false;

    ofs.write(reinterpret_cast<const char*>(jpeg.data()),
              static_cast<std::streamsize>(jpeg.size()));
    return ofs.good();
}

bool CameraSensor::setSaveDirectory(const std::filesystem::path& dir)
{
    if (!connected_ || deviceHandle_ == 0) return false;

    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        std::cerr << "[" << name_ << "] Cannot create save dir: " << dir << "\n";
        return false;
    }

    std::string spath = dir.string();
    auto err = SDK::SetSaveInfo(deviceHandle_,
        const_cast<CrChar*>(spath.c_str()),
        const_cast<CrChar*>("DSC"), -1);
    if (CR_FAILED(err)) {
        std::cerr << "[" << name_ << "] SetSaveInfo failed: 0x"
                  << std::hex << err << std::dec << "\n";
        return false;
    }
    return true;
}

bool CameraSensor::captureFullRes(const std::filesystem::path& targetPath,
                                   std::chrono::milliseconds timeout)
{
    if (!connected_) {
        std::cerr << "[" << name_ << "] captureFullRes: not connected.\n";
        return false;
    }

    if (captureThread_.joinable()) captureThread_.join();

    if (!setSaveDirectory(targetPath.parent_path())) {
        std::cerr << "[" << name_ << "] captureFullRes: failed to set save dir.\n";
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(downloadMutex_);
        downloadPending_ = true;
        lastDownloadedPath_.clear();
    }

    captureThread_ = std::thread([this]() {
        SDK::SendCommand(deviceHandle_, SDK::CrCommandId_Release, SDK::CrCommandParam_Down);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        SDK::SendCommand(deviceHandle_, SDK::CrCommandId_Release, SDK::CrCommandParam_Up);
        std::cout << "[" << name_ << "] Shutter fired.\n";
    });

    std::string downloadedPath;
    {
        std::unique_lock<std::mutex> lock(downloadMutex_);
        bool completed = downloadCv_.wait_for(lock, timeout,
            [this]() { return !downloadPending_; });

        if (!completed) {
            std::cerr << "[" << name_ << "] captureFullRes: timed out.\n";
            if (captureThread_.joinable()) captureThread_.join();
            return false;
        }
        downloadedPath = lastDownloadedPath_;
    }

    if (captureThread_.joinable()) captureThread_.join();

    if (downloadedPath.empty()) {
        std::cerr << "[" << name_ << "] captureFullRes: no file path.\n";
        return false;
    }

    try {
        if (std::filesystem::exists(downloadedPath)) {
            std::filesystem::rename(downloadedPath, targetPath);
            std::cout << "[" << name_ << "] Full-res saved: " << targetPath << "\n";
            return true;
        } else {
            std::cerr << "[" << name_ << "] File not found: " << downloadedPath << "\n";
            return false;
        }
    } catch (const std::exception& e) {
        std::cerr << "[" << name_ << "] Rename failed: " << e.what() << "\n";
        return false;
    }
}

} // namespace bms
