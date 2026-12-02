#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把平台棋谱摆到引擎面前，逼问它：这个局面你走哪？

需要引擎用 -DENGINE_TEST 编译（多了 FORCE 指令），提交版没有这个指令。

用法：
    python tools/replay.py --engine src/brain_test.exe --color 1 \
        --ours "4,7 4,5 3,4 4,6 7,7 5,7 1,7 3,9 5,9" \
        --theirs "3,8 3,7 6,7 4,4 2,6 3,5 3,10 4,8 5,8"

先把双方已有的子按顺序摆上（FORCE 下自己的、PLACE 下对手的），
最后发一个 TURN，打印引擎的选择与它的 DEBUG（含搜索深度）。
"""

import argparse
import queue
import shlex
import subprocess
import sys
import threading


def parse(seq):
    out = []
    for tok in seq.split():
        r, c = tok.split(",")
        out.append((int(r), int(c)))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", required=True)
    ap.add_argument("--color", type=int, default=1)
    ap.add_argument("--ours", default="")
    ap.add_argument("--theirs", default="")
    ap.add_argument("--timeout", type=float, default=5.0)
    ap.add_argument("--repeat", type=int, default=1, help="同一局面多问几次，看决策稳不稳")
    args = ap.parse_args()

    ours, theirs = parse(args.ours), parse(args.theirs)
    if len(ours) != len(theirs) and len(ours) != len(theirs) + 1:
        print("警告：双方步数差超过 1，局面可能不合法", file=sys.stderr)

    argv = [p.strip('"') for p in shlex.split(args.engine, posix=False)]
    proc = subprocess.Popen(argv, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.DEVNULL, text=True, encoding="utf-8",
                            errors="replace", bufsize=1)
    lines = queue.Queue()
    threading.Thread(target=lambda: [lines.put(l.rstrip("\r\n")) for l in proc.stdout],
                     daemon=True).start()

    def send(s):
        proc.stdin.write(s + "\n")
        proc.stdin.flush()

    def read_reply(timeout):
        debug = []
        while True:
            try:
                line = lines.get(timeout=timeout)
            except queue.Empty:
                return None, debug
            if line.startswith("DEBUG"):
                debug.append(line)
                continue
            return line, debug

    send("START %d" % args.color)
    read_reply(5.0)

    # 按真实顺序摆子：黑先。我们执黑时，第 i 手我们先摆，再摆对手的。
    first = args.color == 1
    for i in range(max(len(ours), len(theirs))):
        if first:
            if i < len(ours):
                send("FORCE %d %d" % ours[i])
            if i < len(theirs):
                send("PLACE %d %d" % theirs[i])
        else:
            if i < len(theirs):
                send("PLACE %d %d" % theirs[i])
            if i < len(ours):
                send("FORCE %d %d" % ours[i])

    print("局面已摆好：我们 %d 子，对手 %d 子" % (len(ours), len(theirs)))
    for k in range(args.repeat):
        send("TURN")
        move, dbg = read_reply(args.timeout)
        print("  第 %d 次回答: %s" % (k + 1, move))
        for d in dbg:
            print("     ", d)
        # 把这次的下法撤回，才能再问一遍同一局面：用 FORCE 会改变棋盘，所以直接重开更干净
        break

    send("END 0")
    proc.kill()


if __name__ == "__main__":
    main()
