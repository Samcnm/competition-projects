#!/usr/bin/env python3
"""TCP receiver and browser dashboard for the SmartDesk device."""

import argparse
import base64
import binascii
import io
import json
import socket
import struct
import threading
import time
import zlib
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit

try:
    from PIL import Image
except ImportError:
    Image = None


MAX_LINE_BYTES = 2 * 1024 * 1024
FRAME_MAGIC = b"SDJ1"
FRAME_HEADER_SIZE = 16
MAX_IMAGE_BYTES = 256 * 1024
DISK_SNAPSHOT_INTERVAL = 10
STATE_LOCK = threading.Lock()
FRAME_COND = threading.Condition(STATE_LOCK)
STATE = {
    "connected": False,
    "last_seen": None,
    "last_message": None,
    "pose": {},
    "alert": None,
    "latest_image": None,
    "latest_jpeg": None,
    "frame_seq": 0,
    "snapshot_count": 0,
}
OUTPUT_DIR = Path("received_images")


DASHBOARD_HTML = r"""<!doctype html>
<html lang="zh-CN">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width,initial-scale=1">
  <title>SmartDesk Remote Monitor</title>
  <style>
    :root { color-scheme: dark; font-family: Segoe UI, sans-serif; }
    body { margin: 0; background: #101417; color: #e7edf0; }
    header { padding: 18px 24px; border-bottom: 1px solid #2b363d; }
    h1 { margin: 0; font-size: 22px; }
    main { display: grid; grid-template-columns: minmax(0, 1.4fr) minmax(280px, .6fr); gap: 18px; max-width: 1180px; margin: 18px auto; padding: 0 18px; }
    section { background: #171d21; border: 1px solid #2b363d; border-radius: 6px; padding: 16px; }
    .viewer { min-height: 420px; display: grid; place-items: center; background: #0c1012; }
    #snapshot { display: block; max-width: 100%; max-height: 70vh; object-fit: contain; }
    .empty { display: none; color: #87949b; }
    .metrics { display: grid; grid-template-columns: 1fr 1fr; gap: 10px; }
    .metric { padding: 12px; background: #20282d; border-radius: 4px; }
    .label { color: #91a0a8; font-size: 12px; }
    .value { margin-top: 4px; font-size: 22px; font-weight: 600; }
    .alert { margin-top: 14px; padding: 12px; border-left: 4px solid #3abf78; background: #20282d; }
    .alert.active { border-left-color: #e45757; }
    .meta { margin-top: 14px; color: #91a0a8; font-size: 12px; line-height: 1.7; }
    @media (max-width: 760px) { main { grid-template-columns: 1fr; } .viewer { min-height: 260px; } }
  </style>
</head>
<body>
  <header><h1>SmartDesk Remote Monitor</h1></header>
  <main>
    <section>
      <div class="viewer"><img id="snapshot" src="/stream.mjpg" alt="latest snapshot"><div id="empty" class="empty">Waiting for snapshot...</div></div>
    </section>
    <section>
      <div class="metrics">
        <div class="metric"><div class="label">Connection</div><div id="connection" class="value">Offline</div></div>
        <div class="metric"><div class="label">Focus</div><div id="score" class="value">-</div></div>
        <div class="metric"><div class="label">Posture</div><div id="posture" class="value">-</div></div>
        <div class="metric"><div class="label">Face</div><div id="face" class="value">-</div></div>
      </div>
      <div id="alert" class="alert">No active alert</div>
      <div id="meta" class="meta"></div>
    </section>
  </main>
  <script>
    const $ = id => document.getElementById(id);
    $('snapshot').addEventListener('load', () => {
      $('snapshot').style.display = 'block';
      $('empty').style.display = 'none';
    });
    $('snapshot').addEventListener('error', () => {
      $('snapshot').style.display = 'none';
      $('empty').style.display = 'block';
      setTimeout(() => {
        $('snapshot').src = `/stream.mjpg?retry=${Date.now()}`;
      }, 300);
    });

    async function refresh() {
      try {
        const response = await fetch('/api/state', { cache: 'no-store' });
        const state = await response.json();
        $('connection').textContent = state.connected ? 'Online' : 'Offline';
        $('connection').style.color = state.connected ? '#3abf78' : '#e45757';
        $('score').textContent = state.pose.score ?? '-';
        $('posture').textContent = state.pose.posture ?? '-';
        $('face').textContent = state.pose.faces ?? '-';
        const active = state.alert;
        $('alert').textContent = active ? `${active.name || active.alert} (${active.level || 'alert'})` : 'No active alert';
        $('alert').className = active ? 'alert active' : 'alert';
        $('meta').textContent = `Last data: ${state.last_seen || '-'} | Snapshots: ${state.snapshot_count}`;
      } catch (error) {
        $('connection').textContent = 'Offline';
        $('connection').style.color = '#e45757';
      }
    }
    refresh();
    setInterval(refresh, 150);
  </script>
</body>
</html>"""


