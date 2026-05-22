/**
 * @file app_context.h
 * @brief Application context for shared state and dependency injection.
 */

#ifndef APP_CONTEXT_H
#define APP_CONTEXT_H

#include <string>
#include <memory>
#include <atomic>
#include <chrono>

// Forward declarations
namespace bms {
    class SensorManager;
    class CameraSensor;
    class LidarSensor;
    class VnSensor;
    class ILocationProvider;
}

namespace services {
    class DataService;
    struct S3Config;
}

/**
 * @brief Application context holding shared state and configuration.
 */
class AppContext {
public:
    static AppContext& getInstance();
    
    AppContext(const AppContext&) = delete;
    AppContext& operator=(const AppContext&) = delete;
    
    bool initialize();
    void cleanup();
    
    // Configuration
    std::string getServerUrl() const { return m_serverUrl; }
    std::string getJwtSecret() const { return m_jwtSecret; }
    std::string getMapboxToken() const { return m_mapboxToken; }
    std::string getLogPath() const { return m_logPath; }
    std::string getBasePath() const { return m_basePath; }
    
    const services::S3Config& getS3Config() const { return *m_s3Config; }
    std::string getS3BaseUrl() const;
    
    // Env loading
    static bool loadEnvFromFile(const std::string& filePath);
    
    // Mode management
    bool isOfflineMode() const { 
        return m_offlineMode.load(std::memory_order_relaxed); 
    }
    
    void setOfflineMode(bool offline) { 
        m_offlineMode.store(offline, std::memory_order_relaxed); 
    }
    
    void updateOfflineMode(bool forceCheck = false);
    
    // Sensor access
    bms::CameraSensor*      getCamera();
    bms::LidarSensor*       getLidar();
    bms::VnSensor*          getVn();
    bms::ILocationProvider* getLocationProvider();
    
    // Service access
    services::DataService* getDataService() { return m_dataService.get(); }
    
    // Running state
    bool isRunning() const { return m_isRunning.load(); }
    void setRunning(bool running) { m_isRunning.store(running); }

private:
    AppContext();
    ~AppContext();
    
    bool loadEnvironment();
    bool initializeSensors();
    bool initializeServices();
    
    // Configuration
    std::string m_serverUrl;
    std::string m_jwtSecret;
    std::string m_mapboxToken;
    std::string m_logPath;
    std::string m_basePath;
    std::unique_ptr<services::S3Config> m_s3Config;
    
    // Mode state
    std::atomic<bool> m_offlineMode{false};    
    std::atomic<std::chrono::steady_clock::rep> m_lastNetworkCheckTime{0};
    static constexpr int NETWORK_CHECK_INTERVAL_SECONDS = 30;
    
    // Running state
    std::atomic<bool> m_isRunning{true};
    
    // Sensors
    std::unique_ptr<bms::SensorManager> m_sensorManager;
    
    // Services
    std::unique_ptr<services::DataService> m_dataService;
};

#endif // APP_CONTEXT_H