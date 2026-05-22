#!/bin/bash
# Setup and build script for Ropoli_Headless

set -e

# Create BMS_files folder on Desktop and a log file
mkdir -p ~/Desktop/BMS_files
mkdir -p ~/Desktop/BMS_files/logs
chmod 755 ~/Desktop/BMS_files/logs
echo "Created the log file" > ~/Desktop/BMS_files/log.txt
chmod 644 ~/Desktop/BMS_files/log.txt

# Navigate to project directory
cd ~/Ropoli_Headless/ || { echo "Ropoli_Headless directory not found"; exit 1; }

# Clean previous build
rm -rf build/

# Create and navigate to build directory
mkdir build
cd build/ || exit

# Install necessary dependencies
sudo apt update
sudo apt install -y git cmake libopencv-dev gstreamer1.0-tools libgstreamer1.0-dev \
    libgstreamer-plugins-bad1.0-dev \
    gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-plugins-bad \
    gstreamer1.0-plugins-ugly gstreamer1.0-libav gstreamer1.0-x \
    gstreamer1.0-alsa gstreamer1.0-gl gstreamer1.0-gtk3 gstreamer1.0-qt5 gstreamer1.0-pulseaudio \
    libserialport-dev libpcl-dev doxygen nlohmann-json3-dev \
    libasio-dev nginx vtk7 libusb-1.0-0-dev libzmq3-dev graphviz jq \
    libpcap-dev libyaml-cpp-dev openssl libssl-dev libcurl4-openssl-dev zlib1g-dev

# Clone, build, and install aws-sdk-cpp if not already present
if [ ! -d "$HOME/aws-sdk-cpp" ]; then
    echo "Cloning aws-sdk-cpp..."
    git clone --recurse-submodules https://github.com/aws/aws-sdk-cpp.git "$HOME/aws-sdk-cpp"
fi

cd "$HOME/aws-sdk-cpp" || exit
mkdir -p build && cd build || exit

echo "Building aws-sdk-cpp..."
cmake .. -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local -DBUILD_ONLY="s3"
make -j$(nproc)
sudo cmake --install . --config Release

cd "$HOME/Ropoli_Headless/build" || exit

# Clone, build, and install jwt-cpp if not already present
if [ ! -d "$HOME/jwt-cpp" ]; then
    echo "Cloning jwt-cpp..."
    git clone https://github.com/Thalhammer/jwt-cpp.git "$HOME/jwt-cpp"
fi

cd "$HOME/jwt-cpp" || exit
mkdir -p build && cd build || exit

echo "Building jwt-cpp..."
cmake .. -DJWT_BUILD_TESTS=OFF -DJWT_BUILD_EXAMPLES=OFF
make -j$(nproc)
sudo make install

# Return to the project build directory
cd "$HOME/Ropoli_Headless/build" || exit

echo ""
echo "Dependencies setup complete."
echo ""
echo "Before building Ropoli-Headless, you still need to install manually:"
echo "  1. Sony Camera Remote SDK (CrSDK)"
echo "  2. Hesai LiDAR SDK 2.0"
echo "  3. VectorNav SDK"
echo "  4. Node.js v18+ (for stream server)"
echo ""
echo "See README.md for instructions."