# -*- coding: utf-8 -*-
"""重新打包 BHM 源码交接包。源码一律从 SDK 目录现读，文档用更新过的版本。"""
import os, zipfile, hashlib, sys

SRC = r'C:\w\src\application\samples\Farsight'
OUT = r'C:\Users\10989\Desktop\bhm_source_20261106.zip'
ROOT = 'bhm_source_20261106'
OLD = OUT  # 旧包只用来取 Kconfig_additions.txt（它在 SDK 里不存在）
BUILD_MD = r'C:\Users\10989\Desktop\bhm_firmware\tools\BUILD.md.src'

files = []  # (zip内路径, 磁盘绝对路径)

for sub in ('sle_06_bhm_gateway', 'sle_07_bhm_node'):
    d = os.path.join(SRC, sub)
    for name in sorted(os.listdir(d)):
        p = os.path.join(d, name)
        if os.path.isfile(p) and name.lower().endswith(('.c', '.h', '.txt')):
            files.append(('%s/%s/%s' % (ROOT, sub, name), p))

# wifi 子目录（网关的 STA 连接）
wd = os.path.join(SRC, 'sle_06_bhm_gateway', 'wifi')
for name in sorted(os.listdir(wd)):
    p = os.path.join(wd, name)
    if os.path.isfile(p):
        files.append(('%s/sle_06_bhm_gateway/wifi/%s' % (ROOT, name), p))

# Farsight 级 Kconfig（两个样例的注册入口）
files.append(('%s/Kconfig' % ROOT, os.path.join(SRC, 'Kconfig')))
# 更新过的交接文档
files.append(('%s/BUILD.md' % ROOT, BUILD_MD))

# Kconfig 追加块只存在于旧包里（SDK 里没有这个文件），原文抽出；
# 文件名改成纯 ASCII 避免编码坑。旧包被删了也没关系——上一次运行留下的
# _Kconfig_additions.txt 是同一份内容，直接复用。
kc_tmp = os.path.join(os.path.dirname(OUT), '_Kconfig_additions.txt')
if os.path.exists(OLD):
    zo = zipfile.ZipFile(OLD)
    kc_name = [n for n in zo.namelist() if n.endswith('.txt') and 'Kconfig' in n]
    if not kc_name:
        sys.exit('旧包里没有 Kconfig 追加块')
    with open(kc_tmp, 'wb') as f:
        f.write(zo.read(kc_name[0]))
elif not os.path.exists(kc_tmp):
    sys.exit('既没有旧包也没有 _Kconfig_additions.txt，无法重建源码包')
files.append(('%s/Kconfig_additions.txt' % ROOT, kc_tmp))

with zipfile.ZipFile(OUT, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for arc, disk in files:
        z.write(disk, arc)

print('写出 %s' % OUT)
print('%-58s %9s %s' % ('包内路径', '字节', 'md5'))
for arc, disk in files:
    h = hashlib.md5(open(disk, 'rb').read()).hexdigest()[:12]
    print('%-58s %9d %s' % (arc.split('/', 1)[1], os.path.getsize(disk), h))
print('共 %d 项，包大小 %d' % (len(files), os.path.getsize(OUT)))
