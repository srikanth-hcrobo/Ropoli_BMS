// Global variables
let map;
let draw;
let progressPollingInterval = null;
let currentDownloadId = null;

mapboxgl.accessToken = window.APP_ENV?.MAPBOX_TOKEN;

// Show modal with custom message
function showMapActionModal(title, message, type = 'success') {
  const modal = document.getElementById('mapActionModal');
  const modalTitle = document.getElementById('modalTitle');
  const modalMessage = document.getElementById('modalMessage');
  
  // Set content
  modalTitle.textContent = title;
  modalMessage.textContent = message;
  
  // Reset and add type class
  modal.className = 'modal modal-visible ' + type;
  
  // Prevent background scroll
  document.body.classList.add('modal-open');
}

// Close modal
function closeMapActionModal() {
  const modal = document.getElementById('mapActionModal');
  modal.classList.remove('modal-visible');
  document.body.classList.remove('modal-open');
}

// Initialize the page
document.addEventListener('DOMContentLoaded', function() {
  const urlParams = new URLSearchParams(window.location.search);
  const tokenFromUrl = urlParams.get('token');
  
  if (tokenFromUrl) {
    console.log("Token found in URL, storing it");
    localStorage.setItem("ropoli_token", tokenFromUrl);
  }
  
  // Check if we have a token
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    console.error("No token available");
    showMapActionModal("Authentication Error", "No token available. Please log in first.", "error");
    setTimeout(() => {
      window.location.href = '/login';
    }, 2000);
    return;
  }

  // Ensure accordion starts collapsed
  $('#collapseOne').removeClass('show');
  $('[data-target="#collapseOne"]').attr('aria-expanded', 'false').addClass('collapsed');
  
  // Initialize the map and load data
  initializeMap();
  
  // Setup Bootstrap accordion chevron toggle
  setupAccordionChevrons();
  
  // Setup back button
  setupBackButton();
});

function setupAccordionChevrons() {
  $('#collapseOne').on('show.bs.collapse', function () {
    // Rotate chevron when opening
    $('[data-target="#collapseOne"] .chevron-indicator').css('transform', 'rotate(180deg)');
  });

  $('#collapseOne').on('shown.bs.collapse', function () {
    document.querySelector('.map-container').style.marginTop = '120px';
  });

  $('#collapseOne').on('hide.bs.collapse', function () {
    // Rotate chevron back when closing
    $('[data-target="#collapseOne"] .chevron-indicator').css('transform', 'rotate(0deg)');
  });

  $('#collapseOne').on('hidden.bs.collapse', function () {
    document.querySelector('.map-container').style.marginTop = '5px';
  });
}


function setupBackButton() {
  document.getElementById("backArrow").addEventListener("click", function () {
    window.history.back();
  });
}

function initializeMap() {
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    console.error("No token available");
    showMapActionModal("Authentication Error", "No token available. Please log in first.", "error");
    setTimeout(() => {
      window.location.href = '/login';
    }, 2000);
    return;
  }
  
  // Fetch token from server if not available in APP_ENV
  if (!window.APP_ENV?.MAPBOX_TOKEN) {
    fetch('/mapbox-token', {
      headers: {
        'Authorization': 'Bearer ' + token
      }
    })
    .then(response => response.json())
    .then(data => {
      mapboxgl.accessToken = data.token;
      createMap();
    })
    .catch(error => {
      console.error('Error fetching Mapbox token:', error);
      createMap();
    });
  } else {
    mapboxgl.accessToken = window.APP_ENV.MAPBOX_TOKEN;
    createMap();
  }
}

