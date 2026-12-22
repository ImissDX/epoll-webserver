#include "HttpMessage.h"
#include "Util.h"

std::string HttpRequest::getHeader(const std::string& name) const {
    auto it = headers.find(util::toLower(name));
    return it == headers.end() ? std::string() : it->second;
}

std::string HttpRequest::getCookie(const std::string& name) const {
    std::string cookie = getHeader("cookie");
    size_t start = 0;
    while (start <= cookie.size()) {
        size_t semi = cookie.find(';', start);
        if (semi == std::string::npos) semi = cookie.size();
        std::string part = util::trim(cookie.substr(start, semi - start));
        size_t eq = part.find('=');
        if (eq != std::string::npos) {
            std::string key = util::trim(part.substr(0, eq));
            if (key == name) return util::trim(part.substr(eq + 1));
        }
        if (semi == cookie.size()) break;
        start = semi + 1;
    }
    return "";
}

std::string HttpRequest::getQueryParam(const std::string& name) const {
    auto params = util::parseUrlEncoded(query);
    auto it = params.find(name);
    return it == params.end() ? std::string() : it->second;
}

std::string HttpRequest::getFormParam(const std::string& name) const {
    auto params = util::parseUrlEncoded(body);
    auto it = params.find(name);
    return it == params.end() ? std::string() : it->second;
}

bool HttpRequest::isKeepAlive() const {
    std::string conn = util::toLower(getHeader("connection"));
    if (version == "HTTP/1.1") {
        return conn.find("close") == std::string::npos;
    }
    return conn.find("keep-alive") != std::string::npos;
}

void HttpResponse::setHeader(const std::string& key, const std::string& value) {
    for (auto& kv : headers) {
        if (kv.first == key) {
            kv.second = value;
            return;
        }
    }
    headers.emplace_back(key, value);
}

std::string HttpResponse::serialize(bool keepAlive) const {
    std::string out;
    out.reserve(128 + body.size());
    out += "HTTP/1.1 " + std::to_string(status) + " " + util::statusReason(status) + "\r\n";
    out += "Content-Type: " + contentType + "\r\n";
    out += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    out += "Connection: " + std::string(keepAlive ? "keep-alive" : "close") + "\r\n";
    for (const auto& kv : headers) {
        if (util::toLower(kv.first) == "content-length" ||
            util::toLower(kv.first) == "connection" ||
            util::toLower(kv.first) == "content-type") {
            continue;  // 这三个头由 serialize 统一生成，避免重复
        }
        out += kv.first + ": " + kv.second + "\r\n";
    }
    out += "\r\n";
    out += body;
    return out;
}

HttpResponse HttpResponse::json(int status, const std::string& jsonBody) {
    HttpResponse r;
    r.status = status;
    r.contentType = "application/json; charset=utf-8";
    r.body = jsonBody;
    return r;
}

HttpResponse HttpResponse::text(int status, const std::string& textBody) {
    HttpResponse r;
    r.status = status;
    r.contentType = "text/plain; charset=utf-8";
    r.body = textBody;
    return r;
}

HttpResponse HttpResponse::html(int status, const std::string& htmlBody) {
    HttpResponse r;
    r.status = status;
    r.contentType = "text/html; charset=utf-8";
    r.body = htmlBody;
    return r;
}
