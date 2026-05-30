"""
SkipList KV Client —— 兼容 redis-py 接口的轻量 RESP 客户端

Usage:
    from skv_client import SkipListClient
    client = SkipListClient(host='127.0.0.1', port=9736)
    client.set('hello', 'world')
    print(client.get('hello'))  # 'world'
"""

import socket
import struct
from typing import Optional, List, Tuple, Dict, Any


class RespError(Exception):
    """RESP 协议错误"""
    pass


class SkipListClient:
    """兼容 redis.Redis 的最小接口，连接 SkipList KV Server"""

    def __init__(self, host: str = '127.0.0.1', port: int = 9736,
                 timeout: float = 10.0):
        self._host = host
        self._port = port
        self._timeout = timeout
        self._sock: Optional[socket.socket] = None

    def connect(self):
        """建立 TCP 连接"""
        if self._sock is None:
            self._sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            self._sock.settimeout(self._timeout)
            self._sock.connect((self._host, self._port))

    def close(self):
        """关闭连接"""
        if self._sock:
            try:
                self._sock.close()
            except Exception:
                pass
            self._sock = None

    def __enter__(self):
        self.connect()
        return self

    def __exit__(self, *args):
        self.close()

    # ==================== RESP 协议层 ====================

    @staticmethod
    def _encode_command(*args: str) -> bytes:
        """将命令编码为 RESP 格式"""
        parts = [f"*{len(args)}\r\n".encode('utf-8')]
        for arg in args:
            arg_bytes = arg.encode('utf-8')
            parts.append(f"${len(arg_bytes)}\r\n".encode('utf-8'))
            parts.append(arg_bytes)
            parts.append(b"\r\n")
        return b"".join(parts)

    @staticmethod
    def _decode_resp(data: bytearray) -> Tuple[Optional[Any], int]:
        """从字节缓冲区解码一个 RESP value，返回 (value, consumed_bytes)
        如果数据不完整，返回 (None, 0)
        """
        if len(data) == 0:
            return None, 0

        type_byte = chr(data[0])
        if type_byte == '+':
            # Simple String
            end = data.find(b'\r\n')
            if end < 0:
                return None, 0
            return data[1:end].decode('utf-8'), end + 2

        elif type_byte == '-':
            # Error
            end = data.find(b'\r\n')
            if end < 0:
                return None, 0
            msg = data[1:end].decode('utf-8')
            raise RespError(msg)

        elif type_byte == ':':
            # Integer
            end = data.find(b'\r\n')
            if end < 0:
                return None, 0
            return int(data[1:end]), end + 2

        elif type_byte == '$':
            # Bulk String or Null
            end = data.find(b'\r\n')
            if end < 0:
                return None, 0
            length = int(data[1:end])
            if length == -1:
                return None, end + 2  # Null bulk string
            start = end + 2
            if len(data) < start + length + 2:
                return None, 0  # 不完整
            value = data[start:start + length].decode('utf-8')
            return value, start + length + 2

        elif type_byte == '*':
            # Array
            end = data.find(b'\r\n')
            if end < 0:
                return None, 0
            count = int(data[1:end])
            if count == -1:
                return None, end + 2  # Null array
            if count == 0:
                return [], end + 2  # Empty array

            offset = end + 2
            items = []
            for _ in range(count):
                item, consumed = SkipListClient._decode_resp(data[offset:])
                if consumed == 0:
                    return None, 0  # 不完整
                items.append(item)
                offset += consumed
            return items, offset

        else:
            raise RespError(f"Unknown RESP type byte: {type_byte!r}")

    def _send_command(self, *args: str):
        """发送命令并返回解码后的响应"""
        if self._sock is None:
            self.connect()
        assert self._sock is not None

        self._sock.sendall(self._encode_command(*args))

        # 接收响应
        buf = bytearray()
        while True:
            try:
                chunk = self._sock.recv(4096)
                if not chunk:
                    raise RespError("Connection closed by server")
                buf.extend(chunk)

                result, consumed = self._decode_resp(buf)
                if consumed > 0:
                    # 检查是否还有多余数据（pipeline 场景），这里忽略
                    return result
            except RespError:
                raise
            except socket.timeout:
                raise RespError("Socket timeout")

    # ==================== 标准 Redis 兼容命令 ====================

    def ping(self) -> bool:
        """PING → 返回 True"""
        try:
            result = self._send_command("PING")
            return result in ("PONG", "OK")
        except RespError:
            return False

    def set(self, key: str, value: str) -> bool:
        """SET key value"""
        result = self._send_command("SET", key, value)
        return result == "OK"

    def get(self, key: str) -> Optional[str]:
        """GET key → 返回 value 或 None"""
        return self._send_command("GET", key)

    def delete(self, *keys: str) -> int:
        """DEL key [key...] → 返回删除数"""
        return self._send_command("DEL", *keys)

    def exists(self, key: str) -> bool:
        """EXISTS key"""
        return self._send_command("EXISTS", key) == 1

    def keys(self, pattern: str = '*') -> List[str]:
        """KEYS pattern (仅支持前缀通配)"""
        result = self._send_command("KEYS", pattern)
        return result if isinstance(result, list) else []

    def scan(self, cursor: int = 0, match: Optional[str] = None,
             count: int = 20) -> Tuple[int, List[str]]:
        """SCAN cursor [MATCH pattern] [COUNT count] → (next_cursor, keys)"""
        args = ["SCAN", str(cursor)]
        if match is not None:
            args.extend(["MATCH", match])
        args.extend(["COUNT", str(count)])
        result = self._send_command(*args)
        if isinstance(result, list) and len(result) == 2:
            next_cursor = int(result[0])
            keys = result[1] if isinstance(result[1], list) else []
            return next_cursor, keys
        return 0, []

    def dbsize(self) -> int:
        """DBSIZE → 当前数据量"""
        result = self._send_command("DBSIZE")
        return result if isinstance(result, int) else 0

    def flushdb(self) -> bool:
        """FLUSHDB → 清空当前数据库"""
        return self._send_command("FLUSHDB") == "OK"

    def info(self) -> Dict[str, str]:
        """INFO → 服务器统计信息字典"""
        result = self._send_command("INFO")
        info = {}
        if isinstance(result, str):
            for line in result.split('\r\n'):
                if ':' in line and not line.startswith('#'):
                    k, v = line.split(':', 1)
                    info[k.strip()] = v.strip()
        return info

    # ==================== Namespace 扩展命令 ====================

    def ns_set(self, ns: str, key: str, value: str) -> bool:
        """NS_SET ns key value"""
        return self._send_command("NS_SET", ns, key, value) == "OK"

    def ns_get(self, ns: str, key: str) -> Optional[str]:
        """NS_GET ns key"""
        return self._send_command("NS_GET", ns, key)

    def ns_del(self, ns: str, key: str) -> bool:
        """NS_DEL ns key"""
        return self._send_command("NS_DEL", ns, key) == 1

    def ns_exists(self, ns: str, key: str) -> bool:
        """NS_EXISTS ns key"""
        return self._send_command("NS_EXISTS", ns, key) == 1

    def ns_scan(self, ns: str, prefix: str = '', count: int = 20) -> List[str]:
        """NS_SCAN ns [prefix] [count]"""
        result = self._send_command("NS_SCAN", ns, prefix, str(count))
        return result if isinstance(result, list) else []

    def ns_keys(self, ns: str) -> List[str]:
        """NS_KEYS ns → 列出命名空间下所有 key"""
        result = self._send_command("NS_KEYS", ns)
        return result if isinstance(result, list) else []

    def ns_list(self) -> List[str]:
        """NS_LIST → 列出所有 namespace"""
        result = self._send_command("NS_LIST")
        return result if isinstance(result, list) else []

    def ns_flush(self, ns: str) -> bool:
        """NS_FLUSH ns → 清空整个 namespace"""
        return self._send_command("NS_FLUSH", ns) == "OK"


