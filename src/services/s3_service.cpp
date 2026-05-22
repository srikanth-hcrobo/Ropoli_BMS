/**
 * @file s3_service.cpp
 * @brief Implementation of S3 service functions.
 */

#include "s3_service.h"

#include <aws/core/Aws.h>
#include <aws/s3/S3Client.h>
#include <aws/s3/model/PutObjectRequest.h>
#include <aws/s3/model/HeadObjectRequest.h>

#include <sstream>
#include <algorithm>
#include <thread>
#include <chrono>
#include <mutex>

#ifdef HAS_LOGGER
#include "logger.h"
#endif

namespace services
{

// =======================================================
// Shared Global S3 Client
// =======================================================

static std::shared_ptr<Aws::S3::S3Client> g_s3Client;

static std::mutex s3ClientMutex;
static std::mutex s3UploadMutex;

// =======================================================
// Create S3 Client Once
// =======================================================

static std::shared_ptr<Aws::S3::S3Client>
getOrCreateS3Client(const S3Config& config)
{
    std::lock_guard<std::mutex> lock(s3ClientMutex);

    if (g_s3Client)
    {
        return g_s3Client;
    }

    Aws::Client::ClientConfiguration clientConfig;

    clientConfig.region = config.region;
    clientConfig.connectTimeoutMs = config.connectTimeoutMs;
    clientConfig.requestTimeoutMs = config.requestTimeoutMs;

    clientConfig.maxConnections = 2;

    g_s3Client =
        std::make_shared<Aws::S3::S3Client>(
            clientConfig
        );

    return g_s3Client;
}

// =======================================================
// Content Type Helper
// =======================================================

std::string getContentType(const std::string& key)
{
    std::string extension;

    size_t pos = key.find_last_of('.');

    if (pos != std::string::npos)
    {
        extension = key.substr(pos);

        std::transform(
            extension.begin(),
            extension.end(),
            extension.begin(),
            ::tolower
        );
    }

    if (extension == ".jpg" || extension == ".jpeg")
        return "image/jpeg";

    if (extension == ".png")
        return "image/png";

    if (extension == ".gif")
        return "image/gif";

    if (extension == ".json")
        return "application/json";

    if (extension == ".txt")
        return "text/plain";

    return "application/octet-stream";
}

// =======================================================
// Upload To S3
// =======================================================

std::string uploadToS3(
    const std::string& key,
    const std::string& data,
    const S3Config& config,
    const std::string& logPath,
    int maxRetries)
{
    // Prevent concurrent AWS SDK issues on embedded ARM
    std::lock_guard<std::mutex> uploadLock(s3UploadMutex);

    if (data.empty())
    {
#ifdef HAS_LOGGER
        if (!logPath.empty())
        {
            AppLogger::getInstance(logPath).logMessage(
                log_error,
                "Refusing empty upload: " + key
            );
        }
#endif

        return "";
    }

    auto s3_client = getOrCreateS3Client(config);

    if (!s3_client)
    {
        return "";
    }

    Aws::S3::Model::PutObjectRequest request;

    request.SetBucket(config.bucketName);
    request.SetKey(key);
    request.SetContentType(getContentType(key));

    auto stream =
        std::make_shared<std::stringstream>(data);

    request.SetBody(stream);
    request.SetContentLength(data.size());

#ifdef HAS_LOGGER
    if (!logPath.empty())
    {
        AppLogger::getInstance(logPath).logMessage(
            log_info,
            "Uploading to S3: " + key
        );
    }
#endif

    Aws::S3::Model::PutObjectOutcome outcome;

    int retryCount = 0;

    while (retryCount < maxRetries)
    {
        outcome = s3_client->PutObject(request);

        if (outcome.IsSuccess())
        {
#ifdef HAS_LOGGER
            if (!logPath.empty())
            {
                AppLogger::getInstance(logPath).logMessage(
                    log_info,
                    "Upload success: " + key
                );
            }
#endif

            return config.baseUrl + key;
        }

        retryCount++;

#ifdef HAS_LOGGER
        if (!logPath.empty())
        {
            AppLogger::getInstance(logPath).logMessage(
                log_warning,
                "Upload failed: " +
                outcome.GetError().GetMessage()
            );
        }
#endif

        std::this_thread::sleep_for(
            std::chrono::milliseconds(
                500 * retryCount
            )
        );
    }

    return "";
}

// =======================================================
// Validate Upload Exists
// =======================================================

bool validateS3Upload(
    const std::string& key,
    const S3Config& config)
{
    std::lock_guard<std::mutex> uploadLock(s3UploadMutex);

    auto s3_client = getOrCreateS3Client(config);

    if (!s3_client)
    {
        return false;
    }

    Aws::S3::Model::HeadObjectRequest request;

    request.SetBucket(config.bucketName);
    request.SetKey(key);

    auto outcome =
        s3_client->HeadObject(request);

    return outcome.IsSuccess();
}

} // namespace services
