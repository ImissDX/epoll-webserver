#include "HttpService.h"
#include "RedisClient.h"
#include "SessionManager.h"
#include "UserService.h"
#include "Util.h"
#include "Logger.h"
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits.h>
#include <sys/stat.h>

namespace {

HttpResponse errorJson(int status, const std::string& msg) {
    return HttpResponse::json(status, "{\"code\":" + std::to_string(status) + ",\"message\":\"" +
                                         util::jsonEscape(msg) + "\"}");
}

HttpResponse methodNotAllowed(const std::string& allow) {
    HttpResponse r = HttpResponse::text(405, "405 Method Not Allowed");
    r.setHeader("Allow", allow);
    return r;
}

std::string mimeType(const std::string& path) {
    std::string p = util::toLower(path);
    if (util::endsWith(p, ".html") || util::endsWith(p, ".htm")) return "text/html; charset=utf-8";
    if (util::endsWith(p, ".css")) return "text/css; charset=utf-8";
    if (util::endsWith(p, ".js")) return "application/javascript; charset=utf-8";
    if (util::endsWith(p, ".json")) return "application/json; charset=utf-8";
    if (util::endsWith(p, ".png")) return "image/png";
    if (util::endsWith(p, ".jpg") || util::endsWith(p, ".jpeg")) return "image/jpeg";
    if (util::endsWith(p, ".gif")) return "image/gif";
    if (util::endsWith(p, ".svg")) return "image/svg+xml";
    if (util::endsWith(p, ".ico")) return "image/x-icon";
    if (util::endsWith(p, ".txt")) return "text/plain; charset=utf-8";
    if (util::endsWith(p, ".woff2")) return "font/woff2";
    return "application/octet-stream";
}

}  // namespace

HttpService::HttpService(std::string webRoot, UserService* users, SessionManager* sessions,
                         RedisClient* redis, int sessionTtlSec)
    : webRoot_(std::move(webRoot)), users_(users), sessions_(sessions), redis_(redis),
      sessionTtlSec_(sessionTtlSec > 0 ? sessionTtlSec : 86400) {
    char resolved[PATH_MAX];
    if (!webRoot_.empty() && realpath(webRoot_.c_str(), resolved) != nullptr) {
        canonicalRoot_ = resolved;
    } else {
        canonicalRoot_ = webRoot_;
        LOG_WARN("webroot not found or inaccessible: " << webRoot_
                 << " (static files will return 500)");
    }
    while (canonicalRoot_.size() > 1 && canonicalRoot_.back() == '/') {
        canonicalRoot_.pop_back();
    }
}

HttpResponse HttpService::handle(const HttpRequest& req, const std::string& peer) {
    LOG_DEBUG(peer << " " << req.method << " " << req.path);

    if (req.path == "/api/health") {
        if (req.method != "GET") return methodNotAllowed("GET");
        return HttpResponse::json(200, "{\"code\":0,\"data\":{\"status\":\"ok\"}}");
    }
    if (req.path == "/api/register") {
        if (req.method != "POST") return methodNotAllowed("POST");
        return handleRegister(req);
    }
    if (req.path == "/api/login") {
        if (req.method != "POST") return methodNotAllowed("POST");
        return handleLogin(req);
    }
    if (req.path == "/api/logout") {
        if (req.method != "POST") return methodNotAllowed("POST");
        return handleLogout(req);
    }
    if (req.path == "/api/profile") {
        if (req.method != "GET") return methodNotAllowed("GET");
        return handleProfile(req);
    }

    // 静态资源：只开放 /、/index.html、/static/*
    std::string rel;
    if (req.path == "/") {
        rel = "index.html";
    } else if (req.path == "/index.html") {
        rel = "index.html";
    } else if (util::startsWith(req.path, "/static/")) {
        rel = req.path.substr(1);  // 去掉开头的 '/'
    } else {
        return HttpResponse::text(404, "404 Not Found");
    }
    if (req.method != "GET") return methodNotAllowed("GET");
    return serveStaticFile(rel);
}