class AgentMemory:
    """AI Agent 记忆层 —— 基于 SkipListClient 的命名空间特性

    用法:
        mem = AgentMemory(client)
        mem.save_context("session-abc", {"step": 3, "intent": "buy"})
        ctx = mem.load_context("session-abc")
    """

    def __init__(self, client: SkipListClient):
        self._client = client
        self._context_ns = "agent_context"
        self._memory_ns = "agent_memory"
        self._tool_ns = "agent_tool_state"

    # ---- 会话上下文 ----

    def save_context(self, session_id: str, state: Dict[str, Any]) -> bool:
        import json
        return self._client.ns_set(self._context_ns, session_id,
                                    json.dumps(state, ensure_ascii=False))

    def load_context(self, session_id: str) -> Optional[Dict[str, Any]]:
        import json
        raw = self._client.ns_get(self._context_ns, session_id)
        if raw is None:
            return None
        try:
            return json.loads(raw)
        except json.JSONDecodeError:
            return {"_raw": raw}

    def delete_context(self, session_id: str) -> bool:
        return self._client.ns_del(self._context_ns, session_id)

    def list_sessions(self) -> List[str]:
        return self._client.ns_keys(self._context_ns)

    # ---- 记忆/知识 ----

    def save_memory(self, user_id: str, memory_id: str,
                    entry: Dict[str, Any]) -> bool:
        import json
        key = f"{user_id}:{memory_id}"
        return self._client.ns_set(self._memory_ns, key,
                                    json.dumps(entry, ensure_ascii=False))

    def load_memory(self, user_id: str, memory_id: str) -> Optional[Dict[str, Any]]:
        import json
        key = f"{user_id}:{memory_id}"
        raw = self._client.ns_get(self._memory_ns, key)
        if raw is None:
            return None
        return json.loads(raw)

    def search_memories(self, user_id: str,
                         prefix: str = '') -> List[Dict[str, Any]]:
        """按用户前缀搜索记忆"""
        import json
        search_prefix = f"{user_id}:{prefix}"
        keys = self._client.ns_scan(self._memory_ns, search_prefix, 100)
        results = []
        for k in keys:
            raw = self._client.ns_get(self._memory_ns, k)
            if raw:
                try:
                    results.append(json.loads(raw))
                except json.JSONDecodeError:
                    results.append({"_key": k, "_raw": raw})
        return results

    # ---- 工具状态 ----

    def save_tool_state(self, tool_name: str, state: Dict[str, Any]) -> bool:
        import json
        return self._client.ns_set(self._tool_ns, tool_name,
                                    json.dumps(state, ensure_ascii=False))

    def load_tool_state(self, tool_name: str) -> Optional[Dict[str, Any]]:
        import json
        raw = self._client.ns_get(self._tool_ns, tool_name)
        if raw is None:
            return None
        return json.loads(raw)
