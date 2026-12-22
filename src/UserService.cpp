#include "UserService.h"
#include "Logger.h"
#include "MysqlPool.h"
#include "Util.h"
#include <cctype>
#include <string>
#include <vector>

UserService::UserService(MysqlPool* pool) : pool_(pool) {}

bool UserService::validUsername(const std::string& u) {
    if (u.size() < 3 || u.size() > 32) return false;
    for (unsigned char c : u) {
        if (!(std::isalnum(c) || c == '_')) return false;
    }
    return true;
}

bool UserService::validPassword(const std::string& p) {
    return p.size() >= 6 && p.size() <= 64;
}

std::string UserService::escape(MYSQL* conn, const std::string& s) {
    std::string out(s.size() * 2 + 1, '\0');
    unsigned long n = mysql_real_escape_string(conn, &out[0], s.data(),
                                               static_cast<unsigned long>(s.size()));
    out.resize(n);
    return out;
}

bool UserService::registerUser(const std::string& username, const std::string& password,
                               std::string& msg, int& status) {
    if (!validUsername(username)) {
        msg = "用户名需为 3-32 位字母、数字或下划线";
        status = 400;
        return false;
    }
    if (!validPassword(password)) {
        msg = "密码长度需为 6-64 位";
        status = 400;
        return false;
    }
    if (!pool_) {
        msg = "数据库不可用";
        status = 503;
        return false;
    }
    auto guard = pool_->acquire();
    if (!guard) {
        msg = "数据库不可用";
        status = 503;
        return false;
    }
    MYSQL* conn = guard.get();
    std::string u = escape(conn, username);
    std::string p = escape(conn, password);
    std::string sql = "INSERT INTO users(username,password_hash) VALUES('" + u + "',SHA2('" + p +
                      "',256))";
    if (mysql_real_query(conn, sql.c_str(), sql.size()) != 0) {
        unsigned int e = mysql_errno(conn);
        if (e == 1062) {  // ER_DUP_ENTRY
            msg = "用户名已存在";
            status = 409;
        } else {
            LOG_ERROR("register SQL error: " << mysql_error(conn));
            msg = "数据库错误";
            status = 500;
        }
        return false;
    }
    msg = "注册成功";
    status = 201;
    return true;
}

bool UserService::authenticate(const std::string& username, const std::string& password,
                               std::string& msg, int& status) {
    if (!validUsername(username) || !validPassword(password)) {
        msg = "用户名或密码格式不正确";
        status = 400;
        return false;
    }
    if (!pool_) {
        msg = "数据库不可用";
        status = 503;
        return false;
    }
    auto guard = pool_->acquire();
    if (!guard) {
        msg = "数据库不可用";
        status = 503;
        return false;
    }
    MYSQL* conn = guard.get();
    std::string u = escape(conn, username);
    std::string p = escape(conn, password);
    std::string sql = "SELECT id FROM users WHERE username='" + u + "' AND password_hash=SHA2('" +
                      p + "',256)";
    if (mysql_real_query(conn, sql.c_str(), sql.size()) != 0) {
        LOG_ERROR("login SQL error: " << mysql_error(conn));
        msg = "数据库错误";
        status = 500;
        return false;
    }
    MYSQL_RES* res = mysql_store_result(conn);
    if (!res) {
        LOG_ERROR("mysql_store_result failed: " << mysql_error(conn));
        msg = "数据库错误";
        status = 500;
        return false;
    }
    my_ulonglong rows = mysql_num_rows(res);
    mysql_free_result(res);
    if (rows == 0) {
        msg = "用户名或密码错误";
        status = 401;
        return false;
    }
    msg = "登录成功";
    status = 200;
    return true;
}

bool UserService::getCreatedAt(const std::string& username, std::string& createdAt,
                               std::string& msg) {
    if (!pool_) {
        msg = "数据库不可用";
        return false;
    }
    auto guard = pool_->acquire();
    if (!guard) {
        msg = "数据库不可用";
        return false;
    }
    MYSQL* conn = guard.get();
    std::string u = escape(conn, username);
    std::string sql =
        "SELECT DATE_FORMAT(created_at,'%Y-%m-%d %H:%i:%s') FROM users WHERE username='" + u + "'";
    if (mysql_real_query(conn, sql.c_str(), sql.size()) != 0) {
        LOG_ERROR("profile SQL error: " << mysql_error(conn));
        msg = "数据库错误";
        return false;
    }
    MYSQL_RES* res = mysql_store_result(conn);
    if (!res) {
        LOG_ERROR("mysql_store_result failed: " << mysql_error(conn));
        msg = "数据库错误";
        return false;
    }
    MYSQL_ROW row = mysql_fetch_row(res);
    if (!row || !row[0]) {
        mysql_free_result(res);
        msg = "用户不存在";
        return false;
    }
    createdAt = row[0];
    mysql_free_result(res);
    return true;
}