function createMap() {
  // Create map
  map = new mapboxgl.Map({
    container: 'map',
    style: 'mapbox://styles/mapbox/streets-v11',
    center: [-84.39836, 33.75142],
    zoom: 15
  });

  // Initialize the draw control for polygon selection
  draw = new MapboxDraw({
    displayControlsDefault: false,
    controls: {
      polygon: true,
      trash: true
    }
  });
  map.addControl(draw);

  // Add geocoder to the search input
  const geocoder = new MapboxGeocoder({
    accessToken: mapboxgl.accessToken,
    mapboxgl: mapboxgl,
    marker: false,
    placeholder: 'Search for a location',
    zoom: 15
  });

  // Instead of adding to map, attach to our custom search input
  const searchInput = document.getElementById('mapSearchInput');
  const searchContainer = document.querySelector('.map-search');
  
  // Replace the input with geocoder
  searchContainer.innerHTML = '';
  geocoder.addTo(searchContainer);

  // Keyboard isn't active unless search input is selected
  const geocoderInput = searchContainer.querySelector('.mapboxgl-ctrl-geocoder input');
  geocoderInput.setAttribute('readonly', true);
  geocoderInput.addEventListener('focus', () => {
    geocoderInput.removeAttribute('readonly');
  });

  
  // Style the geocoder to match our design
  const geocoderElement = searchContainer.querySelector('.mapboxgl-ctrl-geocoder');
  geocoderElement.style.width = '100%';
  geocoderElement.style.maxWidth = '100%';
  geocoderElement.style.height = '56px';
  geocoderElement.style.boxShadow = '0 2px 4px rgba(0,0,0,0.2)';
  geocoderElement.style.border = 'none';
  geocoderElement.style.borderRadius = '6px';

  // keep a reference to the search marker
  let searchMarker = null;

  geocoder.on('result', function(e) {
    // Fly to the searched location
    map.flyTo({
      center: e.result.center,
      zoom: 15
    });

    // Remove previous marker if it exists
    if (searchMarker) {
      searchMarker.remove();
    }

    // Add a new marker at the search result
    searchMarker = new mapboxgl.Marker({ color: 'red' })
      .setLngLat(e.result.center)
      .addTo(map);
  });

  // Add icon click handlers
  document.getElementById('polygonTool').addEventListener('click', function() {
    // Trigger polygon mode
    draw.changeMode('draw_polygon');
  });

  document.getElementById('deleteTool').addEventListener('click', function() {
    // Delete all drawings
    draw.deleteAll();
  });

  // Clear selection button handler
  document.getElementById('clearSelection').addEventListener('click', function() {
    draw.deleteAll();
  });

  // Load offline maps when the map is ready
  map.on('load', loadOfflineMaps);
}

// Change map style
function changeMapStyle() {
  const style = document.getElementById('mapStyle').value;
  map.setStyle('mapbox://styles/mapbox/' + style);
}

// Download selected region
function downloadSelectedRegion() {
  const features = draw.getAll();
  if (features.features.length === 0) {
    showMapActionModal("Input Required", "Please draw a region on the map first.", "error");
    return;
  }

  const regionName = document.getElementById('regionName').value.trim();
  if (!regionName) {
    showMapActionModal("Input Required", "Please enter a name for this region.", "error");
    return;
  }

  const minZoom = parseInt(document.getElementById('minZoom').value);
  const maxZoom = parseInt(document.getElementById('maxZoom').value);
  
  // Get the coordinates of the drawn polygon
  const coordinates = features.features[0].geometry.coordinates[0];
  
  // Show progress UI
  showDownloadProgress(regionName);
  document.getElementById('downloadButton').disabled = true;
  
  // Get token from localStorage
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    showMapActionModal("Authentication Error", "No token available. Please log in.", "error");
    return;
  }

  // Disable clear selection button
  document.getElementById('clearSelection').disabled = true;

  // Send request to the server
  fetch('/offline-map/download', {
    method: 'POST',
    headers: {
      'Content-Type': 'application/json',
      'Authorization': 'Bearer ' + token
    },
    body: JSON.stringify({
      name: regionName,
      coordinates: coordinates,
      minZoom: minZoom,
      maxZoom: maxZoom,
      style: document.getElementById('mapStyle').value
    })
  })
  .then(response => {
    if (!response.ok) {
      throw new Error('Failed to download map');
    }
    return response.json();
  })
  .then(data => {
    // Save the mapId for progress polling
    currentDownloadId = data.id;
    
    // Update initial info
    const totalTiles = data.totalTiles || 0;
    // Estimate ~30KB per tile if size missinh
    const estimatedSizeKB = data.estimatedSize || (data.totalTiles * 30);
    const estimatedSizeMB = Math.max(1, Math.round(estimatedSizeKB / 1024));
    
    updateDownloadProgress({
      totalTiles: totalTiles,
      estimatedSize: estimatedSizeMB,
      status: 'Starting...',
      progress: 0,
      downloadedTiles: 0
    });

    // Start polling for progress
    pollDownloadProgress(currentDownloadId);
  })
  .catch(error => {
    showMapActionModal("Download Error", "Error starting map download: " + error.message, "error");
    hideDownloadProgress();
    document.getElementById('downloadButton').disabled = false;
    document.getElementById('clearSelection').disabled = false;
  });
}

