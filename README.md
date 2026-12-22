# epoll-webserver

用 C++17 在 Linux 下写的一个 HTTP 服务器。网络部分用 epoll 边缘触发和非阻塞 IO，请求交给固定线程池处理；数据库用 MySQL，登录会话和个人资料缓存放在 Redis。前端是一个简单的登录/注册页面。

主要是想自己动手把网络编程、多线程和连接池这几个东西串起来，所以没有用现成的网络库。

## 功能

- 静态资源访问
- 用户注册、登录、登出
- 个人资料查询（Session 存在 Redis，资料缓存 60 秒）
- HTTP/1.1 keep-alive，简单的请求解析状态机，支持处理粘包/半包
- 连接超时管理（最小堆定时器）
- MySQL 连接池
- 一个简单的登录/注册前端页面

## 开发环境

- Ubuntu 22.04 / 24.04（WSL2 也可以）
- g++ 13、CMake 3.22+
- MySQL 5.7 / 8.0
- Redis 5+
- libmysqlclient-dev

## 目录结构

```text
epoll-webserver/
├── CMakeLists.txt
├── config.ini
├── include/        # 头文件
├── src/            # 源文件
├── sql/init.sql    # 建库、建表、创建数据库账号
├── webroot/        # 前端页面和静态资源
├── scripts/        # 安装依赖、编译、接口测试、压测脚本
└── tests/          # 单元测试
```

## 编译运行

在项目根目录执行：

```bash
sudo apt update
sudo apt install -y build-essential cmake libmysqlclient-dev mysql-server redis-server
sudo systemctl enable --now mysql redis-server

sudo mysql < sql/init.sql
bash scripts/build.sh
./build/webserver config.ini
```

也可以用 `sudo bash scripts/setup_ubuntu.sh` 一次安装依赖（脚本里包含 wrk 的安装）。

程序需要在项目根目录启动，因为 `config.ini` 里的 `webroot=./webroot` 是相对路径。启动后浏览器打开 `http://127.0.0.1:8080/`。

`sql/init.sql` 会创建数据库 `webapp` 和账号 `webapp`，演示密码是 `webapp_pass`。自己部署时记得改掉。

## 测试

接口测试：

```bash
bash scripts/test_api.sh
```

单元测试：

```bash
./build/unit_tests
```

## 接口

| 方法 | 路径 | 说明 |
| --- | --- | --- |
| GET | `/api/health` | 健康检查，返回 `{"code":0,"data":{"status":"ok"}}` |
| POST | `/api/register` | 表单字段 `username`、`password` |
| POST | `/api/login` | 表单字段 `username`、`password`，成功后设置 Cookie |
| POST | `/api/logout` | 删除 Session 并清除 Cookie |
| GET | `/api/profile` | 需要登录，返回用户名和注册时间 |
| GET | `/`、`/static/*` | 静态资源 |

## 压测

在 VMware 里的 Ubuntu 26.04 虚拟机上压测静态文件（2 vCPU、15 GB 内存）：

```bash
wrk -t4 -c1000 -d30s --latency http://127.0.0.1:8080/static/app.js
```

结果：

```text
Requests/sec:  38315.93
P99 latency:   50.14ms
```

这是 wrk 和服务器在同一台虚拟机里的 loopback 测试，只能大概参考一下。

## 已知问题

- 只实现了 HTTP/1.1 的 `Content-Length` 请求体，没有处理 `Transfer-Encoding: chunked`
- 没有做 HTTPS，Cookie 也没有加 `Secure`
- 密码直接用 MySQL 的 `SHA2(password, 256)` 存，没有加盐，后面应该换成 bcrypt/argon2
- Redis 客户端只有一条连接，用互斥锁串行访问，并发高的时候可能会卡在这里
- 静态文件是读到内存后再发送的，没有用 `sendfile`
- 定时器刷新连接时会往堆里插新节点，靠惰性删除清理，长连接多的时候堆会变大

## 配置

端口、线程数、连接池大小、Redis 地址等都在 `config.ini` 里，按需修改即可。
