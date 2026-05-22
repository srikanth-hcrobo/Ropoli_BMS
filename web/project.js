let uploadedFiles = [];  
let map;
let markers = [];
let currentMarker = null;
let satelliteUpdateInterval = null;
let currentSatelliteCount = 0;
let currentTab = 'basicInfo';
let isBottomPanelExpanded = false;
let socket = null;
let cameraStreamActive = false;
let downguyCount = 0;
let saveInProgress = false;
let saveController = null; // For aborting requests

const OFFLINE_BASE_STYLE = {
  version: 8,
  name: "offline",
  sources: {}, // will add offline raster as a source at runtime
  layers: [
    { id: "background", type: "background", paint: { "background-color": "#e0e0e0" } }
  ]
};

function logNet(msg, extra) {
  console.log(`[NET:${navigator.onLine ? 'ONLINE' : 'OFFLINE'}] ${msg}`, extra ?? '');
}

function logMap(msg, extra) {
  console.log(`[MAP] ${msg}`, extra ?? '');
}

function logOffline(msg, extra) {
  console.log(`[OFFLINE] ${msg}`, extra ?? '');
}


// Get project name from URL
const parts = window.location.pathname.split("/");
const projectName = parts[parts.length - 1] || "Unknown";

// Initialize on DOM load
document.addEventListener('DOMContentLoaded', function() {
    initializeMap();
    initializeDragHandlers();
    updateProjectTitle();
    initializeSocketIO();
    initializeUIEventListeners();
    addNoscrollStyle();
    checkInitialViewState();
    startSatelliteMonitoring();
    initializeProjectWithLazyDownload();
});

function whenStyleReady(cb) {
  if (!map) {
    console.warn("[MAP] whenStyleReady called but map is not created yet.");
    return;
  }
  const run = () => {
    try { cb(); } catch (e) { console.error("[MAP] Error inside whenStyleReady callback", e); }
  };
  if (map.isStyleLoaded()) {
    logMap("Style already loaded; running callback now.");
    run();
  } else {
    logMap("Style not loaded; waiting for 'load'...");
    map.once('load', () => {
      logMap("'load' event received; running deferred callback.");
      run();
    });
  }
}

async function autoLoadLinkedMap() {
    // Get current project ID from URL or global variable
    const projectId = projectName;
    
    if (!projectId) {
        console.log('[AutoLoad] No project ID available');
        return;
    }
    
    // Check if auto-download module is available
    if (typeof getLinkedMapForProject !== 'function') {
        console.log('[AutoLoad] Auto-download module not loaded');
        return;
    }
    
    // Get linked map ID for this project
    const mapId = getLinkedMapForProject(projectId);
    
    if (!mapId) {
        console.warn('[AutoLoad] No linked map for project:', projectId);
        return;
    }
    
    console.log('[AutoLoad] Found linked map:', mapId, 'for project:', projectId);
    
    // Load the offline map automatically
    try {
        if (typeof useOfflineMap === 'function') {
            console.log('[AutoLoad] Loading linked offline map...');
            useOfflineMap(mapId);
        }
    } catch (error) {
        console.error('[AutoLoad] Error loading linked map:', error);
        showToast('Could not auto-load offline map. Please select manually.');
    }
}

async function initializeProjectWithLazyDownload() {
    // Get project ID and token
    const token = localStorage.getItem("ropoli_token");
    if (!token) {
        console.log('[Lazy-Download] No token, skipping');
        return;
    }
    
    // Get current project ID
    const currentProjectId = projectName;
    if (!currentProjectId) {
        console.log('[Lazy-Download] No project ID');
        return;
    }
    
    // Check if we're online
    if (!navigator.onLine) {
        console.log('[Lazy-Download] Offline, will use existing maps');
        return;
    }
    
    if (typeof lazyDownloadMapForProject !== 'function') {
        console.log('[Lazy-Download] Module not loaded');
        return;
    }
    
    // Check if project has linked map already
    if (typeof getLinkedMapForProject === 'function') {
        const linkedMapId = getLinkedMapForProject(currentProjectId);
        if (linkedMapId) {
            console.log('[Lazy-Download] Map already linked:', linkedMapId);
            return; // Already has map, no need to download
        }
    }
    
    // Need to fetch project details to get boundary
    try {
        console.log('[Lazy-Download] Checking if map needed for project:', currentProjectId);
        
        // Fetch project details from API
        const response = await fetch('/users/projects', {
            headers: {
                'Authorization': 'Bearer ' + token
            }
        });
        
        if (!response.ok) {
            console.log('[Lazy-Download] Failed to fetch projects');
            return;
        }
        
        const projects = await response.json();
        const currentProject = projects.find(p => p._id === currentProjectId);
        
        if (!currentProject) {
            console.log('[Lazy-Download] Current project not found in API response');
            return;
        }
        
        // Check if project has boundary
        if (!currentProject.boundary || !currentProject.boundary.coordinates) {
            console.log('[Lazy-Download] Project has no boundary');
            return;
        }
        
        // Trigger lazy download
        console.log('[Lazy-Download] Triggering download for:', currentProject.name);
        const downloaded = await lazyDownloadMapForProject(
            currentProjectId,
            currentProject,
            token
        );
        
        if (downloaded) {
            // Map was downloaded, reload it
            console.log('[Lazy-Download] Map downloaded, loading...');
            
            // Get the new map ID
            const newMapId = getLinkedMapForProject(currentProjectId);
            if (newMapId && typeof useOfflineMap === 'function') {
                useOfflineMap(newMapId);
            }
        }
        
    } catch (error) {
        console.error('[Lazy-Download] Error:', error);
    }
}

// Initialize map
function initializeMap() {
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    console.error("No token available");
    alert("No token available. Please log in first.");
    window.location.href = '/login';
    return;
  }

  logNet("initializeMap() start. APP_ENV token present?", !!(window.APP_ENV?.MAPBOX_TOKEN));

  // If APP_ENV.MAPBOX_TOKEN is empty, try fetching from server
  if (!window.APP_ENV?.MAPBOX_TOKEN || window.APP_ENV.MAPBOX_TOKEN.trim() === '') {
    logNet("No APP_ENV token. Attempting /mapbox-token fetch...");
    fetch('/mapbox-token', { headers: { 'Authorization': 'Bearer ' + token } })
      .then(r => {
        logNet(`/mapbox-token response: ${r.status}`);
        if (!r.ok) throw new Error('Failed to fetch Mapbox token: ' + r.status);
        return r.json();
      })
      .then(data => {
        logNet("Fetched Mapbox token from server.");
        mapboxgl.accessToken = (data && data.token) || '';
        createMapAndSetupEvents('mapbox://styles/mapbox/streets-v11');
      })
      .catch(err => {
        console.error('Error fetching Mapbox token:', err);
        if (window.APP_ENV?.MAPBOX_TOKEN && window.APP_ENV.MAPBOX_TOKEN.trim() !== '') {
          logNet("Using APP_ENV token as fallback after fetch error.");
          mapboxgl.accessToken = window.APP_ENV.MAPBOX_TOKEN.trim();
          createMapAndSetupEvents('mapbox://styles/mapbox/streets-v11');
        } else {
          // FINAL FALLBACK: offline-safe local style so stylesheet is never undefined
          logOffline("No token available. Creating OFFLINE_BASE_STYLE map.");
          mapboxgl.accessToken = '';
          createMapAndSetupEvents(OFFLINE_BASE_STYLE);
          checkInitialNetworkState();
        }
      });
  } else {
    logNet("Using APP_ENV.MAPBOX_TOKEN from env.");
    mapboxgl.accessToken = window.APP_ENV.MAPBOX_TOKEN.trim();
    createMapAndSetupEvents('mapbox://styles/mapbox/streets-v11');
  }
}


function createMapAndSetupEvents(styleArg) {
  logMap("createMapAndSetupEvents() with style:", styleArg);

  map = new mapboxgl.Map({
    container: 'map',
    style: OFFLINE_BASE_STYLE,  // start with guaranteed local style
    center: [-84.39836, 33.75142],
    zoom: 15
  });

  // after the local style loads, show the toast if no offline map
  map.once('load', () => {
    // Show toast after a short delay to ensure map is fully loaded
    setTimeout(() => {
      checkAndShowOfflineMapToast();
    }, 1000);
    
    // only attempt if we have a token AND the requested style is a Mapbox style URL
    if (mapboxgl.accessToken && typeof styleArg === 'string' && styleArg.startsWith('mapbox://')) {
      try {
        map.setStyle(styleArg);
      } catch (e) {
        console.warn('[MAP] Skipping online style swap; staying on offline style.', e);
      }
    }
  });


  // Log when style finishes loading
  map.on('load', () => logMap("map 'load' fired. Style is loaded:", !!(map.isStyleLoaded && map.isStyleLoaded())));
  map.on('error', (e) => console.error("[MAP error]", e && e.error));

  map.on('load', () => {
    loadSavedMarkers();
    
    // Auto-load linked offline map if available
    autoLoadLinkedMap();
  });

  map.on('click', (e) => {
    if (currentMarker) {
      showToast("Please save or cancel the current marker before adding a new one");
      return;
    }

    // Check marker limit
    if (markers.length >= 500) {
      showToast("Cannot add more poles. Maximum limit of 500 reached.");
      return;
    }
    const newMarker = {
      lat: e.lngLat.lat,
      lng: e.lngLat.lng,
      id: generateUniqueId(),
      attachments: [],
      attributes: {},
      cameraCaptures: [],
      lidarCaptures: [],
      newLidarCaptures: []
    };
    const tempMarker = new mapboxgl.Marker()
      .setLngLat([newMarker.lng, newMarker.lat])
      .addTo(map);
    newMarker.tempMarker = tempMarker;
    openPoleForm(newMarker);
  });

  // Start network polling once the map exists
  startNetworkMonitoring();
}


function highlightMarker(marker) {
  // Remove highlight from any previously selected marker
  document.querySelectorAll('.mapboxgl-marker.selected-marker').forEach(el => {
    el.classList.remove('selected-marker');
  });
  
  // Add highlight to current marker
  if (marker && marker.getElement) {
    marker.getElement().classList.add('selected-marker');
  }
}

function removeMarkerHighlight() {
  document.querySelectorAll('.mapboxgl-marker.selected-marker').forEach(el => {
    el.classList.remove('selected-marker');
  });
}

// Initialize drag handlers for bottom panel
function initializeDragHandlers() {
    const dragHandle = document.getElementById('dragHandle');
    const bottomPanel = document.getElementById('bottomPanel');
    let startY, startHeight;

    dragHandle.addEventListener('touchstart', function(e) {
      startY = e.touches[0].clientY;
      startHeight = parseInt(document.defaultView.getComputedStyle(bottomPanel).height, 10);
      document.body.classList.add('no-scroll');
      e.preventDefault();
    });

    dragHandle.addEventListener('touchmove', function(e) {
      e.preventDefault();
      const deltaY = startY - e.touches[0].clientY;
      const newHeight = startHeight + deltaY;
      
      const minHeight = 200;
      const maxHeight = window.innerHeight * 0.8;
      
      if (newHeight >= minHeight && newHeight <= maxHeight) {
        bottomPanel.style.height = newHeight + 'px';
        
        if (newHeight > window.innerHeight * 0.4) {
          isBottomPanelExpanded = true;
          bottomPanel.classList.add('expanded');
        } else {
          isBottomPanelExpanded = false;
          bottomPanel.classList.remove('expanded');
        }
      }
    });

    dragHandle.addEventListener('touchend', function(e) {
      e.preventDefault();
      document.body.classList.remove('no-scroll');
      
      if (isBottomPanelExpanded) {
        bottomPanel.style.height = (window.innerHeight * 0.8) + 'px';
      } else {
        bottomPanel.style.height = '200px';
      }
    });
    
    dragHandle.addEventListener('mousedown', function(e) {
        startY = e.clientY;
        startHeight = parseInt(document.defaultView.getComputedStyle(bottomPanel).height, 10);
        document.body.classList.add('no-scroll');
        e.preventDefault();
        
        function handleMouseMove(e) {
            e.preventDefault();
            const deltaY = startY - e.clientY;
            const newHeight = startHeight + deltaY;
            
            const minHeight = 200;
            const maxHeight = window.innerHeight * 0.8;
            
            if (newHeight >= minHeight && newHeight <= maxHeight) {
                bottomPanel.style.height = newHeight + 'px';
                
                if (newHeight > window.innerHeight * 0.4) {
                    isBottomPanelExpanded = true;
                    bottomPanel.classList.add('expanded');
                } else {
                    isBottomPanelExpanded = false;
                    bottomPanel.classList.remove('expanded');
                }
            }
        }
        
        function handleMouseUp(e) {
            e.preventDefault();
            document.body.classList.remove('no-scroll');
            document.removeEventListener('mousemove', handleMouseMove);
            document.removeEventListener('mouseup', handleMouseUp);
            
            if (isBottomPanelExpanded) {
                bottomPanel.style.height = (window.innerHeight * 0.8) + 'px';
            } else {
                bottomPanel.style.height = '200px';
            }
        }
        
        document.addEventListener('mousemove', handleMouseMove);
        document.addEventListener('mouseup', handleMouseUp);
    });
}

