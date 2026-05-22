/**
 * 
 * Strategy:
 * 1. On login: Auto-download 5 most recent projects
 * 2. On project open: Lazy-download if map doesn't exist
 * 
 * This approach is faster and only downloads what's actually needed.
 */

// Store project-to-map links in memory and localStorage
const PROJECT_MAP_LINKS_KEY = 'rpv_project_map_links';
const MAX_INITIAL_AUTO_DOWNLOAD = 5; // Download 5 most recent on login

// Download state tracking
let isDownloadInProgress = false;
let currentDownloadProject = null;

async function processProjectsForAutoDownload(projects, token) {
    console.log('[Auto-Download] Processing', projects.length, 'projects');
    
    // Only process if we're online
    if (!navigator.onLine) {
        console.log('[Auto-Download] Offline - skipping auto-download');
        return;
    }
    
    // Load existing project-map links
    const links = getProjectMapLinks();
    
    // Filter projects that need downloading (have boundary, no map yet)
    const projectsNeedingMaps = await filterProjectsNeedingMaps(projects, links, token);
    
    if (projectsNeedingMaps.length === 0) {
        console.log('[Auto-Download] All projects already have maps');
        return;
    }
    
    console.log('[Auto-Download] Found', projectsNeedingMaps.length, 'projects needing maps');
    
    // Sort by most recent (updatedAt or createdAt)
    const sortedProjects = projectsNeedingMaps.sort((a, b) => {
        const dateA = new Date(a.updatedAt || a.createdAt || 0);
        const dateB = new Date(b.updatedAt || b.createdAt || 0);
        return dateB - dateA; // Descending (newest first)
    });
    
    // Take only first 5 most recent
    const projectsToDownload = sortedProjects.slice(0, MAX_INITIAL_AUTO_DOWNLOAD);
    const remainingCount = sortedProjects.length - projectsToDownload.length;
    
    console.log('[Auto-Download] Auto-downloading', projectsToDownload.length, 'most recent projects');
    if (remainingCount > 0) {
        console.log('[Auto-Download]', remainingCount, 'projects will be lazy-loaded when opened');
    }
    
    // Show notification
    if (projectsToDownload.length > 0) {
        showInitialDownloadNotification(projectsToDownload.length, remainingCount);
    }
    
    // Download the selected projects in sequence
    for (const project of projectsToDownload) {
        try {
            await downloadProjectMap(project, token, links);
        } catch (error) {
            console.error('[Auto-Download] Failed to download', project.name, error);
            // Continue with next project even if one fails
        }
    }
    
    // Save updated links
    saveProjectMapLinks(links);
    
    console.log('[Auto-Download] Initial download complete');
}

async function lazyDownloadMapForProject(projectId, project, token) {
    // Check if we're online
    if (!navigator.onLine) {
        console.log('[Lazy-Download] Offline - cannot download map');
        return false;
    }
    
    // Load existing links
    const links = getProjectMapLinks();
    
    // Check if already has map
    if (links[projectId]) {
        const mapExists = await checkOfflineMapExists(links[projectId].mapId, token);
        if (mapExists) {
            console.log('[Lazy-Download] Map already exists for project:', project.name);
            return false;
        }
        // Link invalid, remove
        delete links[projectId];
    }
    
    // Check if project has boundary
    if (!project.boundary || 
        !project.boundary.coordinates || 
        project.boundary.type !== 'Polygon') {
        console.log('[Lazy-Download] Project has no boundary:', project.name);
        return false;
    }
    
    // Check if already downloading
    if (isDownloadInProgress) {
        console.log('[Lazy-Download] Download already in progress');
        showToast('Another map is currently downloading. Please wait...');
        return false;
    }
    
    console.log('[Lazy-Download] Starting download for:', project.name);
    
    // Show loading indicator
    showLazyDownloadProgress(project.name);
    
    try {
        await downloadProjectMap(project, token, links);
        saveProjectMapLinks(links);
        
        hideLazyDownloadProgress();
        showToast(`✓ ${project.name} ready for offline use`);
        
        return true;
        
    } catch (error) {
        console.error('[Lazy-Download] Failed:', error);
        hideLazyDownloadProgress();
        showToast(`⚠ Failed to prepare ${project.name} for offline use`);
        return false;
    }
}

