"""
种子数据脚本 —— 灌入丰富的中文演示数据，方便搜索验证
"""
import json, urllib.request, sys, time

BASE = "http://localhost:8080/api/exec"

def run(cmd):
    data = json.dumps({"cmd": cmd}).encode()
    req = urllib.request.Request(BASE, data=data, headers={"Content-Type": "application/json"})
    resp = urllib.request.urlopen(req)
    return json.loads(resp.read())

def do(cmd):
    r = run(cmd)
    status = "✓" if r['result'] == '"OK"' or r['result'].startswith('"') else "?"
    print(f"  {status} {cmd[:60]:60s}")

# ═══════════════════════════════════════
# 1. 项目管理
# ═══════════════════════════════════════
print("╔══ 项目管理 ══╗")
do("SET project:name 跳表KV存储引擎")
do("SET project:version 1.0.0")
do("SET project:author cqqqqq111")
do("SET project:lang C++17")
do("SET project:license MIT")
do("SET project:repo https://github.com/cqqqqq111/skiplist-cpp")
do("SET project:stars 128")
do("SET project:forks 32")

# ═══════════════════════════════════════
# 2. 系统配置
# ═══════════════════════════════════════
print("╔══ 系统配置 ══╗")
do("SET config:max_level 18")
do("SET config:probability 0.5")
do("SET config:worker_threads 8")
do("SET config:max_connections 200")
do("SET config:wal_enabled true")
do("SET config:ttl_cleanup_interval 1")
do("SET config:data_dir ./store")
do("SET config:log_level info")

# ═══════════════════════════════════════
# 3. 数据库表结构
# ═══════════════════════════════════════
print("╔══ 数据库表结构 ══╗")
do("SET schema:users id INTEGER PRIMARY KEY, name TEXT, email TEXT, created_at INTEGER")
do("SET schema:orders id INTEGER PRIMARY KEY, user_id INTEGER, product TEXT, amount REAL, status TEXT")
do("SET schema:products id INTEGER PRIMARY KEY, name TEXT, price REAL, stock INTEGER, category TEXT")
do("SET schema:sessions id TEXT PRIMARY KEY, user_id INTEGER, state TEXT, expires_at INTEGER")
do("SET schema:logs id INTEGER PRIMARY KEY, level TEXT, message TEXT, timestamp INTEGER")

# ═══════════════════════════════════════
# 4. 电商商品数据
# ═══════════════════════════════════════
print("╔══ 商品数据 ══╗")
products = [
    ("product:1001", "MacBook Pro 14寸 M4芯片 16GB 512GB 深空黑色"),
    ("product:1002", "iPhone 16 Pro Max 256GB 原色钛金属"),
    ("product:1003", "AirPods Pro 第二代 USB-C 主动降噪"),
    ("product:1004", "Apple Watch Ultra 2 钛金属表壳 海洋表带"),
    ("product:1005", "iPad Air M2芯片 11寸 256GB WiFi版"),
    ("product:1006", "ThinkPad X1 Carbon Gen12 14寸 32GB 1TB"),
    ("product:1007", "Dell U2723QE 27寸 4K IPS 专业显示器"),
    ("product:1008", "Sony WH-1000XM5 无线降噪头戴式耳机 银色"),
    ("product:1009", "罗技 MX Master 3S 无线鼠标 石墨黑"),
    ("product:1010", "HHKB Professional Hybrid Type-S 静电容键盘 白色"),
    ("product:1011", "Samsung T7 Shield 2TB 移动固态硬盘"),
    ("product:1012", "Raspberry Pi 5 8GB RAM 开发板"),
]
for k, v in products:
    do(f"SET {k} {v}")

# ═══════════════════════════════════════
# 5. 用户数据
# ═══════════════════════════════════════
print("╔══ 用户数据 ══╗")
users = [
    ("user:1:name", "张三"),
    ("user:1:email", "zhangsan@example.com"),
    ("user:1:role", "管理员"),
    ("user:1:department", "技术部"),
    ("user:1:skills", "C++,Python,Redis,Linux,Docker"),
    ("user:2:name", "Alice Wang"),
    ("user:2:email", "alice@example.com"),
    ("user:2:role", "开发者"),
    ("user:2:department", "后端组"),
    ("user:2:skills", "Java,Spring,MySQL,Kubernetes"),
    ("user:3:name", "Bob Chen"),
    ("user:3:email", "bob@example.com"),
    ("user:3:role", "测试工程师"),
    ("user:3:department", "质量保障部"),
    ("user:3:skills", "Selenium,JMeter,Python,Pytest"),
    ("user:4:name", "李四"),
    ("user:4:email", "lisi@example.com"),
    ("user:4:role", "架构师"),
    ("user:4:department", "技术部"),
    ("user:4:skills", "Go,Rust,分布式系统,微服务,消息队列"),
    ("user:5:name", "王五"),
    ("user:5:email", "wangwu@example.com"),
    ("user:5:role", "前端开发"),
    ("user:5:department", "前端组"),
    ("user:5:skills", "React,TypeScript,Vue,Next.js,TailwindCSS"),
]
for k, v in users:
    do(f"SET {k} {v}")

# ═══════════════════════════════════════
# 6. AI Agent 会话
# ═══════════════════════════════════════
print("╔══ AI Agent 会话 ══╗")
do('NS_SET sessions chat-001 {"用户":"张三","意图":"搜索跳表性能优化","步骤":3,"状态":"进行中","上下文":"C++并发编程","模型":"claude-opus-4-8"}')
do('NS_SET sessions chat-002 {"用户":"Alice","意图":"代码审查wal.cpp","步骤":5,"发现":["内存泄漏","锁竞争"],"状态":"已完成"}')
do('NS_SET sessions chat-003 {"用户":"Bob","意图":"调试segfault","步骤":1,"错误":"node.h:30 空指针","状态":"失败"}')
do('NS_SET sessions chat-004 {"用户":"李四","意图":"设计分布式KV方案","步骤":7,"方案":"Raft+Paxos混合","状态":"设计阶段"}')
do('NS_SET sessions chat-005 {"用户":"王五","意图":"前端Dashboard开发","步骤":12,"技术栈":"HTML+CSS+原生JS+WebSocket","状态":"开发中"}')