// Initialize UI Event Listeners
function initializeUIEventListeners() {
    // Back arrow
    document.getElementById("backArrow").addEventListener("click", function() {
        if (saveInProgress) {
          if (confirm("Save is in progress. Are you sure you want to cancel and go back?")) {
            if (saveController) {
              saveController.abort();
            }
            window.location.href = "/index.html";
          }
        } else if (currentMarker && hasMarkerData()) {
          if (confirm("This will discard all entered information. Are you sure you want to go back?")) {
            window.location.href = "/index.html";
          }
        } else {
          window.location.href = "/index.html";
        }
    });
    
    // More options dropdown
    const moreIcon = document.getElementById('moreOptionsIcon');
    const dropdown = document.getElementById('moreOptionsMenu');

    moreIcon.addEventListener('click', () => {
        dropdown.classList.toggle('d-none');
    });

    // Click outside to close dropdown
    document.addEventListener('click', (e) => {
        if (!moreIcon.contains(e.target) && !dropdown.contains(e.target)) {
            dropdown.classList.add('d-none');
        }
    });
    
    // Logout option
    document.getElementById('logoutOption').addEventListener('click', function() {
        localStorage.removeItem('ropoli_token');
        window.location.href = '/login';
    });
    
    // File upload event delegation
    document.addEventListener('change', (e) => {
        if (e.target.id === 'poleImages') {
            handleFileUpload(e);
        }
    });
}

// Update project title
function updateProjectTitle() {
    let displayName = projectName; // Default to ID
    
    try {
        // Get the user-given name from localStorage
        const storedName = localStorage.getItem('currentProjectName');
        if (storedName) {
            displayName = storedName;
        }
    } catch (e) {
        console.log('Project name not exists in local storage');
    }
    
    document.getElementById("projectTitle").innerText = displayName;
}

// Fetch GPS satellite count from backend and update UI
async function updateSatelliteCount() {
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    console.log("No token available for GPS stats");
    return;
  }
  
  try {
    const response = await fetch('/gps-stats', {
      headers: {
        'Authorization': 'Bearer ' + token
      }
    });
    
    if (!response.ok) {
      throw new Error('Failed to fetch GPS stats');
    }
    
    const data = await response.json();
    const satelliteCount = data.satellites || 0;
    
    // Only update if count changed
    if (satelliteCount !== currentSatelliteCount) {
      currentSatelliteCount = satelliteCount;
      updateSatelliteUI(satelliteCount);
    }
    
  } catch (error) {
    console.error('Error fetching GPS stats:', error);
    updateSatelliteUI(0);
  }
}

// Update satellite icon background color based on count
function updateSatelliteUI(satelliteCount) {
  const container = document.getElementById('satelliteCountContainer');
  
  if (!container) return;
  
  // Update background color based on satellite count
  if (satelliteCount < 5) {
    // Red - Poor GPS signal
    container.style.backgroundColor = 'rgba(255, 104, 104, 0.83)';
    container.title = `GPS: ${satelliteCount} satellites (Poor signal)`;
  } else if (satelliteCount >= 5 && satelliteCount <= 11) {
    // Yellow - Moderate GPS signal
    container.style.backgroundColor = 'rgba(195, 177, 40, 1)';
    container.title = `GPS: ${satelliteCount} satellites (Moderate signal)`;
  } else if (satelliteCount >= 12) {
    // Green - Good GPS signal
    container.style.backgroundColor = 'rgba(45, 185, 45, 1)';
    container.title = `GPS: ${satelliteCount} satellites (Good signal)`;
  } else {
    // Fallback - gray
    container.style.backgroundColor = 'rgba(128, 128, 128, 0.5)';
    container.title = 'GPS: No signal';
  }
}

// Start periodic satellite count updates
function startSatelliteMonitoring() {
  // Initial update
  updateSatelliteCount();
  
  // Clear any existing interval
  if (satelliteUpdateInterval) {
    clearInterval(satelliteUpdateInterval);
  }
  
  // Update every 3 seconds
  satelliteUpdateInterval = setInterval(() => {
    updateSatelliteCount();
  }, 3000);
}

// Stop satellite monitoring
function stopSatelliteMonitoring() {
  if (satelliteUpdateInterval) {
    clearInterval(satelliteUpdateInterval);
    satelliteUpdateInterval = null;
  }
}

// Window resize handler
window.addEventListener('resize', function() {
    updateProjectTitle();
});

// View toggle functions - Updated for new UI
function toggleMapCamera() {
    const mapView = document.getElementById('mapView');
    const cameraView = document.getElementById('cameraView');
    const viewToggle = document.getElementById('viewToggle');
    const cameraRefreshContainer = document.getElementById('cameraRefreshContainer');
    const bottomPanel = document.getElementById('bottomPanel');
    
    // Images inside toggle button
    const cameraActive = viewToggle.querySelector('.camera-active');
    const cameraInactive = viewToggle.querySelector('.camera-inactive');
    const mapActive = viewToggle.querySelector('.map-active');
    const mapInactive = viewToggle.querySelector('.map-inactive');

    if (cameraView.classList.contains('hidden-view')) {
        // Switch to camera view
        mapView.classList.add('hidden-view');
        cameraView.classList.remove('hidden-view');

        // Toggle icons
        cameraActive.style.display = 'block';
        cameraInactive.style.display = 'none';
        mapActive.style.display = 'none';
        mapInactive.style.display = 'block';

        // Update background highlight classes
        viewToggle.classList.remove('selected-right');
        viewToggle.classList.add('selected-left');
        
        // Show camera refresh button
        if (cameraRefreshContainer) {
            cameraRefreshContainer.style.display = 'block';
        }
        
        // Hide bottom panel in camera view
        if (bottomPanel) {
            bottomPanel.style.display = 'none';
        }
    } else {
        // Switch to map view
        cameraView.classList.add('hidden-view');
        mapView.classList.remove('hidden-view');

        // Toggle icons
        cameraActive.style.display = 'none';
        cameraInactive.style.display = 'block';
        mapActive.style.display = 'block';
        mapInactive.style.display = 'none';

        // Update background highlight classes
        viewToggle.classList.remove('selected-left');
        viewToggle.classList.add('selected-right');
        
        // Hide camera refresh button
        if (cameraRefreshContainer) {
            cameraRefreshContainer.style.display = 'none';
        }
        
        // Show bottom panel in map view - with restored previous state of form
        if (bottomPanel) {
            bottomPanel.style.display = 'block';
            
            // If there was a marker being edited, maintain the expanded state
            if (currentMarker && document.getElementById('poleInformation') && 
                document.getElementById('poleInformation').style.display === 'block') {
                // Keep the panel expanded if it was previously expanded
                if (isBottomPanelExpanded) {
                    bottomPanel.style.height = (window.innerHeight * 0.6) + 'px';
                    bottomPanel.classList.add('expanded');
                } else {
                    bottomPanel.style.height = '200px';
                    bottomPanel.classList.remove('expanded');
                }
            }
        }

        // Resize map after toggling view
        setTimeout(() => {
            map.resize();
        }, 200);
    }
}

// Tab switching
function switchTab(tabName) {
    document.querySelectorAll('.tab-content').forEach(tab => {
        tab.classList.remove('active');
    });

    document.querySelectorAll('.icon-name-container').forEach(icon => {
        icon.classList.remove('selected');
    });

    document.getElementById(tabName).classList.add('active');

    // Find and select the corresponding icon
    const iconContainers = document.querySelectorAll('.icon-name-container');
    iconContainers.forEach(container => {
        const caption = container.querySelector('.caption-style').textContent.toLowerCase();
        if (tabName.toLowerCase().includes(caption) || caption.includes(tabName.toLowerCase().replace('info', ''))) {
            container.classList.add('selected');
        }
    });

    currentTab = tabName;
    
    // Refresh content when switching to capture or images tab
    if (tabName === 'capture' && currentMarker) {
        updateCapturesListUI(false);
    } else if (tabName === 'images' && currentMarker) {
        updatePreviousImagesUI();
    }
}

// Panel toggle
function togglePanel(event) {
  const panel = event.currentTarget.closest('.expandable-panel');
  const panelContent = panel.querySelector('.panel-content');
  const toggleIcon = panel.querySelector('.toggle-icon');
  
  panelContent.classList.toggle('collapsed');
  toggleIcon.textContent = panelContent.classList.contains('collapsed') ? '▶' : '▼';
}

// Send data to server
function sendData() {
  const sendBtn = document.getElementById('sendDataBtn');
  const originalHTML = sendBtn.innerHTML;
  
  // Use style properties for span
  sendBtn.style.pointerEvents = 'none';
  sendBtn.style.opacity = '0.5';
  sendBtn.style.cursor = 'not-allowed';
  
  sendBtn.innerHTML = '<div class="spinner"></div> Saving...';
  
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    showToast("No token available. Please log in.");
    // Restore original state
    sendBtn.style.pointerEvents = 'auto';
    sendBtn.style.opacity = '1';
    sendBtn.style.cursor = 'pointer';
    sendBtn.innerHTML = originalHTML;
    return;
  }
  
  fetch('/uploadProject', {
    method: 'POST',
    headers: {
      'Content-Type': 'application/json',
      'Authorization': 'Bearer ' + token
    },
    body: JSON.stringify({
      project_id: projectName
    })
  })
  .then(response => {
    if (!response.ok) {
      throw new Error("Upload failed: " + response.status);
    }
    return response.text();
  })
  .then(text => {
    console.log("Upload successful", text);
    showToast("Upload successful: " + text);
    // Restore original state
    sendBtn.style.pointerEvents = 'auto';
    sendBtn.style.opacity = '1';
    sendBtn.style.cursor = 'pointer';
    sendBtn.innerHTML = originalHTML;
    // Hide dropdown after successful save
    document.getElementById('moreOptionsMenu').classList.add('d-none');
  })
  .catch(error => {
    console.error("Error uploading project files:", error);
    showToast("Error uploading project files: " + error.message);
    // Restore original state
    sendBtn.style.pointerEvents = 'auto';
    sendBtn.style.opacity = '1';
    sendBtn.style.cursor = 'pointer';
    sendBtn.innerHTML = originalHTML;
  });
}

