#pragma once
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct HttpRequest {
    std::string method;
    std::string path;     // 解码后的路径，不含 query
    std::string query;    // 原始 query string
    std::string version;
    std::unordered_map<std::string, std::string> headers;  // key 全部小写
    std::string body;

    std::string getHeader(const std::string& name) const;
    std::string getCookie(const std::string& name) const;
    std::string getQueryParam(const std::string& name) const;
    std::string getFormParam(const std::string& name) const;
    bool isKeepAlive() const;
};

struct HttpResponse {
    int status = 200;
    std::string contentType = "text/plain; charset=utf-8";
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;

    void setHeader(const std::string& key, const std::string& value);
    std::string serialize(bool keepAlive) const;

    static HttpResponse json(int status, const std::string& jsonBody);
    static HttpResponse text(int status, const std::string& textBody);
    static HttpResponse html(int status, const std::string& htmlBody);
};
