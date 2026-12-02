#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""本地裁判 / 对局台

在没有平台的情况下，按 PDF 的协议把两个「大脑程序」跑成一场对局，
用于验证协议正确性、测量耗时、以及批量自对弈比较强弱。

用法：
    python tools/referee.py --black "probe/probe.exe" --white "probe/probe.exe"
    python tools/referee.py --black a.exe --white b.exe --games 10

坐标：(x, y) = (行, 列)，左上 (0,0)。与 PDF 附录一致。
"""

import argparse
import json
import queue
import shlex
import subprocess
import sys
import threading
import time

N = 12
BLACK, WHITE = 1, 2
START_TIMEOUT = 1.0     # PDF：START 后 1 秒内回 OK
MOVE_TIMEOUT = 2.0      # PDF：单步 2 秒
TOTAL_TIME = 90.0       # PDF：全局 90 秒（对手思考不计）

# PDF 附录：初始正中 2x2 —— 黑 (5,6)(6,5)，白 (5,5)(6,6)
INITIAL = [((5, 6), BLACK), ((6, 5), BLACK), ((5, 5), WHITE), ((6, 6), WHITE)]

DIRS = ((1, 0), (0, 1), (1, 1), (1, -1))


class Forfeit(Exception):
    """一方违规，对局立即结束。"""


class Brain:
    """一个大脑程序进程：按行收发，DEBUG 行忽略。"""

    def __init__(self, cmd, label):
        self.label = label
        self.cmd = cmd
        # Windows 路径里的反斜杠不能被 shlex 当转义符吃掉：用 posix=False
        argv = [p.strip('"') for p in shlex.split(cmd, posix=False)]
        self.proc = subprocess.Popen(
            argv,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            encoding="utf-8",
            errors="replace",
            bufsize=1,
        )
        self.lines = queue.Queue()
        self.debug = []
        self.transcript = []
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self):
        try:
            for line in self.proc.stdout:
                self.lines.put(line.rstrip("\r\n"))
        except Exception:
            pass
        self.lines.put(None)  # EOF

    def send(self, line):
        self.transcript.append("→ " + line)
        try:
            self.proc.stdin.write(line + "\n")
            self.proc.stdin.flush()
        except (BrokenPipeError, ValueError):
            raise Forfeit("%s 已退出，无法接收指令" % self.label)

    def reply(self, timeout):
        """读一行有效回复；DEBUG 行记录后跳过。超时或崩溃抛 Forfeit。"""
        deadline = time.time() + timeout
        while True:
            remain = deadline - time.time()
            if remain <= 0:
                raise Forfeit("%s 超时（%.1fs 内无有效回复）" % (self.label, timeout))
            try:
                line = self.lines.get(timeout=remain)
            except queue.Empty:
                raise Forfeit("%s 超时（%.1fs 内无有效回复）" % (self.label, timeout))
            if line is None:
                raise Forfeit("%s 进程提前退出" % self.label)
            self.transcript.append("← " + line)
            if line.startswith("DEBUG"):
                self.debug.append(line)
                continue
            return line

    def drain(self):
        """取走当前已到达的多余输出（不算 DEBUG）。"""
        stray = []
        while True:
            try:
                line = self.lines.get_nowait()
            except queue.Empty:
                return stray
            if line is None:
                continue
            if line.startswith("DEBUG"):
                self.debug.append(line)
                continue
            self.transcript.append("← " + line)
            stray.append(line)

    def close(self):
        try:
            self.proc.stdin.close()
        except Exception:
            pass
        try:
            self.proc.wait(timeout=1.0)
        except subprocess.TimeoutExpired:
            self.proc.kill()


class Game:
    def __init__(self, cmds, verbose=False):
        self.cmds = cmds          # {BLACK: cmd, WHITE: cmd}
        self.verbose = verbose
        self.board = [[0] * N for _ in range(N)]
        for (x, y), c in INITIAL:
            self.board[x][y] = c
        self.moves = []           # (x, y, color, seconds)
        self.total = {BLACK: 0.0, WHITE: 0.0}
        self.brains = {}

    def name(self, color):
        return "黑" if color == BLACK else "白"

    def play(self):
        result = {"winner": None, "reason": "", "moves": 0}
        try:
            self.brains[BLACK] = Brain(self.cmds[BLACK], "黑方")
            self.brains[WHITE] = Brain(self.cmds[WHITE], "白方")

            # --- START ---
            for color in (BLACK, WHITE):
                b = self.brains[color]
                b.send("START %d" % color)
                line = b.reply(START_TIMEOUT)
                if line.strip() != "OK":
                    raise Forfeit("%s 对 START 的回复是「%s」，应为 OK" % (b.label, line))

            # --- 主循环 ---
            color = BLACK
            while True:
                b = self.brains[color]
                stray = b.drain()
                if stray:
                    raise Forfeit("%s 在不应答时输出「%s」" % (b.label, stray[0]))

                b.send("TURN")
                t0 = time.time()
                line = b.reply(MOVE_TIMEOUT)
                dt = time.time() - t0
                self.total[color] += dt

                parts = line.split()
                if len(parts) != 2 or not all(p.lstrip("-").isdigit() for p in parts):
                    raise Forfeit("%s 的走子格式非法：「%s」" % (b.label, line))
                x, y = int(parts[0]), int(parts[1])
                if not (0 <= x < N and 0 <= y < N):
                    raise Forfeit("%s 走子越界：(%d, %d)" % (b.label, x, y))
                if self.board[x][y] != 0:
                    raise Forfeit("%s 走到非空棋位：(%d, %d)" % (b.label, x, y))

                self.board[x][y] = color
                self.moves.append((x, y, color, dt))
                if self.verbose:
                    print("  %s: (%d, %d)  %.3fs" % (self.name(color), x, y, dt))

                if self.total[color] > TOTAL_TIME:
                    raise Forfeit("%s 全局用时超过 %.0f 秒" % (b.label, TOTAL_TIME))

                if self.has_five(x, y, color):
                    result.update(winner=color, reason="五连")
                    break
                if len(self.moves) >= N * N - len(INITIAL):   # 初始四子已占格，别写死成 N*N
                    result.update(winner=0, reason="满盘和局")
                    break

                other = 3 - color
                self.brains[other].send("PLACE %d %d" % (x, y))
                color = other

            # --- END ---
            for c in (BLACK, WHITE):
                if result["winner"] == 0:
                    field = 0
                elif result["winner"] == c:
                    field = 1
                else:
                    field = 2
                self.brains[c].send("END %d" % field)

        except Forfeit as e:
            loser = BLACK if str(e).startswith("黑方") else WHITE
            result.update(winner=3 - loser, reason="判负：" + str(e), forfeit_by=loser)
            try:
                for c in (BLACK, WHITE):
                    if c in self.brains:
                        self.brains[c].send("END %d" % (1 if c == 3 - loser else 2))
            except Exception:
                pass
        finally:
            for b in self.brains.values():
                b.close()

        result["moves"] = len(self.moves)
        result["moves_list"] = self.moves
        result["total"] = self.total
        result["debug"] = {c: b.debug for c, b in self.brains.items()}
        return result

    def has_five(self, x, y, color):
        for dx, dy in DIRS:
            cnt = 1
            for sign in (1, -1):
                nx, ny = x + sign * dx, y + sign * dy
                while 0 <= nx < N and 0 <= ny < N and self.board[nx][ny] == color:
                    cnt += 1
                    nx += sign * dx
                    ny += sign * dy
            if cnt >= 5:
                return True
        return False

    def render(self):
        glyph = {0: "·", BLACK: "●", WHITE: "○"}
        out = ["    " + " ".join("%2d" % y for y in range(N))]
        for x in range(N):
            out.append("%2d  " % x + " ".join(" %s" % glyph[self.board[x][y]] for y in range(N)))
        return "\n".join(out)


def fmt(result):
    w = result["winner"]
    who = {0: "和局", BLACK: "黑方胜", WHITE: "白方胜"}[w]
    return "%s（%s，%d 步，黑 %.1fs / 白 %.1fs）" % (
        who, result["reason"], result["moves"],
        result["total"][BLACK], result["total"][WHITE],
    )


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--black", required=True, help="执黑的可执行命令")
    ap.add_argument("--white", required=True, help="执白的可执行命令")
    ap.add_argument("--games", type=int, default=1)
    ap.add_argument("--swap", action="store_true", help="每局交换黑白")
    ap.add_argument("--show", action="store_true", help="打印棋盘与走子")
    ap.add_argument("--json", help="把结果写到 JSON 文件")
    args = ap.parse_args()

    wins = {BLACK: 0, WHITE: 0, 0: 0}
    records = []
    for i in range(args.games):
        cmds = {BLACK: args.black, WHITE: args.white}
        if args.swap and i % 2 == 1:
            cmds = {BLACK: args.white, WHITE: args.black}
        g = Game(cmds, verbose=args.show)
        r = g.play()
        r["game"] = i + 1
        r["black_cmd"], r["white_cmd"] = cmds[BLACK], cmds[WHITE]
        records.append(r)
        wins[r["winner"]] += 1
        print("第 %d 局：%s" % (i + 1, fmt(r)))
        if args.show:
            print(g.render())
        if r.get("forfeit_by"):
            print("  违规方：%s" % ("黑" if r["forfeit_by"] == BLACK else "白"))

    print("---\n黑胜 %d / 白胜 %d / 和 %d" % (wins[BLACK], wins[WHITE], wins[0]))
    if args.json:
        with open(args.json, "w", encoding="utf-8") as f:
            json.dump(records, f, ensure_ascii=False, indent=1)


if __name__ == "__main__":
    main()
