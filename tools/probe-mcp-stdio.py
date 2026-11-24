#!/usr/bin/env python3
"""Minimal MCP stdio probe: initialize + tools/list against a candidate server.

Proves the exact command/args we intend to put in Vibe's config actually starts
an MCP server and advertises REA tools, without needing a client restart.
"""
import json
import subprocess
import sys
import threading
import queue


def probe(cmd, timeout=180):
    p = subprocess.Popen(
        cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        stderr=subprocess.PIPE, text=True, bufsize=1,
    )
    out_q: queue.Queue = queue.Queue()

    def reader():
        for line in p.stdout:
            out_q.put(line)

    threading.Thread(target=reader, daemon=True).start()

    def send(obj):
        p.stdin.write(json.dumps(obj) + "\n")
        p.stdin.flush()

    def wait_for(msg_id, deadline_s):
        import time
        t0 = time.time()
        while time.time() - t0 < deadline_s:
            try:
                line = out_q.get(timeout=deadline_s)
            except queue.Empty:
                return None
            line = line.strip()
            if not line:
                continue
            try:
                msg = json.loads(line)
            except json.JSONDecodeError:
                continue
            if msg.get("id") == msg_id:
                return msg
        return None

    result = {}
    send({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {
        "protocolVersion": "2024-11-05", "capabilities": {},
        "clientInfo": {"name": "rea-probe", "version": "1.0"}}})
    init = wait_for(1, timeout)
    result["initialize_ok"] = bool(init and "result" in init)
    if init and "result" in init:
        si = init["result"].get("serverInfo", {})
        result["server"] = f"{si.get('name')} {si.get('version')}"
    send({"jsonrpc": "2.0", "method": "notifications/initialized"})
    send({"jsonrpc": "2.0", "id": 2, "method": "tools/list"})
    tools = wait_for(2, timeout)
    if tools and "result" in tools:
        names = [t["name"] for t in tools["result"].get("tools", [])]
        result["tool_count"] = len(names)
        result["sample"] = names[:12]
        result["has_binary_session"] = "binary_session" in names
        result["has_open_binary"] = "open_binary" in names
        result["has_reset"] = "reset_investigation" in names
    else:
        result["tool_count"] = 0
    try:
        p.stdin.close()
        p.terminate()
        p.wait(timeout=10)
    except Exception:
        p.kill()
    err = p.stderr.read(2000) if p.stderr else ""
    if err.strip():
        result["stderr_head"] = err.strip()[:600]
    return result


if __name__ == "__main__":
    r = probe(sys.argv[1:])
    print(json.dumps(r, indent=2))
    sys.exit(0 if r.get("initialize_ok") and r.get("tool_count") else 1)
