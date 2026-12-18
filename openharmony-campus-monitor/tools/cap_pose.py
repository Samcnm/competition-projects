#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""带时间戳抓 COM9，用来把"摆姿势的时刻"和"串口里的 pitch"对齐。

为什么要时间戳：OLED 一秒才刷一次，用户说"显示 0 度"的时候那一帧早就被下一帧
盖掉了。串口每秒打一条 vib gpio13 ... pitch:%d roll:%d，是同一份数据但带精确值，
再盖上相对时刻就能分清三种情况：
  1. pitch 真的是 0        -> 读数问题（去皮基准建歪 / 绕垂直轴转 / 模块没跟着动）
  2. pitch 不是 0          -> 只是 OLED 没刷新或看错了行
  3. 压根没有 gpio13 行    -> 读失败，OLED 显示的是 memset 后的 0
"""
import serial
import sys
import time

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM9"
SECS = float(sys.argv[2]) if len(sys.argv) > 2 else 70.0
OUT = sys.argv[3] if len(sys.argv) > 3 else "node1_pose.txt"

ser = serial.Serial(PORT, 115200, timeout=0.2)
t0 = time.time()
n = 0
with open(OUT, "wb") as f:
    f.write(("# pose capture start t0=%.2f\n" % t0).encode())
    f.flush()
    while time.time() - t0 < SECS:
        d = ser.read(8192)
        if d:
            f.write(("%.2f " % (time.time() - t0)).encode())
            f.write(d)
            n += len(d)
        f.flush()
ser.close()
print("captured %d bytes -> %s" % (n, OUT))
