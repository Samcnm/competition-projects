# -*- coding: utf-8 -*-
import io, os, re, shutil, subprocess, glob

D = r"C:\Users\10989\Desktop\bhm_firmware"
SC = r"C:\Users\10989\AppData\Local\Temp\batcheck"
if os.path.isdir(SC):
    shutil.rmtree(SC, ignore_errors=True)
os.makedirs(SC)

# 这四个 .bat 全都开着 enabledelayedexpansion（端口检测要用 !DETECTED!），
# 于是 echo 行里每一个字面 ! 都会被当成变量定界符：从 ! 开始找到下一个 !
# 之间的内容被吃掉，找不到配对的就把行尾全吞掉。句末单个 ! 也会消失。
# 唯一的转义是 ^^!（延迟展开关着时才用 ^!，这里不适用）。
# 2026-11-06 四个文件一共 9 处中招，包括 "!!! HOW TO TIME THE RESET !!!"
# 这种最关键的小标题——用户点进去整行看不见，而批处理照常往下跑，不报错。
# !VAR! 形式的变量引用是故意的，放行；其余一律要求 ^^!。
VARREF = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


def literal_bangs(ln):
    """返回 echo 行里未被 ^^! 转义、也不是 !VAR! 引用的 ! 个数。"""
    n = 0
    i = 0
    while i < len(ln):
        c = ln[i]
        if c == "^" and i + 2 < len(ln) and ln[i + 1] == "^" and ln[i + 2] == "!":
            i += 3
            continue
        if c == "^":
            i += 2
            continue
        if c == "!":
            m = re.match(r"!([A-Za-z_][A-Za-z0-9_]*)!", ln[i:])
            if m and VARREF.match(m.group(1)):
                i += m.end()
                continue
            n += 1
        i += 1
    return n


report = []
allok = True
for f in sorted(glob.glob(os.path.join(D, "*.bat"))):
    name = os.path.basename(f)
    d = io.open(f, "rb").read()
    na = sum(1 for b in d if b > 127)
    crlf = d.count(b"\r\n"); lf = d.count(b"\n"); bare = lf - crlf
    t = d.decode("ascii")
    lines = t.split("\r\n")

    # 静态扫：echo 行里没被 ^ 保护的 | & < > 会把 echo 拆成管道/重定向。
    # 裸 | 会让 cmd 报"不是内部或外部命令"并当场中断整个批处理——
    # 2026-11-06 burn_node1.bat 就这么"点进去就退"，动态检查只能看到行数少了，
    # 静态检查能直接报出行号，所以两个都要。
    meta = []
    bangs = []
    for n, ln in enumerate(lines, 1):
        if not ln.strip().lower().startswith("echo "):
            continue
        i = 0
        while i < len(ln):
            c = ln[i]
            if c == "^":
                i += 2
                continue
            if c in "|&<>":
                meta.append((n, c, ln.strip()))
                break
            i += 1
        if literal_bangs(ln):
            bangs.append((n, literal_bangs(ln), ln.strip()))

    # build a probe containing ONLY the echo lines, so cmd renders exactly
    # what the user will see, and any swallowed line shows up as a stray file.
    # 探针必须和真文件一样开 enabledelayedexpansion，否则 ! 的坑复现不出来。
    echoes = [ln for ln in lines if ln.strip().lower().startswith("echo ")]
    probe = os.path.join(SC, "probe.bat")
    with io.open(probe, "wb") as fh:
        fh.write(("@echo off\r\nsetlocal enabledelayedexpansion\r\n"
                  + "\r\n".join(echoes) + "\r\n").encode("ascii"))

    before = set(os.listdir(SC))
    r = subprocess.run(["cmd", "/c", probe], capture_output=True)
    after = set(os.listdir(SC))
    stray = sorted(after - before - {"probe.bat"})
    out = r.stdout.decode("ascii", "replace")
    err = r.stderr.decode("ascii", "replace").strip()

    # 行数校验是硬指标：回显行数和 cmd 实际渲染出来的行数对不上 = 有行被吞了
    # （批处理已经断了）。这比"输出里有没有 ^"可靠得多——echo sqrt(ax^^2+...)
    # 本来就该渲染出一个 ^，不算毛病。
    rendered = [l for l in out.split("\r\n") if l.strip() != ""]
    swallowed = len(echoes) - len(rendered)

    ok = (na == 0 and bare == 0 and not stray
          and not meta and not bangs
          and r.returncode == 0 and not err and swallowed == 0)
    if not ok:
        allok = False
    report.append((name, len(d), na, bare, len(echoes), stray, meta, bangs,
                   r.returncode, err, swallowed, ok))

    # stdout 里有不可打印字节时 decode 会留下 U+FFFD，写文件必须放行，
    # 否则校验器自己在"抓到了"的那一刻崩掉，比不抓更难看。
    with io.open(os.path.join(SC, "out_%s.txt" % name.replace(".bat", "")), "w",
                 encoding="ascii", errors="replace") as fh:
        fh.write(out)
        if err:
            fh.write("\n[stderr]\n" + err)

print("%-20s %8s %5s %6s %7s %s" % ("file", "bytes", "nonA", "bareLF", "echoes", "result"))
for name, sz, na, bare, ne, stray, meta, bangs, rc, err, sw, ok in report:
    res = "OK" if ok else "FAIL"
    extra = ""
    if stray:
        extra += " stray=%s" % stray
    if meta:
        extra += " unescaped-meta=%s" % ",".join("%d:%s" % (n, c) for n, c, _ in meta)
    if bangs:
        extra += " bare-bang=%s" % ",".join("%d" % n for n, _, _ in bangs)
    if rc != 0:
        extra += " cmd-exit=%d" % rc
    if err:
        extra += " stderr=%r" % err[:80]
    if sw:
        extra += " swallowed-lines=%d" % sw
    print("%-20s %8d %5d %6d %7d %s%s" % (name, sz, na, bare, ne, res, extra))

if any(m for r in report for m in r[6]):
    print()
    print("unescaped metacharacter lines (| & < > must be written as ^| ^& ^< ^>):")
    for r in report:
        for n, c, ln in r[6]:
            print("  %s:%d  %s  ->  %s" % (r[0], n, c, ln))

if any(b for r in report for b in r[7]):
    print()
    print("unescaped '!' in echo lines -- delayed expansion is ON, write ^^!")
    for r in report:
        for n, k, ln in r[7]:
            print("  %s:%d  (%d)  %s" % (r[0], n, k, ln))

print()
print("ALL FOUR CLEAN" if allok else "*** PROBLEMS ***")
