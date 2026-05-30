#!/bin/bash

echo "====================================="
echo "KV存储引擎 - 压力测试"
echo "====================================="

# 创建必要的目录
mkdir -p bin store

# 编译并运行测试
make clean
make test

echo ""
echo "测试完成！"