// Locate user position
function locateMe() {
  const locateBtn = document.getElementById('locateBtn');
  locateBtn.disabled = true;
  locateBtn.innerHTML = '<div class="spinner"></div>';
  
  if (navigator.geolocation) {
    navigator.geolocation.getCurrentPosition((pos) => {
      const userCoords = [pos.coords.longitude, pos.coords.latitude];
      map.flyTo({
        center: userCoords,
        zoom: 18
      });
      
      const redMarker = new mapboxgl.Marker({ color: "red" })
        .setLngLat(userCoords)
        .addTo(map);
      
      setTimeout(() => {
        redMarker.remove();
      }, 30000);
      
      locateBtn.disabled = false;
      locateBtn.innerHTML = '<svg xmlns="http://www.w3.org/2000/svg" x="0" y="0" width="20" height="20" viewBox="0 0 48 48" fill="black"><path d="M 23.970703 1.9726562 A 2.0002 2.0002 0 0 0 22 4 L 22 7.1289062 C 14.230597 8.0473901 8.0473894 14.230601 7.1289062 22 L 4 22 A 2.0002 2.0002 0 1 0 4 26 L 7.1289062 26 C 8.0473894 33.769399 14.230597 39.95261 22 40.871094 L 22 44 A 2.0002 2.0002 0 1 0 26 44 L 26 40.871094 C 33.769403 39.95261 39.952611 33.769399 40.871094 26 L 44 26 A 2.0002 2.0002 0 1 0 44 22 L 40.871094 22 C 39.952611 14.230601 33.769403 8.0473901 26 7.1289062 L 26 4 A 2.0002 2.0002 0 0 0 23.970703 1.9726562 z"></path></svg>';
      
    }, (err) => {
      showToast("Unable to fetch location: " + err.message);
      locateBtn.disabled = false;
      locateBtn.innerHTML = '<svg xmlns="http://www.w3.org/2000/svg" x="0" y="0" width="20" height="20" viewBox="0 0 48 48" fill="black"><path d="M 23.970703 1.9726562 A 2.0002 2.0002 0 0 0 22 4 L 22 7.1289062 C 14.230597 8.0473901 8.0473894 14.230601 7.1289062 22 L 4 22 A 2.0002 2.0002 0 1 0 4 26 L 7.1289062 26 C 8.0473894 33.769399 14.230597 39.95261 22 40.871094 L 22 44 A 2.0002 2.0002 0 1 0 26 44 L 26 40.871094 C 33.769403 39.95261 39.952611 33.769399 40.871094 26 L 44 26 A 2.0002 2.0002 0 1 0 44 22 L 40.871094 22 C 39.952611 14.230601 33.769403 8.0473901 26 7.1289062 L 26 4 A 2.0002 2.0002 0 0 0 23.970703 1.9726562 z"></path></svg>';
    });
  } else {
    showToast("Geolocation not supported by this browser.");
    locateBtn.disabled = false;
    locateBtn.innerHTML = '<svg xmlns="http://www.w3.org/2000/svg" x="0" y="0" width="20" height="20" viewBox="0 0 48 48" fill="black"><path d="M 23.970703 1.9726562 A 2.0002 2.0002 0 0 0 22 4 L 22 7.1289062 C 14.230597 8.0473901 8.0473894 14.230601 7.1289062 22 L 4 22 A 2.0002 2.0002 0 1 0 4 26 L 7.1289062 26 C 8.0473894 33.769399 14.230597 39.95261 22 40.871094 L 22 44 A 2.0002 2.0002 0 1 0 26 44 L 26 40.871094 C 33.769403 39.95261 39.952611 33.769399 40.871094 26 L 44 26 A 2.0002 2.0002 0 1 0 44 22 L 40.871094 22 C 39.952611 14.230601 33.769403 8.0473901 26 7.1289062 L 26 4 A 2.0002 2.0002 0 0 0 23.970703 1.9726562 z"></path></svg>';
  }
}

// Generate unique ID
function generateUniqueId() {
  return 'marker-' + Math.floor(Math.random() * 1e9);
}

// Open pole form
async function openPoleForm(marker) {
  currentMarker = marker;
  
 // Highlight the temp marker if it exists
 if (currentMarker.tempMarker) {
    highlightMarker(currentMarker.tempMarker);
 }

  // Only initialize lidarCaptures if it doesn't exist and it is a new marker
  if (!currentMarker.lidarCaptures) {
    currentMarker.lidarCaptures = [];
  }

  if (!currentMarker.attachments) {
    currentMarker.attachments = [];
  }

  if (!currentMarker.newLidarCaptures) {
    currentMarker.newLidarCaptures = [];
  }
    
  const bottomPanel = document.getElementById('bottomPanel');
    
  // Set proper height and expanded state
  bottomPanel.style.height = (window.innerHeight * 0.6) + 'px';
  bottomPanel.classList.add('expanded');
  isBottomPanelExpanded = true;

  document.getElementById('poleFormContainer').innerHTML = "";
  if (!document.getElementById('poleInformation')) {
    let resp = await fetch('/web/poleForm.html');
    let html = await resp.text(); 
    document.getElementById('poleFormContainer').innerHTML = html;
    
    document.getElementById('poleInformation').style.display = 'block';
        
    // Ensure form section is scrollable
    const formSection = document.querySelector('.form-section');
      if (formSection) {
        formSection.style.overflow = 'auto';
        formSection.style.maxHeight = 'calc(100% - 140px)';
    }
        
    if (window.APP_ENV && window.APP_ENV.CAMERA_ID) {
      setTimeout(() => {
        const ropoliIdField = document.getElementById('ropoliId');
        if (ropoliIdField) {
          ropoliIdField.value = window.APP_ENV.CAMERA_ID;
          ropoliIdField.readOnly = true; // Make it read-only
          ropoliIdField.style.backgroundColor = "#f0f0f0"; // Gray background to indicate it can't be changed
        }
      }, 200);
    }
        
    // Initialize form functionality
   setTimeout(() => {
      switchTab('basicInfo');
  
      // Reset downguy counter for new markers
      if (!currentMarker.isEdit) {
        downguyCount = 0;
        document.getElementById('addDownguyBtn').innerHTML = '<span class="downguy-text">Add Downguy 1</span>';
      }
  
      document.getElementById('addDownguyBtn').addEventListener('click', addDownguy);
      document.querySelectorAll('.panel-header').forEach(header => {
        header.addEventListener('click', togglePanel);
      });

      document.getElementById('poleCompleted').addEventListener('change', function() {
          console.log("Checkbox changed:", this.checked);
          // Force the visual update
          if(this.checked) {
            this.parentElement.querySelector('.checkmark').classList.add('checked');
          } else {
            this.parentElement.querySelector('.checkmark').classList.remove('checked');
          }
      });
    }, 100);
  } else {
    document.getElementById('poleInformation').style.display = 'block';
    document.getElementById('capturesList').innerHTML = "";
        
    const formSection = document.querySelector('.form-section');
    if (formSection) {
      formSection.style.overflow = 'auto';
      formSection.style.maxHeight = 'calc(100% - 140px)';
    }
  }
}

// Remove file
function removeFile(index) {
  if (index < 0 || index >= uploadedFiles.length) return;
  
  const imageEntry = uploadedFiles[index];
  const url = imageEntry?.previewUrl;
  
  // Revoke the Blob URL to free memory
  if (url?.startsWith('blob:')) {
    URL.revokeObjectURL(url);
  }
  
  uploadedFiles.splice(index, 1);
  updatePreviousImagesUI();
}

// Capture LiDAR for marker
async function captureLidarForMarker() {
  if (!currentMarker) {
    showToast("No marker selected!");
    return;
  }
  
  const captureBtn = document.getElementById('captureLidarBtn');
  const originalBtnText = captureBtn.textContent;
  captureBtn.disabled = true;
  captureBtn.classList.add('capturing');
  
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    showToast("No token available. Please log in.");
    captureBtn.disabled = false;
    captureBtn.classList.remove('capturing');
    return;
  }

  const timestamp = new Date().toISOString().replace(/:/g, '_');
  
  try {
    const response = await fetch('/save', {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json',
        'Authorization': 'Bearer ' + token
      },
      body: JSON.stringify({
        command: 's',
        timestamp: timestamp,
        folder: projectName + "/" + currentMarker.id
      })
    });
    
    if (!response.ok) {
      const errorText = await response.text();
      throw new Error(errorText || 'Server responded with ' + response.status);
    }
    
    // Initialize arrays if they don't exist
    if (!currentMarker.lidarCaptures) {
      currentMarker.lidarCaptures = [];
    }
    if (!currentMarker.newLidarCaptures) {
      currentMarker.newLidarCaptures = [];
    }
    
    // Fetch S3 base URL
    if (!window.s3BaseUrl) {
      try {
        const s3Response = await fetch('/s3-config', {
          headers: {
            'Authorization': 'Bearer ' + token
          }
        });
        if (s3Response.ok) {
          const s3Config = await s3Response.json();
          window.s3BaseUrl = s3Config.baseUrl;
        } else {
          throw new Error('Failed to get S3 configuration');
        }
      } catch (error) {
        showToast('Error: Unable to get storage configuration');
        captureBtn.disabled = false;
        captureBtn.classList.remove('capturing');
        captureBtn.textContent = originalBtnText;
        captureBtn.style.opacity = '1';
        return;
      }
    }
    const baseUrl = window.s3BaseUrl;
    const imagePath = baseUrl + projectName + "/" + currentMarker.id + "/" + timestamp + "_maincamera.jpg";
    const pcdPath = baseUrl + projectName + "/" + currentMarker.id + "/" + timestamp + "_pointcloud.pcd";
    
    // Add to both arrays -total list and new captures list
    const newCapture = [imagePath, pcdPath];
    currentMarker.lidarCaptures.push(newCapture);
    currentMarker.newLidarCaptures.push(newCapture);
    
    switchTab('capture');
    updateCapturesListUI(true);

    // Remove the uploading status after 2 seconds
    setTimeout(() => {
      updateCapturesListUI(false);
    }, 2000);
    
    showToast('Capture successful!');
    
    // Start 5-second cooldown with countdown
    let countdown = 5;
    captureBtn.textContent = `Wait ${countdown}s...`;
    captureBtn.style.opacity = '0.6';
    
    const countdownInterval = setInterval(() => {
      countdown--;
      if (countdown > 0) {
        captureBtn.textContent = `Wait ${countdown}s...`;
      } else {
        clearInterval(countdownInterval);
        captureBtn.disabled = false;
        captureBtn.classList.remove('capturing');
        captureBtn.textContent = originalBtnText;
        captureBtn.style.opacity = '1';
      }
    }, 1000);
    
  } catch (error) {
    let errorMessage = 'Capture failed: ';
    
    if (error.message.includes('Camera disconnected')) {
      errorMessage = 'Camera disconnected!\n\n' +
                     '• Check camera USB connection\n' +
                     '• Reconnect camera and try again\n' +
                     '• The LiDAR data has been saved';
    }
     else if (error.message.includes('500') || error.message.includes('Server Error')) {
      errorMessage += 'Hardware issue detected.\n\n' +
                     'LiDAR: Check if sensor is 2-30m from objects\n' +
                     'Camera: Verify USB connection\n' +
                     'Try refreshing and repositioning sensor';
    } else if (error.message.includes('timeout') || error.message.includes('Timeout')) {
      errorMessage += 'Connection timeout.\n\n' +
                     '• Check LiDAR USB connection\n' +
                     '• Ensure sensor is powered on\n' +
                     '• Try capture again in a few seconds';
    } else if (error.message.includes('400') || error.message.includes('Bad Request')) {
      errorMessage += 'Data capture issue.\n\n' +
                     '• Move LiDAR away from walls (>2m)\n' +
                     '• Point sensor at objects within 30m\n' +
                     '• Check camera is not blocked';
    } else {
      errorMessage += error.message + '\n\nIf problem persists:\n' +
                     '• Check all hardware connections\n' +
                     '• Try refreshing the page';
    }
    
    showDetailedErrorToast(errorMessage);
    
    // Re-enable button on error
    captureBtn.disabled = false;
    captureBtn.classList.remove('capturing');
    captureBtn.textContent = originalBtnText;
    captureBtn.style.opacity = '1';
  }
} 

function showDetailedErrorToast(message) {
  const existingToast = document.querySelector('.toast');
  if (existingToast) {
    existingToast.remove();
  }
  
  const toast = document.createElement('div');
  toast.className = 'toast detailed-error';
  toast.style.cssText += `
    white-space: pre-line;
    text-align: left;
    max-width: 400px;
    padding: 15px 20px;
    line-height: 1.4;
    font-size: 13px;
  `;
  
  toast.innerText = message;
  document.body.appendChild(toast);
  
  setTimeout(() => {
    toast.classList.add('visible');
  }, 10);
  
  // Show longer for detailed messages
  setTimeout(() => {
    toast.classList.remove('visible');
    setTimeout(() => {
      toast.remove();
    }, 300);
  }, 6000);
}

// Update captures list UI
function updateCapturesListUI(backgroundUploading = false) {
  const capturesList = document.getElementById('capturesList');
  if (!currentMarker || !currentMarker.lidarCaptures || currentMarker.lidarCaptures.length === 0) {
    capturesList.innerHTML = "<em class='no-capture-text'>No captures yet</em>";
    return;
  }
  
  let html = "<div class='captures-list'>";
  currentMarker.lidarCaptures.forEach((capture, index) => {
    const isNewest = index === currentMarker.lidarCaptures.length - 1;
    
    // Extract timestamp from filename
    let captureTime = "";
    try {
      const imagePath = capture[0];
      const filename = imagePath.split('/').pop();
      const timestampPart = filename.split('_maincamera')[0];
      // Convert back from underscore format to colon format
      const isoTimestamp = timestampPart.replace(/_/g, ':');
      const date = new Date(isoTimestamp);
      
      // Check if date is valid
      if (!isNaN(date.getTime())) {
        captureTime = date.toLocaleTimeString();
      } else {
        // Fallback: Show filename if date parsing fails
        captureTime = "Unknown time";
        console.warn(`Failed to parse timestamp from filename: ${filename}`);
      }
    } catch (e) {
      captureTime = new Date().toLocaleTimeString();
      console.error("Error parsing capture timestamp:", e);
    }
    
    html += `
      <div class="capture-item">
        <div>Capture #${index + 1} - ${captureTime}</div>
        ${isNewest && backgroundUploading ? 
          `<div class="status"><div class="spinner" style="border-color: #888; border-top-color: transparent;"></div> Uploading...</div>` : 
          ''}
      </div>
    `;
  });
  html += "</div>";
  capturesList.innerHTML = html;
}

