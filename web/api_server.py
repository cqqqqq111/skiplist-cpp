"""
SkipList KV Dashboard — FastAPI 桥接层

连接 C++ KVServer（RESP 协议），暴露 REST + WebSocket 给前端。
启动: python3 web/api_server.py   # 自动拉起 C++ 后端，打开 http://localhost:8080
"""

import sys
import os
import json
import time
import signal
import subprocess
import asyncio
import threading
from contextlib import asynccontextmanager
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "python"))
from skv_client import SkipListClient

from fastapi import FastAPI, WebSocket, WebSocketDisconnect
from fastapi.responses import HTMLResponse, JSONResponse
from pydantic import BaseModel
import uvicorn

# ── 全局状态 ─────────────────────────────────────────
client: SkipListClient = None
server_proc: subprocess.Popen = None
_start_time = time.time()

# ── 生命周期 ─────────────────────────────────────────

def find_cpp_binary():
    root = Path(__file__).resolve().parent.parent
    candidates = [root / "bin" / "kv_server"]
    for p in candidates:
        if p.is_file():
            return str(p)
    return None

def ensure_cpp_server():
    global client, server_proc
    port = int(os.environ.get("KV_PORT", "9736"))

    # 尝试连接已有的
    if client is None:
        client = SkipListClient(port=port)
    try:
        client.ping()
        print(f"[api] 连接到已有 KVServer (port {port})")
        return
    except Exception:
        pass

    # 编译 + 启动 C++ 后端
    binary = find_cpp_binary()
    if binary is None:
        print("[api] 编译 kv_server...")
        root = Path(__file__).resolve().parent.parent
        r = subprocess.run(["make", "server"], cwd=str(root), capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(f"Build failed:\n{r.stderr}")
        binary = find_cpp_binary()
        if binary is None:
            raise RuntimeError("binary not found after build")

    print(f"[api] 启动 C++ KVServer (port {port})...")
    store_dir = Path(__file__).resolve().parent.parent / "store"
    store_dir.mkdir(exist_ok=True)
    server_proc = subprocess.Popen(
        [binary, "--port", str(port), "--bind", "127.0.0.1"],
        cwd=str(Path(__file__).resolve().parent.parent),
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
    )

    # 带重试的连接
    client = SkipListClient(port=port)
    for attempt in range(10):
        time.sleep(0.5)
        try:
            client.connect()
            client.ping()
            print("[api] C++ KVServer 就绪")
            return
        except Exception:
            pass

    raise RuntimeError("Cannot connect to C++ KVServer after 10 retries")

def cleanup_cpp_server():
    global client, server_proc
    if client:
        try: client.close()
        except Exception: pass
        client = None
    if server_proc:
        try:
            server_proc.terminate()
            server_proc.wait(timeout=3)
        except Exception:
            server_proc.kill()
        server_proc = None

@asynccontextmanager
async def lifespan(app: FastAPI):
    ensure_cpp_server()
    yield
    cleanup_cpp_server()

app = FastAPI(title="SkipList KV Dashboard", version="1.0", lifespan=lifespan)

# ── REST API ─────────────────────────────────────────

@app.get("/api/ping")
async def api_ping():
    try:
        ok = client.ping()
        return {"ok": ok, "uptime": int(time.time() - _start_time)}
    except Exception as e:
        return JSONResponse({"error": str(e)}, status_code=503)

@app.get("/api/stats")
async def api_stats():
    try:
        info = client.info()
        return {
            "total_size": int(info.get("total_size", 0)),
            "active_connections": int(info.get("active_connections", 0)),
            "pool_workers": int(info.get("pool_workers", 0)),
            "pool_active": int(info.get("pool_active", 0)),
            "pool_pending": int(info.get("pool_pending", 0)),
            "uptime": int(time.time() - _start_time),
        }
    except Exception as e:
        return JSONResponse({"error": str(e)}, status_code=503)

@app.get("/api/ns")
async def api_list_namespaces():
    try:
        return {"namespaces": client.ns_list()}
    except Exception as e:
        return JSONResponse({"error": str(e)}, status_code=503)

@app.get("/api/keys/{ns}")
async def api_list_keys(ns: str):
    try:
        keys = client.ns_keys(ns)
        result = []
        for k in keys:
            val = None
            try:
                val = client.ns_get(ns, k)
            except Exception:
                pass
            result.append({"key": k, "value": val})
        return {"keys": result}
    except Exception as e:
        return JSONResponse({"error": str(e)}, status_code=503)

@app.get("/api/key/{ns}/{key:path}")
async def api_get_key(ns: str, key: str):
    try:
        val = client.ns_get(ns, key)
        ttl_raw = None
        try:
            if ns == "default":
                ttl_raw = client._send_command("TTL", key)
        except Exception:
            pass
        return {"key": key, "value": val, "ttl": ttl_raw}
    except Exception as e:
        return JSONResponse({"error": str(e)}, status_code=503)

class ExecRequest(BaseModel):
    cmd: str

class SearchRequest(BaseModel):
    query: str

@app.post("/api/exec")
async def api_exec(req: ExecRequest):
    try:
        parts = _split_cmd(req.cmd.strip())
        if not parts:
            return {"result": "(empty)"}
        result = client._send_command(*parts)
        return {"result": json.dumps(result, ensure_ascii=False, default=str) if result is not None else "(nil)"}
    except Exception as e:
        return {"result": f"ERROR: {e}"}

@app.post("/api/search")
async def api_search(req: SearchRequest):
    """全局搜索：遍历所有 namespace，匹配 key 名和 value 内容"""
    query = req.query.strip().lower()
    if not query or len(query) < 1:
        return {"results": [], "total": 0}

    results = []
    try:
        namespaces = client.ns_list()
    except Exception:
        return {"results": [], "total": 0}

    for ns in namespaces:
        try:
            keys = client.ns_keys(ns)
        except Exception:
            continue

        for k in keys:
            # 匹配 key 名
            key_match = query in k.lower()

            val = None
            try:
                val = client.ns_get(ns, k)
            except Exception:
                pass

            # 匹配 value
            val_match = False
            if val and query in val.lower():
                val_match = True

            if key_match or val_match:
                # 截断长 value 作为预览
                preview = val
                if val and len(val) > 120:
                    preview = val[:120] + "..."

                results.append({
                    "ns": ns,
                    "key": k,
                    "value": preview,
                    "match_type": "key+value" if (key_match and val_match) else ("key" if key_match else "value"),
                })

                # 限制总结果数
                if len(results) >= 200:
                    break

        if len(results) >= 200:
            break

    return {"results": results, "total": len(results)}

def _split_cmd(s):
    import shlex
    try:
        return shlex.split(s)
    except ValueError:
        return s.split()

# ── WebSocket ────────────────────────────────────────

@app.websocket("/ws")
async def websocket_endpoint(ws: WebSocket):
    await ws.accept()
    try:
        while True:
            try:
                info = client.info()
                stats = {
                    "total_size": int(info.get("total_size", 0)),
                    "active_connections": int(info.get("active_connections", 0)),
                    "pool_workers": int(info.get("pool_workers", 0)),
                    "pool_active": int(info.get("pool_active", 0)),
                    "pool_pending": int(info.get("pool_pending", 0)),
                    "uptime": int(time.time() - _start_time),
                }
                await ws.send_json(stats)
            except Exception:
                await ws.send_json({"error": "backend unreachable"})
            await asyncio.sleep(2)
    except WebSocketDisconnect:
        pass

# ── 前端 ─────────────────────────────────────────────

DASHBOARD_PATH = Path(__file__).resolve().parent / "dashboard.html"

@app.get("/", response_class=HTMLResponse)
async def index():
    if DASHBOARD_PATH.is_file():
        return DASHBOARD_PATH.read_text(encoding="utf-8")
    return "<h1>dashboard.html not found</h1>"

# ── 入口 ─────────────────────────────────────────────

if __name__ == "__main__":
    port = int(os.environ.get("WEB_PORT", "8080"))
    print(f"  SkipList KV Dashboard")
    print(f"  http://localhost:{port}")
    print(f"  Ctrl-C to stop")
    uvicorn.run(app, host="0.0.0.0", port=port, log_level="info")
