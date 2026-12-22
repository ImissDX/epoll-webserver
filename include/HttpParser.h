#pragma once
#include "HttpMessage.h"
#include <cstddef>

enum class ParseResult { Incomplete, Complete, Error };

struct ParseOutcome {
    ParseResult result = ParseResult::Incomplete;
    size_t consumed = 0;  // Complete 时表示本次消费掉的字节数
    int status = 0;       // Error 时建议返回的 HTTP 状态码
};

// HTTP/1.1 请求解析器，支持半包（Incomplete）和流水线/粘包（consumed）。
// 只支持 Content-Length，不支持 Transfer-Encoding: chunked。
class HttpParser {
public:
    static ParseOutcome parse(const char* data, size_t len, HttpRequest& req,
                              size_t maxHeaderBytes = 8192,
                              size_t maxBodyBytes = 1024 * 1024);
};
