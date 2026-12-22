#include "Config.h"
#include "HttpMessage.h"
#include "HttpParser.h"
#include "Logger.h"
#include "ThreadPool.h"
#include "TimerManager.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond)                                                                \
    do {                                                                           \
        if (cond) {                                                                \
            ++g_pass;                                                              \
        } else {                                                                   \
            ++g_fail;                                                              \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
        }                                                                          \
    } while (0)

static void testHttpParser() {
    // 1. 完整 GET 请求、query 解码、Cookie 解析、keep-alive
    {
        std::string raw =
            "GET /hello?name=%E5%BC%A0%E4%B8%89&x=1 HTTP/1.1\r\n"
            "Host: localhost\r\n"
            "Cookie: a=1; sessionId=abc123\r\n"
            "Connection: keep-alive\r\n\r\n";
        HttpRequest req;
        ParseOutcome out = HttpParser::parse(raw.data(), raw.size(), req);
        CHECK(out.result == ParseResult::Complete);
        CHECK(out.consumed == raw.size());
        CHECK(req.method == "GET");
        CHECK(req.path == "/hello");
        CHECK(req.query == "name=%E5%BC%A0%E4%B8%89&x=1");
        CHECK(req.getQueryParam("name") == "\xE5\xBC\xA0\xE4\xB8\x89");
        CHECK(req.getQueryParam("x") == "1");
        CHECK(req.getCookie("sessionId") == "abc123");
        CHECK(req.getCookie("a") == "1");
        CHECK(req.isKeepAlive());
        CHECK(req.getHeader("host") == "localhost");
    }

    // 2. 半包：先到请求头 + 部分 body，再到剩余 body
    {
        std::string body = "username=alice&password=secret123";
        std::string raw = "POST /api/login HTTP/1.1\r\n"
                          "Host: localhost\r\n"
                          "Content-Length: " +
                          std::to_string(body.size()) +
                          "\r\n"
                          "Content-Type: application/x-www-form-urlencoded\r\n\r\n" +
                          body;
        size_t headerEnd = raw.find("\r\n\r\n") + 4;
        HttpRequest req;
        ParseOutcome out1 = HttpParser::parse(raw.data(), headerEnd + 4, req);
        CHECK(out1.result == ParseResult::Incomplete);

        ParseOutcome out2 = HttpParser::parse(raw.data(), raw.size(), req);
        CHECK(out2.result == ParseResult::Complete);
        CHECK(out2.consumed == raw.size());
        CHECK(req.method == "POST");
        CHECK(req.body == body);
        CHECK(req.getFormParam("username") == "alice");
        CHECK(req.getFormParam("password") == "secret123");
    }

    // 3. 流水线：一次 buffer 里有两个请求，按 consumed 连续消费
    {
        std::string r1 = "GET /a HTTP/1.1\r\nHost: x\r\n\r\n";
        std::string r2 = "GET /b HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n";
        std::string raw = r1 + r2;
        HttpRequest req1, req2;
        ParseOutcome o1 = HttpParser::parse(raw.data(), raw.size(), req1);
        CHECK(o1.result == ParseResult::Complete);
        CHECK(o1.consumed == r1.size());
        CHECK(req1.path == "/a");
        CHECK(req1.isKeepAlive());
        ParseOutcome o2 = HttpParser::parse(raw.data() + o1.consumed, raw.size() - o1.consumed, req2);
        CHECK(o2.result == ParseResult::Complete);
        CHECK(o2.consumed == r2.size());
        CHECK(req2.path == "/b");
        CHECK(!req2.isKeepAlive());
    }

    // 4. 错误请求：畸形请求行 / 超大头部 / 超大 body / chunked / 非法 Content-Length
    {
        HttpRequest req;
        std::string bad = "GET /\r\n\r\n";
        ParseOutcome o = HttpParser::parse(bad.data(), bad.size(), req);
        CHECK(o.result == ParseResult::Error && o.status == 400);

        std::string huge = "GET / HTTP/1.1\r\nX-Pad: " + std::string(9000, 'a') + "\r\n\r\n";
        o = HttpParser::parse(huge.data(), huge.size(), req, 8192, 1024);
        CHECK(o.result == ParseResult::Error && o.status == 431);

        std::string bigBody = "POST / HTTP/1.1\r\nContent-Length: 999999999\r\n\r\n";
        o = HttpParser::parse(bigBody.data(), bigBody.size(), req, 8192, 1024);
        CHECK(o.result == ParseResult::Error && o.status == 413);

        std::string chunked =
            "POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n";
        o = HttpParser::parse(chunked.data(), chunked.size(), req);
        CHECK(o.result == ParseResult::Error && o.status == 501);

        std::string neg = "POST / HTTP/1.1\r\nContent-Length: -1\r\n\r\n";
        o = HttpParser::parse(neg.data(), neg.size(), req);
        CHECK(o.result == ParseResult::Error && o.status == 400);

        std::string dup =
            "POST / HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\nab";
        o = HttpParser::parse(dup.data(), dup.size(), req);
        CHECK(o.result == ParseResult::Error && o.status == 400);
    }

    // 5. 头部未收完 -> Incomplete
    {
        std::string part = "GET / HTTP/1.1\r\nHost: loc";
        HttpRequest req;
        ParseOutcome o = HttpParser::parse(part.data(), part.size(), req);
        CHECK(o.result == ParseResult::Incomplete);
    }
}