function updatePreviousImagesUI() {
    const fileListContainer = document.getElementById("fileList");
    if (!fileListContainer || !currentMarker) return;
    
    // Get previously uploaded image names from attributes
    const previousImageNames = currentMarker?.attributes?.uploadedImageNames ?? [];
    
    if (previousImageNames.length === 0 && uploadedFiles.length === 0) {
        fileListContainer.innerHTML = '<div class="no-files-text">No Files Chosen</div>';
        return;
    }
    
    let html = "<div class='file-preview-container'>";
    
    // Show previously saved/uploaded images
    previousImageNames.forEach((fileName) => {
        // check if image stored locally or on S3
        let isLocalImage = true;
        
        if (currentMarker.attachments && currentMarker.attachments.length > 0) {
            currentMarker.attachments.forEach(attachment => {
                if (Array.isArray(attachment) && attachment[0]) {
                    const attachmentUrl = attachment[0];
                    // If attachment URL is a full HTTP URL, it's on S3
                    if (attachmentUrl.includes(fileName) && 
                        (attachmentUrl.startsWith('http://') || 
                         attachmentUrl.startsWith('https://') ||
                         attachmentUrl.includes('s3') ||
                         attachmentUrl.includes('amazonaws'))) {
                        isLocalImage = false;
                    }
                }
            });
        }
        
        if (isLocalImage) {
            // Local disk load
            const localImagePath = `/downloads/${projectName}/${currentMarker.id}/${fileName}`;
            
            html += `
                <div class="file-preview-item saved">
                    <div class="preview-thumbnail">
                        <img src="${localImagePath}" 
                             alt="${fileName}" 
                             onerror="this.onerror=null; this.src='data:image/svg+xml,%3Csvg xmlns=%22http://www.w3.org/2000/svg%22 width=%2250%22 height=%2250%22 viewBox=%220 0 50 50%22%3E%3Crect width=%2250%22 height=%2250%22 fill=%22%23f0f0f0%22/%3E%3Ctext x=%2250%25%22 y=%2250%25%22 dominant-baseline=%22middle%22 text-anchor=%22middle%22 font-size=%2220%22%3E%F0%9F%93%B7%3C/text%3E%3C/svg%3E';" 
                             loading="lazy" />
                    </div>
                    <div class="file-info">
                        <div class="file-name">📎 ${fileName}</div>
                        <div class="file-status saved-status">✓ Saved</div>
                    </div>
                </div>
            `;
        } else {
            // Image is on S3 only - show placeholder
            html += `
                <div class="file-preview-item saved">
                    <div class="preview-thumbnail placeholder-only">
                        <svg xmlns="http://www.w3.org/2000/svg" width="50" height="50" viewBox="0 0 50 50">
                            <rect width="50" height="50" fill="#f0f0f0"/>
                            <text x="50%" y="50%" dominant-baseline="middle" text-anchor="middle" font-size="20">📷</text>
                        </svg>
                    </div>
                    <div class="file-info">
                        <div class="file-name">📎 ${fileName}</div>
                        <div class="file-status saved-status">✓ Saved (Cloud)</div>
                    </div>
                </div>
            `;
        }
    });
    
    // Show newly selected files with status indicators
    uploadedFiles.forEach((imageEntry, index) => {
        let statusHTML = '';
        let actionHTML = '';
        let statusClass = imageEntry.uploadStatus; // pending, uploading, uploaded, failed
        
        // Determine status indicator
        if (statusClass === 'pending') {
            statusHTML = '<div class="file-status pending-status">⏳ Waiting...</div>';
            actionHTML = `<button class="remove-file-btn" onclick="removeFile(${index})">✕</button>`;
            
        } else if (statusClass === 'uploading') {
            statusHTML = `
                <div class="file-status uploading-status">
                    <div class="spinner-small"></div> Uploading...
                </div>
            `;
            actionHTML = ''; // Can't remove while uploading
            
        } else if (statusClass === 'uploaded') {
            statusHTML = '<div class="file-status uploaded-status">✓ Ready</div>';
            actionHTML = `<button class="remove-file-btn" onclick="removeFile(${index})">✕</button>`;
            
        } else if (statusClass === 'failed') {
            const errorMsg = imageEntry.uploadError || 'Upload failed';
            statusHTML = `
                <div class="file-status failed-status">
                    ✗ Failed
                    <span class="error-detail">${errorMsg}</span>
                </div>
            `;
            actionHTML = `
                <button class="retry-file-btn" onclick="retryImageUpload(${index})">↻ Retry</button>
                <button class="remove-file-btn" onclick="removeFile(${index})">✕</button>
            `;
        }
        
        // Get file size display
        const fileSizeMB = (imageEntry.fileSize / (1024 * 1024)).toFixed(2);
        
        html += `
            <div class="file-preview-item ${statusClass}">
                <div class="preview-thumbnail">
                    <img src="${imageEntry.previewUrl}" alt="${imageEntry.fileName}" />
                </div>
                <div class="file-info">
                    <div class="file-name">${imageEntry.fileName}</div>
                    <div class="file-size">${fileSizeMB} MB</div>
                    ${statusHTML}
                </div>
                <div class="file-actions">
                    ${actionHTML}
                </div>
            </div>
        `;
    });
    
    html += "</div>";
    fileListContainer.innerHTML = html;
}

// Handle file upload with duplicate detection and instant preview
function handleFileUpload(e) {
  const newFiles = Array.from(e.target.files);
  
  if (newFiles.length === 0) return;
  
  // Get already uploaded image names
  const previousImageNames = currentMarker?.attributes?.uploadedImageNames ?? [];
  
  let duplicateNames = [];
  let nonImageFiles = [];
  let addedCount = 0;
  
  newFiles.forEach(newFile => {
    // Check if it's an image file
    if (!newFile.type.startsWith("image/")) {
      nonImageFiles.push(newFile.name);
      return;
    }
    
    // Check for duplicate in pending uploads by name
    const isDuplicateInPending = uploadedFiles.some(entry => 
      (entry.fileName || entry.name) === newFile.name
    );
    
    // Check for duplicate in already uploaded images
    const isDuplicateInUploaded = previousImageNames.includes(newFile.name);
    
    if (isDuplicateInPending || isDuplicateInUploaded) {
      duplicateNames.push(newFile.name);
      return;
    }
    
    // Create instant preview using Blob URL
    const blobUrl = URL.createObjectURL(newFile);
    
    const imageEntry = {
      file: newFile,
      fileName: newFile.name,
      fileSize: newFile.size,
      previewUrl: blobUrl,           // Instant preview
      uploadStatus: 'pending',        // pending → uploading → uploaded → failed
      tempPath: null,                 // Filled after upload
      uploadProgress: 0,              // 0-100
      uploadError: null               // Error message if failed
    };
    
    uploadedFiles.push(imageEntry);
    addedCount++;
    
    // Upload immediately in background
    uploadImageInBackground(imageEntry);
  });
  
  // Show feedback messages
  if (nonImageFiles.length > 0) {
    showToast("Only image files are allowed. Some non-image files were ignored");
  }
  
  if (duplicateNames.length > 0) {
    duplicateNames.forEach(name => {
      showToast(`Duplicate image: "${name}" already selected or uploaded`);
    });
  }
  
  // Update UI if any files were added
  if (addedCount > 0) {
    updatePreviousImagesUI();
  }
  
  // Reset file input to allow re-selection
  e.target.value = '';
}

// Upload image immediately in background when selected
async function uploadImageInBackground(imageEntry) {
  if (!currentMarker) {
    console.error("No current marker for background upload");
    imageEntry.uploadStatus = 'failed';
    imageEntry.uploadError = 'No marker selected';
    updatePreviousImagesUI();
    return;
  }
  
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    imageEntry.uploadStatus = 'failed';
    imageEntry.uploadError = 'No authentication token';
    updatePreviousImagesUI();
    return;
  }
  
  // Update status to uploading
  imageEntry.uploadStatus = 'uploading';
  imageEntry.uploadProgress = 0;
  updatePreviousImagesUI();
  
  try {
    console.log(`Starting background upload: ${imageEntry.fileName}`);
    
    // Create FormData for binary upload
    const formData = new FormData();
    formData.append('image', imageEntry.file);
    formData.append('markerId', currentMarker.id);
    formData.append('projectId', projectName);
    
    const response = await fetch('/upload-temp-image', {
      method: 'POST',
      headers: {
        'Authorization': 'Bearer ' + token
      },
      body: formData
    });
    
    if (!response.ok) {
      const errorText = await response.text();
      throw new Error(errorText || `HTTP ${response.status}`);
    }
    
    const result = await response.json();
    
    // Success, Store temp path
    imageEntry.tempPath = result.tempPath;
    imageEntry.uploadStatus = 'uploaded';
    imageEntry.uploadProgress = 100;
    updatePreviousImagesUI();
    
    console.log(`Background upload complete: ${imageEntry.fileName}`);
    
  } catch (error) {
    console.error(`Background upload failed for ${imageEntry.fileName}:`, error);
    
    imageEntry.uploadStatus = 'failed';
    imageEntry.uploadError = error.message;
    imageEntry.uploadProgress = 0;
    updatePreviousImagesUI();
    
    showToast(`Failed to upload ${imageEntry.fileName}: ${error.message}`);
  }
}

// Retry failed upload
function retryImageUpload(index) {
  if (index < 0 || index >= uploadedFiles.length) return;
  
  const imageEntry = uploadedFiles[index];
  
  if (imageEntry.uploadStatus === 'failed') {
    imageEntry.uploadError = null;
    uploadImageInBackground(imageEntry);
  }
}

// Load saved markers
async function loadSavedMarkers() {
  try {
    const token = localStorage.getItem("ropoli_token");
    if (!token) {
      console.error("No token available");
      return;
    }
    
    // Get markers for the current project
    const resp = await fetch('/users/palettes/' + projectName, {
      headers: {
        'Authorization': 'Bearer ' + token
      }
    });
    
    if (!resp.ok) {
      throw new Error('Failed to load markers');
    }
    
    const savedMarkers = await resp.json();
    
    console.log("Loaded markers:", savedMarkers);
    
    // Clear existing markers array
    markers = [];
    
    // Add each marker to the map
    savedMarkers.forEach(markerData => {
      // Extract coordinates from the location data
      if (markerData.location && markerData.location.coordinates) {
        const [lng, lat] = markerData.location.coordinates;
        
        // Determine marker color based on completion status
        const markerColor = markerData.attributes && markerData.attributes.completed ? "orange" : "purple";
        
        const marker = new mapboxgl.Marker({ color: markerColor })
          .setLngLat([lng, lat])
          .addTo(map);
        
        // Store all marker data for editing
        marker.markerData = {
          id: markerData.uid || markerData._id,
          name: markerData.name,
          lat: lat,
          lng: lng,
          attributes: markerData.attributes || {},
          attachments: markerData.attachments || [],
          verification_status: markerData.verification_status || "Pending",
          lidarCaptures: [] // Will be populated from attachments
        };

        // Ensure attributes.poleName is set if server sent `name`
        if (
          marker.markerData.name &&
          (!marker.markerData.attributes || !marker.markerData.attributes.poleName)
        ) {
        if (marker?.markerData?.name && !marker?.markerData?.attributes?.poleName) {
            marker.markerData.attributes ??= {};
            marker.markerData.attributes.poleName = marker.markerData.name;
          }
        }
        
        // Convert attachments to lidarCaptures format
        if (markerData.attachments && markerData.attachments.length > 0) {
          marker.markerData.lidarCaptures = markerData.attachments.filter(att => 
            Array.isArray(att) && 
            att.length === 2 && 
            att[0] !== null && 
            att[1] !== null
          );
        }
        
        // Make the marker clickable for editing
        marker.getElement().addEventListener('click', (e) => {
          e.stopPropagation(); // Prevent map click event
          editExistingMarker(marker);
        });
        
        // Add to markers array for tracking
        markers.push(marker);
      }
    });
  } catch (err) {
    console.error("Error loading markers:", err);
  }
}

