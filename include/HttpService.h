#pragma once
#include "HttpMessage.h"
#include <string>

class UserService;
class SessionManager;
class RedisClient;

// 业务路由层：静态文件、注册/登录/退出、个人信息（带 Redis 缓存）。
class HttpService {
public:
    HttpService(std::string webRoot, UserService* users, SessionManager* sessions,
                RedisClient* redis, int sessionTtlSec);

    HttpResponse handle(const HttpRequest& req, const std::string& peer);

private:
    HttpResponse serveStaticFile(const std::string& relPath) const;
    HttpResponse handleRegister(const HttpRequest& req);
    HttpResponse handleLogin(const HttpRequest& req);
    HttpResponse handleLogout(const HttpRequest& req);
    HttpResponse handleProfile(const HttpRequest& req);

    std::string webRoot_;
    std::string canonicalRoot_;
    UserService* users_;
    SessionManager* sessions_;
    RedisClient* redis_;
    int sessionTtlSec_;
};