# ═══════════════════════════════════════
# 7. 用户记忆与知识库
# ═══════════════════════════════════════
print("╔══ 用户记忆 ══╗")
do('NS_SET memories user:zhangsan:pref {"偏好":"深色模式","语言":"中文","时区":"Asia/Shanghai","编辑器":"VS Code"}')
do('NS_SET memories user:zhangsan:skill {"擅长":["C++模板元编程","跳表算法","Redis协议"],"经验年数":5}')
do('NS_SET memories user:alice:pref {"偏好":"浅色模式","语言":"英文","快捷键":"Vim","代码风格":"Google C++ Style"}')
do('NS_SET memories user:alice:project {"当前项目":"商品推荐引擎","使用技术":["推荐算法","Elasticsearch","Spark"]}')
do('NS_SET memories user:bob:pref {"偏好":"高对比度","语言":"中文","测试框架":"Pytest","CI/CD":"GitHub Actions"}')
do('NS_SET memories user:lisi:pref {"偏好":"暗色模式","语言":"中文","架构风格":"微服务+事件驱动","消息系统":"Kafka"}')
do('NS_SET memories user:wangwu:pref {"偏好":"浅色模式","语言":"中文","框架":"React 18+Next.js","组件库":"Ant Design"}')

# ═══════════════════════════════════════
# 8. 文档 / 知识库
# ═══════════════════════════════════════
print("╔══ 知识库文档 ══╗")
do('SET doc:architecture "系统采用C++17实现跳表索引，通过Redis RESP协议对外暴露TCP服务，支持多租户命名空间隔离"')
do('SET doc:getting_started "克隆仓库→make server→./bin/kv_server --port 9736→打开Dashboard"')
do('SET doc:performance "单线程插入75万ops/s，查询1000万ops/s，4线程并发线性扩展，读写分离shared_mutex"')
do('SET doc:wal_design "WAL采用Tab分隔文本格式，每条写操作先fsync再更新内存，崩溃后自动重放恢复"')
do('SET doc:ttl_design "惰性过期+后台线程主动扫描双重保障，EXPIRE/PERSIST/TTL命令兼容Redis"')
do('SET doc:api_reference "支持PING/SET/GET/DEL/EXISTS/KEYS/SCAN/DBSIZE/EXPIRE/PERSIST/TTL/FLUSHDB/INFO/QUIT"')

# ═══════════════════════════════════════
# 9. 运行统计
# ═══════════════════════════════════════
print("╔══ 运行统计 ══╗")
do("SET stats:total_requests 1047293")
do("SET stats:write_requests 523646")
do("SET stats:read_requests 523647")
do("SET stats:error_count 23")
do("SET stats:avg_latency_us 4700")
do("SET stats:p99_latency_us 15800")
do("SET stats:peak_qps 11428571")
do("SET stats:uptime_days 7")
do("SET stats:wal_bytes_written 268435456")
do("SET stats:expired_keys_cleaned 8472")

# ═══════════════════════════════════════
# 10. 工具运行状态
# ═══════════════════════════════════════
print("╔══ 工具状态 ══╗")
do('NS_SET tool_state web_search {"最后调用":1717200000,"状态":"空闲","剩余配额":95,"今日调用":42,"平均延迟ms":230}')
do('NS_SET tool_state code_executor {"状态":"运行中","沙箱类型":"Docker","活跃会话":3,"最大并发":10,"今日执行":156}')
do('NS_SET tool_state file_reader {"状态":"空闲","打开文件":["wal.cpp","kv_server.cpp","ttl_manager.cpp"],"当前路径":"/app/src","权限":"读写"}')
do('NS_SET tool_state llm_client {"状态":"运行中","模型":"claude-opus-4-8","今日Token":128500,"剩余额度":850000,"温度":0.7}')

# ═══════════════════════════════════════
# 11. 带 TTL 的临时数据
# ═══════════════════════════════════════
print("╔══ 临时数据 ══╗")
do("SET temp:distributed_lock:task_queue locked EX 120")
do("SET temp:cache:hot_search \"[\"跳表优化\",\"Redis协议\",\"C++线程池\",\"WAL设计\"]\" EX 300")
do("SET temp:cache:user_sessions 1042 EX 60")
do("SET temp:rate_limit:api_calls 8472 EX 60")
do("SET temp:rate_limit:search_calls 342 EX 60")
do("SET temp:feature_flag:new_dashboard true EX 86400")

# ═══════════════════════════════════════
# 验证
# ═══════════════════════════════════════
print("\n╔══ 验证 ══╗")
print(f"  总键数:      {run('DBSIZE')['result']}")
print(f"  命名空间:    {run('NS_LIST')['result']}")
print(f"  商品数量:    {len(products)}")
print(f"  用户数量:    5")
print(f"  会话数量:    {len(run('NS_KEYS sessions')['result'].split(','))}")
print(f"  记忆数量:    {len(run('NS_KEYS memories')['result'].split(','))}")
print(f"  文档数量:    6")

print("\n═══════════════════════════════════════")
print("  搜索测试建议:")
print("    跳表 | C++ | Docker | Redis | Alice")
print("    张三 | 架构 | 性能 | WAL | TTL")
print("═══════════════════════════════════════")
print("  Dashboard: http://localhost:8080")
print("═══════════════════════════════════════")
