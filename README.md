# Ropoli_Headless

This is the firmware that runs the Ropoli v2 headless and streams the data to the Android application.
Use Ubuntu 22.04 LTS for this code.

## System Requirements

- **Device**: Cyber X1
- **Storage**: 512 GB
- **Operating System**: Ubuntu 22.04 LTS

## Ubuntu 22.04 Setup on the Cyber X1

### Install Ubuntu 22.04 LTS

The Cyber X1 ships with Windows 11 Pro. To install Ubuntu:

1. Download Ubuntu 22.04.x LTS Desktop or Server ISO (amd64)
2. Create a bootable USB drive (using Rufus, Balena Etcher, or dd)
3. Plug the USB drive into the Cyber X1 and boot from it (press F7 or Del for BIOS boot menu)
4. Install Ubuntu, choosing to erase Windows or dual-boot as needed
5. After installation, verify:
    ```bash
    uname -m
    ```
    Should output `x86_64`

For headless deployment, Ubuntu Server (no GUI) is lighter and better suited. You can SSH in for all operations.

### Install Required Packages

```bash
sudo apt update
sudo apt install -y autoconf libtool libudev-dev gcc g++ make cmake unzip libxml2-dev
```

Optional - for live view display with OpenCV (only if Cyber X1 is connected to a monitor):
```bash
sudo apt install -y libopencv-dev
```

Optional - for network streaming of live view:
```bash
sudo apt install -y ffmpeg gstreamer1.0-tools gstreamer1.0-plugins-good
```

### Configure USB Bulk Transfer Buffer (Critical)

The default USB buffer (16MB) is too small for reliable 61MP image transfer. Increase to 150MB:

1. Edit GRUB configuration:
    ```bash
    sudo nano /etc/default/grub
    ```

2. Find this line:
    ```
    GRUB_CMDLINE_LINUX_DEFAULT="quiet splash"
    ```
    Change it to:
    ```
    GRUB_CMDLINE_LINUX_DEFAULT="quiet splash usbcore.usbfs_memory_mb=150"
    ```

3. Update GRUB and reboot:
    ```bash
    sudo update-grub
    sudo reboot
    ```

4. Verify after reboot:
    ```bash
    cat /sys/module/usbcore/parameters/usbfs_memory_mb
    ```
    Expected output: `150`

    If you see `16`, GRUB did not apply the parameter. Double-check the syntax in `/etc/default/grub` - the parameter must be inside the quotes, on the same line.

### USB Permissions (udev Rule)

By default, USB device access requires root. Create a udev rule for the ILX-LR1 so your user account can access it:

1. Find the camera's USB vendor/product ID:
    ```bash
    lsusb | grep Sony
    ```
    You should see something like: `Bus 001 Device 005: ID 054c:0c34 Sony Corp.`

2. Create a udev rule:
    ```bash
    sudo nano /etc/udev/rules.d/99-sony-camera.rules
    ```
    Add this line (replace `054c` and `0c34` with your actual IDs):
    ```
    SUBSYSTEM=="usb", ATTR{idVendor}=="054c", ATTR{idProduct}=="0c34", MODE="0666"
    ```

3. Reload udev and replug the camera:
    ```bash
    sudo udevadm control --reload-rules
    sudo udevadm trigger
    ```

Now you can run RemoteCli without sudo.

### Enable SSH for Headless Access

```bash
sudo apt install -y openssh-server
sudo systemctl enable ssh
sudo systemctl start ssh
```

Check the status to verify it is running:
```bash
sudo systemctl status ssh
```

Find the device IP address:
```bash
ip a
```
Look under your active interface (e.g., `enp*` for Ethernet or `wlp*` for Wi-Fi).

Connect from another machine:
```bash
ssh hcr@<cyber-x1-ip-address>
```

## Installation

### Run the install script

The install script creates the `BMS_files` directory on the Desktop, installs all system dependencies (including aws-sdk-cpp and jwt-cpp), and prepares the build directory.

```bash
chmod +x install.sh
./install.sh
```

**Note:** The install script does not install the Sony CrSDK, Hesai LiDAR SDK, VectorNav SDK, or Node.js. These must be installed manually before building (see SDK Installation and Stream Server sections below).

### Create Required Directories

Create the offline maps directory that will be used for storing map data:
```bash
mkdir -p ~/Ropoli_Headless/web/offline-maps
chmod 755 ~/Ropoli_Headless/web/offline-maps
```

## Nginx Static File Server Setup on board

### Prerequisites

- Basic familiarity with the terminal and text editors.

### Steps

#### 1. Install Nginx

