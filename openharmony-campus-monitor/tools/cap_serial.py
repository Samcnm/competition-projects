import serial, sys, time, collections

PORT = sys.argv[3] if len(sys.argv) > 3 else "COM6"
# 配置里 CONFIG_LOG_UART_BAUDRATE=921600，但板子实测就是 115200：
# 115200 抓到 100% 可打印 ASCII，921600 只有 0x00/0x80 两种字节。
BAUD = int(sys.argv[4]) if len(sys.argv) > 4 else 115200
SECS = float(sys.argv[1]) if len(sys.argv) > 1 else 90
OUT = sys.argv[2] if len(sys.argv) > 2 else "gw_tls.txt"

for stream in (sys.stdout, sys.stderr):
    try:
        stream.reconfigure(errors="replace")
    except (AttributeError, ValueError):
        pass

ser = serial.Serial(PORT, BAUD, timeout=0.2)
buf = bytearray()
end = time.time() + SECS
while time.time() < end:
    buf += ser.read(4096)
ser.close()

# Raw bytes only. Decoding here destroys data when the baud is wrong --
# every non-ASCII byte would silently become U+FFFD.
with open(OUT, "wb") as f:
    f.write(buf)

n = len(buf)
print(f"captured {n} bytes -> {OUT} (raw, baud {BAUD}, port {PORT})")
if n == 0:
    print("NOTHING RECEIVED. Wrong port, or board is not printing.")
    sys.exit(0)

c = collections.Counter(buf)
printable = sum(1 for b in buf if 32 <= b < 127 or b in (10, 13, 9))
print(f"distinct byte values: {len(c)} / 256   top: {c.most_common(8)}")
print(f"printable-ascii ratio: {printable}/{n} = {printable / n:.1%}")
if printable / n > 0.9:
    print("--- looks like clean text, baud is right ---")
else:
    print("--- NOT clean text, baud/port is wrong ---")
print("first 96 bytes:")
for i in range(0, min(96, n), 16):
    print(f"  {i:04x}  {bytes(buf[i:i + 16]).hex(' ')}")
