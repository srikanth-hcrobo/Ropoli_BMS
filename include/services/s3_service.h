/**
 * @file s3_service.h
 * @brief S3 service for file uploads to AWS S3.
 */

#ifndef S3_SERVICE_H
#define S3_SERVICE_H

#include <string>

namespace services
{

// =======================================================
// S3 Configuration
// =======================================================

struct S3Config
{
    std::string bucketName;
    std::string region;
    std::string baseUrl;

    long connectTimeoutMs = 30000;
    long requestTimeoutMs = 60000;
};

// =======================================================
// Upload File To S3
// =======================================================

std::string uploadToS3(
    const std::string& key,
    const std::string& data,
    const S3Config& config,
    const std::string& logPath,
    int maxRetries = 3
);

// =======================================================
// Validate Upload Exists
// =======================================================

bool validateS3Upload(
    const std::string& key,
    const S3Config& config
);

// =======================================================
// Get Content Type
// =======================================================

std::string getContentType(
    const std::string& key
);

} // namespace services

#endif // S3_SERVICE_H
