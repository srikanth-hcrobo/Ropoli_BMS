cmake_minimum_required(VERSION 3.16)

project(Ropoli-Headless)

# =======================================================
# C++
# =======================================================

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_definitions(-DHAS_LOGGER)

# =======================================================
# VectorNav SDK
# =======================================================

find_library(VN_LIB
    VnSensor
    REQUIRED
)

message(STATUS "VN_LIB=${VN_LIB}")

# =======================================================
# Sony CrSDK
# =======================================================

find_path(CRSDK_INCLUDE_DIR
    CameraRemote_SDK.h
    PATH_SUFFIXES crsdk
    HINTS
        /usr/include
        /usr/include/crsdk
)

find_library(CR_CORE
    Cr_Core
    HINTS
        /usr/lib
        /usr/lib/crsdk
    REQUIRED
)

find_library(CR_PTP_USB
    Cr_PTP_USB
    HINTS
        /usr/lib
        /usr/lib/crsdk
    REQUIRED
)

find_library(CR_PTP_IP
    Cr_PTP_IP
    HINTS
        /usr/lib
        /usr/lib/crsdk
)

find_library(CR_MONITOR
    monitor_protocol
    HINTS
        /usr/lib
        /usr/lib/crsdk
)

find_library(CR_MONITOR_PF
    monitor_protocol_pf
    HINTS
        /usr/lib
        /usr/lib/crsdk
)

message(STATUS "CRSDK_INCLUDE_DIR=${CRSDK_INCLUDE_DIR}")
message(STATUS "CR_CORE=${CR_CORE}")
message(STATUS "CR_PTP_USB=${CR_PTP_USB}")
message(STATUS "CR_PTP_IP=${CR_PTP_IP}")
message(STATUS "CR_MONITOR=${CR_MONITOR}")
message(STATUS "CR_MONITOR_PF=${CR_MONITOR_PF}")

# =======================================================
# CrDebugString (Sony SDK Debug Helpers)
# =======================================================

#set(CR_DEBUG_SOURCES
#    ${CMAKE_CURRENT_SOURCE_DIR}/CrDebugString.cpp
#)

# =======================================================
# Hesai SDK
# =======================================================

set(HESAI_SDK_ROOT
    ${CMAKE_SYSROOT}/usr/include/hesai-sdk
)

add_subdirectory(
    ${HESAI_SDK_ROOT}
    hesai_sdk
)

# =======================================================
# System Libraries
# =======================================================

find_library(PCAP_LIB
    pcap
    REQUIRED
)

find_package(OpenCV REQUIRED COMPONENTS
    core
    highgui
    imgcodecs
    imgproc
)

find_package(CURL REQUIRED)

find_package(OpenSSL REQUIRED)

find_package(ZLIB REQUIRED)

find_package(AWSSDK REQUIRED COMPONENTS
    s3
    core
)

find_package(PkgConfig REQUIRED)

pkg_check_modules(ZMQ REQUIRED libzmq)

# =======================================================
# jwt-cpp
# =======================================================

find_package(jwt-cpp CONFIG QUIET)

if(NOT jwt-cpp_FOUND)

    message(WARNING
        "jwt-cpp package not found"
    )

endif()

# =======================================================
# Sources
# =======================================================

set(INCLUDE_DIR "${CMAKE_SOURCE_DIR}/include")
set(SOURCE_DIR "${CMAKE_SOURCE_DIR}/src")

file(GLOB UTIL_SOURCES
    "${SOURCE_DIR}/utils/*.cpp"
)

file(GLOB SERVICE_SOURCES
    "${SOURCE_DIR}/services/*.cpp"
)

file(GLOB HANDLER_SOURCES
    "${SOURCE_DIR}/handlers/*.cpp"
)

file(GLOB CORE_SOURCES
    "${SOURCE_DIR}/core/*.cpp"
)

file(GLOB_RECURSE HEADERS
    "${INCLUDE_DIR}/*.h"
    "${INCLUDE_DIR}/*.hpp"
)

# =======================================================
# Executable
# =======================================================

add_executable(${PROJECT_NAME}

    ${CMAKE_SOURCE_DIR}/main.cpp

    ${SOURCE_DIR}/app_context.cpp

    ${UTIL_SOURCES}
    ${SERVICE_SOURCES}
    ${HANDLER_SOURCES}
    ${CORE_SOURCES}

    ${CR_DEBUG_SOURCES}

    ${HEADERS}
)