function showDownloadProgress(regionName) {
  const container = document.getElementById('downloadProgressContainer');
  const nameElement = document.getElementById('downloadingRegionName');
  nameElement.textContent = `Downloading ${regionName}`;
  container.style.display = 'flex';
}

function hideDownloadProgress() {
  const container = document.getElementById('downloadProgressContainer');
  container.style.display = 'none';
  currentDownloadId = null;
}

function updateDownloadProgress(data) {
  document.getElementById('totalTilesValue').textContent = data.totalTiles || 0;
  document.getElementById('estimatedSizeValue').textContent = `${data.estimatedSize || 0}MB`;
  document.getElementById('downloadStatusValue').textContent = data.status || 'downloading';
  document.getElementById('progressPercentageValue').textContent = `${Math.round(data.progress || 0)}%`;
  document.getElementById('progressTilesValue').textContent = `(${data.downloadedTiles || 0}/${data.totalTiles || 0})`;
  document.getElementById('progressBarFill').style.width = `${data.progress || 0}%`;
}

// Poll for download progress
function pollDownloadProgress(mapId) {
  // Clear any existing interval
  if (progressPollingInterval) {
    clearInterval(progressPollingInterval);
  }
  
  let errorCount = 0;
  
  // Function to check progress
  const checkProgress = () => {
    const token = localStorage.getItem("ropoli_token");
    if (!token) {
      if (progressPollingInterval) {
        clearInterval(progressPollingInterval);
        progressPollingInterval = null;
      }
      return;
    }
    
    fetch('/offline-map/list', {
      headers: {
        'Authorization': 'Bearer ' + token
      }
    })
    .then(response => {
      if (!response.ok) {
        throw new Error('Failed to get map list: ' + response.status);
      }
      return response.json();
    })
    .then(maps => {
      errorCount = 0;
      
      // Find the map in the list
      const map = maps.find(m => m.id === mapId);
      if (!map) {
        console.error('Map not found in list:', mapId);
        // Stop polling if map disappears
        if (progressPollingInterval) {
          clearInterval(progressPollingInterval);
          progressPollingInterval = null;
        }
        return;
      }
      
      // Update the progress display
      const status = map.status || 'downloading';
      const progress = Math.min(100, Math.max(0, map.downloadProgress || 0));
      const downloadedTiles = map.downloadedTiles || 0;
      const totalTiles = Math.max(map.totalTiles || 1, downloadedTiles);
      const estimatedSizeKB = map.estimatedSize || (map.totalTiles * 30);
      const estimatedSizeMB = Math.max(1, Math.round(estimatedSizeKB / 1024));
      
      updateDownloadProgress({
        totalTiles: totalTiles,
        estimatedSize: estimatedSizeMB,
        status: status.charAt(0).toUpperCase() + status.slice(1),
        progress: progress,
        downloadedTiles: downloadedTiles
      });
      
      // If download is complete or failed, stop polling and update UI
      if (status === 'completed' || status === 'failed' || status === 'cancelled') {
        if (progressPollingInterval) {
          clearInterval(progressPollingInterval);
          progressPollingInterval = null;
        }
        
        if (status === 'completed') {
          // Success message
          showMapActionModal("Success", "Map downloaded successfully!");
          // Reset UI
          hideDownloadProgress();
          document.getElementById('downloadButton').disabled = false;
          document.getElementById('regionName').value = '';
          document.getElementById('clearSelection').disabled = false;
          draw.deleteAll();
        } else if (status === 'failed') {
          // Error message
          showMapActionModal("Download Failed", "Map download failed. Please try again.", "error");
          // Reset UI
          hideDownloadProgress();
          document.getElementById('downloadButton').disabled = false;
          document.getElementById('clearSelection').disabled = false;
        } else if (status === 'cancelled') {
          // Cancelled message
          showMapActionModal("Download Cancelled", "Map download was cancelled.");
          // Reset UI
          hideDownloadProgress();
          document.getElementById('downloadButton').disabled = false;
          document.getElementById('clearSelection').disabled = false;
        }
        
        // Refresh the list of available maps
        loadOfflineMaps();
      }
    })
    .catch(error => {
      console.error('Error checking download progress:', error);
      errorCount++;
      
      // If we get too many consecutive errors, stop polling
      if (errorCount > 5) {
        if (progressPollingInterval) {
          clearInterval(progressPollingInterval);
          progressPollingInterval = null;
        }
        showMapActionModal("Progress Error", "Error monitoring download progress. Please refresh the page to check status.", "error");
      }
    });
  };
  
  // Do an initial check
  checkProgress();
  
  // Start polling every 3 seconds
  progressPollingInterval = setInterval(checkProgress, 3000);
}

