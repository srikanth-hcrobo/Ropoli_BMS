// Password toggle functionality when DOM is loaded
document.addEventListener('DOMContentLoaded', function() {
    const passwordInput = document.getElementById("password");
    const togglePassword = document.getElementById("togglePassword");

    if (passwordInput && togglePassword) {
        togglePassword.addEventListener("click", () => {
            const isPassword = passwordInput.type === "password";
            passwordInput.type = isPassword ? "text" : "password";
            togglePassword.src = isPassword ? "/web/icons/eye.svg" : "/web/icons/Hide.svg";
            togglePassword.alt = isPassword ? "Hide Password" : "Show Password";
        });
    }

    // Add Enter key support for form submission
    const loginForm = document.getElementById("loginForm");
    if (loginForm) {
        loginForm.addEventListener("keypress", function(event) {
            if (event.key === "Enter") {
                event.preventDefault();
                submitLogin();
            }
        });
    }
});

function submitLogin() {
    const email = document.getElementById("email").value.trim();
    const password = document.getElementById("password").value.trim();

    if (!email || !password) {
        displayMessage("Please enter both email and password.", true);
        return;
    }

    // Validate email format
    const emailRegex = /^[^\s@]+@[^\s@]+\.[^\s@]+$/;
    if (!emailRegex.test(email)) {
        displayMessage("Please enter a valid email address.", true);
        return;
    }

    // Password validation - at least 4 characters
    if (password.length < 4) {
        displayMessage("Password must be at least 4 characters long.", true);
        return;
    }

    // Show loading state
    const button = document.querySelector("button[onclick='submitLogin()']");
    const originalText = button.textContent;
    button.textContent = "Logging in...";
    button.disabled = true;

    // Build the payload
    const payload = {
        email: email,
        password: password
    };

    // Send a POST request to /auth/login
    fetch("/auth/login", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(payload)
    })
    .then(response => {
        if (!response.ok) {
            if (response.status === 401) {
                throw new Error("Invalid email or password. Please check your credentials and try again.");
            } else {
                throw new Error("Server error. Please try again in a few moments.");
            }
        }
        return response.json();
    })
    .then(data => {
        if (data.token) {
            console.log("Received token:", data.token);
            // Save token in localStorage for subsequent API calls 
            localStorage.setItem("ropoli_token", data.token);
            
            if (data.user) {
                localStorage.setItem("user_name", data.user.name);
                localStorage.setItem("user_email", data.user.email);
            }
            
            displayMessage("Login successful! Redirecting...", false);
            // Redirect to project list page after a short delay
            setTimeout(() => {
                window.location.href = "/index.html";
            }, 1500);
        } else {
            displayMessage("Login failed: Invalid server response.", true);
        }
    })
    .catch(error => {
        console.error("Login error:", error);
        
        // Handle network errors, otherwise use the error message from server response
        if (error.message.includes("Failed to fetch") || error.message.includes("NetworkError")) {
            displayMessage("Server error. Please try again in a few moments.", true);
        } else {
            displayMessage(error.message, true);
        }
    })
    .finally(() => {
        // Reset button state
        button.textContent = originalText;
        button.disabled = false;
    });
}

function displayMessage(msg, isError) {
    const messageDiv = document.getElementById("loginMessage");
    if (messageDiv) {
        messageDiv.innerText = msg;
        messageDiv.style.color = isError ? "#dc3545" : "#28a745";
        messageDiv.style.backgroundColor = isError ? "#f8d7da" : "#d4edda";
        messageDiv.style.border = isError ? "1px solid #f5c6cb" : "1px solid #c3e6cb";
        messageDiv.style.padding = "0.75rem";
        messageDiv.style.marginTop = "1rem";
        messageDiv.style.borderRadius = "4px";
        
        // Clear message after 5 seconds
        setTimeout(() => {
            if (messageDiv.innerText === msg) {
                messageDiv.innerText = "";
                messageDiv.style.backgroundColor = "";
                messageDiv.style.border = "";
                messageDiv.style.padding = "";
                messageDiv.style.marginTop = "";
            }
        }, 5000);
    }
}