HttpResponse HttpService::serveStaticFile(const std::string& relPath) const {
    // 只有 realpath 成功得到的绝对路径才能做前缀校验，否则拒绝服务
    if (canonicalRoot_.empty() || canonicalRoot_[0] != '/') {
        return HttpResponse::text(500, "500 Internal Server Error");
    }
    if (relPath.find('\0') != std::string::npos) {
        return HttpResponse::text(404, "404 Not Found");
    }
    std::string full = canonicalRoot_ + "/" + relPath;
    char resolvedBuf[PATH_MAX];
    char* resolved = realpath(full.c_str(), resolvedBuf);
    if (!resolved) {
        return HttpResponse::text(404, "404 Not Found");
    }
    std::string resolvedStr(resolved);
    // realpath 之后做前缀校验，彻底防 '../' 与符号链接越界。
    if (resolvedStr.size() <= canonicalRoot_.size() ||
        resolvedStr.compare(0, canonicalRoot_.size(), canonicalRoot_) != 0 ||
        (canonicalRoot_ != "/" && resolvedStr[canonicalRoot_.size()] != '/')) {
        return HttpResponse::text(403, "403 Forbidden");
    }
    struct stat st{};
    if (stat(resolved, &st) != 0 || !S_ISREG(st.st_mode)) {
        return HttpResponse::text(404, "404 Not Found");
    }
    const off_t kMaxStaticSize = 4 * 1024 * 1024;
    if (st.st_size > kMaxStaticSize) {
        return HttpResponse::text(413, "413 Payload Too Large");
    }
    std::ifstream in(resolved, std::ios::binary);
    if (!in) {
        return HttpResponse::text(500, "500 Internal Server Error");
    }
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    HttpResponse r;
    r.status = 200;
    r.contentType = mimeType(resolvedStr);
    r.body = std::move(content);
    r.setHeader("Cache-Control", "no-cache");
    return r;
}

HttpResponse HttpService::handleRegister(const HttpRequest& req) {
    std::string username = req.getFormParam("username");
    std::string password = req.getFormParam("password");
    if (username.empty() || password.empty()) {
        return errorJson(400, "缺少用户名或密码");
    }
    if (!users_) return errorJson(503, "服务不可用");
    std::string msg;
    int status = 500;
    bool ok = users_->registerUser(username, password, msg, status);
    if (!ok) return errorJson(status, msg);
    return HttpResponse::json(201, "{\"code\":0,\"message\":\"" + util::jsonEscape(msg) + "\"}");
}

HttpResponse HttpService::handleLogin(const HttpRequest& req) {
    std::string username = req.getFormParam("username");
    std::string password = req.getFormParam("password");
    if (username.empty() || password.empty()) {
        return errorJson(400, "缺少用户名或密码");
    }
    if (!users_ || !sessions_) return errorJson(503, "服务不可用");
    std::string msg;
    int status = 500;
    bool ok = users_->authenticate(username, password, msg, status);
    if (!ok) return errorJson(status, msg);

    std::string sid = sessions_->createSession(username);
    if (sid.empty()) {
        return errorJson(503, "会话服务不可用");
    }
    HttpResponse r = HttpResponse::json(
        200, "{\"code\":0,\"message\":\"登录成功\",\"data\":{\"username\":\"" +
                 util::jsonEscape(username) + "\"}}");
    r.headers.emplace_back(
        "Set-Cookie", "sessionId=" + sid + "; Path=/; HttpOnly; SameSite=Lax; Max-Age=" +
                          std::to_string(sessionTtlSec_));
    return r;
}

HttpResponse HttpService::handleLogout(const HttpRequest& req) {
    if (sessions_) {
        std::string sid = req.getCookie("sessionId");
        if (!sid.empty()) sessions_->destroySession(sid);
    }
    HttpResponse r = HttpResponse::json(200, "{\"code\":0,\"message\":\"已退出登录\"}");
    r.headers.emplace_back("Set-Cookie",
                           "sessionId=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax");
    return r;
}

HttpResponse HttpService::handleProfile(const HttpRequest& req) {
    if (!sessions_ || !users_) return errorJson(503, "服务不可用");
    std::string sid = req.getCookie("sessionId");
    if (sid.empty()) return errorJson(401, "未登录");
    auto username = sessions_->getUsername(sid);
    if (!username) return errorJson(401, "登录已过期，请重新登录");

    const std::string cacheKey = "profile:" + *username;
    bool cached = false;
    std::string createdAt;
    if (redis_) {
        auto cachedValue = redis_->get(cacheKey);
        if (cachedValue) {
            createdAt = *cachedValue;
            cached = true;
        }
    }
    if (!cached) {
        std::string msg;
        if (!users_->getCreatedAt(*username, createdAt, msg)) {
            return errorJson(404, msg);
        }
        if (redis_) {
            redis_->set(cacheKey, createdAt, 60);  // 个人信息缓存 60 秒
        }
    }
    std::string body = "{\"code\":0,\"data\":{\"username\":\"" + util::jsonEscape(*username) +
                       "\",\"createdAt\":\"" + util::jsonEscape(createdAt) +
                       "\",\"cached\":" + (cached ? "true" : "false") + "}}";
    return HttpResponse::json(200, body);
}