// Edit existing marker
function editExistingMarker(marker) {
  if (!marker.markerData) {
    showToast("No data available for this marker");
    return;
  }

  highlightMarker(marker);

  if (marker.markerData.attributes && marker.markerData.attributes.completed) {
    if (!confirm("This pole is marked as completed. Do you want to edit it?")) {
      return;
    }
  }
  
  // Set currentMarker = existing marker's data
  currentMarker = {
    id: marker.markerData.id,
    name: marker.markerData.name,
    lat: marker.markerData.lat,
    lng: marker.markerData.lng,
    attributes: marker.markerData.attributes || {},
    attachments: marker.markerData.attachments || [],
    lidarCaptures: marker.markerData.lidarCaptures || [],
    newLidarCaptures: [],
    existingMarker: marker,
    isEdit: true
  };
  
  openPoleForm(currentMarker).then(() => {
    // Pre-fill the form with existing data
    setTimeout(() => {
      // Basic Info - Pole Name with fallback to server's `name`
      const poleNameInput = document.getElementById('poleName');
      if (poleNameInput) {
        const existingPoleName =
          (currentMarker.attributes && currentMarker.attributes.poleName) ||
          currentMarker.name || '';

        poleNameInput.value = existingPoleName;
      }
      if (currentMarker.attributes.ropoliId) {
        //Overwrite the server value with actual hardware value from env.js
        document.getElementById('ropoliId').value = window.APP_ENV.CAMERA_ID;
      }
      if (currentMarker.attributes.completed) {
        document.getElementById('poleCompleted').checked = true;
      }
      
      // Downguys
      if (currentMarker.attributes.downguys && currentMarker.attributes.downguys.length > 0) {
        // Clear existing downguys first and reset counter
        document.getElementById('downguy-container').innerHTML = '';
        downguyCount = 0;
        
        // Add each saved downguy
        currentMarker.attributes.downguys.forEach((downguy, index) => {
          addDownguy();
          const count = index + 1;
          
          if (downguy.downguyDirection) {
            document.getElementById(`downguyDirection${count}`).value = downguy.downguyDirection;
          }
          if (downguy.downguySize) {
            document.getElementById(`downguySize${count}`).value = downguy.downguySize;
          }
          if (downguy.downguyType) {
            document.getElementById(`downguyType${count}`).value = downguy.downguyType;
          }
          if (downguy.downguyNote) {
            document.getElementById(`downguyNote${count}`).value = downguy.downguyNote;
          }
          if (downguy.downguyRodSize) {
            document.getElementById(`downguyRodSize${count}`).value = downguy.downguyRodSize;
          }
        });
      } else {
          // If no downguys, ensure counter is reset
          downguyCount = 0;
          document.getElementById('addDownguyBtn').innerHTML = '<span class="downguy-text">Add Downguy 1</span>';
      }
      
      // Update captures list UI if there are existing captures
      setTimeout(() => {
          if (currentMarker.lidarCaptures && currentMarker.lidarCaptures.length > 0) {
              updateCapturesListUI(false);
          }
          updatePreviousImagesUI();
      }, 100);
    }, 200);
  });
}

// Add downguy
function addDownguy() {
  // Increment the counter first => first downguy is 1
  downguyCount++;
  
  const container = document.getElementById("downguy-container");
  const newDownguySection = document.createElement("div");

  const downguyId = `downguySection${downguyCount}`;
  newDownguySection.id = downguyId;
  newDownguySection.classList.add("downguy-section", "expandable-panel");
  
  newDownguySection.innerHTML = `
    <div class="panel-header">
      <h5 class="downguy-text">Downguy ${downguyCount}</h5>
      <span class="toggle-icon">▼</span>
    </div>
    <div class="panel-content">
      <div class="formRow">
        <label for="downguyDirection${downguyCount}">Direction:</label>
        <select id="downguyDirection${downguyCount}">
          <option value="">Select Direction</option>
          <option value="E">East (E)</option>
          <option value="W">West (W)</option>
          <option value="N">North (N)</option>
          <option value="S">South (S)</option>
          <option value="NE">Northeast (NE)</option>
          <option value="NW">Northwest (NW)</option>
          <option value="SE">Southeast (SE)</option>
          <option value="SW">Southwest (SW)</option>
        </select>
      </div>
      <div class="formRow">
        <label for="downguySize${downguyCount}">Size (inches):</label>
        <input type="number" id="downguySize${downguyCount}" min="0.1" max="10" step="0.1" placeholder="Size in inches" />
      </div>
      <div class="formRow">
        <label for="downguyType${downguyCount}">Type:</label>
        <select id="downguyType${downguyCount}">
          <option value="">Select Type</option>
          <option value="Power">Power</option>
          <option value="Communication">Communication</option>
        </select>
      </div>
      <div class="formRow">
        <label for="downguyNote${downguyCount}">Note:</label>
        <input type="text" id="downguyNote${downguyCount}" maxlength="200" placeholder="Note (max 200 chars)" />
      </div>
      <div class="formRow">
        <label for="downguyRodSize${downguyCount}">Rod Size:</label>
        <input type="number" id="downguyRodSize${downguyCount}" min="5" max="25" step="0.5" placeholder="5-25" />
      </div>
      <button type="button" class="remove-btn" onclick="removeDownguy('${downguyId}')">Remove This Downguy</button>
    </div>
  `;
  container.appendChild(newDownguySection);
  
  const header = newDownguySection.querySelector('.panel-header');
  header.addEventListener('click', togglePanel);
  
  // Update the add button text with the next number
  document.getElementById('addDownguyBtn').innerHTML = `<span class="downguy-text">Add Downguy ${downguyCount + 1}</span>`;
}

// Remove downguy
function removeDownguy(id) {
  const section = document.getElementById(id);
  if (section) {
    section.remove();
    
    // Renumber all remaining downguys to maintain consecutive numbering
    renumberDownguys();
  }
}

function renumberDownguys() {
  const container = document.getElementById("downguy-container");
  const downguysSections = container.querySelectorAll('.downguy-section');
  
  // Update the count to match remaining sections
  downguyCount = downguysSections.length;
  
  // Renumber each downguy section
  downguysSections.forEach((section, index) => {
    const newNumber = index + 1;
    const oldId = section.id;
    const newId = `downguySection${newNumber}`;
    
    // Update section ID
    section.id = newId;
    
    // Update header text
    const headerText = section.querySelector('.downguy-text');
    if (headerText) {
      headerText.textContent = `Downguy ${newNumber}`;
    }
    
    // Update all form field IDs and labels
    const fields = [
      'downguyDirection',
      'downguySize',
      'downguyType',
      'downguyNote',
      'downguyRodSize'
    ];
    
    fields.forEach(fieldName => {
      // Find the field by partial ID match
      const field = section.querySelector(`[id^="${fieldName}"]`);
      if (field) {
  
        const currentValue = field.value;
        field.id = `${fieldName}${newNumber}`;
        field.value = currentValue;
        
        // Update the corresponding label
        const label = section.querySelector(`label[for^="${fieldName}"]`);
        if (label) {
          label.setAttribute('for', `${fieldName}${newNumber}`);
        }
      }
    });
    
    // Update remove button onclick
    const removeBtn = section.querySelector('.remove-btn');
    if (removeBtn) {
      removeBtn.setAttribute('onclick', `removeDownguy('${newId}')`);
    }
  });
  
  // Update the add button text with the correct next number
  document.getElementById('addDownguyBtn').innerHTML = 
    `<span class="downguy-text">Add Downguy ${downguyCount + 1}</span>`;
}

function resetDownguyCounter() {
  downguyCount = 0;
  const addBtn = document.getElementById('addDownguyBtn');
  if (addBtn) {
    addBtn.innerHTML = '<span class="downguy-text">Add Downguy 1</span>';
  }
}

// Reset form fields
function resetFormFields() {
  document.getElementById('poleName').value = '';
  document.getElementById('ropoliId').value = '';
  document.getElementById('poleCompleted').checked = false;
  if (document.getElementById('capturesList')) {
    document.getElementById('capturesList').innerHTML = "<em class='no-capture-text'>No captures yet</em>";
  }

  document.getElementById('downguy-container').innerHTML = '';
  
  resetDownguyCounter();
  
  uploadedFiles = [];
  updatePreviousImagesUI();
  
  document.getElementById('poleInformation').style.display = 'block';
}

// Cancel pole form
function cancelPoleForm() {

  // If there are no markers currently set, show a warning message and exit the function early
  if (!currentMarker) {
        showToast("No markers to clear!");
        return;
  }

  // Check if there's any data and ask for confirmation
  if (hasMarkerData()) {
    if (!confirm("This will discard all entered information. Are you sure you want to clear this marker?")) {
      return; // User cancelled, don't proceed
    }
  }

  // If save is in progress, abort it
  if (saveInProgress && saveController) {
    saveController.abort();
    saveInProgress = false;
    saveController = null;
    showToast("Save cancelled");
  }

  document.getElementById('poleInformation').style.display = 'none';

  removeMarkerHighlight();
    
  const bottomPanel = document.getElementById('bottomPanel');
  bottomPanel.style.height = '200px';
  bottomPanel.classList.remove('expanded');
  isBottomPanelExpanded = false;
  
  // Only remove temporary markers, not existing ones being edited
  if (currentMarker && currentMarker.tempMarker) {
    currentMarker.tempMarker.remove();
  }
  
  currentMarker = null;
  uploadedFiles = []; // Clear accumulated files
  updatePreviousImagesUI();

  if (document.getElementById('poleCompleted')) {
    document.getElementById('poleCompleted').checked = false;
  }
  
  resetDownguyCounter();

  const formSection = document.querySelector('.form-section');
  if (formSection) {
    formSection.scrollTop = 0;
  }
}

function addNoscrollStyle() {
    if (!document.getElementById('no-scroll-style')) {
        const style = document.createElement('style');
        style.id = 'no-scroll-style';
        style.textContent = `
            .no-scroll {
                overflow: hidden !important;
                height: 100vh !important;
            }
            
            .no-scroll .form-section {
                overflow-y: auto !important;
            }
        `;
        document.head.appendChild(style);
    }
}

// Handle browser back button during save
window.addEventListener('beforeunload', function (e) {
  if (saveInProgress) {
    e.preventDefault();
    e.returnValue = 'Save is in progress. Are you sure you want to leave?';
    return 'Save is in progress. Are you sure you want to leave?';
  }
});

function checkInitialViewState() {
    const cameraView = document.getElementById('cameraView');
    const bottomPanel = document.getElementById('bottomPanel');
    
    // If camera view is initially visible (not hidden), hide the bottom panel
    if (cameraView && !cameraView.classList.contains('hidden-view') && bottomPanel) {
        bottomPanel.style.display = 'none';
    }
}

// Show toast notification
function showToast(message) {
  const existingToast = document.querySelector('.toast');
  if (existingToast) {
    existingToast.remove();
  }
  
  const toast = document.createElement('div');
  toast.className = 'toast';
  toast.innerText = message;
  document.body.appendChild(toast);
  
  setTimeout(() => {
    toast.classList.add('visible');
  }, 10);
  
  setTimeout(() => {
    toast.classList.remove('visible');
    setTimeout(() => {
      toast.remove();
    }, 300);
  }, 3000);
}

function checkAndShowOfflineMapToast() {
  // Check if any offline map is currently loaded
  if (!window.currentOfflineMap) {
    showToast('Load an offline map to view map');
  }
}

function updateUIForSaveState(saving) {
  const saveBtn = document.querySelector('.save-upload-button');
  const clearBtn = document.querySelector('.clear-marker-button');
  const backArrow = document.getElementById('backArrow');
  
  if (saving) {
    // Disable all navigation and action buttons
    if (clearBtn) clearBtn.disabled = true;
    if (backArrow) backArrow.style.pointerEvents = 'none';
    
    // Add visual indicator
    document.getElementById("bottomPanel")?.classList.add("save-in-progress");
  } else {
    // Re-enable buttons
    if (clearBtn) clearBtn.disabled = false;
    if (backArrow) backArrow.style.pointerEvents = 'auto';
    
    // Remove visual indicator
    document.getElementById("bottomPanel")?.classList.remove("save-in-progress");
  }
}

function resetSaveBtnStatus(saveBtn, originalBtnText) {
  saveBtn.disabled = false;
  saveBtn.innerHTML = originalBtnText;
  saveInProgress = false;
  saveController = null;
  updateUIForSaveState(false);
}

function hasMarkerData() {
  if (!currentMarker) return false;
  
  // Check basic form fields
  const poleName = document.getElementById('poleName')?.value.trim();
  const isCompleted = document.getElementById('poleCompleted')?.checked;
  
  // Check for downguys
  const hasDownguys = document.querySelectorAll('.downguy-section').length > 0;
  
  // Check for uploaded files
  const hasFiles = uploadedFiles && uploadedFiles.length > 0;
  
  // Check for new LiDAR captures
  const hasNewCaptures = currentMarker.newLidarCaptures && currentMarker.newLidarCaptures.length > 0;
  
  return poleName || isCompleted || hasDownguys || hasFiles || hasNewCaptures;
}