def now_text():
    return datetime.now().strftime("%Y-%m-%d %H:%M:%S")


def mark_seen(message_type):
    with STATE_LOCK:
        STATE["connected"] = True
        STATE["last_seen"] = now_text()
        STATE["last_message"] = message_type


def save_snapshot_bytes(frame_id, image):
    if not image.startswith(b"\xff\xd8") or not image.endswith(b"\xff\xd9"):
        print("[snapshot] invalid JPEG markers")
        return

    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    path = OUTPUT_DIR / "latest.jpg"
    # CRC32 already protects the frame on the UART/TCP path.  Keep the hot
    # path in memory and touch the disk only occasionally for a local copy.
    if frame_id % DISK_SNAPSHOT_INTERVAL == 0:
        path.write_bytes(image)
    with FRAME_COND:
        STATE["latest_image"] = str(path)
        STATE["latest_jpeg"] = image
        STATE["frame_seq"] += 1
        STATE["snapshot_count"] += 1
        FRAME_COND.notify_all()
    print("[snapshot] frame=%d (%d bytes)" % (frame_id, len(image)))


def save_snapshot(message):
    encoded = message.get("data", "")
    try:
        image = base64.b64decode(encoded, validate=True)
    except (ValueError, binascii.Error) as exc:
        print("[snapshot] invalid base64:", exc)
        return

    expected = message.get("size")
    if expected is not None and len(image) != int(expected):
        print("[snapshot] size mismatch: got %d, expected %s" % (len(image), expected))
        return
    frame_id = int(message.get("frame_id", 0))
    save_snapshot_bytes(frame_id, image)


def handle_message(message):
    message_type = message.get("type")
    mark_seen(message_type)
    if message_type == "snapshot":
        save_snapshot(message)
    elif message_type == "pose":
        with STATE_LOCK:
            STATE["pose"] = dict(message)
            if not message.get("alert"):
                STATE["alert"] = None
        print("[pose] score=%s posture=%s" % (message.get("score"), message.get("posture")))
    elif message_type == "alert":
        with STATE_LOCK:
            STATE["alert"] = dict(message)
        print("[alert] %s level=%s" % (message.get("name"), message.get("level")))
    else:
        print("[message]", message)


def client_worker(conn, address):
    print("[connect] %s:%s" % address)
    conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    buffer = bytearray()
    try:
        while True:
            data = conn.recv(4096)
            if not data:
                break
            buffer.extend(data)
            if len(buffer) > MAX_LINE_BYTES:
                print("[client] line too large, dropping connection")
                break
            while True:
                if buffer.startswith(FRAME_MAGIC):
                    if len(buffer) < FRAME_HEADER_SIZE:
                        break
                    _, frame_id, size, expected_crc = struct.unpack(">4sIII", buffer[:FRAME_HEADER_SIZE])
                    if size <= 0 or size > MAX_IMAGE_BYTES:
                        del buffer[0]
                        continue
                    if len(buffer) < FRAME_HEADER_SIZE + size:
                        break
                    image = bytes(buffer[FRAME_HEADER_SIZE:FRAME_HEADER_SIZE + size])
                    del buffer[:FRAME_HEADER_SIZE + size]
                    actual_crc = zlib.crc32(image) & 0xffffffff
                    if actual_crc != expected_crc:
                        print("[snapshot] CRC mismatch: got %08x, expected %08x" %
                              (actual_crc, expected_crc))
                        continue
                    mark_seen("snapshot")
                    save_snapshot_bytes(frame_id, image)
                    continue

                if not buffer.startswith(b"{"):
                    candidates = [p for p in (buffer.find(b"{"), buffer.find(FRAME_MAGIC)) if p >= 0]
                    if candidates:
                        del buffer[:min(candidates)]
                        continue
                    keep = len(FRAME_MAGIC) - 1
                    if len(buffer) > keep:
                        del buffer[:-keep]
                    break

                try:
                    end = buffer.index(10)
                except ValueError:
                    magic_pos = buffer.find(FRAME_MAGIC)
                    if magic_pos > 0:
                        del buffer[:magic_pos]
                        continue
                    break
                line = bytes(buffer[:end]).strip()
                del buffer[:end + 1]
                if not line:
                    continue
                try:
                    message = json.loads(line.decode("utf-8"))
                except (UnicodeDecodeError, json.JSONDecodeError) as exc:
                    print("[client] invalid JSON:", exc)
                    continue
                handle_message(message)
    finally:
        conn.close()
        with STATE_LOCK:
            STATE["connected"] = False
        print("[disconnect] %s:%s" % address)