# =======================================================
# Include Directories
# =======================================================

target_include_directories(${PROJECT_NAME} PRIVATE

    # ---------------------------------------------------
    # Project
    # ---------------------------------------------------

    ${INCLUDE_DIR}
    ${INCLUDE_DIR}/utils
    ${INCLUDE_DIR}/services
    ${INCLUDE_DIR}/handlers
    ${INCLUDE_DIR}/core
    ${SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}

    # ---------------------------------------------------
    # VectorNav
    # ---------------------------------------------------

    /usr/include

    # ---------------------------------------------------
    # Sony CrSDK
    # ---------------------------------------------------

    ${CRSDK_INCLUDE_DIR}

    # ---------------------------------------------------
    # Hesai SDK
    # ---------------------------------------------------

    ${HESAI_SDK_ROOT}/driver
    ${HESAI_SDK_ROOT}/libhesai
    ${HESAI_SDK_ROOT}/libhesai/Common/include
    ${HESAI_SDK_ROOT}/libhesai/Container/include
    ${HESAI_SDK_ROOT}/libhesai/Lidar
    ${HESAI_SDK_ROOT}/libhesai/Logger/include
    ${HESAI_SDK_ROOT}/libhesai/PtcClient/include
    ${HESAI_SDK_ROOT}/libhesai/PtcParser
    ${HESAI_SDK_ROOT}/libhesai/PtcParser/include
    ${HESAI_SDK_ROOT}/libhesai/Source/include
    ${HESAI_SDK_ROOT}/libhesai/UdpParser
    ${HESAI_SDK_ROOT}/libhesai/UdpParser/include
    ${HESAI_SDK_ROOT}/libhesai/UdpProtocol

    # ---------------------------------------------------
    # ZMQ
    # ---------------------------------------------------

    ${ZMQ_INCLUDE_DIRS}

    # ---------------------------------------------------
    # CURL
    # ---------------------------------------------------

    ${CURL_INCLUDE_DIRS}
)

# =======================================================
# Link Libraries
# =======================================================

target_link_libraries(${PROJECT_NAME} PRIVATE

    # ---------------------------------------------------
    # Sensor SDKs
    # ---------------------------------------------------

    ${VN_LIB}

    # Sony CrSDK
    ${CR_CORE}
    ${CR_PTP_USB}

    # Optional Sony libs
    ${CR_PTP_IP}
    ${CR_MONITOR}
    ${CR_MONITOR_PF}

    # Hesai
    hesai_sdk_lib

    # PCAP
    ${PCAP_LIB}

    # ---------------------------------------------------
    # OpenCV
    # ---------------------------------------------------

    ${OpenCV_LIBS}

    # ---------------------------------------------------
    # Network / Security
    # ---------------------------------------------------

    CURL::libcurl
    OpenSSL::SSL
    OpenSSL::Crypto

    # ---------------------------------------------------
    # AWS
    # ---------------------------------------------------

    aws-cpp-sdk-s3
    aws-cpp-sdk-core

    # ---------------------------------------------------
    # ZMQ
    # ---------------------------------------------------

    ${ZMQ_LIBRARIES}

    # ---------------------------------------------------
    # System
    # ---------------------------------------------------

    pthread
    stdc++fs
    ZLIB::ZLIB
)

# =======================================================
# Runtime RPATH (FIXED - matches working sony-camera)
# =======================================================

set_target_properties(${PROJECT_NAME} PROPERTIES
    BUILD_WITH_INSTALL_RPATH TRUE
    INSTALL_RPATH "\$ORIGIN/../lib:\$ORIGIN/../lib/crsdk"
)

# =======================================================
# Debug Info
# =======================================================

message(STATUS "--------------------------------------")
message(STATUS "Project: ${PROJECT_NAME}")
message(STATUS "C++ Standard: ${CMAKE_CXX_STANDARD}")
message(STATUS "CRSDK Include: ${CRSDK_INCLUDE_DIR}")
message(STATUS "CR Core: ${CR_CORE}")
message(STATUS "CR PTP USB: ${CR_PTP_USB}")
message(STATUS "CrDebugString: ${CR_DEBUG_SOURCES}")
message(STATUS "--------------------------------------")
