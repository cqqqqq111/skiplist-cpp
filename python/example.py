"""
SkipList KV Server 完整演示
运行前确保服务器已启动: ./bin/kv_server --port 9736
"""

import sys
import os

sys.path.insert(0, os.path.dirname(__file__))
from skv_client import SkipListClient, AgentMemory


def demo_basic_kv():
    """演示基本 KV 操作（兼容 redis-py）"""
    print("=" * 50)
    print("  Basic KV Operations")
    print("=" * 50)

    client = SkipListClient()
    client.connect()

    # PING
    print(f"PING: {client.ping()}")

    # SET / GET
    client.set("hello", "world")
    print(f"GET hello: {client.get('hello')}")

    # EXISTS
    print(f"EXISTS hello: {client.exists('hello')}")
    print(f"EXISTS nope:  {client.exists('nope')}")

    # SET 多 key
    for i in range(5):
        client.set(f"key_{i}", f"value_{i}")

    # KEYS
    print(f"KEYS: {client.keys()}")

    # SCAN
    cursor, keys = client.scan(0, count=2)
    print(f"SCAN cursor=0 count=2: cursor={cursor}, keys={keys}")

    # DBSIZE
    print(f"DBSIZE: {client.dbsize()}")

    # DEL
    deleted = client.delete("hello", "key_0")
    print(f"DEL hello key_0: {deleted}")

    # GET deleted key
    print(f"GET hello (after del): {client.get('hello')}")

    # INFO
    info = client.info()
    print(f"INFO: {info}")

    client.close()


def demo_namespace():
    """演示多租户 namespace 隔离"""
    print("\n" + "=" * 50)
    print("  Namespace Isolation")
    print("=" * 50)

    client = SkipListClient()
    client.connect()

    client.flushdb()

    # 两个不同的 namespace
    client.ns_set("agent_1", "state", "idle")
    client.ns_set("agent_1", "step", "5")
    client.ns_set("agent_2", "state", "running")
    client.ns_set("agent_2", "step", "3")

    print(f"agent_1 state: {client.ns_get('agent_1', 'state')}")
    print(f"agent_2 state: {client.ns_get('agent_2', 'state')}")

    # namespace 之间完全隔离
    print(f"agent_1 keys: {client.ns_keys('agent_1')}")
    print(f"agent_2 keys: {client.ns_keys('agent_2')}")

    # 列出所有 namespace
    print(f"All namespaces: {client.ns_list()}")

    client.close()


def demo_agent_memory():
    """演示 AI Agent 记忆层"""
    print("\n" + "=" * 50)
    print("  Agent Memory Layer")
    print("=" * 50)

    client = SkipListClient()
    client.connect()
    mem = AgentMemory(client)

    # 保存会话上下文
    mem.save_context("session-001", {
        "step": 3,
        "intent": "buy_product",
        "product": "laptop",
        "budget": 8000
    })
    print("Saved session-001 context")

    # 加载会话
    ctx = mem.load_context("session-001")
    print(f"Loaded context: {ctx}")

    # 保存记忆
    mem.save_memory("user-42", "mem-1", {
        "type": "preference",
        "content": "用户偏爱深色模式",
        "timestamp": 1700000000
    })
    mem.save_memory("user-42", "mem-2", {
        "type": "fact",
        "content": "用户上次购买了 MacBook Pro",
        "timestamp": 1700000100
    })
    print("Saved 2 memories for user-42")

    # 搜索记忆
    results = mem.search_memories("user-42")
    print(f"user-42 memories: {results}")

    # 工具状态
    mem.save_tool_state("web_search", {"last_call": 1700000200, "rate_limit_remaining": 95})
    tool_state = mem.load_tool_state("web_search")
    print(f"Tool state: {tool_state}")

    # 列出所有 sessions
    sessions = mem.list_sessions()
    print(f"Active sessions: {sessions}")

    client.close()


if __name__ == '__main__':
    try:
        demo_basic_kv()
        demo_namespace()
        demo_agent_memory()
        print("\n✅ All demos passed!")
    except ConnectionRefusedError:
        print("❌ Connection refused. Make sure the server is running:")
        print("   ./bin/kv_server --port 9736")
        sys.exit(1)
    except Exception as e:
        print(f"❌ Error: {e}")
        import traceback
        traceback.print_exc()
        sys.exit(1)
