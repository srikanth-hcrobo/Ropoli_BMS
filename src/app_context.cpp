/**
 * @file app_context.cpp
 * @brief Implementation of application context.
 */

#include "app_context.h"
#include "services/s3_service.h"
#include "services/data_service.h"
#include "services/network_service.h"
#include "SensorManager.hpp"
#include "CameraSensor.hpp"
#include "LidarSensor.hpp"
#include "VnSensor.hpp"
#include "logger.h"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <thread>
#include <filesystem>

namespace fs = std::filesystem;

AppContext& AppContext::getInstance() {
    static AppContext instance;
    return instance;
}

bool AppContext::loadEnvFromFile(const std::string& filePath) {
    std::ifstream envFile(filePath);
    if (!envFile.is_open()) {
        return false;
    }

    std::string line;
    int loadedCount = 0;
    while (std::getline(envFile, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }

        size_t equalPos = line.find('=');
        if (equalPos != std::string::npos) {
            std::string name = line.substr(0, equalPos);
            std::string value = line.substr(equalPos + 1);
            setenv(name.c_str(), value.c_str(), 1);
            loadedCount++;
        }
    }

    envFile.close();
    std::cout << "Loaded " << loadedCount << " environment variables" << std::endl;
    return true;
}

std::string AppContext::getS3BaseUrl() const {
    return m_s3Config->baseUrl;
}

AppContext::AppContext()
    : m_s3Config(std::make_unique<services::S3Config>()) {
}

AppContext::~AppContext() {
    cleanup();
}

bool AppContext::loadEnvironment() {
    const char* requiredVars[] = {
        "SERVER_URL", "JWT_SECRET", "S3_BUCKET", "AWS_DEFAULT_REGION", "MAPBOX_TOKEN"
    };

    for (const char* envVar : requiredVars) {
        const char* value = std::getenv(envVar);
        if (!value || std::string(value).empty()) {
            AppLogger::getInstance(m_logPath).logMessage(log_error,
                std::string("Required environment variable ") + envVar + " not found");
            return false;
        }
    }

    m_serverUrl = std::getenv("SERVER_URL");
    m_jwtSecret = std::getenv("JWT_SECRET");
    m_mapboxToken = std::getenv("MAPBOX_TOKEN");

    m_s3Config->bucketName = std::getenv("S3_BUCKET");
    m_s3Config->region = std::getenv("AWS_DEFAULT_REGION");
    m_s3Config->baseUrl = "https://" + m_s3Config->bucketName + ".s3." +
                          m_s3Config->region + ".amazonaws.com/";
    m_s3Config->connectTimeoutMs = 30000;
    m_s3Config->requestTimeoutMs = 60000;

    AppLogger::getInstance(m_logPath).logMessage(log_info,
        "Environment variables loaded successfully");

    return true;
}

bool AppContext::initializeSensors() {
    std::cout << "[Camera] initializeSensors() called" << std::endl;
    
    m_sensorManager = std::make_unique<bms::SensorManager>();

    // Sony Camera via CrSDK.
    std::cout << "[Camera] Calling SCRSDK::Init()..." << std::endl;
    if (!SCRSDK::Init()) {
        std::cerr << "[Camera] SCRSDK::Init() FAILED!" << std::endl;
        AppLogger::getInstance(m_logPath).logMessage(log_error, "Sony CrSDK Init failed");
        return false;
    }
    std::cout << "[Camera] SCRSDK::Init() SUCCESS" << std::endl;

    SCRSDK::ICrEnumCameraObjectInfo* enumObj = nullptr;
    std::cout << "[Camera] Calling EnumCameraObjects with timeout 5 seconds..." << std::endl;
    auto err = SCRSDK::EnumCameraObjects(&enumObj, 5);
    std::cout << "[Camera] EnumCameraObjects returned: " << err << std::endl;
    
    if (err != SCRSDK::CrError_None || !enumObj || enumObj->GetCount() == 0) {
        std::cerr << "[Camera] No Sony cameras found! err=" << err 
                  << ", count=" << (enumObj ? enumObj->GetCount() : 0) << std::endl;
        AppLogger::getInstance(m_logPath).logMessage(log_warning,
            "No Sony cameras found — continuing without camera");
    } else {
        std::cout << "[Camera] Found " << enumObj->GetCount() << " camera(s)" << std::endl;
        
        bms::SonyCameraConfig camConfig;
        camConfig.deviceIndex    = 0;
        camConfig.logPath        = m_basePath;
        camConfig.enableLiveView = true;
        camConfig.enableZmqStream = true;
        camConfig.zmqStreamPort   = 5555;
        camConfig.saveFrames     = false;

        std::cout << "[Camera] Creating CameraSensor object..." << std::endl;
        auto camera = std::make_unique<bms::CameraSensor>(
            camConfig, enumObj->GetCameraObjectInfo(0));

        std::cout << "[Camera] Calling camera->connect()..." << std::endl;
        if (camera->connect()) {
            std::cout << "[Camera] camera->connect() SUCCESS, calling startLogging()..." << std::endl;
            camera->startLogging();
            AppLogger::getInstance(m_logPath).logMessage(log_info, "Sony camera connected and streaming");
        } else {
            std::cerr << "[Camera] camera->connect() FAILED!" << std::endl;
            AppLogger::getInstance(m_logPath).logMessage(log_warning, "Sony camera connect failed");
        }

        m_sensorManager->setCameraSensor(std::move(camera));
        AppLogger::getInstance(m_logPath).logMessage(log_info, "Sony camera registered");
    }
    if (enumObj) enumObj->Release();

    // VectorNav VN-200.
    bms::VnSensorConfig vnConfig;
    vnConfig.port = "/dev/ttyUSB0";

    auto vn200 = std::make_unique<bms::VnSensor>(vnConfig);
    m_sensorManager->setVnSensor(std::move(vn200));
    AppLogger::getInstance(m_logPath).logMessage(log_info, "VN-200 registered");

    // Hesai LiDAR.
    bms::LidarConfig lidarConfig;
    lidarConfig.deviceIp = "192.168.1.201";
    lidarConfig.udpPort  = 2368;
    lidarConfig.ptcPort  = 9347;

    auto lidar = std::make_unique<bms::LidarSensor>(lidarConfig);
    m_sensorManager->setLidarSensor(std::move(lidar));
    AppLogger::getInstance(m_logPath).logMessage(log_info, "Hesai LiDAR registered");

    return true;
}

