CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -O3 -pthread -march=native
INCLUDES = -I./include

GREEN = \033[0;32m
RED = \033[0;31m
NC = \033[0m

# 共享对象文件
CORE_OBJS = src/node.o src/skiplist.o
SERVER_OBJS = src/resp_protocol.o src/wal.o src/ttl_manager.o

.PHONY: all clean distclean help run server test-server test-unit test-unit-extended

all: bin/main

# ==================== 编译规则 ====================

%.o: %.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

# 主程序
bin/main: $(CORE_OBJS) $(SERVER_OBJS) src/main.cpp
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) $(INCLUDES) $^ -o $@
	@echo "$(GREEN)✓ 编译完成: bin/main$(NC)"

# KV 服务器
server: $(CORE_OBJS) $(SERVER_OBJS) src/kv_server.cpp src/server_main.cpp
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) $(INCLUDES) src/kv_server.cpp src/server_main.cpp $(CORE_OBJS) $(SERVER_OBJS) -o bin/kv_server
	@echo "$(GREEN)✓ 编译完成: bin/kv_server$(NC)"

# 压力测试
bin/stress: $(CORE_OBJS) tests/stress_test.cpp
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) $(INCLUDES) tests/stress_test.cpp $(CORE_OBJS) -o $@
	@echo "$(GREEN)✓ 编译完成: bin/stress$(NC)"

bin/stress_threaded: $(CORE_OBJS) tests/stress_threaded.cpp
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) $(INCLUDES) tests/stress_threaded.cpp $(CORE_OBJS) -o $@
	@echo "$(GREEN)✓ 编译完成: bin/stress_threaded$(NC)"

# ==================== 运行目标 ====================

run: bin/main
	./bin/main

test-server: server
	@echo "$(GREEN)启动服务器（后台）...$(NC)"
	@mkdir -p store
	@./bin/kv_server --port 9737 &
	@sleep 1
	@echo "$(GREEN)测试 PING...$(NC)"
	@echo "PING" | timeout 3 nc -w1 127.0.0.1 9737 || echo "PING failed"
	@echo ""
	@echo "$(GREEN)测试 SET/GET...$(NC)"
	@printf '*3\r\n$$3\r\nSET\r\n$$3\r\nfoo\r\n$$3\r\nbar\r\n' | timeout 3 nc -w1 127.0.0.1 9737
	@echo ""
	@printf '*2\r\n$$3\r\nGET\r\n$$3\r\nfoo\r\n' | timeout 3 nc -w1 127.0.0.1 9737
	@echo ""
	@echo "$(GREEN)关闭服务器...$(NC)"
	@pkill -f "bin/kv_server --port 9737" 2>/dev/null || true
	@echo "$(GREEN)✓ 服务器测试完成$(NC)"

# ==================== 单元测试 ====================

test-unit: $(CORE_OBJS) tests/unit_tests.cpp
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) $(INCLUDES) tests/unit_tests.cpp $(CORE_OBJS) -o bin/unit_tests
	@./bin/unit_tests

test-unit-extended: $(CORE_OBJS) tests/unit_tests_extended.cpp
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) $(INCLUDES) tests/unit_tests_extended.cpp $(CORE_OBJS) -o bin/unit_tests_extended
	@./bin/unit_tests_extended

# ==================== 清理 ====================

clean:
	@rm -rf bin src/*.o tests/*.o
	@echo "$(GREEN)✓ 清理完成$(NC)"

distclean: clean
	@rm -rf store/*.txt store/dumpFile store/*.dump
	@echo "$(GREEN)✓ 深度清理完成$(NC)"

help:
	@echo "$(GREEN)可用命令:$(NC)"
	@echo "  make              - 编译演示程序"
	@echo "  make run          - 运行演示程序"
	@echo "  make server       - 编译 KV 服务器"
	@echo "  make test-server  - 编译并快速测试 KV 服务器"
	@echo "  make test-unit    - 运行单元测试"
	@echo "  make test-unit-extended - 运行扩展测试"
	@echo "  make clean        - 清理构建产物"
	@echo "  make distclean    - 深度清理（包括数据文件）"
	@echo "  make help         - 显示帮助信息"