1. Update the package lists:
    ```bash
    sudo apt update
    ```
2. Install Nginx:
    ```bash
    sudo apt install nginx
    ```

#### 2. Set Up the Directory

1. Create a symbolic link to the `BMS_files` directory in the Nginx root directory:
    ```bash
    sudo ln -s /home/hcr/Desktop/BMS_files /var/www/html/downloads
    ```

#### 3. Configure Nginx

1. Open the Nginx default configuration file for editing:
    ```bash
    sudo nano /etc/nginx/sites-available/default
    ```
2. Modify the server block to include the following configuration:
    ```nginx
    server {
        listen 80 default_server;
        listen [::]:80 default_server;

        root /var/www/html;

        index index.html index.htm index.nginx-debian.html;

        server_name _;

        location /downloads/{
            alias /home/hcr/Desktop/BMS_files/;
            autoindex on;
            try_files $uri $uri/ =404;
        }

        location / {
            try_files $uri $uri/ =404;
        }
    }
    ```

#### 4. Adjust Permissions

1. Change the ownership of the `BMS_files` directory to the `www-data` user:
    ```bash
    sudo chown -R www-data:www-data /home/hcr/Desktop/BMS_files
    ```
2. Set appropriate permissions for the directory and its contents:
    ```bash
    sudo chmod -R 775 /home/hcr/Desktop/BMS_files
    ```
3. Ensure that the `Desktop` and `hcr` directories have the correct permissions:
    ```bash
    sudo chmod 755 /home/hcr/Desktop
    sudo chmod 755 /home/hcr
    ```

#### 5. Test the Nginx Configuration

1. Test the Nginx configuration for syntax errors:
    ```bash
    sudo nginx -t
    ```
2. If the test is successful, restart Nginx to apply the changes:
    ```bash
    sudo systemctl restart nginx
    ```

#### 6. Verify the Setup

1. Open a web browser and navigate to:
    ```plaintext
    http://<your-ip>/downloads
    ```
2. You should see the contents of the `BMS_files` directory. You can also test by accessing a specific file directly:
    ```plaintext
    http://<your-ip>/downloads/yourfile.txt
    ```

### Troubleshooting

- **Permission Denied Errors**: Ensure the `nginx` user (usually `www-data`) has read permissions to all directories leading to `BMS_files`.
- **Configuration Errors**: Double-check the Nginx configuration file for syntax errors or misconfigurations.
- **Logs**: Check the Nginx error logs for detailed error messages:
    ```bash
    sudo tail -f /var/log/nginx/error.log
    ```

### Additional Notes

- **Security**: Be cautious when serving files from directories within the home directory. Ensure no sensitive files are exposed.
- **Customization**: Adjust the Nginx configuration as needed for additional features or security settings.

## SDK Installation

The install script handles system dependencies, aws-sdk-cpp, and jwt-cpp. The following SDKs need to be installed manually before building Ropoli_Headless.

### 1. Install Sony Camera Remote SDK (CrSDK)

Download CrSDK (Linux 64-bit PC package) from Sony's Camera Remote SDK page. Then:

1. Extract the SDK:
    ```bash
    mkdir -p ~/camera-sdk && cd ~/camera-sdk
    unzip CrSDK_*.zip
    cd CrSDK_*/
    unzip RemoteCli.zip
    cd RemoteCli
    ```

2. Build with CMake:
    ```bash
    mkdir build && cd build
    cmake -DCMAKE_BUILD_TYPE=Release ..
    cmake --build .
    ```

3. Verify the build:
    ```bash
    chmod +x RemoteCli
    ./RemoteCli
    ```
    If the ILX-LR1 is connected and powered, it should appear in the enumerated camera list. The output will show the camera model and its USB serial number.

### 2. Install Hesai LiDAR SDK 2.0

1. Clone the repository:
    ```bash
    cd ~
    git clone --recurse-submodules https://github.com/HesaiTechnology/HesaiLidar_SDK_2.0.git
    ```

2. Build the SDK:
    ```bash
    cd ~/HesaiLidar_SDK_2.0
    mkdir -p build && cd build
    cmake -DCMAKE_BUILD_TYPE=Release ..
    make -j$(nproc)
    ```

### 3. Install VectorNav SDK

1. Extract the VectorNav SDK archive to your home directory so it is located at:
    ```
    ~/vectornav-sdk-1-2-0/
    ```

2. Verify the structure:
    ```bash
    ls ~/vectornav-sdk-1-2-0/cpp/
    ```
    You should see `CMakeLists.txt`, `include`, `src`, `plugins`, etc.

    The SDK is built as a subdirectory by the Ropoli_Headless CMake project, so no separate build step is needed.