bool AppContext::initializeServices() {
    m_dataService = std::make_unique<services::DataService>(m_basePath, m_logPath);
    return true;
}

bool AppContext::initialize() {
    // Check for Yocto embedded environment first
    if (fs::exists("/mnt/data/ropoli/BMS_files")) {
        m_basePath = "/mnt/data/ropoli/BMS_files";
    } else {
        // Fallback to original Ubuntu behavior for development
        const char* homeDir = std::getenv("HOME");
        if (homeDir) {
            m_basePath = std::string(homeDir) + "/Desktop/BMS_files";
        } else {
            m_basePath = "/tmp/BMS_files";
        }
    }
    m_logPath = m_basePath + "/logs";
    
    // Create logs directory
    fs::create_directories(m_logPath);
    
    std::cout << "[AppContext] Using base path: " << m_basePath << std::endl;

    if (!loadEnvironment()) {
        std::cerr << "[AppContext] loadEnvironment() FAILED" << std::endl;
        return false;
    }

    if (!initializeServices()) {
        std::cerr << "[AppContext] initializeServices() FAILED" << std::endl;
        return false;
    }

    if (!initializeSensors()) {
        AppLogger::getInstance(m_logPath).logMessage(log_warning,
            "Sensor initialization had errors — some sensors may be unavailable");
    }

    // Connect and start all sensors.
    m_sensorManager->connect();

    // Background network check.
    std::thread([this]() {
        std::this_thread::sleep_for(std::chrono::seconds(5));
        updateOfflineMode(true);
    }).detach();

    m_isRunning.store(true);
    return true;
}

void AppContext::cleanup() {
    if (m_sensorManager) {
        m_sensorManager->stopAll();
        AppLogger::getInstance(m_logPath).logMessage(log_info, "All sensors stopped");
    }
    SCRSDK::Release();
}

// Sensor accessors.

bms::CameraSensor* AppContext::getCamera() {
    return m_sensorManager ? m_sensorManager->getCamera() : nullptr;
}

bms::LidarSensor* AppContext::getLidar() {
    return m_sensorManager ? m_sensorManager->getLidar() : nullptr;
}

bms::VnSensor* AppContext::getVn() {
    return m_sensorManager ? m_sensorManager->getVn() : nullptr;
}

bms::ILocationProvider* AppContext::getLocationProvider() {
    return m_sensorManager ? m_sensorManager->getLocationProvider() : nullptr;
}

// Network check (unchanged).

void AppContext::updateOfflineMode(bool forceCheck) {
    auto now = std::chrono::steady_clock::now();
    auto nowRep = now.time_since_epoch().count();
    auto lastCheckRep = m_lastNetworkCheckTime.load(std::memory_order_relaxed);

    auto lastCheck = std::chrono::steady_clock::time_point(
        std::chrono::steady_clock::duration(lastCheckRep));
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
        now - lastCheck).count();

    if (!forceCheck && lastCheckRep != 0 && elapsed < NETWORK_CHECK_INTERVAL_SECONDS) {
        return;
    }

    m_lastNetworkCheckTime.store(nowRep, std::memory_order_relaxed);

    AppLogger::getInstance(m_logPath).logMessage(log_info,
        "Checking network availability" + std::string(forceCheck ? " (forced)" : " (scheduled)"));
    
    bool hasNetwork = services::isNetworkAvailable(m_serverUrl);

    if (!hasNetwork && !m_offlineMode.load(std::memory_order_relaxed)) {
        m_offlineMode.store(true, std::memory_order_relaxed);
        AppLogger::getInstance(m_logPath).logMessage(log_warning,
            "Network unavailable. Switched to offline mode.");
    } else if (hasNetwork && m_offlineMode.load(std::memory_order_relaxed)) {
        m_offlineMode.store(false, std::memory_order_relaxed);
        AppLogger::getInstance(m_logPath).logMessage(log_info,
            "Network is available. Switched to online mode.");
    } else if (hasNetwork) {
        AppLogger::getInstance(m_logPath).logMessage(log_info,
            "Network check complete: ONLINE");
    } else {
        AppLogger::getInstance(m_logPath).logMessage(log_info,
            "Network check complete: OFFLINE");
    }
}
