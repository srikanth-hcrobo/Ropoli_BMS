let selectedProjects = [];
let backupInProgress = false;
let backupCancelled = false;
let currentBackupId = null;
let selectedSyncProjects = [];
let currentPage = 1;
let itemsPerPage = 10;
let allProjects = [];
let isSearchActive = false;

function validateProjectName(name) {
    name = name.trim();
    
    // Check if empty
    if (!name) {
        return { valid: false, error: "Project name cannot be empty." };
    }
    
    // Check length
    if (name.length < 3) {
        return { valid: false, error: "Project name must be at least 3 characters long." };
    }
    
    if (name.length > 30) {
        return { valid: false, error: "Project name cannot exceed 30 characters." };
    }
    
    // Only allow alphanumeric characters - no spaces, special chars, or non-ASCII
    if (!/^[a-zA-Z0-9_]+$/.test(name)) {
        return { valid: false, error: "Project name can only contain letters, numbers, and underscores. No spaces or special characters allowed." };
    }
    
    // Check if name is only numbers
    if (/^\d+$/.test(name)) {
        return { valid: false, error: "Project name cannot contain only numbers." };
    }

    // Check for invalid filesystem characters
    const invalidChars = /[<>:"/\\|?*\x00-\x1f]/g;
    if (invalidChars.test(name)) {
        return { valid: false, error: "Project name contains invalid characters: < > : \" / \\ | ? *" };
    }
    
    // Check for Windows reserved names
    const reservedNames = ['CON', 'PRN', 'AUX', 'NUL', 'COM1', 'COM2', 'COM3', 'COM4', 'COM5', 'COM6', 'COM7', 'COM8', 'COM9', 'LPT1', 'LPT2', 'LPT3', 'LPT4', 'LPT5', 'LPT6', 'LPT7', 'LPT8', 'LPT9'];
    const upperName = name.toUpperCase();
    if (reservedNames.includes(upperName)) {
        return { valid: false, error: `"${name}" is a reserved system name. Please choose another name.` };
    }
    
    return { valid: true };
}

function openProjectNameModal() {
    document.getElementById('projectNameModal').style.display = 'flex';
    document.body.classList.add('modal-open');
    document.getElementById('projectNameInput').value = '';
    document.getElementById('projectNameError').style.display = 'none';
    // Focus on input field
    setTimeout(() => {
        document.getElementById('projectNameInput').focus();
    }, 100);
}

function closeProjectNameModal() {
    document.getElementById('projectNameModal').style.display = 'none';
    document.body.classList.remove('modal-open');
    document.getElementById('projectNameInput').value = '';
    document.getElementById('projectNameError').style.display = 'none';
}

function validateAndCreateProject() {
    const projectNameInput = document.getElementById('projectNameInput');
    const projectNameError = document.getElementById('projectNameError');
    const projectName = projectNameInput.value;
    
    const validation = validateProjectName(projectName);
    
    if (!validation.valid) {
        
        projectNameError.textContent = validation.error;
        projectNameError.style.display = 'block';
        projectNameInput.focus();
        return;
    }
    
    projectNameError.style.display = 'none';
    
    const payload = {
        name: projectName.trim(),
        type: "delivery",
        boundary: {
            "type": "Polygon",
            "coordinates": [[
                [-98.39, 38.12],
                [-94.85, 38.21],
                [-95.01, 37.22],
                [-98.08, 37.04],
                [-98.39, 38.12]
            ]]
        }
    };
    
    const createBtn = document.querySelector('#projectNameModal .project-create');
    createBtn.disabled = true;
    createBtn.textContent = 'Creating...';
    
    fetch("/users/project", {
        method: "POST",
        headers: {
            "Content-Type": "application/json",
            "Authorization": "Bearer " + localStorage.getItem("ropoli_token")
        },
        body: JSON.stringify(payload)
    })
    .then(response => {

        if (response.status === 409) {
            // Parse the error response
            return response.json().then(data => {
                const errorMsg = data.error || "A project with this name already exists";
                projectNameError.textContent = errorMsg;
                projectNameError.style.display = 'block';
                projectNameInput.focus();
                
                // Re-enable the button
                createBtn.disabled = false;
                createBtn.textContent = 'Create Project';
                
                // Prevent further processing
                throw new Error('DUPLICATE_NAME');
            });
        }

        if (!response.ok) {
            throw new Error("Failed to create project: " + response.status);
        }
        return response.text();
    })
    .then(() => {
        closeProjectNameModal();
        alert("Project created successfully!");
        location.reload();
    })
    .catch(error => {
        if (error.message === 'DUPLICATE_NAME') {
            console.warn("Duplicate project name attempted.");
            return;
        }
        console.error("Error creating project:", error);
        alert("Failed to create project: " + error.message);
        // Re-enable the button
        createBtn.disabled = false;
        createBtn.textContent = 'Create Project';
    });
}

document.addEventListener("DOMContentLoaded", function() {
    const token = localStorage.getItem("ropoli_token");
    if (!token) {
        console.error("No token found. Redirecting to login.");
        window.location.href = "/login";
        return;
    }

    fetch("/users/projects", {
        headers: {
            "Authorization": "Bearer " + token
        }
    })
    .then(response => {
        if (!response.ok) {
            throw new Error("Failed to load projects: " + response.status);
        }
        return response.json();
    })
    .then(projects => {
        // The response isa direct array
        const projectList = document.getElementById("projectList");
        projectList.innerHTML = "";
        
        if (projects.length === 0) {
            projectList.innerHTML = "<li>No projects found. Create a new project to get started.</li>";
            updateProjectCount();
            return;
        }

        // Sort projects by creation time (newest first)
        projects.sort((a, b) => {
            const dateA = new Date(a.createdAt || 0);
            const dateB = new Date(b.createdAt || 0);
            return dateB - dateA; // Descending order (newest first)
        });
        
        // Store original order for sort cycling
        window.originalProjects = [...projects];
        
        projects.forEach(project => {
            let li = document.createElement("li");
            
            // Format the createdAt date from API
            const dateObj = new Date(project.createdAt);
            const options = { year: 'numeric', month: 'long', day: 'numeric' };
            const formattedDate = dateObj.toLocaleDateString("en-US", options);
            
            // Create enhanced list item with icon and date
            li.innerHTML = `
                <a href="/project/${project._id}" 
                onclick="localStorage.setItem('currentProjectName', '${project.name.replace(/'/g, "\\'")}')" 
                style="text-decoration: none; color: inherit; width: 100%; display: flex; align-items: center; gap: 10px;">
                    <div class="project-icon-container d-flex align-items-center justify-content-center">
                        <img src="/web/icons/project-icon.svg" alt="Project Icon" style="width:15px; height:15px;">
                    </div>
                    <div style="display:flex; flex-direction:column;">
                        <span class="project-name">${project.name}</span>
                        <span class="project-date">${formattedDate}</span>
                    </div>
                </a>
            `;
            
            projectList.appendChild(li);
        });

        // Reset pagination to page 1
        currentPage = 1;
        isSearchActive = false;
        
        // Apply limit and update count
        limitProjectList();
        updateProjectCount();
        
        // Check for pending syncs after loading projects
        checkPendingSync();

        // Auto-download maps for projects with boundaries when online
        if (navigator.onLine && typeof processProjectsForAutoDownload === 'function') {
            console.log('[Main] Triggering auto-download check for', projects.length, 'projects');
            processProjectsForAutoDownload(projects, token)
                .then(() => {
                    console.log('[Main] Auto-download check completed');
                })
                .catch(error => {
                    console.error('[Main] Auto-download error:', error);
                    // Don't break the application if auto-download fails
                });
        }
    })
    .catch(error => {
        console.error("Error loading projects:", error);
        alert("Failed to load projects: " + error.message);
    });
    
    // Setup event listeners
    setupEventListeners();
});

function createProject() {
    openProjectNameModal();
}


// Check for pending sync projects
function checkPendingSync() {
    const token = localStorage.getItem("ropoli_token");
    if (!token) {
        console.error("No token available for checking pending sync");
        return;
    }
    
    fetch("/check-pending-sync", {
        headers: {
            "Authorization": "Bearer " + token
        }
    })
    .then(response => {
        if (!response.ok) {
            throw new Error("Failed to check pending sync: " + response.status);
        }
        return response.json();
    })
    .then(data => {
        if (data.pending_count > 0) {
            document.getElementById("syncBadge").innerHTML = `<p class="d-flex justify-content-center" style="color: rgba(29, 129, 249, 1);">${data.pending_count}</p>`;
            document.getElementById("syncContainer").style.display = "block";
        } else {
            document.getElementById("syncContainer").style.display = "none";
        }
    })
    .catch(error => {
        console.error("Error checking pending sync:", error);
    });
}

// Sync offline projects
function syncOfflineProjects() {
    openSyncModal();
}

function hide(el){ el && el.classList.add('hidden'); }

function show(el){ el && el.classList.remove('hidden'); }

function showAllItems(items) {
    items.forEach(item => {
        item.style.display = '';
        item.classList.remove('filtered-out-by-limit');
    });
}
    
// Pagination for project list
function limitProjectList() {
    const projectList = document.getElementById('projectList');
    const listItems = Array.from(projectList.querySelectorAll('li'));
    const paginationControls = document.getElementById('paginationControls');
    
    // Store all projects
    allProjects = listItems;
    
    // Don't paginate if search is active
    if (isSearchActive) {
        hide(paginationControls);
        return;
    }
    
    const totalPages = Math.ceil(listItems.length / itemsPerPage);
    
    // Show/hide pagination based on number of items
    if (listItems.length <= itemsPerPage) {
        hide(paginationControls);
        showAllItems(listItems);
        return;
    }
    
    // Show pagination controls
    show(paginationControls);
    
    // Calculate start and end indices
    const startIndex = (currentPage - 1) * itemsPerPage;
    const endIndex = startIndex + itemsPerPage;
    
    // Show/hide items based on current page
    listItems.forEach((item, index) => {
        if (index >= startIndex && index < endIndex) {
            item.style.display = '';
            item.classList.remove('filtered-out-by-limit');
        } else {
            item.style.display = 'none';
            item.classList.add('filtered-out-by-limit');
        }
    });
    
    // Update pagination UI
    updatePaginationUI(totalPages);
}

function updatePaginationUI(totalPages) {
    const prevBtn = document.getElementById('prevPageBtn');
    const nextBtn = document.getElementById('nextPageBtn');
    const currentPageSpan = document.getElementById('currentPage');
    const totalPagesSpan = document.getElementById('totalPages');
    
    currentPageSpan.textContent = currentPage;
    totalPagesSpan.textContent = totalPages;
    
    // Enable/disable buttons
    prevBtn.disabled = currentPage === 1;
    nextBtn.disabled = currentPage === totalPages;
}

function nextPage() {
    const totalPages = Math.ceil(allProjects.length / itemsPerPage);
    if (currentPage < totalPages) {
        currentPage++;
        limitProjectList();
        updateProjectCount();
        
        // Scroll to top of project list smoothly
        document.getElementById('projectListContainer').scrollTop = 0;
    }
}

function prevPage() {
    if (currentPage > 1) {
        currentPage--;
        limitProjectList();
        updateProjectCount();
        
        // Scroll to top of project list smoothly
        document.getElementById('projectListContainer').scrollTop = 0;
    }
}

function setupSearch() {
    const searchBar = document.getElementById('searchBar');
    const projectList = document.getElementById('projectList');
    const noResults = document.getElementById('noResults');
    const clearBtn = document.getElementById('clearSearchBtn');
    
    searchBar.addEventListener('input', function() {
        const searchTerm = this.value.toLowerCase().trim();
        const listItems = projectList.querySelectorAll('li');
        let visibleCount = 0;
        
        // Show/hide clear button based on input
        if (this.value.length > 0) {
            clearBtn.classList.remove('hidden');
        } else {
            clearBtn.classList.add('hidden');
        }
        
        // Set search active state
        isSearchActive = searchTerm !== '';
        
        // Remove pagination limit classes and reset display
        showAllItems(Array.from(projectList.querySelectorAll('li')));
        
        // Filter based on search term
        listItems.forEach(item => {
            const projectText = item.textContent.toLowerCase();
            if (searchTerm === '' || projectText.includes(searchTerm)) {
                item.style.display = '';
                visibleCount++;
            } else {
                item.style.display = 'none';
            }
        });
        
        if (visibleCount === 0) {
            noResults.classList.remove('hidden');
        } else {
            noResults.classList.add('hidden');
        }
        
        // If search term is empty, reset to page 1 and reapply pagination
        if (searchTerm === '') {
            currentPage = 1;
            limitProjectList();
        } else {
            // Hide pagination during search
            document.getElementById('paginationControls')?.classList.add('hidden');
        }
        
        updateProjectCount();
    });
    
    // Clear button click handler
    clearBtn.addEventListener('click', function() {
        searchBar.value = '';
        clearBtn.classList.add('hidden');
        
        // Trigger input event to reset the list
        searchBar.dispatchEvent(new Event('input'));
        
        searchBar.focus();
    });
}

function setupEventListeners() {
    setupSearch();
    
    // Two-button sort system
    const sortDateBtn = document.getElementById('sortDateBtn');
    const sortNameBtn = document.getElementById('sortNameBtn');
    const dateSortIcon = document.getElementById('dateSortIcon');
    const nameSortIcon = document.getElementById('nameSortIcon');
    
    let currentSort = 'date'; // 'date' or 'name'
    let dateAscending = false; // false = newest first (descending)
    let nameAscending = false; // false = Z-A (descending)
    
    function updateSortButtons() {
        if (currentSort === 'date') {
            sortDateBtn.classList.add('active');
            sortNameBtn.classList.remove('active');
            
            if (dateAscending) {
                dateSortIcon.src = '/web/icons/up-active.svg';
            } else {
                dateSortIcon.src = '/web/icons/down-active.svg';
            }
            nameSortIcon.src = '/web/icons/down-inactive.svg';
        } else {
            sortNameBtn.classList.add('active');
            sortDateBtn.classList.remove('active');
            
            if (nameAscending) {
                nameSortIcon.src = '/web/icons/up-active.svg';
            } else {
                nameSortIcon.src = '/web/icons/down-active.svg';
            }
            dateSortIcon.src = '/web/icons/down-inactive.svg';
        }
    }
    
    function sortProjects(sortType) {
        const projectList = document.getElementById('projectList');
        const allItems = Array.from(projectList.getElementsByTagName('li'));
        let sorted;
        let toastMessage;
        
        if (sortType === 'date') {
            if (currentSort === 'date') {
                // Toggle direction
                dateAscending = !dateAscending;
            } else {
                // Switch to date sort (start with descending)
                currentSort = 'date';
                dateAscending = false;
            }
            
            // Sort by date
            if (window.originalProjects && window.originalProjects.length > 0) {
                const orderMap = new Map();
                window.originalProjects.forEach((project, index) => {
                    orderMap.set(project._id, { index, date: new Date(project.createdAt || 0) });
                });
                
                sorted = allItems.sort((a, b) => {
                    const idA = a.querySelector('a').getAttribute('href').split('/').pop();
                    const idB = b.querySelector('a').getAttribute('href').split('/').pop();
                    const dateA = orderMap.get(idA)?.date || new Date(0);
                    const dateB = orderMap.get(idB)?.date || new Date(0);
                    
                    return dateAscending ? dateA - dateB : dateB - dateA;
                });
            } else {
                sorted = allItems;
            }
            
            toastMessage = dateAscending ? "Sorted by Date (Oldest First)" : "Sorted by Date (Newest First)";
            
        } else if (sortType === 'name') {
            if (currentSort === 'name') {
                // Toggle direction
                nameAscending = !nameAscending;
            } else {
                // Switch to name sort (start with descending Z-A)
                currentSort = 'name';
                nameAscending = false;
            }
            
            // Sort by name
            sorted = allItems.sort((a, b) => {
                const nameA = a.textContent.toLowerCase().trim();
                const nameB = b.textContent.toLowerCase().trim();
                return nameAscending ? nameA.localeCompare(nameB) : nameB.localeCompare(nameA);
            });
            
            toastMessage = nameAscending ? "Sorted A-Z" : "Sorted Z-A";
        }
        
        // Clear and rebuild list
        projectList.innerHTML = '';
        sorted.forEach(item => projectList.appendChild(item));
        
        // Reset to page 1 after sorting
        currentPage = 1;
        
        // Reapply pagination if not searching
        if (!isSearchActive) {
            limitProjectList();
        }
        
        updateSortButtons();
        showToast(toastMessage);
        updateProjectCount();
    }
    
    // Event listeners for sort buttons
    sortDateBtn.addEventListener('click', () => sortProjects('date'));
    sortNameBtn.addEventListener('click', () => sortProjects('name'));
    
    // Initialize button states on page load
    updateSortButtons();

    function showToast(message) {
        // Remove any existing toast
        const existingToast = document.querySelector('.toast-notification');
        if (existingToast) {
            existingToast.remove();
        }
        
        // Create new toast
        const toast = document.createElement('div');
        toast.className = 'toast-notification';
        toast.textContent = message;
        toast.style.cssText = `
            position: fixed;
            bottom: 20px;
            left: 50%;
            transform: translateX(-50%);
            background-color: #333;
            color: white;
            padding: 10px 20px;
            border-radius: 4px;
            font-size: 14px;
            z-index: 1000;
            opacity: 0;
            transition: opacity 0.3s ease-in-out;
        `;
        
        document.body.appendChild(toast);
        
        // Fade in
        setTimeout(() => toast.style.opacity = '1', 10);
        
        // Fade out and remove
        setTimeout(() => {
            toast.style.opacity = '0';
            setTimeout(() => toast.remove(), 300);
        }, 2000);
    }

    const projectList = document.getElementById('projectList');
    const observer = new MutationObserver(function(mutations) {
        // Only apply limit if search is not active
        const searchBar = document.getElementById('searchBar');
        if (!searchBar.value.trim()) {
            limitProjectList();
        }
        updateProjectCount();
    });
    
    observer.observe(projectList, { childList: true });
    
    const driveSelect = document.getElementById('usbDriveSelect');
    if (driveSelect) {
        driveSelect.addEventListener('change', updateDriveStatus);
    }
    
    window.addEventListener('click', function(event) {
        if (event.target.classList.contains('modal')) {
            if (event.target.id === 'backupProgressModal' && !backupInProgress) {
                event.target.style.display = 'none';
            }
        }
    });
}

function updateProjectCount() {
    // Count all the projects that were fetched/ exists
    const projectCount = document.querySelectorAll('#projectList li a[href^="/project/"]').length;
    document.getElementById('projectCount').textContent = projectCount;
}

function openBackupModal() {
    // Reset any lingering backup state
    backupInProgress = false;
    backupCancelled = false;
    currentBackupId = null;
    
    document.getElementById('backupModal').style.display = 'block';
    document.body.classList.add('modal-open');
    refreshDrives();
    loadBackupProjects();
}

function closeBackupModal() {
    document.getElementById('backupModal').style.display = 'none';
    document.body.classList.remove('modal-open');
}

function refreshDrives() {
    const driveSelect = document.getElementById('usbDriveSelect');
    const mountBtn = document.getElementById('mountBtn');
    const unmountBtn = document.getElementById('unmountBtn');
    const usbStatus = document.getElementById('usbStatus');
    const availableSpace = document.getElementById('availableSpace');
    
    // Reset select
    driveSelect.innerHTML = '<option value="">Loading drives...</option>';
    driveSelect.disabled = true;
    mountBtn.disabled = true;
    unmountBtn.disabled = true;
    
    // Reset status
    usbStatus.textContent = 'Checking...';
    usbStatus.className = 'not-connected';
    
    // Clear any previous mount operations
    if (window.mountInProgress) {
        console.log('Mount operation in progress, please wait...');
        return;
    }
    
    // Get drives from backend
    fetch('/list-usb-drives?t=' + Date.now(), {
        headers: {
            'Authorization': 'Bearer ' + localStorage.getItem('ropoli_token'),
            'Cache-Control': 'no-cache'
        }
    })
    .then(response => {
        if (!response.ok) {
            throw new Error('Failed to get USB drives');
        }
        return response.json();
    })
    .then(data => {
        driveSelect.innerHTML = '';
        
        if (data.drives && data.drives.length > 0) {
            data.drives.forEach(drive => {
                const option = document.createElement('option');
                option.value = drive.device;
                
                let label = drive.label || drive.device;
                let size = drive.size ? ` (${formatSize(drive.size)})` : '';
                
                option.textContent = `${label}${size}`;
                option.dataset.mounted = drive.mounted ? 'true' : 'false';
                option.dataset.mountpoint = drive.mountpoint || '';
                option.dataset.size = drive.size || 0;
                option.dataset.available = drive.available || 0;
                
                driveSelect.appendChild(option);
            });
            
            driveSelect.disabled = false;
            updateDriveStatus();
        } else {
            const option = document.createElement('option');
            option.value = '';
            option.textContent = 'No drives detected';
            driveSelect.appendChild(option);
            
            usbStatus.textContent = 'Not Connected';
            usbStatus.className = 'not-connected';
        }
    })
    .catch(error => {
        console.error('Error loading USB drives:', error);
        driveSelect.innerHTML = '<option value="">Error loading drives</option>';
        
        usbStatus.textContent = 'Error';
        usbStatus.className = 'not-connected';
        
        setTimeout(() => {
            console.log('Retrying drive refresh...');
            refreshDrives();
        }, 3000);
    });
}

function updateDriveStatus() {
    const driveSelect = document.getElementById('usbDriveSelect');
    const mountBtn = document.getElementById('mountBtn');
    const unmountBtn = document.getElementById('unmountBtn');
    const usbStatus = document.getElementById('usbStatus');
    const availableSpace = document.getElementById('availableSpace');
    const startBackupBtn = document.getElementById('startBackupBtn');
    
    if (driveSelect.value) {
        const selectedOption = driveSelect.options[driveSelect.selectedIndex];
        const isMounted = selectedOption.dataset.mounted === 'true';
        const mountpoint = selectedOption.dataset.mountpoint;
        const available = parseInt(selectedOption.dataset.available) || 0;
        
        if (isMounted) {
            usbStatus.textContent = `Mounted at ${mountpoint}`;
            usbStatus.className = 'mounted';
            
            mountBtn.disabled = true;
            unmountBtn.disabled = false;
            startBackupBtn.disabled = selectedProjects.length === 0;
            
            availableSpace.textContent = formatSize(available);
        } else {
            usbStatus.textContent = 'Connected (Not Mounted)';
            usbStatus.className = 'connected';
            
            mountBtn.disabled = false;
            unmountBtn.disabled = true;
            startBackupBtn.disabled = true;
            
            availableSpace.textContent = '-- GB';
        }
    } else {
        usbStatus.textContent = 'Not Connected';
        usbStatus.className = 'not-connected';
        
        mountBtn.disabled = true;
        unmountBtn.disabled = true;
        startBackupBtn.disabled = true;
        
        availableSpace.textContent = '-- GB';
    }
    
    // Update required space
    updateRequiredSpace();
}

function mountDrive() {
    const driveSelect = document.getElementById('usbDriveSelect');
    const device = driveSelect.value;
    
    if (!device) return;
    
    // Prevent multiple mount operations
    if (window.mountInProgress) {
        alert('A mount operation is already in progress. Please wait.');
        return;
    }
    
    const mountBtn = document.getElementById('mountBtn');
    const originalText = mountBtn.textContent;
    
    window.mountInProgress = true;
    mountBtn.disabled = true;
    mountBtn.innerHTML = '<div class="spinner"></div> Mounting...';
    
    // Timeout to handle cases where mount hangs
    const mountTimeout = setTimeout(() => {
        window.mountInProgress = false;
        mountBtn.disabled = false;
        mountBtn.textContent = originalText;
        alert('Mount operation timed out. This might be due to permission issues. Please check if the drive is mounted manually.');
        refreshDrives();
    }, 30000); // 30 second timeout
    
    fetch('/mount-usb-drive', {
        method: 'POST',
        headers: {
            'Content-Type': 'application/json',
            'Authorization': 'Bearer ' + localStorage.getItem('ropoli_token')
        },
        body: JSON.stringify({ device })
    })
    .then(response => {
        clearTimeout(mountTimeout);
        return response.json().then(data => {
            if (!response.ok) {
                throw new Error(data.message || 'Failed to mount drive');
            }
            return data;
        });
    })
    .then(data => {
        window.mountInProgress = false;
        
        // Always reset button state
        mountBtn.disabled = false;
        mountBtn.textContent = originalText;
        
        if (data.success) {
            // Wait for the mount to complete
            setTimeout(() => {
                refreshDrives();
            }, 1000);
        } else {
            alert('Mount Error: ' + (data.message || 'Failed to mount USB drive'));
        }
    })
    .catch(error => {
        clearTimeout(mountTimeout);
        window.mountInProgress = false;
        console.error('Error mounting drive:', error);
        alert('Mount Error: ' + error.message);
        
        // Always reset button state
        mountBtn.disabled = false;
        mountBtn.textContent = originalText;
        
        // Refresh drives to check actual state
        setTimeout(() => {
            refreshDrives();
        }, 1000);
    })
    .finally(() => {
        window.mountInProgress = false;
        mountBtn.disabled = false;
        mountBtn.textContent = originalText;
    });
}

function unmountDrive() {
    const driveSelect = document.getElementById('usbDriveSelect');
    const selectedOption = driveSelect.options[driveSelect.selectedIndex];
    const mountpoint = selectedOption.dataset.mountpoint;
    
    if (!mountpoint) return;
    
    const unmountBtn = document.getElementById('unmountBtn');
    const originalText = unmountBtn.textContent;
    
    unmountBtn.disabled = true;
    unmountBtn.innerHTML = '<div class="spinner"></div> Unmounting...';
    
    fetch('/unmount-usb-drive', {
        method: 'POST',
        headers: {
            'Content-Type': 'application/json',
            'Authorization': 'Bearer ' + localStorage.getItem('ropoli_token')
        },
        body: JSON.stringify({ mountpoint })
    })
    .then(response => {
        return response.json().then(data => {
            // Always reset button state after response
            unmountBtn.disabled = false;
            unmountBtn.textContent = originalText;
            
            if (!response.ok) {
                throw new Error(data.message || 'Failed to unmount drive');
            }
            return data;
        });
    })
    .then(data => {
        if (data.success) {
            refreshDrives();
        } else {
            showBackupResult('error', 'Unmount Error', data.message || 'Failed to unmount USB drive');
        }
    })
    .catch(error => {
        console.error('Error unmounting drive:', error);
        showBackupResult('error', 'Unmount Error', error.message);
        // Ensure button is reset even on error
        unmountBtn.disabled = false;
        unmountBtn.textContent = originalText;
    });
}

function closeBackupModal() {
    document.getElementById('backupModal').style.display = 'none';
    document.body.classList.remove('modal-open');
    
    // Stop any ongoing backup polling
    if (backupInProgress) {
        backupInProgress = false;
        backupCancelled = true;
    }
}

function loadBackupProjects() {
    const projectList = document.getElementById('backupProjectList');
    projectList.innerHTML = '<div class="loading-projects">Loading projects...</div>';
    
    fetch('/get-projects-size', {
        headers: {
            'Authorization': 'Bearer ' + localStorage.getItem('ropoli_token')
        }
    })
    .then(response => {
        if (!response.ok) {
            throw new Error('Failed to load projects');
        }
        return response.json();
    })
    .then(data => {
        projectList.innerHTML = '';

        // Add master checkbox
        const masterItem = document.createElement('div');
        masterItem.className = 'project-item';
        masterItem.style.borderBottom = '2px solid #007bff';
        masterItem.style.paddingBottom = '15px';
        masterItem.style.marginBottom = '10px';

        const masterCheckbox = document.createElement('input');
        masterCheckbox.type = 'checkbox';
        masterCheckbox.className = 'project-checkbox';
        masterCheckbox.id = 'selectAllCheckbox';
        masterCheckbox.addEventListener('change', function() {
            const checkboxes = document.querySelectorAll('.project-checkbox:not(#selectAllCheckbox)');
            checkboxes.forEach(cb => {
                cb.checked = this.checked;
            });
            updateSelectedProjects();
        });

        const masterInfo = document.createElement('div');
        masterInfo.className = 'project-info';
        masterInfo.style.fontWeight = '600';
        masterInfo.style.color = '#007bff';

        const masterName = document.createElement('div');
        masterName.className = 'project-name';
        masterName.textContent = 'Select All Projects';

        masterInfo.appendChild(masterName);
        masterItem.appendChild(masterCheckbox);
        masterItem.appendChild(masterInfo);
        projectList.appendChild(masterItem);
        
        if (data.projects && data.projects.length > 0) {
            data.projects.forEach(project => {
                const projectItem = document.createElement('div');
                projectItem.className = 'project-item';
                
                const checkbox = document.createElement('input');
                checkbox.type = 'checkbox';
                checkbox.className = 'project-checkbox';
                checkbox.dataset.id = project.id;
                checkbox.dataset.size = project.size || 0;
                checkbox.addEventListener('change', updateSelectedProjects);
                
                const projectInfo = document.createElement('div');
                projectInfo.className = 'project-info';
                
                const projectName = document.createElement('div');
                projectName.className = 'project-name';
                projectName.textContent = project.name;
                
                const projectSize = document.createElement('div');
                projectSize.className = 'project-size';
                projectSize.textContent = formatSize(project.size);
                
                projectInfo.appendChild(projectName);
                projectInfo.appendChild(projectSize);
                
                projectItem.appendChild(checkbox);
                projectItem.appendChild(projectInfo);
                
                projectList.appendChild(projectItem);
            });
        } else {
            projectList.innerHTML = '<div class="loading-projects">No projects found</div>';
        }
    })
    .catch(error => {
        console.error('Error loading projects:', error);
        projectList.innerHTML = '<div class="loading-projects">Error loading projects</div>';
    })
    .finally(() => {
        // Update required space to show total even when nothing is selected which is total size of Ropoli_files foldr
        updateRequiredSpace();
    });
}

function updateSelectedProjects() {
    selectedProjects = [];
    let totalSize = 0;
    
    document.querySelectorAll('.project-checkbox:not(#selectAllCheckbox):checked').forEach(checkbox => {
        selectedProjects.push(checkbox.dataset.id);
        totalSize += parseInt(checkbox.dataset.size) || 0;
    });
    
    // Update required space
    document.getElementById('requiredSpace').textContent = formatSize(totalSize);
    
    // Update backup button state
    const driveSelect = document.getElementById('usbDriveSelect');
    const selectedOption = driveSelect.options[driveSelect.selectedIndex];
    const isMounted = selectedOption && selectedOption.dataset.mounted === 'true';
    
    document.getElementById('startBackupBtn').disabled = !(selectedProjects.length > 0 && isMounted);

    // Update master checkbox state
    const masterCheckbox = document.getElementById('selectAllCheckbox');
    if (masterCheckbox) {
        const allCheckboxes = document.querySelectorAll('.project-checkbox:not(#selectAllCheckbox)');
        const checkedCheckboxes = document.querySelectorAll('.project-checkbox:not(#selectAllCheckbox):checked');
        
        if (allCheckboxes.length > 0) {
            masterCheckbox.checked = allCheckboxes.length === checkedCheckboxes.length;
            masterCheckbox.indeterminate = checkedCheckboxes.length > 0 && checkedCheckboxes.length < allCheckboxes.length;
        }
    }
}

function updateRequiredSpace() {
    let totalSize = 0;
    let selectedSize = 0;
    
    // Calculate total size of all projects
    document.querySelectorAll('.project-checkbox:not(#selectAllCheckbox)').forEach(checkbox => {
        const size = parseInt(checkbox.dataset.size) || 0;
        totalSize += size;
        
        if (checkbox.checked) {
            selectedSize += size;
        }
    });
    
    // Show selected size if any projects are selected, otherwise show total
    const displaySize = selectedSize > 0 ? selectedSize : totalSize;
    const displayText = selectedSize > 0 
        ? formatSize(selectedSize) 
        : formatSize(totalSize) + ' (all projects)';
    
    document.getElementById('requiredSpace').textContent = displayText;
    
    // Also update button state based on selection and available space
    const driveSelect = document.getElementById('usbDriveSelect');
    const selectedOption = driveSelect.options[driveSelect.selectedIndex];
    
    if (selectedOption && selectedOption.dataset.mounted === 'true') {
        const available = parseInt(selectedOption.dataset.available) || 0;
        
        // Enable backup button if something is selected and there's enough space
        const startBackupBtn = document.getElementById('startBackupBtn');
        startBackupBtn.disabled = !(selectedProjects.length > 0 && selectedSize <= available);
        
        // Show warning if not enough space
        if (selectedSize > available && selectedProjects.length > 0) {
            const availableSpace = document.getElementById('availableSpace');
            availableSpace.style.color = '#e74c3c';
            availableSpace.title = 'Not enough space for selected projects';
        } else {
            const availableSpace = document.getElementById('availableSpace');
            availableSpace.style.color = '';
            availableSpace.title = '';
        }
    }
}

function selectAllProjects() {
    document.querySelectorAll('.project-checkbox').forEach(checkbox => {
        checkbox.checked = true;
    });
    updateSelectedProjects();
}

function deselectAllProjects() {
    document.querySelectorAll('.project-checkbox').forEach(checkbox => {
        checkbox.checked = false;
    });
    updateSelectedProjects();
}

function formatSize(bytes) {
    if (typeof bytes === 'string') {
        const match = bytes.match(/^(\d+(?:\.\d+)?)\s*([KMGT]?)B?$/i);
        if (match) {
            const num = parseFloat(match[1]);
            const unit = match[2].toUpperCase();
            const units = {'': 1, 'K': 1024, 'M': 1024*1024, 'G': 1024*1024*1024, 'T': 1024*1024*1024*1024};
            bytes = num * (units[unit] || 1);
        } else {
            bytes = parseInt(bytes) || 0;
        }
    }
    
    bytes = parseInt(bytes) || 0;
    
    if (bytes === 0) return '0 B';
    
    const units = ['B', 'KB', 'MB', 'GB', 'TB'];
    const i = Math.floor(Math.log(bytes) / Math.log(1024));
    
    return (bytes / Math.pow(1024, i)).toFixed(2) + ' ' + units[i];
}

function startBackup() {
    if (selectedProjects.length === 0) {
        showBackupResult('warning', 'No Projects Selected', 'Please select at least one project to backup.');
        return;
    }
    
    // Get drive information
    const driveSelect = document.getElementById('usbDriveSelect');
    const selectedOption = driveSelect.options[driveSelect.selectedIndex];
    const mountpoint = selectedOption.dataset.mountpoint;
    const available = parseInt(selectedOption.dataset.available) || 0;
    
    // Calculate total size
    let totalSize = 0;
    document.querySelectorAll('.project-checkbox:checked').forEach(checkbox => {
        totalSize += parseInt(checkbox.dataset.size) || 0;
    });
    
    // Check if enough space
    if (totalSize > available) {
        showBackupResult('warning', 'Insufficient Space', 
            `The selected projects require ${formatSize(totalSize)} but only ${formatSize(available)} is available on the USB drive.`);
        return;
    }
    
    // Hide backup modal and show progress modal
    document.getElementById('backupModal').style.display = 'none';
    document.getElementById('backupProgressModal').style.display = 'flex';
    
    // Reset progress
    document.getElementById('currentProjectName').textContent = 'Preparing...';
    document.getElementById('currentProjectPercent').textContent = '0%';
    document.getElementById('currentProjectBar').style.width = '0%';
    document.getElementById('overallPercent').textContent = '0%';
    document.getElementById('overallProgressBar').style.width = '0%';
    document.getElementById('timeRemaining').textContent = 'Calculating...';
    
    backupInProgress = true;
    backupCancelled = false;
    
    // Start backup
    fetch('/start-backup', {
        method: 'POST',
        headers: {
            'Content-Type': 'application/json',
            'Authorization': 'Bearer ' + localStorage.getItem('ropoli_token')
        },
        body: JSON.stringify({
            projects: selectedProjects,
            mountpoint: mountpoint
        })
    })
    .then(response => {
        // Read response as text first to handle both JSON and plain text
        return response.text().then(text => {
            try {
                const data = text ? JSON.parse(text) : {};
                if (!response.ok || !data.success) {
                    throw new Error(data.message || text || `Server error: ${response.status}`);
                }
                return data;
            } catch (e) {
                if (!response.ok) {
                    throw new Error(text || `Server error: ${response.status}`);
                }
                throw new Error('Invalid response from server');
            }
        });
    })
    .then(data => {
        if (data.success) {
            currentBackupId = data.backupId;
            window.backupStartTime = Date.now(); 
            // Start polling for progress
            pollBackupProgress();
        } else {
            throw new Error(data.message || 'Failed to start backup');
        }
    })
    .catch(error => {
        console.error('Error starting backup:', error);
        
        // Always restore UI state
        backupInProgress = false;
        document.getElementById('backupProgressModal').style.display = 'none';
        
        // Check if this is a 403 permission error
        if (error.message && error.message.includes('Server error: 403')) {
            // Keep backup modal open for 403 errors
            showBackupResult('error', 'Permission Error', 
                'Cannot write to USB drive. Please check if the drive is read-only, full, or has permission issues.');
        } else {
            document.getElementById('backupModal').style.display = 'none';
            
            // Show error with context
            let errorMessage = error.message || 'Unknown error occurred';
            if (errorMessage.includes('Failed to fetch')) {
                errorMessage = 'Cannot connect to device. Please check the connection.';
            }
            
            showBackupResult('error', 'Backup Error', errorMessage);
        }
        
        // Re-enable the backup button
        document.getElementById('startBackupBtn').disabled = false;
    });
}

function pollBackupProgress() {
    if (!backupInProgress || backupCancelled || !currentBackupId) {
        backupInProgress = false;
        return;
    }
    
    fetch(`/backup-progress?id=${currentBackupId}`, {
        headers: {
            'Authorization': 'Bearer ' + localStorage.getItem('ropoli_token')
        }
    })
    .then(response => {
        if (!response.ok) {
            throw new Error('Failed to get backup progress');
        }
        return response.json();
    })
    .then(data => {
        console.log('Backup status:', data.status, 'Progress:', data.overallProgress);// Debug log
        
        // Check for immediate/early failures
        if (data.status === 'error' && (!data.overallProgress || data.overallProgress === 0)) {
            backupInProgress = false;
            document.getElementById('backupProgressModal').style.display = 'none';
            
            let errorMsg = data.message || 'Backup failed to start';
            if (errorMsg.includes('Failed to create target directory')) {
                errorMsg += '\n\nThis usually means the USB drive is read-only or full. Please check USB permissions.';
            }
            
            showBackupResult('error', 'Backup Failed', errorMsg, data.details);
            return; // Stop polling
        }
        if (data.status === 'completed') {
            console.log('Backup completed, details:', data.details); // Debug log
            
            // Ensure progress modal shows for at least 3 seconds
            const backupStartTime = window.backupStartTime || Date.now();
            const elapsed = Date.now() - backupStartTime;
            const minDisplayTime = 3000; // 3 seconds minimum
            
            if (elapsed < minDisplayTime) {
                // Show "finalizing" message during the delay
                document.getElementById('currentProjectName').textContent = 'Finalizing backup...';
                document.getElementById('currentProjectPercent').textContent = '100%';
                document.getElementById('currentProjectBar').style.width = '100%';
                document.getElementById('overallPercent').textContent = '100%';
                document.getElementById('overallProgressBar').style.width = '100%';
                document.getElementById('timeRemaining').textContent = 'Complete!';
                
                setTimeout(() => {
                    document.getElementById('backupProgressModal').style.display = 'none';
                    console.log('Showing success modal with details:', data.details); // Debug log
                    showBackupResult('success', 'Backup Complete', data.message || 'Backup completed successfully', data.details);
                    backupInProgress = false;
                }, minDisplayTime - elapsed);
            } else {
                // Normal completion
                document.getElementById('backupProgressModal').style.display = 'none';
                console.log('Showing success modal with details:', data.details); // Debug log
                showBackupResult('success', 'Backup Complete', data.message || 'Backup completed successfully', data.details);
                backupInProgress = false;
            }
        } else if (data.status === 'error') {
            // Backup error
            console.log('Backup error:', data.message); // Debug log
            document.getElementById('backupProgressModal').style.display = 'none';
            showBackupResult('error', 'Backup Failed', data.message, data.details);
            backupInProgress = false;
        } else if (data.status === 'cancelled') {
            // Backup cancelled
            console.log('Backup cancelled'); // Debug log
            document.getElementById('backupProgressModal').style.display = 'none';
            showBackupResult('warning', 'Backup Cancelled', 'The backup operation was cancelled.');
            backupInProgress = false;
        } else {
            // Update progress
            const currentProgress = Math.max(0, Math.min(100, data.currentProgress || 0));
            const overallProgress = Math.max(0, Math.min(100, data.overallProgress || 0));

            document.getElementById('currentProjectName').textContent = data.currentProject || 'Processing...';
            document.getElementById('currentProjectPercent').textContent = `${Math.round(currentProgress)}%`;
            document.getElementById('currentProjectBar').style.width = `${currentProgress}%`;

            document.getElementById('overallPercent').textContent = `${Math.round(overallProgress)}%`;
            document.getElementById('overallProgressBar').style.width = `${overallProgress}%`;
            
            if (data.timeRemaining) {
                document.getElementById('timeRemaining').textContent = formatTime(data.timeRemaining);
            }
            
            // Continue polling
            setTimeout(pollBackupProgress, 500);
        }
    })
    .catch(error => {
        console.error('Error polling backup progress:', error);

        if (backupInProgress && !backupCancelled) {
            setTimeout(pollBackupProgress, 2000);
        }
    });
}

function cancelBackup() {
    if (!backupInProgress || !currentBackupId) {
        console.log('No backup in progress to cancel');
        return;
    }
    
    const cancelBtn = document.querySelector('.progress-cancel-button');
    const originalHTML = cancelBtn.innerHTML;
    
    cancelBtn.disabled = true;
    cancelBtn.innerHTML = '<div class="spinner"></div> Cancelling...';
    
    backupCancelled = true;
    backupInProgress = false;
    
    fetch('/cancel-backup', {
        method: 'POST',
        headers: {
            'Content-Type': 'application/json',
            'Authorization': 'Bearer ' + localStorage.getItem('ropoli_token')
        },
        body: JSON.stringify({ backupId: currentBackupId })
    })
    .then(response => {
        if (!response.ok) {
            throw new Error('Failed to cancel backup');
        }
        return response.json();
    })
    .then(data => {
        document.getElementById('backupProgressModal').style.display = 'none';
        
        if (data.success) {
            showBackupResult('warning', 'Backup Cancelled', 'The backup operation was cancelled.');
        } else {
            showBackupResult('error', 'Cancel Error', data.message || 'Failed to cancel backup');
        }
        
        currentBackupId = null;
        cancelBtn.disabled = false;
        cancelBtn.innerHTML = originalHTML;
    })
    .catch(error => {
        console.error('Error cancelling backup:', error);
        document.getElementById('backupProgressModal').style.display = 'none';
        showBackupResult('error', 'Cancel Error', error.message);
        
        backupInProgress = false;
        currentBackupId = null;
        cancelBtn.disabled = false;
        cancelBtn.innerHTML = originalHTML;
    });
}

function showBackupResult(type, title, message, details, operation = 'backup') {
    // Always hide progress modal first
    document.getElementById('backupProgressModal').style.display = 'none';
    
    // Get result modal elements with safety checks
    const resultModal = document.getElementById('backupResultModal');
    const resultTitle = document.getElementById('resultTitle');
    const resultIcon = document.getElementById('resultIcon');
    const resultDetails = document.getElementById('resultDetails');
    
    // Check if required elements exist
    if (!resultModal || !resultTitle || !resultIcon || !resultDetails) {
        console.error('Result modal elements not found:', {
            resultModal: !!resultModal,
            resultTitle: !!resultTitle, 
            resultIcon: !!resultIcon,
            resultDetails: !!resultDetails
        });
        
        // Fallback: use browser alert
        alert(title + ': ' + message);
        return;
    }
    
    // First close any existing result modal
    resultModal.style.display = 'none';
    
    // Store operation type for later use
    resultModal.dataset.operation = operation;
    
    // Wait a brief moment to ensure DOM is ready
    setTimeout(() => {
        resultTitle.textContent = title;
        
        // Set icon based on type
        resultIcon.className = `d-flex flex-column backup-success-image justify-content-center ${type}`;
        
        if (type === 'success') {
            if (operation === 'sync') {
                // Use sync-specific icon and color
                resultIcon.innerHTML = `
                    <img src="/web/icons/sync_status.svg" alt="" style="height:145px;width:275px;">
                    <span class="backup-text-container mt-4" style="color:rgba(235, 128, 58, 1);font-size: 16px;">${message}</span>
                `;
            } else {
                // Existing backup icon
                resultIcon.innerHTML = `
                    <img src="/web/icons/backup-success.svg" alt="" style="height:145px;width:275px;">
                    <span class="backup-text-container mt-4" style="color:rgba(29, 129, 249, 1);font-size: 16px;">${message}</span>
                `;
            }
        } else if (type === 'error') {
            if (operation === 'sync') {
                resultIcon.innerHTML = `
                    <svg width="145" height="145" viewBox="0 0 24 24" fill="none" xmlns="http://www.w3.org/2000/svg">
                        <circle cx="12" cy="12" r="10" stroke="#EB803A" stroke-width="2"/>
                        <line x1="15" y1="9" x2="9" y2="15" stroke="#EB803A" stroke-width="2" stroke-linecap="round"/>
                        <line x1="9" y1="9" x2="15" y2="15" stroke="#EB803A" stroke-width="2" stroke-linecap="round"/>
                    </svg>
                    <span class="backup-text-container mt-4" style="color:#EB803A;font-size: 16px;">${message}</span>
                `;
            } else {
                resultIcon.innerHTML = `
                    <svg width="145" height="145" viewBox="0 0 24 24" fill="none" xmlns="http://www.w3.org/2000/svg">
                        <circle cx="12" cy="12" r="10" stroke="#dc3545" stroke-width="2"/>
                        <line x1="15" y1="9" x2="9" y2="15" stroke="#dc3545" stroke-width="2" stroke-linecap="round"/>
                        <line x1="9" y1="9" x2="15" y2="15" stroke="#dc3545" stroke-width="2" stroke-linecap="round"/>
                    </svg>
                    <span class="backup-text-container mt-4" style="color:#dc3545;font-size: 16px;">${message}</span>
                `;
            }
        } else if (type === 'warning') {
            resultIcon.innerHTML = `
                <svg width="145" height="145" viewBox="0 0 24 24" fill="none" xmlns="http://www.w3.org/2000/svg">
                    <path d="M10.29 3.86L1.82 18a2 2 0 0 0 1.71 3h16.94a2 2 0 0 0 1.71-3L13.71 3.86a2 2 0 0 0-3.42 0z" stroke="#ffc107" stroke-width="2"/>
                    <line x1="12" y1="9" x2="12" y2="13" stroke="#ffc107" stroke-width="2" stroke-linecap="round"/>
                    <line x1="12" y1="17" x2="12.01" y2="17" stroke="#ffc107" stroke-width="2" stroke-linecap="round"/>
                </svg>
                <span class="backup-text-container mt-4" style="color:#ffc107;font-size: 16px;">${message}</span>
            `;
        }
        
        if (details && details.length > 0) {
            resultDetails.innerHTML = '';
            
            if (typeof details === 'string') {
                resultDetails.textContent = details;
            } else if (Array.isArray(details)) {
                details.forEach(item => {
                    const div = document.createElement('div');
                    div.className = 'backup-success-item';
                    div.textContent = item;
                    resultDetails.appendChild(div);
                });
            } else if (typeof details === 'object') {
                for (const key in details) {
                    const div = document.createElement('div');
                    div.className = 'backup-success-item';
                    div.textContent = `${key}: ${details[key]}`;
                    resultDetails.appendChild(div);
                }
            }
            
            resultDetails.style.display = 'block';
        } else {
            resultDetails.style.display = 'none';
        }
        
        // Update OK button color for sync operations
        const okButton = resultModal.querySelector('.progress-cancel-button');
        if (okButton && operation === 'sync') {
            okButton.style.background = 'rgba(235, 128, 58, 1)';
        } else if (okButton) {
            okButton.style.background = 'rgba(29, 129, 249, 1)';
        }
        
        resultModal.style.display = 'flex';
        
        // If backup was successful, prepare to show unmount option
        if (type === 'success' && operation === 'backup') {
            // Set a flag to refresh and highlight unmount when result modal is closed
            resultModal.dataset.backupSuccess = 'true';
        }
        
        console.log('Result modal displayed successfully'); // Debug log
    }, 100); // 100ms delay to ensure DOM is ready
}

function closeResultModal() {
    const resultModal = document.getElementById('backupResultModal');

    // Check if page refresh is needed - for sync operations
    if (resultModal.dataset.refreshOnClose === 'true') {
        resultModal.dataset.refreshOnClose = 'false';
        resultModal.style.display = 'none';
        location.reload(); // Refresh the page to update sync status
        return;
    }

    // Close the result modal
    resultModal.style.display = 'none';

    // Always reopen the backup modal for any backup-related result
    if (resultModal.dataset.operation === 'backup') {
        document.getElementById('backupModal').style.display = 'block';

        refreshDrives();
        
        // Clear selected projects
        selectedProjects = [];
        document.querySelectorAll('.project-checkbox').forEach(checkbox => {
            checkbox.checked = false;
        });
        updateSelectedProjects();

        // Highlight the unmount button only if backup was successful
        if (resultModal.dataset.backupSuccess === 'true') {
            resultModal.dataset.backupSuccess = 'false';
            setTimeout(() => {
                const unmountBtn = document.getElementById('unmountBtn');
                if (unmountBtn && !unmountBtn.disabled) {
                    unmountBtn.style.animation = 'pulse 2s ease-in-out 3';
                    unmountBtn.style.backgroundColor = '#f39c12';
                    setTimeout(() => {
                        unmountBtn.style.animation = '';
                        unmountBtn.style.backgroundColor = '';
                    }, 6000);
                }
            }, 500);
        }
    }
}

function formatTime(seconds) {
    if (seconds < 60) {
        return `${seconds} seconds`;
    } else if (seconds < 3600) {
        const minutes = Math.floor(seconds / 60);
        const remainingSeconds = seconds % 60;
        return `${minutes}:${remainingSeconds.toString().padStart(2, '0')}`;
    } else {
        const hours = Math.floor(seconds / 3600);
        const minutes = Math.floor((seconds % 3600) / 60);
        return `${hours}:${minutes.toString().padStart(2, '0')}`;
    }
}

function openSyncModal() {
    document.getElementById('syncModal').style.display = 'block';
    document.body.classList.add('modal-open');
    loadPendingProjects();
}

function closeSyncModal() {
    document.getElementById('syncModal').style.display = 'none';
    document.body.classList.remove('modal-open');
    selectedSyncProjects = [];
}

function loadPendingProjects() {
    const projectList = document.getElementById('syncProjectList');
    projectList.innerHTML = '<div class="loading-projects">Loading projects...</div>';
    
    fetch('/check-pending-sync-details', {
        headers: {
            'Authorization': 'Bearer ' + localStorage.getItem('ropoli_token')
        }
    })
    .then(response => {
        if (!response.ok) {
            throw new Error('Failed to load pending projects');
        }
        return response.json();
    })
    .then(data => {
        projectList.innerHTML = '';
        
        if (data.projects && data.projects.length > 0) {
            document.getElementById('pendingSyncCount').textContent = data.projects.length;
            
            // Add master checkbox
            const masterItem = document.createElement('div');
            masterItem.className = 'project-item';
            masterItem.style.borderBottom = '2px solid #007bff';
            masterItem.style.paddingBottom = '15px';
            masterItem.style.marginBottom = '10px';

            const masterCheckbox = document.createElement('input');
            masterCheckbox.type = 'checkbox';
            masterCheckbox.className = 'project-checkbox';
            masterCheckbox.id = 'selectAllSyncCheckbox';
            masterCheckbox.addEventListener('change', function() {
                const checkboxes = document.querySelectorAll('#syncProjectList .project-checkbox:not(#selectAllSyncCheckbox)');
                checkboxes.forEach(cb => {
                    cb.checked = this.checked;
                });
                updateSelectedSyncProjects();
            });

            const masterInfo = document.createElement('div');
            masterInfo.className = 'project-info';
            masterInfo.style.fontWeight = '600';
            masterInfo.style.color = '#007bff';

            const masterName = document.createElement('div');
            masterName.className = 'project-name';
            masterName.textContent = 'Select All Projects';

            masterInfo.appendChild(masterName);
            masterItem.appendChild(masterCheckbox);
            masterItem.appendChild(masterInfo);
            projectList.appendChild(masterItem);
            
            data.projects.forEach(project => {
                const projectItem = document.createElement('div');
                projectItem.className = 'project-item';
                
                const checkbox = document.createElement('input');
                checkbox.type = 'checkbox';
                checkbox.className = 'project-checkbox';
                checkbox.dataset.id = project.project_id;
                checkbox.dataset.name = project.name;
                checkbox.addEventListener('change', updateSelectedSyncProjects);
                
                const projectInfo = document.createElement('div');
                projectInfo.className = 'project-info';
                
                const projectName = document.createElement('div');
                projectName.className = 'project-name';
                projectName.textContent = project.name;
                
                const projectStatus = document.createElement('div');
                projectStatus.className = 'project-size';
                projectStatus.textContent = project.sync_attempts > 0 ? 
                    `Failed ${project.sync_attempts} time(s)` : 'Ready to sync';
                
                projectInfo.appendChild(projectName);
                projectInfo.appendChild(projectStatus);
                
                projectItem.appendChild(checkbox);
                projectItem.appendChild(projectInfo);
                
                projectList.appendChild(projectItem);
            });
        } else {
            projectList.innerHTML = '<div class="loading-projects">No projects pending sync</div>';
            document.getElementById('pendingSyncCount').textContent = '0';
        }
    })
    .catch(error => {
        console.error('Error loading pending projects:', error);
        projectList.innerHTML = '<div class="loading-projects">Error loading projects</div>';
    });
}

function updateSelectedSyncProjects() {
    selectedSyncProjects = [];
    
    document.querySelectorAll('#syncProjectList .project-checkbox:not(#selectAllSyncCheckbox):checked').forEach(checkbox => {
        selectedSyncProjects.push({
            id: checkbox.dataset.id,
            name: checkbox.dataset.name
        });
    });
    
    document.getElementById('selectedSyncCount').textContent = selectedSyncProjects.length;
    document.getElementById('startSyncBtn').disabled = selectedSyncProjects.length === 0;
    
    // Update master checkbox state
    const masterCheckbox = document.getElementById('selectAllSyncCheckbox');
    if (masterCheckbox) {
        const allCheckboxes = document.querySelectorAll('#syncProjectList .project-checkbox:not(#selectAllSyncCheckbox)');
        const checkedCheckboxes = document.querySelectorAll('#syncProjectList .project-checkbox:not(#selectAllSyncCheckbox):checked');
        
        if (allCheckboxes.length > 0) {
            masterCheckbox.checked = allCheckboxes.length === checkedCheckboxes.length;
            masterCheckbox.indeterminate = checkedCheckboxes.length > 0 && checkedCheckboxes.length < allCheckboxes.length;
        }
    }
}

function startCloudSync() {
    if (selectedSyncProjects.length === 0) {
        alert('Please select at least one project to sync.');
        return;
    }
    
    // Hide sync modal and show progress modal
    document.getElementById('syncModal').style.display = 'none';
    document.getElementById('syncProgressModal').style.display = 'flex';
    
    // Reset progress
    document.getElementById('syncProjectName').textContent = 'Starting sync...';
    document.getElementById('syncProgressCount').textContent = '0 / ' + selectedSyncProjects.length;
    
    // Track sync start time for minimum display duration
    window.syncStartTime = Date.now();

    // Send sync request with selected projects
    fetch('/sync-offline-projects', {
        method: 'POST',
        headers: {
            'Content-Type': 'application/json',
            'Authorization': 'Bearer ' + localStorage.getItem('ropoli_token')
        },
        body: JSON.stringify({
            projects: selectedSyncProjects.map(p => p.id)
        })
    })
    .then(response => {
        if (!response.ok) {
            throw new Error('Sync failed: ' + response.status);
        }
        return response.json();
    })
    .then(data => {
    // Calculate elapsed time
    const syncStartTime = window.syncStartTime || Date.now();
    const elapsed = Date.now() - syncStartTime;
    const minDisplayTime = 3000; // 3 seconds minimum
    
    // Function to show sync results
    const showSyncResults = () => {
        // Hide progress modal
        document.getElementById('syncProgressModal').style.display = 'none';
        
        // Using styled modal
        if (data.results && data.results.length > 0) {
            // Format details for the modal
            const details = [];
            data.results.forEach(result => {
                const statusText = result.status === "completed" ? "Synced successfully" : "Sync failed";
                let detail = `${result.name}: ${statusText}`;
                if (result.error) {
                    detail += ` - ${result.error}`;
                }
                details.push(detail);
            });
            
            // Show result modal
            const resultType = data.failed > 0 ? 'warning' : 'success';
            showBackupResult(
                resultType, 
                'Cloud Sync Complete', 
                `${data.success} projects synced, ${data.failed} failed`,
                details,
                'sync' // sync operation
            );
            
            // Flag refreshed in page when modal is closed
            document.getElementById('backupResultModal').dataset.refreshOnClose = 'true';
        } else {
            showBackupResult(
                'success', 
                'Cloud Sync Complete', 
                `${data.success} projects synced, ${data.failed} failed.`,
                null,
                'sync'
            );
            document.getElementById('backupResultModal').dataset.refreshOnClose = 'true';
        }
    };
    
    // Check if we need to delay showing results
    if (elapsed < minDisplayTime) {
        // Update progress modal to show "finalizing"
        document.getElementById('syncProjectName').textContent = 'Finalizing sync...';
        document.getElementById('syncProgressCount').textContent = `${selectedSyncProjects.length} / ${selectedSyncProjects.length}`;
        
        // Wait for remaining time before showing results
        setTimeout(showSyncResults, minDisplayTime - elapsed);
    } else {
        // Show results immediately
        showSyncResults();
    }
})
    .catch(error => {
        console.error('Sync error:', error);
        document.getElementById('syncProgressModal').style.display = 'none';
        showBackupResult(
            'error', 
            'Sync Failed', 
            'Error syncing projects: ' + error.message,
            null,
            'sync'
        );
    });
}