### 4. Create env.js in /web folder

1. Navigate to the web directory:
    ```bash
    cd ~/Ropoli_Headless/web/
    ```

2. Create and populate the env.js file:
    ```bash
    nano env.js
    ```
3. Include the Mapbox token, server id and Hardware Id:
    ```javascript
    window.APP_ENV = {
        MAPBOX_TOKEN: "pk.xxxx",
        SERVER_URL: "https://ropoli.centillionnetworks.in",
        CAMERA_ID: "eg:HC001"
    };
    ```

## Building and Running Ropoli_Headless

### Step 1: Configure Environment Variables

Create a secure environment file:

```bash
sudo mkdir -p /etc/ropoli
sudo nano /etc/ropoli/ropoli.env
```

Add your environment variables (replace with your actual values):
```
OFFLINE_USER_EMAIL=test@ropoli.com
OFFLINE_USER_PASSWORD=test1234
AWS_ACCESS_KEY_ID=Axxxxx
AWS_SECRET_ACCESS_KEY=xxxxxx
AWS_DEFAULT_REGION=ap-south-1
S3_BUCKET=poleviewer
MAPBOX_TOKEN=xxx
JWT_SECRET=default_secret
cameraId=<fill_hardware_id>
SERVER_URL=xxxxx
```

Secure the file:
```bash
sudo chmod 600 /etc/ropoli/ropoli.env
sudo chown root:root /etc/ropoli/ropoli.env
```

### Step 2: Build the Project

```bash
cd ~/Ropoli_Headless/build/
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j4
```

### Step 3: Set Up the Stream Server

Install Node.js v18+ and stream server dependencies:

```bash
# Install Node.js v18 via NodeSource
sudo apt update && sudo apt install -y curl
curl -fsSL https://deb.nodesource.com/setup_18.x | sudo -E bash -
sudo apt-get install -y nodejs
node -v  # must be v18.x.x or higher

# Install ZeroMQ development libraries
sudo apt install -y libzmq3-dev

# Install Node.js packages
cd ~/Ropoli_Headless/stream_server
npm install express socket.io@4 zeromq
```

### Step 4: Start the Stream Server

```bash
cd ~/Ropoli_Headless/stream_server
npm start
```

### Step 5: Run Ropoli-Headless

In a separate terminal:
```bash
cd ~/Ropoli_Headless/build/
./Ropoli-Headless
```

## System Configuration

### Hotspot Configuration

This section describes how to configure a system-wide Wi-Fi hotspot that starts automatically on boot and is available to all users.

#### Create a System-Wide Hotspot Profile

1. Create the configuration file:

```bash
sudo nano /etc/NetworkManager/system-connections/Hotspot.nmconnection
```

2. Paste the following configuration (adjust `interface-name` if your Wi-Fi interface differs from `wlp4s0`):

```ini
[connection]
id=Hotspot
uuid=2e9c9e9b-9721-4ac1-95c0-1431e32a0669
type=wifi
autoconnect=true
interface-name=wlp4s0
permissions=

[wifi]
mode=ap
ssid=ropoli_new
band=bg
channel=6

[wifi-security]
key-mgmt=wpa-psk
psk=kkkkkkkk

[ipv4]
method=shared

[ipv6]
method=ignore
```

3. Set the correct permissions:

```bash
sudo chmod 600 /etc/NetworkManager/system-connections/Hotspot.nmconnection
sudo chown root:root /etc/NetworkManager/system-connections/Hotspot.nmconnection
```

4. Reload NetworkManager to pick up the new configuration:

```bash
sudo nmcli connection reload
```

5. Test the hotspot:

```bash
sudo nmcli connection up Hotspot
```

6. Ensure the hotspot starts at boot:

```bash
sudo nmcli connection modify Hotspot connection.autoconnect yes
```

#### Notes

- This setup ensures the hotspot is active at system boot, even before any user logs in.
- You can check your active connections using `nmcli connection show`.

---

### Ensure All Devices Can Connect to the Hotspot

Follow this workflow to ensure your hotspot is configured with secure **WPA2-PSK (RSN + AES/CCMP)** settings so all devices can connect reliably.

#### 1. List Available Connections
```bash
nmcli connection show
nmcli connection show Hotspot
nmcli -f 802-11-wireless-security connection show Hotspot
```
If it only shows wpa-psk with no proto/pairwise/group, proceed to fix.

#### 2. Force WPA2-PSK (RSN + AES/CCMP) explicitly:

