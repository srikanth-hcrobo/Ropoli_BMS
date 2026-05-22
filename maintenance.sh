#!/bin/bash
# maintenance.sh - System log rotation for Ropoli (Yocto Embedded)

# =========================================================
# Determine log directory based on environment
# =========================================================

# Check for Yocto embedded environment first
if [ -d "/mnt/data/ropoli/BMS_files" ]; then
    LOG_DIR="/mnt/data/ropoli/BMS_files"
elif [ -n "$BMS_BASE_PATH" ] && [ -d "$BMS_BASE_PATH" ]; then
    LOG_DIR="$BMS_BASE_PATH"
elif [ -d "/home/rpi-ropoli/Desktop/Ropoli_files" ]; then
    LOG_DIR="/home/rpi-ropoli/Desktop/Ropoli_files"
else
    LOG_DIR="/tmp/ropoli_logs"
fi

# Create necessary directories
mkdir -p "$LOG_DIR/logs"
mkdir -p "$LOG_DIR"

MAINTENANCE_LOG="$LOG_DIR/logs/maintenance.log"

log_message() {
    echo "[$(date '+%Y-%m-%d %H:%M:%S')] $1" >> "$MAINTENANCE_LOG"
}

get_size_mb() {
    if [ -f "$1" ]; then
        stat -c%s "$1" 2>/dev/null | awk '{print int($1/1024/1024)}'
    else
        echo "0"
    fi
}

rotate_oversized_logs() {
    log_message "Checking for oversized system logs..."
    
    # List of system logs to check (Yocto paths)
    SYSTEM_LOGS=(
        "/var/log/ropoli-stream.log"
        "/var/log/ropoli-headless.log"
        "$LOG_DIR/logs/ropoli_error.log"
        "/var/log/nginx/error.log"
        "/var/log/nginx/access.log"
    )
    
    for LOG_FILE in "${SYSTEM_LOGS[@]}"; do
        if [ -f "$LOG_FILE" ]; then
            LOG_SIZE_MB=$(get_size_mb "$LOG_FILE")
            
            if [ "$LOG_SIZE_MB" -gt 10 ]; then
                TIMESTAMP=$(date +%Y%m%d_%H%M%S)
                LOG_NAME=$(basename "$LOG_FILE" .log)
                
                # Copy and compress the log
                if cp "$LOG_FILE" "$LOG_DIR/logs/${LOG_NAME}_${TIMESTAMP}.log"; then
                    gzip "$LOG_DIR/logs/${LOG_NAME}_${TIMESTAMP}.log" 2>/dev/null
                    
                    # Truncate original log
                    > "$LOG_FILE"
                    
                    log_message "Rotated $LOG_FILE (${LOG_SIZE_MB}MB)"
                else
                    log_message "ERROR: Failed to rotate $LOG_FILE"
                fi
            fi
        fi
    done
    
    # Clean up old compressed logs - keep last 10
    log_message "Cleaning up old system logs..."
    for LOG_TYPE in "ropoli-stream" "ropoli-headless" "ropoli_error" "error" "access"; do
        LOG_COUNT=$(find "$LOG_DIR/logs" -name "${LOG_TYPE}_*.log.gz" 2>/dev/null | wc -l)
        
        if [ "$LOG_COUNT" -gt 10 ]; then
            find "$LOG_DIR/logs" -name "${LOG_TYPE}_*.log.gz" -type f 2>/dev/null | \
                sort -r | \
                tail -n +11 | \
                xargs rm -f 2>/dev/null
            
            log_message "Cleaned up old ${LOG_TYPE} logs"
        fi
    done
}

# Generate storage summary
generate_storage_summary() {
    # Get storage statistics
    TOTAL_SIZE_MB=$(du -sm "$LOG_DIR" 2>/dev/null | cut -f1)
    AVAILABLE_GB=$(df --output=avail -BG "$LOG_DIR" 2>/dev/null | tail -n1 | sed 's/[^0-9]//g')
    
    # Count projects and images
    PROJECT_COUNT=$(find "$LOG_DIR" -maxdepth 1 -type d -name "proj_*" 2>/dev/null | wc -l)
    IMAGE_COUNT=$(find "$LOG_DIR/images" -name "*.JPG" -o -name "*.jpg" 2>/dev/null | wc -l)
    LOG_COUNT=$(find "$LOG_DIR/logs" -name "*.gz" 2>/dev/null | wc -l)
    
    # Write summary
    {
        echo "=========================================="
        echo "Storage Summary - $(date)"
        echo "=========================================="
        echo "Log directory: $LOG_DIR"
        echo "Total used: ${TOTAL_SIZE_MB}MB"
        echo "Available: ${AVAILABLE_GB}GB"
        echo "Projects: $PROJECT_COUNT"
        echo "Images: $IMAGE_COUNT"
        echo "Archived logs: $LOG_COUNT"
        echo "=========================================="
    } > "$LOG_DIR/logs/storage_summary.txt"
    
    log_message "Storage: ${TOTAL_SIZE_MB}MB used, ${AVAILABLE_GB}GB available, $PROJECT_COUNT projects, $IMAGE_COUNT images, $LOG_COUNT archived logs"
}

# Clean up old images (older than 30 days)
cleanup_old_images() {
    log_message "Cleaning up old images..."
    
    if [ -d "$LOG_DIR/images" ]; then
        # Delete images older than 30 days
        find "$LOG_DIR/images" -name "*.JPG" -o -name "*.jpg" -type f -mtime +30 -delete 2>/dev/null
        DELETED_COUNT=$(find "$LOG_DIR/images" -name "*.JPG" -o -name "*.jpg" -type f -mtime +30 2>/dev/null | wc -l)
        log_message "Deleted $DELETED_COUNT images older than 30 days"
    fi
}

# Check disk space and alert if low
check_disk_space() {
    if [ -n "$AVAILABLE_GB" ] && [ "$AVAILABLE_GB" -lt 2 ]; then
        log_message "WARNING: Low disk space! Only ${AVAILABLE_GB}GB available"
        
        # Create alert file
        {
            echo "WARNING: Low disk space on Ropoli device"
            echo "Available space: ${AVAILABLE_GB}GB"
            echo "Please free up space by deleting old images or logs"
        } > "$LOG_DIR/logs/disk_space_warning.txt"
    fi
}

main() {
    # Create log directory if it doesn't exist
    mkdir -p "$LOG_DIR/logs"
    
    log_message "=========================================="
    log_message "System log maintenance started"
    log_message "Log directory: $LOG_DIR"
    log_message "=========================================="
    
    # Run maintenance tasks
    rotate_oversized_logs
    generate_storage_summary
    cleanup_old_images
    check_disk_space
    
    log_message "System log maintenance completed"
    log_message "=========================================="
}

# Run main function
main