// Save and upload marker
async function saveAndUploadMarker() {
  if (!currentMarker) {
    showToast("No marker selected!");
    return;
  }

  // Prevent multiple simultaneous saves
  if (saveInProgress) {
    showToast("Save already in progress");
    return;
  }
  
  // Reset all validation states
  document.querySelectorAll('.error-field').forEach(field => {
    field.classList.remove('error-field');
  });
  
  let hasErrors = false;

  const poleName = document.getElementById('poleName').value.trim();
  const ropoliId = document.getElementById('ropoliId').value.trim();
  
  if (!poleName || !ropoliId) {
    switchTab('basicInfo');
    
    if (!poleName) {
      document.getElementById('poleName').classList.add('error-field');
      showToast("Pole Name is required");
    }
    
    if (!ropoliId) {
      document.getElementById('ropoliId').classList.add('error-field');
      showToast("Ropoli ID is required");
    }
    
    return;
  }

  // Validate Downguy fields
  document.querySelectorAll(".downguy-section").forEach((section, index) => {
    const count = index + 1;
    
    // Size validation (0.1-10 inches)
    const sizeInput = document.getElementById(`downguySize${count}`);
    if (sizeInput && sizeInput.value) {
      const size = parseFloat(sizeInput.value);
      if (isNaN(size) || size < 0.1 || size > 10) {
        sizeInput.classList.add('error-field');
        switchTab('downguys');
        showToast("Downguy Size must be between 0.1 and 10 inches");
        hasErrors = true;
      }
    }
    
    // Rod Size validation (5-25)
    const rodSizeInput = document.getElementById(`downguyRodSize${count}`);
    if (rodSizeInput && rodSizeInput.value) {
      const rodSize = parseFloat(rodSizeInput.value);
      if (isNaN(rodSize) || rodSize < 5 || rodSize > 25) {
        rodSizeInput.classList.add('error-field');
        switchTab('downguys');
        showToast("Rod Size must be between 5 and 25");
        hasErrors = true;
      }
    }

  });

  // If any validation errors, stop form submission
  if (hasErrors) {
    return;
  }

  // Mark save as in progress
  saveInProgress = true;
  saveController = new AbortController();
  updateUIForSaveState(true);

  document.getElementById('poleName').classList.remove('error-field');
  document.getElementById('ropoliId').classList.remove('error-field');

  const saveBtn = document.querySelector('.save-upload-button');
  const originalBtnText = saveBtn.textContent;
  saveBtn.disabled = true;
  saveBtn.innerHTML = '<div class="spinner"></div> Saving...';
  
  currentMarker.attributes.poleName = poleName;
  currentMarker.attributes.ropoliId = ropoliId;
  currentMarker.attributes.completed = document.getElementById('poleCompleted').checked;
  
  // Process attachments - preserve existing and add new
  if (!currentMarker.attachments) {
    currentMarker.attachments = [];
  }
  
  // If this is an edit, preserve existing attachments
  if (currentMarker.isEdit && currentMarker.existingMarker && currentMarker.existingMarker.markerData.attachments) {
    // Start with existing attachments
    currentMarker.attachments = [...currentMarker.existingMarker.markerData.attachments];
  }
  
  // Add only new LiDAR captures
  if (currentMarker.newLidarCaptures && currentMarker.newLidarCaptures.length > 0) {
    const token = localStorage.getItem("ropoli_token");
    
    for (const capture of currentMarker.newLidarCaptures) {
      let imagePath = capture[0];
      let pcdPath = capture[1];
      
      // Ensure we have S3 base URL
      if (!window.s3BaseUrl) {
       try {
        const s3Response = await fetch('/s3-config', {
          headers: {
            'Authorization': 'Bearer ' + token
          }
        });
        if (s3Response.ok) {
          const s3Config = await s3Response.json();
          window.s3BaseUrl = s3Config.baseUrl;
        } else {
          throw new Error('Failed to get S3 configuration');
        }
       } catch (error) {
        showToast('Error: Unable to get storage configuration');
        resetSaveBtnStatus(saveBtn, originalBtnText);
        return;
       }
     }

     // Convert to S3 URL
     if (imagePath && !imagePath.startsWith(window.s3BaseUrl)) {
      if (imagePath.startsWith("downloads/")) {
        imagePath = window.s3BaseUrl + 
                    projectName + "/" + currentMarker.id + "/" + 
                    imagePath.split('/').pop();
      }
     }

     if (pcdPath && !pcdPath.startsWith(window.s3BaseUrl)) {
      if (pcdPath.startsWith("downloads/")) {
        pcdPath = window.s3BaseUrl + 
                  projectName + "/" + currentMarker.id + "/" + 
                  pcdPath.split('/').pop();
      }
     }
      
      // avoid duplicates
      const attachmentExists = currentMarker.attachments.some(att => 
        Array.isArray(att) && att[0] === imagePath && att[1] === pcdPath
      );
      
      if (!attachmentExists) {
        currentMarker.attachments.push([imagePath, pcdPath]);
      }
    }
  }
  
  // Check upload status and collect paths
  const imagePaths = [];
  
  if (uploadedFiles.length > 0) {
    console.log(`Checking status of ${uploadedFiles.length} images...`);
    
    // Count images by status
    const statusCounts = {
      pending: 0,
      uploading: 0,
      uploaded: 0,
      failed: 0
    };
    
    uploadedFiles.forEach(entry => {
      statusCounts[entry.uploadStatus]++;
    });
    
    console.log('Image status:', statusCounts);
    
    // Check if any images are still uploading or pending
    const stillUploading = uploadedFiles.filter(entry => 
      entry.uploadStatus === 'pending' || entry.uploadStatus === 'uploading'
    );
    
    if (stillUploading.length > 0) {
      const stillUploadingNames = stillUploading.map(e => e.fileName).join(', ');
      showToast(`Please wait: ${stillUploading.length} image(s) still uploading: ${stillUploadingNames}`);
      
      // Switch to images tab to show status
      switchTab('images');
      
      // Reset save state
      resetSaveBtnStatus(saveBtn, originalBtnText);
      return;
    }
    
    // Check for failed uploads
    const failedUploads = uploadedFiles.filter(entry => entry.uploadStatus === 'failed');
    
    if (failedUploads.length > 0) {
      const failedNames = failedUploads.map(e => e.fileName).join(', ');
      const errorMessages = failedUploads.map(e => `${e.fileName}: ${e.uploadError || 'Unknown error'}`).join('\n');
      
      console.error('Failed uploads:', errorMessages);
      
      // Switch to images tab to show failed uploads
      switchTab('images');
      
      // Ask user if they want to continue without failed images
      if (!confirm(
        `${failedUploads.length} image(s) failed to upload:\n\n${failedNames}\n\n` +
        `You can use the Retry button to try uploading them again, or ` +
        `click OK to save the pole without these images.`
      )) {
        // User wants to fix the issues
        resetSaveBtnStatus(saveBtn, originalBtnText);
        return;
      }
      
      // User chose to continue without failed images, they will be excluded
      console.log('User chose to continue without failed images');
    }
    
    // Collect temp paths from successfully uploaded images only
    uploadedFiles.forEach(entry => {
      if (entry.uploadStatus === 'uploaded' && entry.tempPath) {
        imagePaths.push(entry.tempPath);
      }
    });
    
    console.log(`Collected ${imagePaths.length} successfully uploaded image paths`);
    
    if (imagePaths.length === 0 && uploadedFiles.length > 0) {
      // All images failed
      showToast("All images failed to upload. Cannot save marker.");
      resetSaveBtnStatus(saveBtn, originalBtnText);
      return;
    }
  }

  // Collect downguy data from the dynamically added sections
  const downguys = [];
  document.querySelectorAll(".downguy-section").forEach((section, index) => {
    const count = index + 1;
    downguys.push({
      downguyDirection: document.getElementById(`downguyDirection${count}`)?.value || "",
      downguySize: document.getElementById(`downguySize${count}`)?.value || "",
      downguyType: document.getElementById(`downguyType${count}`)?.value || "",
      downguyNote: document.getElementById(`downguyNote${count}`)?.value || "",
      downguyRodSize: document.getElementById(`downguyRodSize${count}`)?.value || ""
    });
  });

  // Add downguys to marker attributes
  currentMarker.attributes.downguys = downguys;

  //Build marker payload with imagePaths
  const markerPayload = {
    project_id: projectName,
    marker: {
      id: currentMarker.id,
      lat: currentMarker.lat,
      lng: currentMarker.lng,
      attributes: currentMarker.attributes,
      cameraId: window.APP_ENV.CAMERA_ID || ""
    },
    imagePaths: imagePaths,
    attachments: currentMarker.attachments || []
  };

  console.log("Sending marker payload:", {
    project: projectName,
    marker: currentMarker.id,
    imagePaths: imagePaths.length,
    attachments: currentMarker.attachments.length
  });

  // Retrieve token from localStorage
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    showToast("No token available. Please log in.");
    resetSaveBtnStatus(saveBtn, originalBtnText);
    return;
  }

  // Create timeout promise
  const timeoutPromise = new Promise((_, reject) =>
    setTimeout(() => reject(new Error('Save timeout after 45 seconds')), 45000)
  );  //45seconds

  try {
    let resp = await Promise.race([
      fetch('/uploadMarker', {
        method: 'POST',
        headers: { 
          'Content-Type': 'application/json',
          'Authorization': 'Bearer ' + token
        },
        body: JSON.stringify(markerPayload),
        signal: saveController.signal
      }),
      timeoutPromise
    ]);
    
    if (!resp.ok) {
      const errorText = await resp.text();
      throw new Error(`Server error (${resp.status}): ${errorText}`);
    }
    
    let text = await resp.text();
    console.log("Upload response:", text);
    showToast("Save successful: " + text);

    // Update uploaded image names and cleanup Blob URLs
    if (imagePaths.length > 0) {
      if (!currentMarker.attributes.uploadedImageNames) {
        currentMarker.attributes.uploadedImageNames = [];
      }
      
      // Extract filenames from paths and add to tracking list
      imagePaths.forEach(path => {
        const filename = path.split('/').pop();
        if (!currentMarker.attributes.uploadedImageNames.includes(filename)) {
          currentMarker.attributes.uploadedImageNames.push(filename);
        }
      });
      
      console.log(`Tracked ${currentMarker.attributes.uploadedImageNames.length} uploaded images`);
    }
    
    // Cleanup Blob URLs to prevent memory leaks
    uploadedFiles.forEach(entry => {
      const url = entry?.previewUrl;
      if (url?.startsWith('blob:')) {
        URL.revokeObjectURL(url);
        console.log(`Revoked Blob URL for ${entry.fileName}`);
      }
    });

    // Handle marker update on the map
    if (currentMarker.isEdit && currentMarker.existingMarker) {
      // Remove the old marker from msp
      currentMarker.existingMarker.remove();
      
      // Remove from markers array
      const markerIndex = markers.indexOf(currentMarker.existingMarker);
      if (markerIndex > -1) {
        markers.splice(markerIndex, 1);
      }
    }

    // Remove the temporary marker if it exists
    if (currentMarker.tempMarker) {
      currentMarker.tempMarker.remove();
    }

    // Add marker with color based on completion status
    const markerColor = currentMarker.attributes.completed ? "orange" : "purple";
    const savedMarker = new mapboxgl.Marker({ color: markerColor })
      .setLngLat([currentMarker.lng, currentMarker.lat])
      .addTo(map);

    // Store the complete marker data for future editing
    const lngNum = Number(currentMarker.lng);
    const latNum = Number(currentMarker.lat);
    const coordKey = `${lngNum.toFixed(6)},${latNum.toFixed(6)}`;

    savedMarker.markerData = {
      id: currentMarker.id,
      key: coordKey,
      lat: latNum,
      lng: lngNum,
      attributes: currentMarker.attributes,
      attachments: currentMarker.attachments || [],
      lidarCaptures: currentMarker.lidarCaptures || [],
      verification_status: currentMarker.verification_status || "Verified"
    };

    // Make the marker clickable for editing
    savedMarker.getElement().addEventListener('click', (e) => {
      e.stopPropagation(); // Prevent map click event
      editExistingMarker(savedMarker);
    });

    // Add to markers array for tracking
    markers.push(savedMarker);

    // Check if we hit the 500 marker limit
    if (markers.length >= 500) {
        showToast("Maximum limit - reached 500 poles");
    }

    document.getElementById('poleInformation').style.display = 'none';
    const bottomPanel = document.getElementById('bottomPanel');
    bottomPanel.style.height = '200px';
    bottomPanel.classList.remove('expanded');
    isBottomPanelExpanded = false;
    
    removeMarkerHighlight();
    
    currentMarker = null;
    uploadedFiles = [];  // Clear the upload queue
    updatePreviousImagesUI();

  } catch (ex) {
    if (ex.name === 'AbortError') {
      console.log("Save was cancelled");
      showToast("Save cancelled");
    } else if (ex.message.includes('timeout') || ex.message.includes('Timeout')) {
      console.error("Save timeout:", ex);
      showToast("Save timed out. Please try again.");
    } else if (ex.message.includes('NetworkError') || ex.message.includes('fetch') || ex.message.includes('Failed to fetch')) {
      console.error("Network error:", ex);
      showToast("Network error. Please check your connection and try again.");
    } else {
      console.error("Save error:", ex);
      showToast("Error: " + ex.message);
    }
   } finally {
    saveInProgress = false;
    saveController = null;
    updateUIForSaveState(false);
    
    // Only update UI if save button still exists ie. page hasn't navigated
    const currentSaveBtn = document.querySelector('.save-upload-button');
    if (currentSaveBtn && currentSaveBtn.parentNode) {
      currentSaveBtn.disabled = false;
      currentSaveBtn.innerHTML = originalBtnText;
    }
  }
}

