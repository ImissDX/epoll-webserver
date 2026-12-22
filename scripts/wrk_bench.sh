#!/usr/bin/env bash
# 压测脚本：4 线程、1000 并发连接、30 秒 keep-alive
# 注意：1000 并发连接需要调高文件描述符上限：ulimit -n 65535
set -euo pipefail

BASE="${1:-http://127.0.0.1:8080}"
URL="$BASE/static/app.js"

if ! command -v wrk >/dev/null 2>&1; then
  echo "未找到 wrk，请先安装：sudo apt install -y wrk"
  exit 1
fi

ulimit -n 65535 2>/dev/null || echo "警告：ulimit -n 设置失败，当前 $(ulimit -n)，1000 连接可能报 too many open files"

echo "压测目标：$URL"
echo "参数：-t4 -c1000 -d30s --latency"
wrk -t4 -c1000 -d30s --latency "$URL"

echo
echo "提示：把这里测到的真实 QPS/P99 填进简历，并记录CPU、内存和机器配置；"
echo "      不要直接照抄任何示例数字。"