async function filterProjectsNeedingMaps(projects, links, token) {
    const needingMaps = [];
    
    for (const project of projects) {
        // Must have boundary
        if (!project.boundary || 
            !project.boundary.coordinates || 
            project.boundary.type !== 'Polygon') {
            continue;
        }
        
        const projectId = project._id;
        
        // Check if already has linked map
        if (links[projectId]) {
            const mapExists = await checkOfflineMapExists(links[projectId].mapId, token);
            if (mapExists) {
                continue; // Map exists
            } else {
                delete links[projectId]; // Link invalid, need to re-download
            }
        }
        
        // Check if map with project name already exists
        const existingMap = await findOfflineMapByName(project.name, token);
        if (existingMap) {
            // Link existing map instead of downloading
            links[projectId] = {
                mapId: existingMap.id,
                mapName: existingMap.name,
                linkedAt: new Date().toISOString(),
                autoDownloaded: false
            };
            saveProjectMapLinks(links);
            continue;
        }
        
        needingMaps.push(project);
    }
    
    return needingMaps;
}

async function downloadProjectMap(project, token, links) {
    isDownloadInProgress = true;
    currentDownloadProject = project.name;
    
    try {
        const mapId = await autoDownloadMapForProject(project, token);
        
        // Link the map to the project
        links[project._id] = {
            mapId: mapId,
            mapName: project.name,
            linkedAt: new Date().toISOString(),
            autoDownloaded: true
        };
        
        console.log('[Download] Successfully downloaded and linked map for', project.name);
        
    } finally {
        isDownloadInProgress = false;
        currentDownloadProject = null;
    }
}

async function autoDownloadMapForProject(project, token) {
    const projectName = project.name;
    const boundary = project.boundary;
    
    // Extract coordinates from boundary
    const coordinates = boundary.coordinates[0]; // Get outer ring
    
    // Determine appropriate zoom levels based on boundary size
    const bounds = calculateBounds(coordinates);
    const area = calculateArea(bounds);
    
    // Auto-select zoom levels based on area
    let minZoom = 12;
    let maxZoom = 18;
    
    if (area > 100) { // Large area (>100 sq km)
        minZoom = 11;
        maxZoom = 15;
    } else if (area < 10) { // Small area (<10 sq km)
        minZoom = 13;
        maxZoom = 17;
    }
    
    console.log('[Download] Project area:', area.toFixed(2), 'sq km, zoom:', minZoom, '-', maxZoom);
    
    // Prepare download request
    const downloadPayload = {
        name: projectName,
        coordinates: coordinates,
        minZoom: minZoom,
        maxZoom: maxZoom,
        style: 'satellite-v9', // Default to satellite for better pole visibility
        auto_downloaded: true,
        source_project_id: project._id
    };
    
    const response = await fetch('/offline-map/download', {
        method: 'POST',
        headers: {
            'Content-Type': 'application/json',
            'Authorization': 'Bearer ' + token
        },
        body: JSON.stringify(downloadPayload)
    });
    
    if (!response.ok) {
        throw new Error('Failed to start map download: ' + response.status);
    }
    
    const data = await response.json();
    const mapId = data.id;
    
    console.log('[Download] Download started, map ID:', mapId);
    
    // Wait for download to complete
    await waitForDownloadCompletion(mapId, projectName, token);
    
    return mapId;
}

async function waitForDownloadCompletion(mapId, projectName, token) {
    const maxAttempts = 120; // 10 minutes max (5s intervals)
    let attempts = 0;
    
    while (attempts < maxAttempts) {
        await new Promise(resolve => setTimeout(resolve, 5000)); // Wait 5 seconds
        attempts++;
        
        try {
            const response = await fetch('/offline-map/list', {
                headers: { 'Authorization': 'Bearer ' + token }
            });
            
            if (!response.ok) {
                throw new Error('Failed to fetch map list');
            }
            
            const maps = await response.json();
            const map = maps.find(m => m.id === mapId);
            
            if (!map) {
                throw new Error('Map not found in list');
            }
            
            const progress = map.downloadProgress || 0;
            const status = map.status || 'downloading';
            
            console.log('[Download]', projectName, '-', status, progress.toFixed(0) + '%');
            
            // Update UI if this is current download
            if (currentDownloadProject === projectName) {
                updateDownloadProgress(projectName, progress, status);
            }
            
            if (status === 'completed') {
                console.log('[Download] Completed:', projectName);
                return;
            } else if (status === 'failed' || status === 'cancelled') {
                throw new Error('Download failed: ' + status);
            }
            
        } catch (error) {
            console.error('[Download] Error checking status:', error);
            throw error;
        }
    }
    
    throw new Error('Download timeout');
}

