#!/usr/bin/env python3
"""Regression checks for the request-body pool and TLS buffer setting.

The 503 "request body capacity unavailable" appeared after WSS connected because
per-request heap allocations of the body buffer failed on a fragmented heap.
Bodies must come from static storage, and TLS must allocate buffers dynamically.
"""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
web = (ROOT / "src/web.cpp").read_text(encoding="utf-8")
sdk = (ROOT / "sdkconfig.custom").read_text(encoding="utf-8")

checks = [
    ("body pool is static storage", "RequestBody bodyPool[MAX_ACTIVE_BODIES];" in web),
    ("body slots are atomic flags", "std::atomic<bool> bodyInUse[MAX_ACTIVE_BODIES]" in web),
    ("<atomic> included", "#include <atomic>" in web),
    ("no per-request heap RequestBody", "new (std::nothrow) RequestBody" not in web),
    ("no activeBodies counter left", "activeBodies" not in web),
    ("bodyChunk acquires from pool", "RequestBody* state = acquireRequestBody();" in web),
    ("guard releases only its own ticket", "~RequestBodyGuard() { releaseBodySlot(body, ticket); }" in web),
    ("disconnect callback does not capture the request", "req->onDisconnect([state, ticket]() { releaseBodySlot(state, ticket); });" in web),
    ("no delete of request body", re.search(r"\bdelete\s+(state|body)\b", web) is None),
    ("TLS dynamic buffers enabled", re.search(r"^CONFIG_MBEDTLS_DYNAMIC_BUFFER=y$", sdk, re.M) is not None),
]

failed = [name for name, ok in checks if not ok]
for name, ok in checks:
    print(("PASS " if ok else "FAIL ") + name)
if failed:
    sys.exit(1)
