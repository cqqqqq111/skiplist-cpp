"""
并发负载生成器 —— 模拟多客户端同时访问，驱动 Dashboard 实时数据

用法:
  python3 web/load_generator.py                # 默认: 20 客户端, 持续 60 秒
  python3 web/load_generator.py 50 120          # 50 客户端, 持续 120 秒
  python3 web/load_generator.py 10 0            # 10 客户端, 持续运行 (Ctrl-C 停止)
"""

import sys, os, time, random, threading, argparse
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "python"))
from skv_client import SkipListClient

# 模拟数据池
NAMES = ["张三", "李四", "王五", "赵六", "Alice", "Bob", "Charlie", "Diana",
         "用户A", "用户B", "用户C", "用户D", "player_1", "player_2", "player_3"]
ACTIONS = ["登录", "搜索", "下单", "支付", "评论", "收藏", "分享", "导出", "删除", "更新"]
STATUS = ["进行中", "已完成", "失败", "等待中", "已取消"]
PRODUCTS = ["笔记本", "手机", "耳机", "键盘", "显示器", "鼠标", "音箱", "平板"]

class LoadClient:
    """单个模拟客户端"""
    def __init__(self, client_id, port=9736):
        self.id = client_id
        self.port = port
        self.client = SkipListClient(port=port)
        self.ops = 0
        self.errors = 0
        self.running = True

    def connect(self):
        self.client.connect()

    def run(self):
        """持续发送随机命令"""
        ns = f"user_{self.id % 8}"  # 分散到不同 namespace
        while self.running:
            try:
                op = random.random()
                if op < 0.45:
                    # SET
                    key = f"item_{random.randint(0, 999)}"
                    val = f"{random.choice(NAMES)}_{random.choice(ACTIONS)}_{int(time.time())}"
                    self.client.set(key, val)
                    self.ops += 1
                elif op < 0.65:
                    # GET
                    key = f"item_{random.randint(0, 999)}"
                    self.client.get(key)
                    self.ops += 1
                elif op < 0.75:
                    # NS_SET
                    key = f"{random.choice(['session','state','pref','log'])}_{random.randint(0, 99)}"
                    val = f"{{\"用户\":\"{random.choice(NAMES)}\",\"操作\":\"{random.choice(ACTIONS)}\",\"状态\":\"{random.choice(STATUS)}\"}}"
                    self.client.ns_set(ns, key, val)
                    self.ops += 1
                elif op < 0.85:
                    # NS_GET
                    key = f"session_{random.randint(0, 99)}"
                    self.client.ns_get(ns, key)
                    self.ops += 1
                elif op < 0.92:
                    # DEL (occasional cleanup)
                    key = f"item_{random.randint(900, 999)}"
                    try:
                        self.client.delete(key)
                    except:
                        pass
                    self.ops += 1
                else:
                    # INFO
                    self.client.info()
                    self.ops += 1

                # 短暂停顿模拟真实间隔
                time.sleep(random.uniform(0.001, 0.05))
            except Exception as e:
                self.errors += 1
                time.sleep(0.5)
                try:
                    self.client.close()
                    self.client.connect()
                except:
                    pass

    def stop(self):
        self.running = False

def main():
    parser = argparse.ArgumentParser(description="SkipList KV 并发负载生成器")
    parser.add_argument("clients", nargs="?", type=int, default=20, help="模拟客户端数量 (默认 20)")
    parser.add_argument("duration", nargs="?", type=int, default=60, help="运行时长秒数, 0=持续运行 (默认 60)")
    parser.add_argument("--port", type=int, default=9736, help="KVServer 端口 (默认 9736)")
    args = parser.parse_args()

    NUM_CLIENTS = args.clients
    DURATION = args.duration
    PORT = args.port

    print(f"""
╔══════════════════════════════════════════╗
║   🚀 跳表 KV 负载生成器                  ║
╠══════════════════════════════════════════╣
║   客户端数量: {NUM_CLIENTS:<3}                        ║
║   运行时长:   {DURATION if DURATION>0 else '持续运行':<20} ║
║   目标端口:   {PORT:<5}                      ║
║   Dashboard:  http://localhost:8080      ║
╚══════════════════════════════════════════╝
""")

    # 创建客户端线程
    clients = [LoadClient(i, PORT) for i in range(NUM_CLIENTS)]
    threads = []

    print(f"[初始化] 连接 {NUM_CLIENTS} 个客户端...")
    for c in clients:
        try:
            c.connect()
        except Exception as e:
            print(f"[警告] 客户端 {c.id} 连接失败: {e}")

    print(f"[启动] 开始生成负载...")
    start_time = time.time()

    for c in clients:
        t = threading.Thread(target=c.run, daemon=True)
        t.start()
        threads.append(t)

    try:
        last_report = start_time
        while True:
            elapsed = time.time() - start_time
            if DURATION > 0 and elapsed >= DURATION:
                break

            time.sleep(2)

            # 统计
            total_ops = sum(c.ops for c in clients)
            total_errors = sum(c.errors for c in clients)
            elapsed_since = time.time() - last_report
            qps = total_ops / max(elapsed, 1) if elapsed > 0 else 0

            # 尝试获取服务器 stats
            try:
                info_client = SkipListClient(port=PORT)
                info_client.connect()
                info = info_client.info()
                info_client.close()
            except:
                info = {}

            print(f"  [{elapsed:5.0f}s]  "
                  f"总操作: {total_ops:>8} | "
                  f"QPS: {qps:>8.0f} | "
                  f"错误: {total_errors:>4} | "
                  f"键数: {info.get('total_size','?'):>5} | "
                  f"活跃连接: {info.get('active_connections','?'):>3} | "
                  f"活跃任务: {info.get('pool_active','?'):>2}")

            last_report = time.time()

    except KeyboardInterrupt:
        print("\n[中断] 正在停止所有客户端...")

    # 停止所有客户端
    for c in clients:
        c.stop()
    for t in threads:
        t.join(timeout=2)

    elapsed = time.time() - start_time
    total_ops = sum(c.ops for c in clients)
    total_errors = sum(c.errors for c in clients)

    print(f"""
╔══════════════════════════════════════════╗
║   📊 负载测试结果                        ║
╠══════════════════════════════════════════╣
║   运行时长:     {elapsed:>6.1f} 秒                ║
║   总操作数:     {total_ops:>8}                   ║
║   平均 QPS:     {total_ops/elapsed:>8.0f}                   ║
║   错误数:       {total_errors:>8}                   ║
║   成功率:       {(1-total_errors/max(1,total_ops))*100:>7.2f}%               ║
╚══════════════════════════════════════════╝
""")

    # 清理
    for c in clients:
        try: c.client.close()
        except: pass

if __name__ == "__main__":
    main()
