#include "HttpParser.h"
#include "Util.h"
#include <cstdlib>

namespace {

bool isTokenChar(unsigned char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           c == '!' || c == '#' || c == '$' || c == '%' || c == '&' || c == '\'' || c == '*' ||
           c == '+' || c == '-' || c == '.' || c == '^' || c == '_' || c == '`' || c == '|' ||
           c == '~';
}

// 在 headerBlock（不含结尾的 \r\n\r\n）中按 CRLF 切行。
// 最后一行可能不带 CRLF。返回 false 表示出现非法行（如孤立 CR/LF）。
bool splitHeaderLines(const char* data, size_t len, std::vector<std::string>& lines) {
    size_t pos = 0;
    while (pos < len) {
        size_t crlf = std::string::npos;
        for (size_t i = pos; i < len; ++i) {
            if (data[i] == '\r') {
                if (i + 1 < len && data[i + 1] == '\n') {
                    crlf = i;
                    break;
                }
                return false;  // 裸 CR
            }
            if (data[i] == '\n') return false;  // 裸 LF
        }
        if (crlf == std::string::npos) {
            lines.emplace_back(data + pos, len - pos);
            break;
        }
        lines.emplace_back(data + pos, crlf - pos);
        pos = crlf + 2;
        if (pos == len) break;
    }
    return true;
}

}  // namespace

ParseOutcome HttpParser::parse(const char* data, size_t len, HttpRequest& req,
                               size_t maxHeaderBytes, size_t maxBodyBytes) {
    ParseOutcome out;
    req = HttpRequest();
    if (data == nullptr || len == 0) {
        out.result = ParseResult::Incomplete;
        return out;
    }

    // ---------- 状态 1：在头部上限内寻找 \r\n\r\n ----------
    const size_t scanLimit = std::min(len, maxHeaderBytes);
    size_t headerEnd = std::string::npos;
    if (scanLimit >= 4) {
        for (size_t i = 0; i + 3 < scanLimit; ++i) {
            if (data[i] == '\r' && data[i + 1] == '\n' && data[i + 2] == '\r' &&
                data[i + 3] == '\n') {
                headerEnd = i;
                break;
            }
        }
    }
    if (headerEnd == std::string::npos) {
        if (len >= maxHeaderBytes) {
            out.result = ParseResult::Error;
            out.status = 431;  // Request Header Fields Too Large
        } else {
            out.result = ParseResult::Incomplete;
        }
        return out;
    }
    if (headerEnd + 4 > maxHeaderBytes) {
        out.result = ParseResult::Error;
        out.status = 431;
        return out;
    }

    std::vector<std::string> lines;
    if (!splitHeaderLines(data, headerEnd, lines) || lines.empty()) {
        out.result = ParseResult::Error;
        out.status = 400;
        return out;
    }

    // ---------- 状态 2：请求行 method SP target SP version ----------
    {
        const std::string& line = lines[0];
        size_t sp1 = line.find(' ');
        size_t sp2 = (sp1 == std::string::npos) ? std::string::npos : line.find(' ', sp1 + 1);
        if (sp1 == std::string::npos || sp2 == std::string::npos ||
            line.find(' ', sp2 + 1) != std::string::npos) {
            out.result = ParseResult::Error;
            out.status = 400;
            return out;
        }
        req.method = line.substr(0, sp1);
        std::string target = line.substr(sp1 + 1, sp2 - sp1 - 1);
        req.version = line.substr(sp2 + 1);
        if (req.method.empty() || target.empty()) {
            out.result = ParseResult::Error;
            out.status = 400;
            return out;
        }
        for (unsigned char c : req.method) {
            if (!(c >= 'A' && c <= 'Z')) {
                out.result = ParseResult::Error;
                out.status = 400;
                return out;
            }
        }
        if (req.version != "HTTP/1.1" && req.version != "HTTP/1.0") {
            out.result = ParseResult::Error;
            out.status = 400;
            return out;
        }
        // 仅支持 origin-form：/path?query
        if (target[0] != '/') {
            out.result = ParseResult::Error;
            out.status = 400;
            return out;
        }
        size_t q = target.find('?');
        if (q == std::string::npos) {
            req.path = util::urlDecode(target, false);
            req.query.clear();
        } else {
            req.path = util::urlDecode(target.substr(0, q), false);
            req.query = target.substr(q + 1);
        }
    }

    // ---------- 状态 3：头部字段 ----------
    size_t contentLength = 0;
    bool hasContentLength = false;
    for (size_t i = 1; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        if (line.empty()) continue;
        if (line[0] == ' ' || line[0] == '\t') {
            out.result = ParseResult::Error;
            out.status = 400;  // obs-fold 不再支持
            return out;
        }
        size_t colon = line.find(':');
        if (colon == std::string::npos || colon == 0) {
            out.result = ParseResult::Error;
            out.status = 400;
            return out;
        }
        std::string key = line.substr(0, colon);
        for (unsigned char c : key) {
            if (!isTokenChar(c)) {
                out.result = ParseResult::Error;
                out.status = 400;
                return out;
            }
        }
        key = util::toLower(key);
        std::string val = util::trim(line.substr(colon + 1));

        if (key == "content-length") {
            if (val.empty()) {
                out.result = ParseResult::Error;
                out.status = 400;
                return out;
            }
            size_t v = 0;
            for (char c : val) {
                if (c < '0' || c > '9') {
                    out.result = ParseResult::Error;
                    out.status = 400;
                    return out;
                }
                const size_t digit = static_cast<size_t>(c - '0');
                // 先做溢出检查，避免超长数字回绕成小值绕过 maxBodyBytes
                if (v > maxBodyBytes / 10 ||
                    (v == maxBodyBytes / 10 && digit > maxBodyBytes % 10)) {
                    out.result = ParseResult::Error;
                    out.status = 413;
                    return out;
                }
                v = v * 10 + digit;
            }
            if (hasContentLength && v != contentLength) {
                out.result = ParseResult::Error;
                out.status = 400;
                return out;
            }
            contentLength = v;
            hasContentLength = true;
        } else if (key == "transfer-encoding") {
            if (util::toLower(val) != "identity") {
                out.result = ParseResult::Error;
                out.status = 501;  // chunked 不支持
                return out;
            }
        }
        auto it = req.headers.find(key);
        if (it == req.headers.end()) {
            req.headers[key] = val;
        } else {
            it->second += "," + val;
        }
    }

    // ---------- 状态 4：body（仅 Content-Length） ----------
    const size_t bodyStart = headerEnd + 4;
    const size_t available = len - bodyStart;
    if (available < contentLength) {
        out.result = ParseResult::Incomplete;
        return out;
    }
    req.body.assign(data + bodyStart, contentLength);
    out.result = ParseResult::Complete;
    out.consumed = bodyStart + contentLength;
    return out;
}
