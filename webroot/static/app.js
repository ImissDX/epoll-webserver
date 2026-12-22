(function () {
    "use strict";

    var mode = "login"; // login | register
    var tabs = document.querySelectorAll(".tab");
    var authForm = document.getElementById("authForm");
    var usernameInput = document.getElementById("username");
    var passwordInput = document.getElementById("password");
    var submitBtn = document.getElementById("submitBtn");
    var messageEl = document.getElementById("message");
    var profileBox = document.getElementById("profileBox");
    var profileUser = document.getElementById("profileUser");
    var profileCreated = document.getElementById("profileCreated");
    var profileCache = document.getElementById("profileCache");
    var logoutBtn = document.getElementById("logoutBtn");
    var healthEl = document.getElementById("health");

    function showMessage(text, ok) {
        messageEl.textContent = text || "";
        messageEl.className = "message " + (text ? (ok ? "success" : "error") : "");
    }

    function setMode(next) {
        mode = next;
        for (var i = 0; i < tabs.length; ++i) {
            tabs[i].classList.toggle("active", tabs[i].getAttribute("data-tab") === next);
        }
        submitBtn.textContent = next === "login" ? "登录" : "注册";
        passwordInput.setAttribute("autocomplete", next === "login" ? "current-password" : "new-password");
        showMessage("", true);
    }

    for (var i = 0; i < tabs.length; ++i) {
        tabs[i].addEventListener("click", function (e) {
            setMode(e.currentTarget.getAttribute("data-tab"));
        });
    }

    function showProfile(data) {
        profileUser.textContent = data.username;
        profileCreated.textContent = data.createdAt;
        profileCache.textContent = data.cached ? "Redis 缓存命中" : "MySQL 查询（已写入 Redis 缓存）";
        profileBox.classList.remove("hidden");
        authForm.classList.add("hidden");
        document.querySelector(".tabs").classList.add("hidden");
    }

    function hideProfile() {
        profileBox.classList.add("hidden");
        authForm.classList.remove("hidden");
        document.querySelector(".tabs").classList.remove("hidden");
    }

    function loadProfile() {
        return fetch("/api/profile", { credentials: "same-origin" })
            .then(function (res) {
                return res.json().then(function (body) {
                    return { ok: res.ok, body: body };
                });
            })
            .then(function (result) {
                if (result.ok) {
                    showProfile(result.body.data);
                } else {
                    hideProfile();
                }
            })
            .catch(function () {
                hideProfile();
            });
    }

    authForm.addEventListener("submit", function (e) {
        e.preventDefault();
        var username = usernameInput.value.trim();
        var password = passwordInput.value;
        if (!username || !password) {
            showMessage("请填写用户名和密码", false);
            return;
        }
        submitBtn.disabled = true;
        var params = new URLSearchParams();
        params.append("username", username);
        params.append("password", password);

        fetch("/api/" + mode, {
            method: "POST",
            credentials: "same-origin",
            headers: { "Content-Type": "application/x-www-form-urlencoded;charset=UTF-8" },
            body: params.toString()
        })
            .then(function (res) {
                return res.json().then(function (body) {
                    return { ok: res.ok, status: res.status, body: body };
                });
            })
            .then(function (result) {
                if (!result.ok) {
                    showMessage(result.body.message || ("请求失败: " + result.status), false);
                    return;
                }
                if (mode === "register") {
                    setMode("login");
                    showMessage("注册成功，请切换到登录页登录", true);
                    passwordInput.value = "";
                    return;
                }
                showMessage("登录成功", true);
                passwordInput.value = "";
                return loadProfile();
            })
            .catch(function (err) {
                showMessage("网络错误：" + err.message, false);
            })
            .finally(function () {
                submitBtn.disabled = false;
            });
    });

    logoutBtn.addEventListener("click", function () {
        fetch("/api/logout", { method: "POST", credentials: "same-origin" })
            .then(function () {
                hideProfile();
                showMessage("已退出登录", true);
            })
            .catch(function () {
                showMessage("退出失败", false);
            });
    });

    function checkHealth() {
        fetch("/api/health", { credentials: "same-origin" })
            .then(function (res) { return res.json(); })
            .then(function (body) {
                healthEl.textContent = "服务状态：" + (body.data && body.data.status === "ok" ? "正常" : "异常");
            })
            .catch(function () {
                healthEl.textContent = "服务状态：无法连接";
            });
    }

    checkHealth();
    loadProfile();
})();