```bash
nmcli connection modify Hotspot 802-11-wireless-security.proto rsn
nmcli connection modify Hotspot 802-11-wireless-security.pairwise ccmp
nmcli connection modify Hotspot 802-11-wireless-security.group ccmp
```

#### 3. Apply the changes by restarting the connection:

```bash
nmcli connection down Hotspot && nmcli connection up Hotspot
```

#### 4. Verify changes

```bash
nmcli -f 802-11-wireless-security connection show Hotspot
```

#### 5. Should now display:

```bash
802-11-wireless-security.key-mgmt: wpa-psk
802-11-wireless-security.proto:    rsn
802-11-wireless-security.pairwise: ccmp
802-11-wireless-security.group:    ccmp
```
Remove the saved Hotspot and reconnect to Ropoli's Hotspot.

---

### Configure Local DNS for poleviewer Access (Friendly URL)

This section enables users connected to the hotspot to access the Ropoli web app via `http://poleviewer/login` instead of `<ip>:9090/login`.

It works fully offline and online, with automatic redirection to `/login` for any mistyped URL.

#### 1. Enable NetworkManager's dnsmasq

Edit the configuration:
```bash
sudo nano /etc/NetworkManager/NetworkManager.conf
```
Ensure it contains:
```bash
[main]
plugins=ifupdown,keyfile
dns=dnsmasq
```
Restart:
```bash
sudo systemctl restart NetworkManager
```

#### 2. Add Local DNS Mapping

Create a new dnsmasq configuration file:
```bash
sudo mkdir -p /etc/NetworkManager/dnsmasq.d
sudo nano /etc/NetworkManager/dnsmasq.d/poleviewer.conf
```
Add:
```bash
address=/poleviewer/<ip for example: 10.42.0.1>
```

**How to find your Cyber X1's hotspot IP (`<ip>`):**

Before using the `<ip>` placeholder above, verify the actual IP assigned to the hotspot interface (usually `wlp4s0`):

```bash
ip addr show wlp4s0 | grep "inet "
```

Example output:
```
inet 10.42.0.1/24 brd 10.42.0.255 scope global noprefixroute wlp4s0
```

In this case, use `10.42.0.1` as your IP. If you see a different IP (e.g., `10.42.1.1`), substitute that wherever `<ip>` is shown below.

Copy it to the hotspot's dnsmasq directory:
```bash
sudo cp /etc/NetworkManager/dnsmasq.d/poleviewer.conf /etc/NetworkManager/dnsmasq-shared.d/
```
Restart NetworkManager and the hotspot:
```bash
sudo systemctl restart NetworkManager
sudo nmcli connection down Hotspot
sudo nmcli connection up Hotspot
```
Reconnect your client device (phone/laptop) to the hotspot and test:
```bash
http://poleviewer/login
```

#### Optional: Force All Clients to Use Local DNS

Some devices (e.g. Android/iOS) may use hardcoded DNS like 8.8.8.8. To ensure all DNS queries resolve locally:
```bash
sudo iptables -t nat -A PREROUTING -p udp --dport 53 -j DNAT --to-destination <ip>
sudo iptables -t nat -A PREROUTING -p tcp --dport 53 -j DNAT --to-destination <ip>
sudo apt install -y iptables-persistent
sudo netfilter-persistent save
```

---

## Automatic Startup Service Configuration

This section describes how to configure the Ropoli system to automatically start the required services (stream server and Ropoli-Headless) on boot using systemd.

### Prerequisites

Ensure you have completed the Environment Configuration section and have:

- Secure environment file: `/etc/ropoli/ropoli.env` (created in the Configure Environment Variables section)
- Stream server directory: `~/Ropoli_Headless/stream_server/`
- Ropoli-Headless executable: `~/Ropoli_Headless/build/Ropoli-Headless`

---

### Step 1: Create Systemd Service Files

Create two systemd service template files in the Ropoli_Headless directory:

#### 1. Create the Stream Server Service File

```bash
nano ~/Ropoli_Headless/ropoli-stream@.service
```

Add the following content:

```bash
[Unit]
Description=Ropoli Stream Server (npm)
Wants=network-online.target NetworkManager-wait-online.service
After=network-online.target NetworkManager-wait-online.service

[Service]
Type=simple
User=%i
Group=%i
EnvironmentFile=/etc/ropoli/ropoli.env
Environment=PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
WorkingDirectory=/home/%i/Ropoli_Headless/stream_server
ExecStart=/usr/bin/npm start
Restart=on-failure
RestartSec=5s
UMask=0027
NoNewPrivileges=true
PrivateTmp=true
ProtectSystem=strict
ReadWritePaths=/home/%i/Ropoli_Headless

# Journal logging
StandardOutput=journal
StandardError=journal
SyslogIdentifier=ropoli-stream

[Install]
WantedBy=multi-user.target
```