// Read file as base64 dataURL
function fileToBase64(file) {
  return new Promise((resolve, reject) => {
    let reader = new FileReader();
    reader.onload = () => resolve(reader.result);
    reader.onerror= () => reject(reader.error);
    reader.readAsDataURL(file);
  });
}

// Upload image using FormData (binary upload)
async function uploadImageWithFormData(file, markerId, projectId) {
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    throw new Error("No token available");
  }
  
  const formData = new FormData();
  formData.append('image', file);
  formData.append('markerId', markerId);
  formData.append('projectId', projectId);
  
  const response = await fetch('/upload-temp-image', {
    method: 'POST',
    headers: {
      'Authorization': 'Bearer ' + token
    },
    body: formData  // Binary upload
  });
  
  if (!response.ok) {
    const errorText = await response.text();
    throw new Error(`Upload failed: ${errorText}`);
  }
  
  return await response.json();
}

// Initialize Socket.IO for camera stream
function initializeSocketIO() {
  const socketIoUrl = "http://" + window.location.hostname + ":3000/socket.io/socket.io.js";
  const s = document.createElement('script');
  s.src = socketIoUrl;
  document.head.appendChild(s);

  s.onload = function() {
    initializeCameraStream();
  };
}

// Initialize camera stream
function initializeCameraStream() {
  // Clean up existing socket if any
  if (socket) {
    socket.removeAllListeners('camera-frame');
    socket.disconnect();
    socket = null;
  }
  
  // Clear the camera feed
  const cameraFeed = document.getElementById('cameraFeed');
  if (cameraFeed) {
    cameraFeed.src = '';
  }
  
  // Create new socket connection
  socket = io("http://" + window.location.hostname + ":3000");
  
  socket.on('connect', function() {
    console.log('Camera stream connected');
    cameraStreamActive = true;
  });
  
  socket.on('disconnect', function() {
    console.log('Camera stream disconnected');
    cameraStreamActive = false;
  });
  
  socket.on('camera-frame', (data) => {
    if (cameraStreamActive) {
      const blob = new Blob([data], { type: 'image/jpeg' });
      const url = URL.createObjectURL(blob);
      const cameraFeed = document.getElementById('cameraFeed');
      if (cameraFeed) {
        // Revoke the previous URL to prevent memory leaks
        if (cameraFeed.dataset.previousUrl) {
          URL.revokeObjectURL(cameraFeed.dataset.previousUrl);
        }
        cameraFeed.src = url;
        cameraFeed.dataset.previousUrl = url;
      }
    }
  });
  
  socket.on('error', function(error) {
    console.error('Camera stream error:', error);
    cameraStreamActive = false;
  });
}

// Refresh camera feed
let isRefreshing = false;
function refreshCameraFeed() {
  // Prevent multiple simultaneous refreshes
  if (isRefreshing) return;
  
  const refreshBtn = document.getElementById('cameraRefreshBtn');
  
  // Visual feedback
  isRefreshing = true;
  refreshBtn.classList.add('refreshing');
  refreshBtn.disabled = true;
  
  // Show a brief loading state on the camera feed
  const cameraFeed = document.getElementById('cameraFeed');
  const originalSrc = cameraFeed.src;
  cameraFeed.style.opacity = '0.5';
  
  // Disconnect and reconnect
  setTimeout(() => {
    initializeCameraStream();
    
    // Remove visual feedback after a short delay
    setTimeout(() => {
      cameraFeed.style.opacity = '1';
      refreshBtn.classList.remove('refreshing');
      refreshBtn.disabled = false;
      isRefreshing = false;
      showToast('Camera feed refreshed');
    }, 1000);
  }, 100);
}

// Offline maps functions
function showOfflineMaps() {
  document.getElementById('offlineMapsModal').style.display = 'block';
  loadOfflineMaps();
}

function hideOfflineMaps() {
  document.getElementById('offlineMapsModal').style.display = 'none';
}

// Load list of available offline maps
function loadOfflineMaps() {
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    document.getElementById('offlineMapsList').innerHTML = '<p>Please log in to view offline maps.</p>';
    return;
  }
  
  fetch('/offline-map/list', {
    headers: {
      'Authorization': 'Bearer ' + token
    }
  })
  .then(response => {
    if (!response.ok) {
      throw new Error('Failed to load offline maps');
    }
    return response.json();
  })
  .then(data => {
    if (data.length === 0) {
      document.getElementById('offlineMapsList').innerHTML = '<p>No offline maps available.</p>';
      return;
    }
    
    let html = '';
    data.forEach(offlineMap => {
      const styleDisplay = offlineMap.style === 'satellite-v9' ? 'Satellite' : 'Streets';
      html += `
        <li class="items">
          <div class="row-container d-flex flex-row">
            <div class="name-style-container d-flex flex-column">
              <div class="d-flex">
                <p class="region-name">${offlineMap.name}</p>
              </div>
              <div class="style-zoom-container d-flex flex-row" style="gap: 10px;">
                <div class="d-flex flex-row" style="gap: 5px;">
                  <p class="text-styling">Style </p>
                  <div class="style-type">${styleDisplay}</div>
                </div>
                <div class="d-flex flex-row" style="gap: 5px;">
                  <p class="text-styling">Zoom </p>
                  <div class="style-type">${offlineMap.minZoom}-${offlineMap.maxZoom}</div>
                </div>
              </div>
            </div>
            <div class="use-button-container d-flex align-items-center">
              <button class="use-button" onclick="useOfflineMap('${offlineMap.id}')">Use</button>
            </div>
          </div>
        </li>
      `;
    });
    document.getElementById('offlineMapsList').innerHTML = html;
  })
  .catch(error => {
    console.error('Error loading offline maps:', error);
    document.getElementById('offlineMapsList').innerHTML = '<p>Error loading offline maps: ' + error.message + '</p>';
  });
}

// Use an offline map
function useOfflineMap(mapId) {
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    alert("No token available. Please log in.");
    return;
  }

  logOffline(`useOfflineMap(${mapId}) called. Online? ${navigator.onLine}`);

  // Track if already processing this map to prevent infinite loops
  if (!window.offlineMapProcessing) {
    window.offlineMapProcessing = {};
  }
  
  // If already processing this map, skip
  if (window.offlineMapProcessing[mapId]) {
    logOffline(`Already processing map ${mapId}, skipping duplicate call`);
    return;
  }
  
  // Mark as processing
  window.offlineMapProcessing[mapId] = true;

  fetch('/offline-map/view/' + mapId, {
    headers: { 'Authorization': 'Bearer ' + token }
  })
  .then(response => {
    logOffline(`/offline-map/view/${mapId} -> ${response.status}`);
    if (!response.ok) throw new Error('Failed to load offline map');
    return response.json();
  })
  .then(data => {
    window.currentOfflineMap = data;
    logOffline("Offline map metadata:", data);

    // Apply the map
    const applyOfflineMap = () => {
      // Clean up any previous offline map resources
      cleanupPreviousOfflineMap();

      // Calculate center from bounds
      const centerLng = (data.bounds[0][0] + data.bounds[1][0]) / 2;
      const centerLat = (data.bounds[0][1] + data.bounds[1][1]) / 2;

      const sourceId = `offline-tiles-${mapId}`;
      const layerId  = `offline-base-${mapId}`;
      const boundarySourceId = `offline-boundary-${mapId}`;
      const boundaryLayerId  = `offline-boundary-line-${mapId}`;

      logOffline("Adding offline raster source/layer", { sourceId, layerId });

      if (!map.getSource(sourceId)) {
        map.addSource(sourceId, {
          type: 'raster',
          tiles: [`/offline-maps/${mapId}/{z}/{x}/{y}.png`],
          tileSize: 256,
          minzoom: data.minZoom,
          maxzoom: data.maxZoom
        });
      }

      if (!map.getLayer(layerId)) {
        // Try to insert below any label layer if available
        const style = map.getStyle();
        let beforeId;
        if (style && style.layers) {
          const labelLayer = style.layers.find(l => l.type === 'symbol');
          beforeId = labelLayer ? labelLayer.id : undefined;
        }
        map.addLayer({
          id: layerId,
          type: 'raster',
          source: sourceId,
          minzoom: data.minZoom,
          maxzoom: data.maxZoom,
          paint: { 'raster-opacity': 1.0 }
        }, beforeId);
      }

      // Draw bounds overlay
      addOrUpdateOfflineBoundary(data, boundarySourceId, boundaryLayerId);

      // Fit to bounds
      if (data.bounds && data.bounds.length === 2) {
        logOffline("Fitting map to offline bounds");
        map.fitBounds(data.bounds, { padding: 40, animate: false });
      } else {
        logOffline("No bounds found; centering fallback", { centerLng, centerLat });
        map.setCenter([centerLng, centerLat]);
      }

      // Online fallback layer only if we're actually online and have a token
      if (navigator.onLine && mapboxgl.accessToken) {
        logNet("Online; adding online fallback layer under offline layer.");
        addOnlineFallbackLayer();
      } else {
        logOffline("Staying purely offline; no online fallback layer will be added.");
      }

      // Only show toast once per map load
      if (!window.offlineMapToastShown || window.offlineMapToastShown !== mapId) {
        showToast(`Using offline map: ${data.name}`);
        window.offlineMapToastShown = mapId;
      }
    };

    // First attempt
    whenStyleReady(() => {
      try {
        applyOfflineMap();
      } catch (e) {
        logOffline("First attempt error:", e);
      }
    });

    // Second attempt after a delay
    setTimeout(() => {
      try {
        // Check if map style is loaded, if not set it again
        if (!map.isStyleLoaded || !map.isStyleLoaded()) {
          logOffline("Style not loaded on second attempt, setting OFFLINE_BASE_STYLE again");
          map.setStyle(OFFLINE_BASE_STYLE);
          
          whenStyleReady(() => {
            try {
              applyOfflineMap();
            } catch (e) {
              logOffline("Second attempt error:", e);
            }
          });
        } else {
          // Style is loaded, just apply the map
          applyOfflineMap();
        }
      } catch (e) {
        logOffline("Error in second attempt:", e);
      } finally {
        // Clear processing flag after both attempts
        setTimeout(() => {
          delete window.offlineMapProcessing[mapId];
        }, 1000);
      }
    }, 800); // 800ms delay for second attempt

  })
  .catch(err => {
    // Clear processing flag on error
    delete window.offlineMapProcessing[mapId];
    console.error('Error using offline map:', err);
    showToast('Error using offline map: ' + (err && err.message ? err.message : err));
  });
}

