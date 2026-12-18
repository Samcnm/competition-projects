# -*- coding: utf-8 -*-
"""上电自启入口 —— 把 crack_demo.py 拉起来。

为什么单独一个文件而不是直接把 crack_demo.py 改名成 main.py：
    crack_demo.py 还要在 CanMV IDE 里手动跑（改参数、调试、重测），
    名字不能动；而且自启要包一层错误处理，混在业务脚本里会把逻辑搞脏。

CanMV 固件每次上电会执行 /sdcard/main.py，所以"自启"只需要这个文件在。
想临时关掉自启：把本文件改名（main.py.off）或删掉，板子就回到 REPL，
不影响 crack_demo.py 本身，随时可以改回来。

直接跑 /sdcard/main.py 时 MicroPython 会把 /sdcard 放进 sys.path，
但 crack_demo.py 和 crack_width.py 在 /sdcard/crack_yolo/ 下，不在路径里，
必须显式补。
"""
import sys
import time

for _p in ("/sdcard", "/sdcard/crack_yolo"):
    if _p not in sys.path:
        sys.path.append(_p)

print("=== boot: crack_yolo 自动启动 ===")

# 冷启动时 camera 和显示驱动还没就绪，直接建 PipeLine 有概率失败。
# 上电那一下多等 500ms 换一次成功的启动，值得。
time.sleep_ms(500)

try:
    import crack_demo
except Exception as e:
    # 自启失败绝不能让板子卡在半死状态（屏幕黑、串口没反应、看不出原因）。
    # 打全异常栈然后落到 REPL，这样串口还能敲命令补救，不用拆机断电。
    #
    # 不能用 traceback 模块：这个固件没带它，import traceback 会再抛一次
    # ImportError，把真正的失败原因盖掉——2026-11-05 上电实测踩到，
    # 屏幕上只剩一行 "no module named 'traceback'"，啥都看不出来。
    # sys.print_exception 已在同一块板子上实测可用（hasattr=True，
    # 调用正常打出 ValueError: manual）。
    try:
        sys.print_exception(e)
    except Exception as e2:
        # 万一连 print_exception 都没有（换固件/裁剪过 sys），
        # 至少把异常类型和参数留下来，别让诊断信息全丢。
        print("(sys.print_exception 不可用:", repr(e2), ")")
        print("异常类型:", type(e).__name__, "参数:", e.args)
    print("AUTORUN FAILED:", repr(e))
    print("板子已进入 REPL，可手工排查；修好后重新上电即可")
