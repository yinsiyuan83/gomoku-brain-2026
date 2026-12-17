#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把一份 round log 的落子序列打印出来（带双方）。"""
import json
import sys


def dump(path):
    moves = []
    for line in open(path, encoding="utf-8", errors="replace"):
        line = line.strip()
        if not line:
            continue
        try:
            e = json.loads(line)
        except Exception:
            continue
        d = e.get("data", {})
        if d.get("action") == "place":
            moves.append((d.get("field"), d.get("position")))
        if d.get("action") == "initialize":
            cfg = d.get("brainsConfig", {})
            print("config:", {k: v.get("field") for k, v in cfg.items()})
    print("moves:", len(moves))
    for i, (f, p) in enumerate(moves, 1):
        print("%2d %s %s" % (i, "B" if f == 1 else "W", p), end="   ")
        if i % 6 == 0:
            print()
    print()
    # final board
    b = [["."] * 12 for _ in range(12)]
    for f, p in moves:
        x, y = map(int, p.split())
        b[x][y] = "B" if f == 1 else "W"
    for (x, y) in ((5, 6), (6, 5)):
        b[x][y] = "B"
    for (x, y) in ((5, 5), (6, 6)):
        b[x][y] = "W"
    print("   " + " ".join("%2d" % c for c in range(12)))
    for r in range(12):
        print("%2d " % r + " ".join(" " + b[r][c] for c in range(12)))


if __name__ == "__main__":
    dump(sys.argv[1])
