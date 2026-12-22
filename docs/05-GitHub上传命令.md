# GitHub 上传与更新命令

仓库地址：<https://github.com/ImissDX/epoll-webserver>

> 不要把 GitHub 登录密码写进命令、脚本或仓库。GitHub 已经不再支持用账户密码做 HTTPS 推送，HTTPS 推送时“密码”一栏要填 Personal Access Token（PAT）；或者改用 SSH Key。

---

## 一、第一次上传现有项目

在项目根目录执行（Linux 和 Windows Git Bash 命令相同）：

```bash
cd /home/imiss/high-concurrency-web-server

git init -b main
git config user.name "ImissDX"
git config user.email "你的GitHub邮箱"

git add -A
git status --short
git commit -m "Initial commit: epoll HTTP web server"

git branch -M main
git remote add origin https://github.com/ImissDX/epoll-webserver.git
git push -u origin main
```

如果之前已经执行过 `git remote add origin`，再执行会提示 `remote origin already exists`，改用：

```bash
git remote set-url origin https://github.com/ImissDX/epoll-webserver.git
```

如果本地仓库已经有提交，但 GitHub 上也有初始提交，首次推送前先同步：

```bash
git pull --rebase origin main
git push -u origin main
```

---

## 二、生成 Personal Access Token（PAT）

1. 打开 GitHub，登录 `ImissDX`。
2. 右上角头像 → **Settings** → 左侧最下方 **Developer settings**。
3. **Personal access tokens** → **Tokens (classic)** → **Generate new token (classic)**。
4. Note 填写：`epoll upload`，Expiration 选择 `7 days`。
5. 勾选权限：`repo`（如果是 fine-grained token，选择 `epoll-webserver` 仓库，并给 `Contents` 读/写权限）。
6. 点击 **Generate token**，立刻复制生成的 token（只显示一次）。

执行 `git push` 时，终端会提示：

```text
Username for 'https://github.com': ImissDX
Password for 'https://ImissDX@github.com':
```

这里：

```text
Username：ImissDX
Password：粘贴刚生成的 Token（不是 GitHub 登录密码）
```

### 不想每次输入 Token

临时保存凭据到本机：

```bash
git config --global credential.helper store
git push -u origin main
```

输入一次用户名和 Token 后，会保存到本机用户目录的凭据文件中。**不要提交这个文件，也不要在公共电脑上这样做。**

删除保存的凭据：

```bash
git config --global --unset credential.helper
```

> 本机 Git Bash 若没有 `credential.helper store`，直接在推送提示里输入 Token 即可。

---

## 三、使用 SSH Key（可选，长期使用更方便）

### 1. 本机生成 SSH Key

```bash
ssh-keygen -t ed25519 -C "你的GitHub邮箱"
```

一路回车即可（不想设置口令就直接回车）。

### 2. 查看并复制公钥

```bash
cat ~/.ssh/id_ed25519.pub
```

复制输出的整行。

### 3. 添加到 GitHub

GitHub → **Settings** → **SSH and GPG keys** → **New SSH key**：

- Title：`my-linux`
- Key type：`Authentication Key`
- Key：粘贴刚才的公钥

> 只需要粘贴 `.pub` 结尾的**公钥**，绝对不要上传 `id_ed25519` 私钥。

### 4. 测试连接

```bash
ssh -T git@github.com
```

第一次会询问是否信任主机指纹，输入：

```text
yes
```

看到 `Hi ImissDX! You've successfully authenticated` 即成功。

### 5. 把远程地址换成 SSH

```bash
git remote set-url origin git@github.com:ImissDX/epoll-webserver.git
git push -u origin main
```

---

## 四、日常修改后更新 GitHub

每次修改代码后：

```bash
cd /home/imiss/high-concurrency-web-server

git status
git diff
```

确认无误后：

```bash
git add -A
git commit -m "描述本次修改，例如：完善 HTTP 解析和文档"
git push
```

推荐先拉取远程改动，避免冲突：

```bash
git pull --rebase origin main
git push
```

查看历史：

```bash
git log --oneline --decorate -10
git remote -v
git branch -vv
```

---

## 五、从 GitHub 克隆到新的 Linux 机器

```bash
git clone https://github.com/ImissDX/epoll-webserver.git
cd epoll-webserver

sudo bash scripts/setup_ubuntu.sh
sudo mysql < sql/init.sql
bash scripts/build.sh
./build/webserver config.ini
```

浏览器或 curl 验证：

```bash
curl http://127.0.0.1:8080/api/health
curl -I http://127.0.0.1:8080/
```

后台启动：

```bash
nohup ./build/webserver config.ini > server.log 2>&1 &
echo $! > server.pid
```

停止：

```bash
kill "$(cat server.pid)"
```

---

## 六、Linux 快速启动命令（本地开发）

前提：已经执行过 `sudo bash scripts/setup_ubuntu.sh` 和 `sudo mysql < sql/init.sql`。

```bash
cd /home/imiss/high-concurrency-web-server

# 1. 确认 MySQL、Redis 正在运行
sudo systemctl start mysql
sudo systemctl start redis-server

# 2. 编译
bash scripts/build.sh

# 3. 运行单元测试
./build/unit_tests

# 4. 前台启动
./build/webserver config.ini
```

后台启动：

```bash
cd /home/imiss/high-concurrency-web-server
nohup ./build/webserver config.ini > server.log 2>&1 &
echo $! > server.pid
```

接口回归测试：

```bash
bash scripts/test_api.sh
```

压测：

```bash
bash scripts/wrk_bench.sh
```

---

## 七、常见问题

### 1. `remote origin already exists`

```bash
git remote set-url origin https://github.com/ImissDX/epoll-webserver.git
```

### 2. `Authentication failed`

原因通常是：在 Password 输入框填了 GitHub 登录密码，而不是 Token。

解决：

- 重新生成 PAT，推送时 Password 填 PAT
- 或改用 SSH Key
- 或检查系统时间是否准确

### 3. `Updates were rejected because the remote contains work`

说明 GitHub 上有你本地没有的提交：

```bash
git pull --rebase origin main
```

有冲突就解决冲突后：

```bash
git add -A
git rebase --continue
git push
```

如果确定要以本地覆盖远程（谨慎）：

```bash
git push --force-with-lease origin main
```

### 4. `Permission denied (publickey)`

说明 SSH 公钥没有添加到 GitHub，或者用错了私钥：

```bash
ssh -T git@github.com
```

重新检查 GitHub 的 **SSH and GPG keys**。

### 5. 不要把生成的 key 文件提交进仓库

`.gitignore` 至少应该包含：

```text
build/
*.exe
*.o
server.log
server.pid
config.local.ini
```

> 仓库里 `config.ini` 的 `webapp_pass` 只是本地开发示例密码。不要把真实 MySQL root 密码、sudo 密码、GitHub 密码或 Token 写进仓库。
