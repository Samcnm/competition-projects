#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
探测串口是不是真的能打开，别让烧录脚本被注册表里的幽灵口骗了。

背景：板子 USB 掉过之后，Windows 的 HKLM\HARDWARE\DEVICEMAP\SERIALCOMM 里
那个 COM 条目还在（PnP 状态甚至还是 OK，ConfigManagerErrorCode=0），
但 CreateFile 之后的 SetCommState 直接失败（WinError 31 ERROR_GEN_FAILURE）。
此时烧录工具只打印一句 "SetCommState failed"，完全不告诉你根因，
而用户已经做完"按住复位键 -> 回车 -> 松手"那一套动作才看到它。

用法：
    python port_probe.py            列出所有非蓝牙口并逐个探
    python port_probe.py COM9       只探 COM9

退出码：0 = 指定的口能打开；1 = 打不开 / 口不存在。给批量列表用，
脚本自己判断有没有活口，不靠退出码。
"""
import sys

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    # pyserial 没装就别猜，直接放行让烧录工具自己去报错，
    # 比在这里假装成功或假装失败都好。
    print("[probe] pyserial not installed, skip probe")
    sys.exit(0)


def alive(port, baud=115200):
    """真的开一次再关掉。开成功只说明通路在，不代表对端在说话。"""
    try:
        s = serial.Serial(port, baud, timeout=0.5)
        s.close()
        return True
    except Exception:
        return False


def non_bluetooth():
    """蓝牙口名字里带 BthModem，烧录用不到，列出来只会误导。"""
    out = []
    for p in list_ports.comports():
        if p.device and "BthModem" not in p.device:
            out.append(p.device)
    return sorted(set(out))


def main():
    if len(sys.argv) > 1:
        port = sys.argv[1].strip().upper()
        if alive(port):
            print("[probe] %s ALIVE" % port)
            return 0
        print("[probe] %s DEAD (listed but cannot be opened)" % port)
        print("[probe] unplug the USB cable, wait 5s, plug it back in firmly")
        return 1

    ports = non_bluetooth()
    if not ports:
        print("[probe] no non-Bluetooth serial port found")
        return 0

    live = []
    for p in ports:
        ok = alive(p)
        print("[probe] %-8s %s" % (p, "ALIVE" if ok else "DEAD"))
        if ok:
            live.append(p)

    if live:
        print("[probe] live ports: %s" % " ".join(live))
    else:
        print("[probe] no live port; replug USB before burning")
    return 0


if __name__ == "__main__":
    sys.exit(main())
