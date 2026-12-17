#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""带 stderr 的 replay：把引擎在局面上的根节点各手得分打出来。"""
import subprocess
import sys
import time
import os

import sys as _sys
exe = _sys.argv[1] if len(_sys.argv) > 1 else r"D:\高程期末项目\src\brain_test.exe"
ours = "4,7 6,7 4,4"
theirs = "7,4 7,7 7,5"

env = dict(os.environ, BRAIN_VERBOSE="1")
errf = open(r"D:\高程期末项目\data\dbg_stderr.txt", "w", encoding="utf-8")
p = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=errf,
                     text=True, encoding="utf-8", errors="replace", env=env)
p.stdin.write("START 1\n"); p.stdin.flush()
time.sleep(0.3)
for a, b in zip(ours.split(), theirs.split()):
    p.stdin.write("FORCE %s\n" % a.replace(",", " "))
    p.stdin.write("PLACE %s\n" % b.replace(",", " "))
p.stdin.write("TURN\n"); p.stdin.flush()
time.sleep(6)
p.kill()
out, _ = p.communicate(timeout=5)
errf.close()
err = open(r"D:\高程期末项目\data\dbg_stderr.txt", encoding="utf-8", errors="replace").read()
print("STDOUT:", out[:500])
lines = err.splitlines()
print("stderr lines:", len(lines))
print("\n".join(lines[-12:]))
print("--- depth>=5 ---")
print("\n".join(l for l in lines if "depth 5 " in l or "depth 6 " in l or "depth 7 " in l or "depth 8 " in l)[:3000])