#### 2. Create the Ropoli-Headless Service File

```bash
nano ~/Ropoli_Headless/ropoli-headless@.service
```

Add the following content:

```bash
[Unit]
Description=Ropoli Headless App
Wants=ropoli-stream@%i.service network-online.target NetworkManager-wait-online.service
After=ropoli-stream@%i.service network-online.target NetworkManager-wait-online.service

[Service]
Type=simple
User=%i
Group=%i
EnvironmentFile=/etc/ropoli/ropoli.env
Environment=PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
WorkingDirectory=/home/%i/Ropoli_Headless/build
ExecStart=/home/%i/Ropoli_Headless/build/Ropoli-Headless
Restart=on-failure
RestartSec=5s
UMask=0027
NoNewPrivileges=true
PrivateTmp=true
ProtectSystem=strict
ReadWritePaths=/home/%i/Ropoli_Headless /home/%i/Desktop/BMS_files

# Journal logging
StandardOutput=journal
StandardError=journal
SyslogIdentifier=ropoli-headless

[Install]
WantedBy=multi-user.target
```

---

### Step 2: Complete Setup

1. Setup the logging:
```bash
sudo mkdir -p /var/log/journal
sudo systemctl restart systemd-journald
```

2. Install the services:
```bash
cd ~/Ropoli_Headless/
sudo cp ropoli-*.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable NetworkManager-wait-online.service
```

3. Enable and start the services for your user:

Substitute `hcr` with your actual username (find out using `whoami`):
```bash
sudo systemctl enable ropoli-stream@hcr.service ropoli-headless@hcr.service
sudo systemctl start ropoli-stream@hcr.service ropoli-headless@hcr.service
```

---

### Step 3: Verify the Service Logs

```bash
journalctl -fu ropoli-stream@hcr.service -u ropoli-headless@hcr.service
```

### Step 4: Test Automatic Startup

Reboot the system to test automatic startup:

```bash
sudo reboot
```

---

## Documentation

### Doxygen Documentation
- Doxygen Documentation available in /docs/html/index.html
- If the documentation isn't fully populated please run this command in Ropoli-Headless folder where doxyfie is present
    ```bash
    doxygen
    ```
- This would regenerate and populate the documentation without building the code again.
- Feel free to modify the doxyfile (advance users only*)

## Accessing the Application

Connect to the Ropoli hardware through Wi-fi (with or without internet).
Once the application is running, you can access the web interface through your browser:

```bash
http://<device-ip>:9090
```

## Troubleshooting

If you encounter any issues during the installation or runtime, check the following logs:

- **Systemd service logs** (primary):
    ```bash
    journalctl -fu ropoli-stream@hcr.service
    journalctl -fu ropoli-headless@hcr.service
    ```
- Stream server logs: `/home/hcr/stream_server.log`
- Ropoli-Headless logs: `/home/hcr/ropoli_headless.log`
- Error logs: `/home/hcr/ropoli_error.log`
- Nginx error logs: `/var/log/nginx/error.log`

## Storage Management and Maintenance

The system includes automatic storage management with integrated cleanup for both projects and logs.

### Log Rotation
- **Main application log (log.txt)**: Rotates automatically at 10MB, compressed and archived
- **System logs**: Rotate at 10MB during maintenance runs
  - stream_server.log
  - ropoli_headless.log
  - ropoli_error.log
- **Systemd journal logs**: Persistent logging to `/var/log/journal/`, viewable via `journalctl`
- **Archive location**: `/home/hcr/Desktop/BMS_files/logs/`
- **Retention policy**: 
  - Keeps 10 most recent logs per type
  - Automatically deletes logs older than 60 days

### Project Cleanup
The system monitors storage usage and removes old synced project directories:

Under 1.5GB - No cleanup needed
1.5-3GB - Remove synced projects older than 45 days
3-4GB - Remove synced projects older than 30 days
Over 4GB - Remove synced projects older than 14 days

**Important notes:**
- Only project directories are deleted; `ropoli_data.json` is never modified
- Unsynced projects are never deleted
- System directories (logs, offline_*, backup_*) are protected

### When Maintenance Runs
Automatic maintenance runs during application runtime if:
- Storage usage exceeds 1.5GB
- Available space is less than 5GB
- More than 7 days since last maintenance run
- When manually triggered via API

Maintenance performs both project cleanup and system log rotation in a single coordinated operation.# Ropoli_BMS
# Ropoli_BMS