class MonitorHandler(BaseHTTPRequestHandler):
    def log_message(self, format_string, *args):
        return

    def send_bytes(self, data, content_type, status=200):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        request_path = urlsplit(self.path).path
        if request_path == "/":
            self.send_bytes(DASHBOARD_HTML.encode("utf-8"), "text/html; charset=utf-8")
            return
        if request_path == "/api/state":
            with STATE_LOCK:
                state = dict(STATE)
                state.pop("latest_jpeg", None)
                state["pose"] = dict(STATE["pose"])
                state["alert"] = dict(STATE["alert"]) if STATE["alert"] else None
            self.send_bytes(json.dumps(state, ensure_ascii=False).encode("utf-8"), "application/json; charset=utf-8")
            return
        if request_path == "/latest.jpg":
            with STATE_LOCK:
                latest = STATE["latest_jpeg"]
            if latest:
                self.send_bytes(latest, "image/jpeg")
            else:
                self.send_bytes(b"", "image/jpeg", 404)
            return
        if request_path == "/stream.mjpg":
            self.send_response(200)
            self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=frame")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Connection", "close")
            self.end_headers()
            last_seq = -1
            try:
                while True:
                    with FRAME_COND:
                        FRAME_COND.wait_for(lambda: STATE["frame_seq"] > last_seq, timeout=15)
                        frame = STATE["latest_jpeg"]
                        seq = STATE["frame_seq"]
                    if not frame or seq == last_seq:
                        continue
                    self.wfile.write(b"--frame\r\n")
                    self.wfile.write(b"Content-Type: image/jpeg\r\n")
                    self.wfile.write(("Content-Length: %d\r\n\r\n" % len(frame)).encode("ascii"))
                    self.wfile.write(frame)
                    self.wfile.write(b"\r\n")
                    self.wfile.flush()
                    last_seq = seq
            except (BrokenPipeError, ConnectionResetError):
                return
        if request_path == "/health":
            self.send_bytes(b"ok\n", "text/plain; charset=utf-8")
            return
        self.send_bytes(b"not found\n", "text/plain; charset=utf-8", 404)


def tcp_server(host, port):
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as server:
        server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        server.bind((host, port))
        server.listen(5)
        print("[tcp] listening on %s:%d" % (host, port))
        while True:
            conn, address = server.accept()
            threading.Thread(target=client_worker, args=(conn, address), daemon=True).start()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--tcp-host", default="0.0.0.0")
    parser.add_argument("--tcp-port", type=int, default=8086)
    parser.add_argument("--http-host", default="0.0.0.0")
    parser.add_argument("--http-port", type=int, default=8080)
    parser.add_argument("--output", default="received_images")
    args = parser.parse_args()
    global OUTPUT_DIR
    OUTPUT_DIR = Path(args.output)

    http = ThreadingHTTPServer((args.http_host, args.http_port), MonitorHandler)
    threading.Thread(target=http.serve_forever, daemon=True).start()
    print("[http] dashboard on http://0.0.0.0:%d" % args.http_port)
    tcp_server(args.tcp_host, args.tcp_port)


if __name__ == "__main__":
    main()
