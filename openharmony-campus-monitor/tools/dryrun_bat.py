# -*- coding: utf-8 -*-
import io, os, glob, subprocess, shutil

SRC = r"C:\Users\10989\Desktop\bhm_firmware"
WORK = r"C:\Users\10989\AppData\Local\Temp\batdry"
STUB = os.path.join(WORK, "stub_burn.bat")

if os.path.isdir(WORK):
    shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
io.open(STUB, "wb").write(b"@echo off\r\necho [DRYRUN] burn tool args: %*\r\n")

res = []
for f in sorted(glob.glob(os.path.join(SRC, "*.bat"))):
    name = os.path.basename(f)
    dry = os.path.join(WORK, "dry_" + name)
    t = io.open(f, "rb").read().decode("ascii")
    # 烧录工具换成存根；所有 pause（含缩进的）整行删掉；set /p 换成直接赋值，
    # 喂 COM9（这台机器上确实是活口，否则 PORTOK 那道注册表检查会拦下来）
    t = t.replace(r"C:\HiSpark Studio\tools\BurnToolCmd\BurnToolCmd.exe", STUB)
    t = "\r\n".join("" if ln.strip().lower() == "pause" else ln
                    for ln in t.split("\r\n"))
    t = t.replace("set /p PORT=", 'set "PORT=COM9" & echo AUTO-PORT:')
    io.open(dry, "wb").write(t.encode("ascii"))

    p = subprocess.run(["cmd", "/c", dry], capture_output=True,
                       input=b"\r\n\r\n\r\n\r\n")
    out = p.stdout
    err = p.stderr
    # 每次演练都该以存根那行收尾；缺了它说明中途断了
    tail_ok = b"[DRYRUN] burn tool args:" in out
    rc_ok = (p.returncode == 0)
    err_ok = (err.strip() == b"")
    # cmd 中文本地化消息：说明有 echo 行被延迟展开吞成裸 echo
    zh = [l for l in out.split(b"\r\n")
          if any(b > 127 for b in l)]
    res.append((name, len(out), tail_ok, rc_ok, err_ok, zh, err[:120]))

lines = []
for name, n, t, r, e, zh, err in res:
    ok = t and r and e and not zh
    lines.append("%-20s out=%-6d %s%s%s%s" % (
        name, n,
        "burn-stub-reached " if t else "ABORTED ",
        "rc0 " if r else "rc!=0 ",
        "stderr-clean " if e else "STDERR ",
        "" if not zh else "GBK-OUTPUT=%r" % zh))
    lines.append("    => %s" % ("OK" if ok else "FAIL"))
io.open(os.path.join(WORK, "summary.txt"), "w", encoding="utf-8").write("\n".join(lines))
print("\n".join(lines))