function cancelCurrentDownload() {
  if (!currentDownloadId) {
    return;
  }
  
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    showMapActionModal("Authentication Error", "No token available. Please log in.", "error");
    return;
  }
  
  if (!confirm('Are you sure you want to cancel this download?')) {
    return;
  }
  
  // Disable the cancel button
  document.getElementById('cancelDownloadBtn').disabled = true;
  document.getElementById('cancelDownloadBtn').innerHTML = 'Cancelling...';
  
  fetch('/offline-map/download/cancel/' + currentDownloadId, {
    method: 'POST',
    headers: {
      'Authorization': 'Bearer ' + token
    }
  })
  .then(response => {
    if (!response.ok) {
      throw new Error('Failed to cancel download');
    }
    return response.text();
  })
  .then(() => {
    showMapActionModal("Success", "Download cancelled successfully.");
    
    // Reset the UI
    hideDownloadProgress();
    document.getElementById('downloadButton').disabled = false;
    document.getElementById('clearSelection').disabled = false;
    
    // Stop polling
    if (progressPollingInterval) {
      clearInterval(progressPollingInterval);
      progressPollingInterval = null;
    }
  })
  .catch(error => {
    showMapActionModal("Error", "Error cancelling download: " + error.message, "error");
    document.getElementById('cancelDownloadBtn').disabled = false;
    document.getElementById('cancelDownloadBtn').innerHTML = 'Stop download';
  });
}