static void testHttpMessage() {
    HttpRequest req;
    req.method = "GET";
    req.path = "/";
    req.version = "HTTP/1.1";
    req.headers["cookie"] = "theme=dark; sessionId=xyz; lang=zh";
    CHECK(req.getCookie("sessionId") == "xyz");
    CHECK(req.getCookie("theme") == "dark");
    CHECK(req.getCookie("missing").empty());
    CHECK(req.isKeepAlive());

    req.version = "HTTP/1.0";
    CHECK(!req.isKeepAlive());
    req.headers["connection"] = "Keep-Alive";
    CHECK(req.isKeepAlive());

    HttpResponse r = HttpResponse::json(200, "{\"ok\":true}");
    r.setHeader("Set-Cookie", "sessionId=abc; HttpOnly");
    r.setHeader("X-Request-Id", "req-1");
    std::string wire = r.serialize(true);
    CHECK(wire.find("HTTP/1.1 200 OK\r\n") == 0);
    CHECK(wire.find("Content-Type: application/json; charset=utf-8\r\n") != std::string::npos);
    CHECK(wire.find("Content-Length: 11\r\n") != std::string::npos);
    CHECK(wire.find("Connection: keep-alive\r\n") != std::string::npos);
    CHECK(wire.find("Set-Cookie: sessionId=abc; HttpOnly\r\n") != std::string::npos);
    CHECK(wire.find("X-Request-Id: req-1\r\n") != std::string::npos);
    CHECK(wire.find("\r\n\r\n{\"ok\":true}") != std::string::npos);

    std::string closed = r.serialize(false);
    CHECK(closed.find("Connection: close\r\n") != std::string::npos);
}

static void testConfig() {
    const std::string path = "unit_test_config.ini";
    {
        std::ofstream out(path, std::ios::binary);
        out << "# comment\r\n"
               "; another comment\r\n"
               "[server]\r\n"
               "port = 9090\r\n"
               "name = hello world\r\n"
               "badInt = abc\r\n"
               "empty =\r\n";
    }
    Config cfg;
    std::string err;
    CHECK(cfg.load(path, err));
    CHECK(cfg.getInt("server.port", 0) == 9090);
    CHECK(cfg.getInt("server.badInt", 123) == 123);
    CHECK(cfg.getInt("server.missing", 7) == 7);
    CHECK(cfg.getString("server.name", "") == "hello world");
    CHECK(cfg.getString("server.empty", "fallback") == "fallback");
    CHECK(!cfg.load("no_such_file.ini", err));
    std::remove(path.c_str());
}

static void testThreadPool() {
    // 容量 1 的队列：worker 被占用时，第二个任务能入队，第三个应被拒绝
    {
        std::mutex m;
        std::condition_variable cv;
        bool started = false;
        bool release = false;
        std::atomic<int> done{0};

        ThreadPool pool(1, 1);
        bool ok1 = pool.submit([&]() {
            {
                std::lock_guard<std::mutex> lock(m);
                started = true;
            }
            cv.notify_all();
            std::unique_lock<std::mutex> lock(m);
            cv.wait(lock, [&]() { return release; });
        });
        CHECK(ok1);
        {
            std::unique_lock<std::mutex> lock(m);
            cv.wait(lock, [&]() { return started; });
        }
        bool ok2 = pool.submit([&]() { ++done; });
        CHECK(ok2);
        CHECK(pool.queueSize() == 1);
        bool ok3 = pool.submit([&]() { ++done; });
        CHECK(!ok3);
        {
            std::lock_guard<std::mutex> lock(m);
            release = true;
        }
        cv.notify_all();
        pool.stop();
        // stop 会等队列里的任务也执行完
        CHECK(done.load() == 1);
        CHECK(!pool.submit([&]() { ++done; }));
    }

    // 大批量任务全部执行
    {
        ThreadPool pool(4, 1024);
        std::atomic<int> total{0};
        for (int i = 0; i < 300; ++i) {
            bool ok = pool.submit([&]() { ++total; });
            CHECK(ok);
        }
        pool.stop();
        CHECK(total.load() == 300);
    }
}

static void testTimerManager() {
    std::mutex m;
    std::condition_variable cv;
    std::vector<uint64_t> fired;

    TimerManager timer(
        [&](uint64_t id) {
            {
                std::lock_guard<std::mutex> lock(m);
                fired.push_back(id);
            }
            cv.notify_all();
        },
        100);
    timer.start();

    timer.addOrRefresh(10, 1);
    timer.addOrRefresh(20, 1);
    timer.cancel(20);

    // 在 10 号第一次到期前刷新它：旧堆项应被惰性删除跳过
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    timer.addOrRefresh(10, 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    {
        std::lock_guard<std::mutex> lock(m);
        CHECK(fired.empty());
    }

    {
        std::unique_lock<std::mutex> lock(m);
        bool got = cv.wait_for(lock, std::chrono::milliseconds(2500),
                               [&]() { return !fired.empty(); });
        CHECK(got);
        if (!fired.empty()) CHECK(fired[0] == 10);
    }
    // 给 20 号（已取消）留出原到期时间，确认它不会触发
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    {
        std::lock_guard<std::mutex> lock(m);
        for (uint64_t id : fired) CHECK(id != 20);
        CHECK(fired.size() == 1);
    }
    timer.stop();

    // stop 后不应再回调
    size_t countBefore = 0;
    {
        std::lock_guard<std::mutex> lock(m);
        countBefore = fired.size();
    }
    timer.addOrRefresh(30, 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    {
        std::lock_guard<std::mutex> lock(m);
        CHECK(fired.size() == countBefore);
    }
}

int main() {
    Logger::setLevel(Logger::ERROR);
    testHttpParser();
    testHttpMessage();
    testConfig();
    testThreadPool();
    testTimerManager();

    std::printf("passed=%d failed=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
