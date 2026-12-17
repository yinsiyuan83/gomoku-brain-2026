#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""分析已下载的本方回合日志：怎么输的、多深、多久、是否判负。"""
import glob
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LOGS = os.path.join(ROOT, "data", "logs")


def analyze(path):
    events = []
    for line in open(path, encoding="utf-8", errors="replace"):
        line = line.strip()
        if not line:
            continue
        try:
            events.append(json.loads(line))
        except Exception:
            pass
    # init
    init = None
    for e in events:
        if e.get("data", {}).get("action") == "initialize":
            init = e["data"]
            break
    if not init:
        return None
    cfg = init["brainsConfig"]
    # who is us? our DEBUG messages look like "t=1.60 d=8 n=..."
    our = None
    for e in events:
        d = e.get("data", {})
        if d.get("type") == "brainDebug":
            msg = d.get("message", "")
            if re.search(r"\bt=[\d.]+", msg):
                our = str(d.get("id"))
                break
    if our is None:
        our = "?"  # 对手日志（无我们的 DEBUG）
    field = cfg.get(our, {}).get("field") if our != "?" else None
    # collect our responses
    times = []
    depths = []
    for e in events:
        d = e.get("data", {})
        if d.get("type") == "brainDebug" and str(d.get("id")) == our:
            m = re.search(r"t=([\d.]+) d=(\d+) n=(\d+)", d.get("message", ""))
            if m:
                times.append(float(m.group(1)))
                depths.append(int(m.group(2)))
    # final summary
    summary = None
    for e in events:
        if e.get("type") == "info" and e.get("data", {}).get("action") == "summary":
            summary = e["data"]["data"]
            break
    res = ""
    if summary:
        rt = summary.get("elapsedRoundTime", {})
        res = "elapsed " + str(rt)
        ec = summary.get("exitCausedBy", "")
        res += " | " + ec
    return {
        "file": os.path.basename(path),
        "our_id": our,
        "field": field,
        "n_our_moves": len(times),
        "max_t": max(times) if times else 0,
        "avg_t": sum(times) / len(times) if times else 0,
        "min_d": min(depths) if depths else 0,
        "max_d": max(depths) if depths else 0,
        "avg_d": sum(depths) / len(depths) if depths else 0,
        "summary": res,
    }


def main():
    files = sorted(glob.glob(os.path.join(LOGS, "*.jsonl")))
    print("logs:", len(files))
    for f in files:
        r = analyze(f)
        if not r:
            continue
        print("%s field=%s moves=%2d maxT=%.2f avgT=%.2f d=[%d-%d] avgd=%.1f | %s" % (
            r["file"][:16], r["field"], r["n_our_moves"], r["max_t"], r["avg_t"],
            r["min_d"], r["max_d"], r["avg_d"], r["summary"][:90]))


if __name__ == "__main__":
    main()