async function checkOfflineMapExists(mapId, token) {
    try {
        const response = await fetch('/offline-map/list', {
            headers: { 'Authorization': 'Bearer ' + token }
        });
        
        if (!response.ok) return false;
        
        const maps = await response.json();
        return maps.some(m => m.id === mapId && m.status === 'completed');
    } catch (error) {
        console.error('[Auto-Download] Error checking map existence:', error);
        return false;
    }
}

async function findOfflineMapByName(name, token) {
    try {
        const response = await fetch('/offline-map/list', {
            headers: { 'Authorization': 'Bearer ' + token }
        });
        
        if (!response.ok) return null;
        
        const maps = await response.json();
        const map = maps.find(m => m.name === name && m.status === 'completed');
        return map || null;
    } catch (error) {
        console.error('[Auto-Download] Error finding map by name:', error);
        return null;
    }
}

function getProjectMapLinks() {
    try {
        const stored = localStorage.getItem(PROJECT_MAP_LINKS_KEY);
        return stored ? JSON.parse(stored) : {};
    } catch (error) {
        console.error('[Auto-Download] Error loading links:', error);
        return {};
    }
}

function saveProjectMapLinks(links) {
    try {
        localStorage.setItem(PROJECT_MAP_LINKS_KEY, JSON.stringify(links));
    } catch (error) {
        console.error('[Auto-Download] Error saving links:', error);
    }
}

function getLinkedMapForProject(projectId) {
    const links = getProjectMapLinks();
    return links[projectId] ? links[projectId].mapId : null;
}

function calculateBounds(coordinates) {

    // Ensuring coordinates is an array
    if (!coordinates || !Array.isArray(coordinates)) {
        console.error('[Download] Invalid coordinates:', coordinates);
        return { minLng: 0, maxLng: 0, minLat: 0, maxLat: 0 };
    }

    let minLng = Infinity, maxLng = -Infinity;
    let minLat = Infinity, maxLat = -Infinity;
    
    coordinates.forEach(([lng, lat]) => {
        minLng = Math.min(minLng, lng);
        maxLng = Math.max(maxLng, lng);
        minLat = Math.min(minLat, lat);
        maxLat = Math.max(maxLat, lat);
    });
    
    return { minLng, maxLng, minLat, maxLat };
}

function calculateArea(bounds) {
    const { minLng, maxLng, minLat, maxLat } = bounds;
    
    // Rough approximation using lat/lng degrees
    // 1 degree ≈ 111 km at equator
    const width = (maxLng - minLng) * 111 * Math.cos(minLat * Math.PI / 180);
    const height = (maxLat - minLat) * 111;
    
    return width * height;
}

function showInitialDownloadNotification(downloadCount, remainingCount) {
    if (typeof showToast === 'function') {
        let message = `Preparing ${downloadCount} most recent project${downloadCount > 1 ? 's' : ''} for offline use`;
        if (remainingCount > 0) {
            message += ` (${remainingCount} more will load on-demand)`;
        }
        showToast(message);
    }
}

function showLazyDownloadProgress(projectName) {
    let indicator = document.getElementById('lazyDownloadIndicator');
    
    if (!indicator) {
        indicator = document.createElement('div');
        indicator.id = 'lazyDownloadIndicator';
        indicator.className = 'lazy-download-indicator';
        indicator.innerHTML = `
            <div class="lazy-download-content">
                <div class="lazy-download-spinner"></div>
                <div class="lazy-download-text">
                    <div class="lazy-download-title">Preparing for offline use</div>
                    <div class="lazy-download-project" id="lazyDownloadProject"></div>
                    <div class="lazy-download-status" id="lazyDownloadStatus">Starting...</div>
                </div>
            </div>
        `;
        document.body.appendChild(indicator);
    }
    
    document.getElementById('lazyDownloadProject').textContent = projectName;
    document.getElementById('lazyDownloadStatus').textContent = 'Starting...';
    
    indicator.style.display = 'block';
}

function updateDownloadProgress(projectName, progress, status) {
    const statusEl = document.getElementById('lazyDownloadStatus');
    if (statusEl) {
        statusEl.textContent = `${Math.round(progress)}% - ${status}`;
    }
}

function hideLazyDownloadProgress() {
    const indicator = document.getElementById('lazyDownloadIndicator');
    if (indicator) {
        setTimeout(() => {
            indicator.style.display = 'none';
        }, 2000);
    }
}


if (typeof module !== 'undefined' && module.exports) {
    module.exports = {
        processProjectsForAutoDownload,
        lazyDownloadMapForProject,
        getLinkedMapForProject,
        getProjectMapLinks
    };
}