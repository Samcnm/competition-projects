# -*- coding: utf-8 -*-
"""打包**全部源码**：WS63 两个样例 + K230D 脚本 + 构建/烧录脚本 + 交接文档。

和 pack_source.py 的区别：那个只打 SDK 侧两个样例目录（给组内对接用），
这个连 K230D 的 MicroPython、构建脚本、烧录脚本、串口抓取工具一起打，
换一台机器也能从零复现整套系统。
"""
import os, zipfile, hashlib, sys

DESK = r'C:\Users\10989\Desktop'
SRC = r'C:\w\src\application\samples\Farsight'
FW = os.path.join(DESK, 'bhm_firmware')
BK = os.path.join(DESK, '备份')
OUT = os.path.join(DESK, 'bhm_all_source_20261112.zip')
ROOT = 'bhm_all_source_20261112'

files = []  # (zip 内路径, 磁盘绝对路径)


def add(arc, path):
    if not os.path.exists(path):
        print('  跳过（不存在）:', path)
        return
    files.append(('%s/%s' % (ROOT, arc), path))


# ---- 1. WS63 SDK 侧两个样例（全部 .c/.h/.txt）----
for sub in ('sle_06_bhm_gateway', 'sle_07_bhm_node'):
    d = os.path.join(SRC, sub)
    for name in sorted(os.listdir(d)):
        p = os.path.join(d, name)
        if os.path.isfile(p) and name.lower().endswith(('.c', '.h', '.txt')):
            add('sdk_samples/%s/%s' % (sub, name), p)
wd = os.path.join(SRC, 'sle_06_bhm_gateway', 'wifi')
for name in sorted(os.listdir(wd)):
    p = os.path.join(wd, name)
    if os.path.isfile(p):
        add('sdk_samples/sle_06_bhm_gateway/wifi/%s' % name, p)
add('sdk_samples/Kconfig', os.path.join(SRC, 'Kconfig'))
add('Kconfig_additions.txt', os.path.join(DESK, '_Kconfig_additions.txt'))

# ---- 2. K230D MicroPython 源码 ----
k230 = [
    ('main.py', os.path.join(BK, '_k230sdcard', 'main.py')),
    ('crack_demo.py', os.path.join(BK, '_k230sdcard', 'crack_demo.py')),
    ('k230_link.py', os.path.join(BK, '_k230sdcard', 'k230_link.py')),
    ('crack_width.py', os.path.join(BK, '_k230x', 'crack_width.py')),
    ('k230_pinprobe.py', os.path.join(BK, '_k230x', 'k230_pinprobe.py')),
    ('K230D_wiring_README.txt', os.path.join(BK, '_k230x', '_README_接线说明.txt')),
]
for arc, p in k230:
    add('k230d/' + arc, p)

# ---- 3. 构建 / 烧录脚本 ----
for name in ('build_alarm.sh', 'build_node.sh', 'build_gw_only.sh',
             'burn_gateway.bat', 'burn_node1.bat', 'burn_node2.bat', 'burn_node3.bat'):
    add('build/' + name, os.path.join(FW, name))

# ---- 4. 串口/打包工具 ----
td = os.path.join(FW, 'tools')
for name in sorted(os.listdir(td)):
    p = os.path.join(td, name)
    if os.path.isfile(p) and name.endswith('.py'):
        add('tools/' + name, p)

# ---- 5. 交接文档 ----
add('BUILD.md', os.path.join(FW, 'tools', 'BUILD.md.src'))

# ---- 写包 ----
files = [(a, p) for a, p in files if os.path.exists(p)]
with zipfile.ZipFile(OUT, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for arc, disk in files:
        z.write(disk, arc)

print('写出 %s' % OUT)
for arc, disk in files:
    print('  %-62s %8d' % (arc.split('/', 1)[1], os.path.getsize(disk)))
print('共 %d 项，包大小 %d，md5 %s' % (
    len(files), os.path.getsize(OUT),
    hashlib.md5(open(OUT, 'rb').read()).hexdigest()))