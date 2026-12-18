#!/usr/bin/env python3
"""Receive newline-delimited K230D telemetry and snapshot JSON over TCP."""

import argparse
import base64
import binascii
import json
import socket
import threading
from datetime import datetime
from pathlib import Path


MAX_LINE_BYTES = 2 * 1024 * 1024


def save_snapshot(message, output_dir):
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
    if not image.startswith(b"\xff\xd8") or not image.endswith(b"\xff\xd9"):
        print("[snapshot] invalid JPEG markers")
        return

    output_dir.mkdir(parents=True, exist_ok=True)
    frame_id = int(message.get("frame_id", 0))
    stamp = datetime.now().strftime("%Y%m%d_%H%M%S_%f")[:-3]
    path = output_dir / ("frame_%s_%04d.jpg" % (stamp, frame_id))
    path.write_bytes(image)
    print("[snapshot] saved %s (%d bytes) alert=%s" %
          (path, len(image), message.get("alert", "")))


def handle_message(message, output_dir):
    msg_type = message.get("type")
    if msg_type == "snapshot":
        save_snapshot(message, output_dir)
    elif msg_type == "pose":
        print("[pose] score=%s posture=%s pitch=%s yaw=%s" %
              (message.get("score"), message.get("posture"),
               message.get("pitch"), message.get("yaw")))
    elif msg_type == "alert":
        print("[alert] %s level=%s" %
              (message.get("name"), message.get("level")))
    else:
        print("[message]", message)


def client_worker(conn, address, output_dir):
    print("[connect] %s:%s" % address)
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
                try:
                    end = buffer.index(10)
                except ValueError:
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
                handle_message(message, output_dir)
    finally:
        conn.close()
        print("[disconnect] %s:%s" % address)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--host", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=8086)
    parser.add_argument("--output", default="received_images")
    args = parser.parse_args()
    output_dir = Path(args.output)

    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as server:
        server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        server.bind((args.host, args.port))
        server.listen(5)
        print("[listen] %s:%d -> %s" % (args.host, args.port, output_dir))
        while True:
            conn, address = server.accept()
            thread = threading.Thread(
                target=client_worker,
                args=(conn, address, output_dir),
                daemon=True,
            )
            thread.start()


if __name__ == "__main__":
    main()