function addOrUpdateOfflineBoundary(data, boundarySourceId, boundaryLayerId) {
  let polygonCoordinates;

  if (Array.isArray(data.coordinates) && data.coordinates.length > 2) {
    const ring = data.coordinates.slice();

    // Ensure the ring is closed
    const first = ring[0], last = ring[ring.length - 1];
    if (first[0] !== last[0] || first[1] !== last[1]) {
      ring.push(first);
    }

    polygonCoordinates = [ring];
  }

  else if (Array.isArray(data.boundaryPolygon) && data.boundaryPolygon.length) {
    polygonCoordinates = data.boundaryPolygon;
  }

  // Fallback: build a rectangle from bounds
  else if (data.bounds && data.bounds.length === 2) {
    polygonCoordinates = [[
      [data.bounds[0][0], data.bounds[0][1]],
      [data.bounds[1][0], data.bounds[0][1]],
      [data.bounds[1][0], data.bounds[1][1]],
      [data.bounds[0][0], data.bounds[1][1]],
      [data.bounds[0][0], data.bounds[0][1]]
    ]];
  } else {
    console.warn("[OFFLINE] No polygon or bounds found for offline boundary overlay.");
    return;
  }

  if (map.getSource(boundarySourceId)) {
    map.getSource(boundarySourceId).setData({
      type: "Feature",
      geometry: { type: "Polygon", coordinates: polygonCoordinates }
    });
  } else {
    map.addSource(boundarySourceId, {
      type: "geojson",
      data: {
        type: "Feature",
        geometry: { type: "Polygon", coordinates: polygonCoordinates }
      }
    });
  }

  // Add/update the dashed line layer
  if (!map.getLayer(boundaryLayerId)) {
    map.addLayer({
      id: boundaryLayerId,
      type: "line",
      source: boundarySourceId,
      paint: {
        "line-color": "#ff0000",
        "line-width": 2,
        "line-dasharray": [2, 2]
      }
    });
  }
}

// Helper function to clean up previous offline map sources and layers
function cleanupPreviousOfflineMap() {
  // Get current map ID if exists
  const currentMapId = window.currentOfflineMap ? window.currentOfflineMap.id : null;
  
  // Remove all offline-related sources and layers except the current one
  const style = (map && map.isStyleLoaded && map.isStyleLoaded()) ? map.getStyle() : null;
  
  if (style && style.layers) {
    style.layers.forEach(layer => {
      // Skip if it's the current map's layer
      if (currentMapId && (layer.id === `offline-base-${currentMapId}` || 
          layer.id === `online-base-${currentMapId}` ||
          layer.id === `offline-boundary-line-${currentMapId}`)) {
        return;
      }
      
      if (layer.id.includes('offline-') || layer.id.includes('online-base-')) {
        try {
          map.removeLayer(layer.id);
        } catch (e) {
          console.log('Layer already removed:', layer.id);
        }
      }
    });
  }
  
  if (style && style.sources) {
    Object.keys(style.sources).forEach(sourceId => {
      // Skip if it's the current map's source
      if (currentMapId && (sourceId === `offline-tiles-${currentMapId}` || 
          sourceId === `mapbox-base-${currentMapId}` ||
          sourceId === `offline-boundary-${currentMapId}`)) {
        return;
      }
      
      if (sourceId.includes('offline-') || sourceId.includes('mapbox-base-')) {
        try {
          map.removeSource(sourceId);
        } catch (e) {
          console.log('Source already removed:', sourceId);
        }
      }
    });
  }
}

function updateZoomIndicator(offlineMapData) {
  // Remove existing indicator
  const existingIndicator = document.querySelector('.map-status-indicator');
  if (existingIndicator) {
    existingIndicator.remove();
  }
  
  // Create new indicator
  const statusIndicator = document.createElement('div');
  statusIndicator.className = 'map-status-indicator';
  statusIndicator.style.cssText = `
    position: absolute;
    bottom: 40px;
    left: 10px;
    background-color: rgba(0, 0, 0, 0.8);
    color: white;
    padding: 10px 15px;
    border-radius: 4px;
    font-size: 12px;
    z-index: 10;
    pointer-events: none;
    max-width: 200px;
  `;
  
  // Update indicator on zoom change
  const updateIndicatorText = () => {
    const currentZoom = Math.round(map.getZoom());
    const isInRange = currentZoom >= offlineMapData.minZoom && 
                      currentZoom <= offlineMapData.maxZoom;
    
    statusIndicator.innerHTML = `
      <div><strong>${offlineMapData.name}</strong></div>
      <div>Current zoom: ${currentZoom}</div>
      <div>Offline range: ${offlineMapData.minZoom}-${offlineMapData.maxZoom}</div>
      <div style="color: ${isInRange ? '#4CAF50' : '#FF9800'}">
        ${isInRange ? '✓ Offline tiles available' : '⚠ Outside offline range'}
      </div>
    `;
  };
  
  updateIndicatorText();
  document.getElementById('mapContainer').appendChild(statusIndicator);
  
  // Update on zoom
  map.on('zoom', updateIndicatorText);
}

function addOfflineMapBoundary(data) {
  // Use unique IDs for boundary
  const boundarySourceId = `offline-boundary-${data.id}`;
  const boundaryLayerId = `offline-boundary-line-${data.id}`;
  
  // Remove any existing boundary only if it exists
  if (map.getLayer(boundaryLayerId)) {
    map.removeLayer(boundaryLayerId);
  }
  if (map.getSource(boundarySourceId)) {
    map.removeSource(boundarySourceId);
  }
  
  let polygonCoordinates;
  if (data.coordinates && Array.isArray(data.coordinates)) {
    const coords = [...data.coordinates];
    if (coords.length > 0 && 
        (coords[0][0] !== coords[coords.length-1][0] || 
         coords[0][1] !== coords[coords.length-1][1])) {
      coords.push(coords[0]);
    }
    polygonCoordinates = [coords];
  } else {
    // Fall back to bounds rect if no polygon coordinates
    polygonCoordinates = [[
      [data.bounds[0][0], data.bounds[0][1]],
      [data.bounds[1][0], data.bounds[0][1]],
      [data.bounds[1][0], data.bounds[1][1]],
      [data.bounds[0][0], data.bounds[1][1]],
      [data.bounds[0][0], data.bounds[0][1]]
    ]];
  }
  
  // Add boundary visualization with unique IDs
  map.addSource(boundarySourceId, {
    type: 'geojson',
    data: {
      type: 'Feature',
      geometry: {
        type: 'Polygon',
        coordinates: polygonCoordinates
      }
    }
  });
  
  map.addLayer({
    id: boundaryLayerId,
    type: 'line',
    source: boundarySourceId,
    paint: {
      'line-color': '#3498db',
      'line-width': 2,
      'line-dasharray': [2, 2],
      'line-opacity': 0.7
    }
  });
}

function navigateToMapDownload() {
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    showToast("No token available. Please log in first.");
    window.location.href = '/login';
    return;
  }
  
  window.location.href = '/map-download?token=' + encodeURIComponent(token);
}

// Network state monitoring
function checkInitialNetworkState() {
  if (!navigator.onLine) {
    showOfflineIndicator();
    
    // Try to auto-load linked map first, fallback to first available map
    const projectId = projectName; // Current project
    const linkedMapId = typeof getLinkedMapForProject === 'function' ? 
                       getLinkedMapForProject(projectId) : null;
    
    if (linkedMapId) {
      console.log('[Network] Offline - loading linked map:', linkedMapId);
      useOfflineMap(linkedMapId);
    } else {
      console.log('[Network] Offline - loading first available map');
      autoLoadFirstOfflineMap();
    }
  }
}

function showOfflineIndicator() {
  if (!document.querySelector('.offline-indicator')) {
    const offlineIndicator = document.createElement('div');
    offlineIndicator.className = 'offline-indicator';
    offlineIndicator.innerText = 'Offline Mode - Using stored maps';
    document.body.prepend(offlineIndicator);
  }
}

function autoLoadFirstOfflineMap() {
  const token = localStorage.getItem("ropoli_token");
  if (!token) return;
  
  fetch('/offline-map/list', {
    headers: {
      'Authorization': 'Bearer ' + token
    }
  })
  .then(response => response.json())
  .then(data => {
    if (data.length > 0 && data[0].status === 'completed') {
      useOfflineMap(data[0].id);
      showToast('Auto-loaded offline map: ' + data[0].name);
    }
  })
  .catch(error => {
    console.error('Error auto-loading offline map:', error);
  });
}

// Network monitoring
let networkStateCheckInterval = null;
let lastNetworkState = navigator.onLine;

function startNetworkMonitoring() {
  // Checking network state every 5 seconds
  networkStateCheckInterval = setInterval(() => {
    const currentNetworkState = navigator.onLine;
    
    if (currentNetworkState !== lastNetworkState) {
      lastNetworkState = currentNetworkState;
      handleNetworkStateChange(currentNetworkState);
    }
  }, 5000);
}

function handleNetworkStateChange(isOnline) {
  if (isOnline) {
    showToast('Connection restored. Map tiles will update automatically.');
    
    // Only add online fallback when actually online
    if (window.currentOfflineMap) {
      addOnlineFallbackLayer();
    }
  } else {
    showToast('Connection lost. Using offline maps where available.');
    
    // Don't add online layers when offline
    checkAndLoadBestOfflineMap();
  }
}

function addOnlineFallbackLayer() {
  if (!mapboxgl.accessToken || !window.currentOfflineMap) return;
  
  const fallbackSourceId = `mapbox-fallback-${window.currentOfflineMap.id}`;
  const fallbackLayerId = `online-fallback-${window.currentOfflineMap.id}`;
  
  if (!map.getSource(fallbackSourceId)) {
    map.addSource(fallbackSourceId, {
      type: 'raster',
      tiles: [`https://api.mapbox.com/styles/v1/mapbox/streets-v11/tiles/{z}/{x}/{y}?access_token=${mapboxgl.accessToken}`],
      tileSize: 256
    });
    
    // Find the offline layer to add this underneath
    const offlineLayerId = `offline-base-${window.currentOfflineMap.id}`;
    
    map.addLayer({
      id: fallbackLayerId,
      type: 'raster',
      source: fallbackSourceId,
      minzoom: 0,
      maxzoom: 22,
      paint: {
        'raster-opacity': 0.8
      }
    }, map.getLayer(offlineLayerId) ? offlineLayerId : undefined);
  }
}

function checkAndLoadBestOfflineMap() {
  const token = localStorage.getItem("ropoli_token");
  if (!token) return;
  
  const center = map.getCenter();
  
  fetch('/offline-map/list', {
    headers: {
      'Authorization': 'Bearer ' + token
    }
  })
  .then(response => response.json())
  .then(maps => {
    let bestMap = null;
    let bestDistance = Infinity;
    
    maps.forEach(offlineMap => {
      if (offlineMap.status === 'completed' && offlineMap.bounds) {
        //center of offline map
        const mapCenterLng = (offlineMap.bounds[0][0] + offlineMap.bounds[1][0]) / 2;
        const mapCenterLat = (offlineMap.bounds[0][1] + offlineMap.bounds[1][1]) / 2;
        
        const distance = Math.sqrt(
          Math.pow(center.lng - mapCenterLng, 2) + 
          Math.pow(center.lat - mapCenterLat, 2)
        );
        
        // Check if current location is within bounds
        if (center.lng >= offlineMap.bounds[0][0] && 
            center.lng <= offlineMap.bounds[1][0] &&
            center.lat >= offlineMap.bounds[0][1] && 
            center.lat <= offlineMap.bounds[1][1]) {
          bestMap = offlineMap;
          bestDistance = 0;
        } else if (distance < bestDistance) {
          bestMap = offlineMap;
          bestDistance = distance;
        }
      }
    });
    
    if (bestMap) {
      useOfflineMap(bestMap.id);
    }
  })
  .catch(error => {
    console.error('Error finding offline maps:', error);
  });
}

// Event listeners
window.addEventListener('load', function() {
  if (!navigator.onLine) {
    const offlineIndicator = document.createElement('div');
    offlineIndicator.className = 'offline-indicator';
    offlineIndicator.innerText = 'Offline Mode - Using stored maps';
    document.body.prepend(offlineIndicator);
    
    setTimeout(showOfflineMaps, 1000);
  }
  // Check initial network state
  checkInitialNetworkState();
});

window.addEventListener('offline', function() {
  showToast('You are now offline. Please use offline maps.');
  
  if (!document.querySelector('.offline-indicator')) {
    const offlineIndicator = document.createElement('div');
    offlineIndicator.className = 'offline-indicator';
    offlineIndicator.innerText = 'Offline Mode - Using stored maps';
    document.body.prepend(offlineIndicator);
  }
  
  showOfflineMaps();
});

window.addEventListener('online', function() {
  const offlineIndicator = document.querySelector('.offline-indicator');
  if (offlineIndicator) {
    offlineIndicator.remove();
  }
  
  showToast('You are back online. You can continue using online maps or offline maps.');
});

// Start network monitoring on DOM load
document.addEventListener('DOMContentLoaded', startNetworkMonitoring);

// Cleanup on page unload
window.addEventListener('beforeunload', () => {
  // Stop satellite monitoring
  stopSatelliteMonitoring();
  
  if (networkStateCheckInterval) {
    clearInterval(networkStateCheckInterval);
  }
  if (socket) {
    socket.disconnect();
  }
});