#!/usr/bin/env bash
# 编译（在项目根目录执行）
set -euo pipefail
cd "$(dirname "$0")/.."

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc 2>/dev/null || echo 4)"
echo "构建完成：./build/webserver"