// Load list of available offline maps
function loadOfflineMaps() {
  const token = localStorage.getItem("ropoli_token");
  const listContainer = document.getElementById('offlineMapsList');
  
  if (!token) {
    listContainer.innerHTML = '<li class="text-center py-3"><p>Please log in to view offline maps.</p></li>';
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
      listContainer.innerHTML = '<li class="text-center py-3"><p>No offline maps available.</p></li>';
      return;
    }

    let html = '';
    data.forEach(map => {
      // Calculate info about the map
      const status = map.status || 'unknown';
      const progress = map.downloadProgress || 0;
      const isDownloading = status === 'downloading';
      const isCompleted = status === 'completed';
      const isFailed = status === 'failed';
      const downloadedTiles = map.downloadedTiles || 0;
      const totalTiles = map.totalTiles || 0;
      const estimatedSizeKB = map.estimatedSize || (map.totalTiles * 30) || 1024; // At least 1MB
      const sizeMB = Math.max(1, Math.round(estimatedSizeKB / 1024));
      
      // Build the status display
      let statusHtml = '';
      if (isDownloading) {
        statusHtml = `
          <div style="margin-top: 5px;">
            <div class="d-flex justify-content-between align-items-center">
              <span class="text-styling">Status: <span class="status-downloading">Downloading (${Math.round(progress)}%)</span></span>
              <button class="btn btn-sm btn-danger" onclick="cancelDownload('${map.id}')">Cancel</button>
            </div>
            <div style="height: 5px; width: 100%; background-color: #e0e0e0; border-radius: 5px; margin-top: 2px;">
              <div style="height: 100%; width: ${progress}%; background-color: #3498db; border-radius: 5px;"></div>
            </div>
            <div style="font-size: 0.8em; color: #666; margin-top: 2px;">
              ${downloadedTiles} of ${totalTiles} tiles
            </div>
          </div>
        `;
      } else if (isFailed) {
        statusHtml = `<div class="status-failed" style="margin-top: 5px;">Download failed</div>`;
      }
      
      html += `
        <li class="items">
          <div class="row-container d-flex flex-row">
            <div class="name-style-container d-flex flex-column">
              <div class="d-flex" style="margin-bottom:10px">
                <p class="region-name">${map.name}</p>
              </div>
              <div class="style-zoom-container d-flex flex-row">
                <div class="d-flex flex-row" style="gap: 5px;">
                  <p class="text-styling">Style </p>
                  <div class="style-type d-flex align-items-center justify-content-center">
                    ${map.style === 'satellite-v9' ? 'Satellite' : 'Street'}
                  </div>
                </div>
                <div class="d-flex flex-row" style="gap: 5px;">
                  <p class="text-styling">Zoom </p>
                  <div class="style-type d-flex align-items-center justify-content-center">
                    ${map.minZoom}-${map.maxZoom}
                  </div>
                </div>
                <div class="d-flex flex-column" style="gap: 10px;">
                <p class="text-styling">Size </p>
                <div class="style-type d-flex align-items-center justify-content-center"> ~${sizeMB} MB</div>
                
              </div>
              </div>
              
              ${statusHtml}
            </div>

            <div class="use-button-container d-flex flex-column">
              ${isCompleted || isFailed ? `
                <img src="/web/icons/delete-map.svg" alt="Delete" class="delete-icon" onclick="deleteOfflineMap('${map.id}')" title="Delete map" style="height:20px;width:20px;cursor:pointer;">
              ` : ''}
            </div>
          </div>
        </li>
      `;
    });
    
    listContainer.innerHTML = html;
    
    // If there are any downloading maps, start polling for updates
    const downloadingMap = data.find(map => map.status === 'downloading');
    if (downloadingMap && !progressPollingInterval) {
      progressPollingInterval = setInterval(() => loadOfflineMaps(), 2000);
    } else if (!downloadingMap && progressPollingInterval) {
      clearInterval(progressPollingInterval);
      progressPollingInterval = null;
    }
  })
  .catch(error => {
    listContainer.innerHTML = `<li class="text-center py-3"><p>Error loading offline maps: ${error.message}</p></li>`;
  });
}

// Delete an offline map
function deleteOfflineMap(mapId) {
  if (!confirm('Are you sure you want to delete this offline map?')) {
    return;
  }

  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    showMapActionModal("Authentication Error", "No token available. Please log in.", "error");
    return;
  }

  fetch('/offline-map/delete/' + mapId, {
    method: 'DELETE',
    headers: {
      'Authorization': 'Bearer ' + token
    }
  })
  .then(response => {
    if (!response.ok) {
      throw new Error('Failed to delete offline map');
    }
    return response.text();
  })
  .then(() => {
    showMapActionModal("Success", "Offline map deleted successfully.");
    loadOfflineMaps();
  })
  .catch(error => {
    showMapActionModal("Error", "Error deleting offline map: " + error.message, "error");
  });
}

// Cancel a specific download from the list
function cancelDownload(mapId) {
  const token = localStorage.getItem("ropoli_token");
  if (!token) {
    showMapActionModal("Authentication Error", "No token available. Please log in.", "error");
    return;
  }
  
  if (!confirm('Are you sure you want to cancel this download?')) {
    return;
  }
  
  fetch('/offline-map/download/cancel/' + mapId, {
    method: 'POST',
    headers: {
      'Authorization': 'Bearer ' + token
    }
  })
  .then(response => {
    if (!response.ok) {
      throw new Error('Failed to cancel download');
    }
    return response.text();
  })
  .then(() => {
    showMapActionModal("Success", "Download cancelled successfully.");
    loadOfflineMaps();
  })
  .catch(error => {
    showMapActionModal("Error", "Error cancelling download: " + error.message, "error");
  });
}
