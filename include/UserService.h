#pragma once
#include <mysql.h>
#include <string>

class MysqlPool;

// 用户业务：注册、登录校验、查询创建时间。
// 只在工作线程中调用（由 HttpService 路由进入）。
class UserService {
public:
    explicit UserService(MysqlPool* pool);

    bool registerUser(const std::string& username, const std::string& password,
                      std::string& msg, int& status);
    bool authenticate(const std::string& username, const std::string& password,
                      std::string& msg, int& status);
    bool getCreatedAt(const std::string& username, std::string& createdAt,
                      std::string& msg);

private:
    static bool validUsername(const std::string& u);
    static bool validPassword(const std::string& p);
    static std::string escape(MYSQL* conn, const std::string& s);
    MysqlPool* pool_;
};
