#####################################################################################################
# @file         smart_desk_vision.py
# @brief        智能桌面视觉 — 人脸姿态+专注度+坐姿+异常检测+拍照上传
#####################################################################################################

from libs.PipeLine import PipeLine, ScopedTiming
from libs.AIBase import AIBase
from libs.AI2D import Ai2d
import os
import ujson
from media.media import *
from media.sensor import *
import nncase_runtime as nn
import ulab.numpy as np
import time
import image
import aidemo
import gc
import sys
import math
import ubinascii
import machine
from machine import Pin, FPIOA, UART


def ALIGN_UP(x, align):
    return ((x + align - 1) // align) * align


def _uart_discard(uart):
    try:
        if uart.any():
            uart.read()
    except Exception:
        pass


def _esp_command(uart, command, wait_ms=500):
    _uart_discard(uart)
    uart.write(command + b"\r\n")
    time.sleep_ms(wait_ms)
    response = uart.read()
    return response if response else b""


def esp_connect(uart):
    """Put the ESP8266 in TCP transparent mode after every power-up."""
    start_command = (b'AT+CIPSTART="TCP","' + ESP_REMOTE_HOST.encode() +
                     b'",' + str(ESP_REMOTE_PORT).encode())
    for attempt in range(1, ESP_CONNECT_RETRIES + 1):
        try:
            print("[ESP] connect %d/%d" % (attempt, ESP_CONNECT_RETRIES))
            time.sleep_ms(1200)
            uart.write(b"+++")
            time.sleep_ms(1200)
            _uart_discard(uart)
            _esp_command(uart, b"AT", 300)
            _esp_command(uart, b"AT+CIPCLOSE", 500)
            _esp_command(uart, b"AT+CIPMODE=0", 500)
            _esp_command(uart, b"AT+CIPMODE=1", 500)
            response = _esp_command(uart, start_command, 4000)
            if b"ERROR" in response and b"ALREADY" not in response:
                raise RuntimeError("CIPSTART failed: %s" % response)
            response = _esp_command(uart, b"AT+CIPSEND", 1500)
            if b">" in response:
                print("[ESP] TCP transparent ready")
                return True
            raise RuntimeError("CIPSEND failed: %s" % response)
        except Exception as e:
            print("[ESP] retry:", e)
            time.sleep_ms(1500)
    print("[ESP] not connected; retrying in background")
    return False


class Button():
    def __init__(self, fpioa, pinx, valid=0):
        fpioa.set_function(pinx, fpioa.GPIO0 + pinx)
        pull = Pin.PULL_UP if valid == 0 else Pin.PULL_DOWN
        self.pin = Pin(pinx, Pin.IN, pull=pull, drive=7)
        self.valid = valid

    def is_pressing(self):
        return True if self.pin.value() == self.valid else False


# ══════════════════════════════════════════════════════════════
#  配置
# ══════════════════════════════════════════════════════════════

FACE_DET_KMODEL = "/sdcard/examples/kmodel/face_detection_320.kmodel"
FACE_LANDMARK_KMODEL = "/sdcard/examples/kmodel/face_landmark.kmodel"
FACE_POSE_KMODEL = "/sdcard/examples/kmodel/face_pose.kmodel"
ANCHORS_PATH = "/sdcard/examples/utils/prior_data_320.bin"

DET_INPUT_SIZE = [320, 320]
LANDMARK_INPUT_SIZE = [192, 192]
POSE_INPUT_SIZE = [120, 120]
CONFIDENCE_THRESHOLD = 0.5
NMS_THRESHOLD = 0.2
ANCHOR_LEN = 4200
DET_DIM = 4
RGB888P_SIZE = [1280, 960]
DISPLAY_SIZE = [640, 480]
# High-speed link for the ESP8266 transparent TCP bridge.  The ESP8266 must
# be configured with AT+UART_DEF=921600,8,1,0,0 before this firmware starts.
UART_BAUDRATE = 921600
SNAPSHOT_INTERVAL_MS = 100
# Flow-first monitoring profile.  AI still runs on the full sensor frame;
# this only reduces the JPEG payload sent through the UART bridge.
STREAM_JPEG_QUALITY = 18
# The ESP8266 module is more reliable with smaller transparent-mode writes.
# This trades a little throughput for a clean stream without CRC bursts.
UART_CHUNK_DELAY_MS = 1
UART_CHUNK_SIZE = 128
UART_POST_FRAME_DELAY_MS = 0
STREAM_CHANNEL = 1
STREAM_WIDTH = 640
STREAM_HEIGHT = 480
POSE_INTERVAL_MS = 250
SNAPSHOT_TMP_PATH = "/sdcard/smartdesk_snapshot.jpg"
ESP_REMOTE_HOST = "10.55.90.127"
ESP_REMOTE_PORT = 8086
ESP_CONNECT_RETRIES = 5

LEFT_EYE_IDX = [35, 36, 33, 37, 39, 42, 40, 41]
RIGHT_EYE_IDX = [89, 90, 87, 91, 93, 96, 94, 95]
POSTURE_NAMES = {0: "Normal", 1: "Head Tilt", 2: "Slouch", 3: "Tilting"}


# ══════════════════════════════════════════════════════════════
#  FaceDetApp
# ══════════════════════════════════════════════════════════════

class FaceDetApp(AIBase):
    def __init__(self, kmodel_path, model_input_size, anchors, conf, nms, rgb_size, disp_size):
        super().__init__(kmodel_path, model_input_size, rgb_size, 0)
        self.model_input_size = model_input_size
        self.confidence_threshold = conf
        self.nms_threshold = nms
        self.anchors = anchors
        self.rgb888p_size = [ALIGN_UP(rgb_size[0], 16), rgb_size[1]]
        self.display_size = [ALIGN_UP(disp_size[0], 16), disp_size[1]]
        self.ai2d = Ai2d(0)
        self.ai2d.set_ai2d_dtype(nn.ai2d_format.NCHW_FMT, nn.ai2d_format.NCHW_FMT, np.uint8, np.uint8)

    def config_preprocess(self, input_size=None):
        with ScopedTiming("det", 0):
            s = input_size if input_size else self.rgb888p_size
            self.ai2d.pad(self.get_pad_param(), 0, [104, 117, 123])
            self.ai2d.resize(nn.interp_method.tf_bilinear, nn.interp_mode.half_pixel)
            self.ai2d.build([1, 3, s[1], s[0]], [1, 3, self.model_input_size[1], self.model_input_size[0]])

    def postprocess(self, results):
        with ScopedTiming("det_post", 0):
            res = aidemo.face_det_post_process(
                self.confidence_threshold, self.nms_threshold,
                self.model_input_size[0], self.anchors,
                self.rgb888p_size, results)
            return res[0] if len(res) > 0 else []

    def get_pad_param(self):
        dst_w, dst_h = self.model_input_size
        ratio = min(dst_w / self.rgb888p_size[0], dst_h / self.rgb888p_size[1])
        new_w = int(ratio * self.rgb888p_size[0])
        new_h = int(ratio * self.rgb888p_size[1])
        dw = (dst_w - new_w) / 2
        dh = (dst_h - new_h) / 2
        return [0, 0, 0, 0, 0, int(round(dh * 2 + 0.1)), 0, int(round(dw * 2 - 0.1))]


# ══════════════════════════════════════════════════════════════
#  FaceLandMarkApp
# ══════════════════════════════════════════════════════════════

class FaceLandMarkApp(AIBase):
    def __init__(self, kmodel_path, model_input_size, rgb_size, disp_size):
        super().__init__(kmodel_path, model_input_size, rgb_size, 0)
        self.model_input_size = model_input_size
        self.rgb888p_size = [ALIGN_UP(rgb_size[0], 16), rgb_size[1]]
        self.display_size = [ALIGN_UP(disp_size[0], 16), disp_size[1]]
        self.matrix_dst = None
        self.ai2d = Ai2d(0)
        self.ai2d.set_ai2d_dtype(nn.ai2d_format.NCHW_FMT, nn.ai2d_format.NCHW_FMT, np.uint8, np.uint8)

    def config_preprocess(self, det, input_size=None):
        with ScopedTiming("lm", 0):
            s = input_size if input_size else self.rgb888p_size
            self.matrix_dst = self.get_affine_matrix(det)
            m = [self.matrix_dst[0][0], self.matrix_dst[0][1], self.matrix_dst[0][2],
                 self.matrix_dst[1][0], self.matrix_dst[1][1], self.matrix_dst[1][2]]
            self.ai2d.affine(nn.interp_method.cv2_bilinear, 0, 0, 127, 1, m)
            self.ai2d.build([1, 3, s[1], s[0]], [1, 3, self.model_input_size[1], self.model_input_size[0]])

    def postprocess(self, results):
        with ScopedTiming("lm_post", 0):
            pred = results[0].flatten()
            half = self.model_input_size[0] // 2
            for i in range(len(pred)):
                pred[i] += (pred[i] + 1) * half
            inv = aidemo.invert_affine_transform(self.matrix_dst).flatten()
            half_out = len(pred) // 2
            for k in range(half_out):
                x, y = pred[k * 2], pred[k * 2 + 1]
                pred[k * 2] = x * inv[0] + y * inv[1] + inv[2]
                pred[k * 2 + 1] = x * inv[3] + y * inv[4] + inv[5]
            return pred

    def get_affine_matrix(self, bbox):
        x1, y1, w, h = map(lambda x: int(round(x, 0)), bbox[:4])
        s = self.model_input_size[0] / (max(w, h) * 1.5)
        cx = (x1 + w / 2) * s
        cy = (y1 + h / 2) * s
        half = self.model_input_size[0] / 2
        m = np.zeros((2, 3), dtype=np.float)
        m[0, 0] = s
        m[0, 2] = half - cx
        m[1, 1] = s
        m[1, 2] = half - cy
        return m


# ══════════════════════════════════════════════════════════════
#  FacePoseApp
# ══════════════════════════════════════════════════════════════

class FacePoseApp(AIBase):
    def __init__(self, kmodel_path, model_input_size, rgb_size, disp_size):
        super().__init__(kmodel_path, model_input_size, rgb_size, 0)
        self.model_input_size = model_input_size
        self.rgb888p_size = [ALIGN_UP(rgb_size[0], 16), rgb_size[1]]
        self.display_size = [ALIGN_UP(disp_size[0], 16), disp_size[1]]
        self.ai2d = Ai2d(0)
        self.ai2d.set_ai2d_dtype(nn.ai2d_format.NCHW_FMT, nn.ai2d_format.NCHW_FMT, np.uint8, np.uint8)

    def config_preprocess(self, det, input_size=None):
        with ScopedTiming("pose", 0):
            s = input_size if input_size else self.rgb888p_size
            m = self.get_affine_matrix(det)
            self.ai2d.affine(nn.interp_method.cv2_bilinear, 0, 0, 127, 1, m)
            self.ai2d.build([1, 3, s[1], s[0]], [1, 3, self.model_input_size[1], self.model_input_size[0]])

    def postprocess(self, results):
        with ScopedTiming("pose_post", 0):
            R = results[0][0][:3, :3].copy()
            sy = np.sqrt(R[0, 0] ** 2 + R[1, 0] ** 2)
            if sy < 1e-6:
                pitch = np.arctan2(-R[1, 2], R[1, 1]) * 180 / np.pi
                yaw = np.arctan2(-R[2, 0], sy) * 180 / np.pi
                roll = 0
            else:
                pitch = np.arctan2(R[2, 1], R[2, 2]) * 180 / np.pi
                yaw = np.arctan2(-R[2, 0], sy) * 180 / np.pi
                roll = np.arctan2(R[1, 0], R[0, 0]) * 180 / np.pi
            return [pitch, yaw, roll]

    def get_affine_matrix(self, bbox):
        factor = 2.7
        x1, y1, w, h = map(lambda x: int(round(x, 0)), bbox[:4])
        edge = self.model_input_size[1]
        td = edge / 2.0
        cx, cy = x1 + w / 2.0, y1 + h / 2.0
        me = factor * max(w, h)
        scale = edge * 2.0 / me
        return [scale, 0, td - scale * cx, 0, scale, td - scale * cy]


# ══════════════════════════════════════════════════════════════
#  EAR 眨眼检测
# ══════════════════════════════════════════════════════════════

def compute_ear(lm):
    def eye_ear(idx, l):
        pts = [(l[i * 2], l[i * 2 + 1]) for i in idx]
        v1 = math.sqrt((pts[1][0] - pts[7][0]) ** 2 + (pts[1][1] - pts[7][1]) ** 2)
        v2 = math.sqrt((pts[2][0] - pts[6][0]) ** 2 + (pts[2][1] - pts[6][1]) ** 2)
        h = math.sqrt((pts[0][0] - pts[4][0]) ** 2 + (pts[0][1] - pts[4][1]) ** 2)
        return 0.3 if h < 1 else (v1 + v2) / (2.0 * h)
    return (eye_ear(LEFT_EYE_IDX, lm) + eye_ear(RIGHT_EYE_IDX, lm)) / 2.0


# ══════════════════════════════════════════════════════════════
#  FocusScorer 专注度评分
# ══════════════════════════════════════════════════════════════

class FocusScorer:
    def __init__(self):
        self._score = 50.0
        self._history = []
        self._blinks = []
        self._last_ear = 0.3
        self._counting = False

    def update(self, euler, ear, present):
        if not present:
            self._score *= 0.7
            return max(0, self._score)
        p, y, r = euler
        ds = max(0, 100 * (1 - min(1.0, max(0, abs(y) - 15) / 60 + max(0, abs(p) - 15) / 45)))
        self._history.append((p, y))
        if len(self._history) > 30:
            self._history.pop(0)
        ss = 80.0
        if len(self._history) >= 3:
            ps = [h[0] for h in self._history]
            ys = [h[1] for h in self._history]
            n = len(ps)
            mp = sum(ps) / n
            my = sum(ys) / n
            sp = math.sqrt(sum((v - mp) ** 2 for v in ps) / (n - 1))
            sy = math.sqrt(sum((v - my) ** 2 for v in ys) / (n - 1))
            ss = max(0, 100 - (sp + sy) / 2 * 5)
        now = time.ticks_ms()
        if self._last_ear > 0.20 and ear < 0.15:
            self._counting = True
        elif self._counting and ear > 0.20:
            self._blinks.append(now)
            self._counting = False
        self._last_ear = ear
        self._blinks = [t for t in self._blinks if t > now - 60000]
        bpm = len(self._blinks)
        bs = 100 if 10 <= bpm <= 25 else 70 if bpm < 5 else max(0, 100 - (bpm - 30) * 3) if bpm > 30 else 85
        raw = ds * 0.45 + ss * 0.30 + bs * 0.10 + 100 * 0.15
        self._score = 0.3 * raw + 0.7 * self._score
        return max(0, min(100, self._score))


# ══════════════════════════════════════════════════════════════
#  PostureDetector 坐姿检测
# ══════════════════════════════════════════════════════════════

class PostureDetector:
    def __init__(self):
        self._hist = []
        self._last = 0
        self._start = time.ticks_ms()

    def update(self, p, y, r, fy=None):
        self._hist.append((p, y, r))
        if len(self._hist) > 10:
            self._hist.pop(0)
        n = len(self._hist)
        ap = sum(h[0] for h in self._hist) / n
        ay = sum(h[1] for h in self._hist) / n
        ar = sum(h[2] for h in self._hist) / n
        ps = 0
        if ap > 25 and fy and fy > 0.50:
            ps = 2
        elif ap > 35:
            ps = 2
        elif abs(ap) > 15:
            ps = 1
        if ps == 0 and abs(ar) > 18:
            ps = 3
        now = time.ticks_ms()
        if ps != self._last:
            self._start = now
            self._last = ps
        return {"posture": ps, "name": POSTURE_NAMES.get(ps, "?"), "duration": time.ticks_diff(now, self._start)}


# ══════════════════════════════════════════════════════════════
#  AnomalyDetector 异常检测
# ══════════════════════════════════════════════════════════════

class AnomalyDetector:
    def __init__(self):
        self._tilt_start = None
        self._low_start = None
        self._leave_start = None
        self._yawns = []
        self._last_snap = 0

    def check(self, has_face, euler, score, posture, ear, ts):
        alerts = []

        # 离开座位
        if not has_face:
            if not self._leave_start:
                self._leave_start = ts
            elif ts - self._leave_start > 120000:
                alerts.append({"type": "leave", "name": "Leave Seat", "level": "low"})
        else:
            self._leave_start = None

        if not has_face:
            return alerts

        # 趴桌
        if posture["posture"] == 2:
            alerts.append({"type": "slouch", "name": "Slouching", "level": "high"})

        # 低头过久
        if posture["posture"] == 1:
            if not self._tilt_start:
                self._tilt_start = ts
            elif ts - self._tilt_start > 180000:
                alerts.append({"type": "head_tilt", "name": "Head Tilt Too Long", "level": "medium"})
        else:
            self._tilt_start = None

        # 专注度低
        if score < 30:
            if not self._low_start:
                self._low_start = ts
            elif ts - self._low_start > 300000:
                alerts.append({"type": "low_focus", "name": "Low Focus", "level": "medium"})
        else:
            self._low_start = None

        # 打哈欠频繁
        if ear < 0.12:
            self._yawns.append(ts)
            self._yawns = [t for t in self._yawns if t > ts - 600000]
            if len(self._yawns) >= 5:
                alerts.append({"type": "yawn", "name": "Frequent Yawning", "level": "low"})

        return alerts

    def need_snapshot(self, alerts, ts):
        if not alerts:
            return False
        if ts - self._last_snap < 30000:
            return False
        for a in alerts:
            if a["level"] in ["high", "medium"]:
                self._last_snap = ts
                return True
        return False


def encode_snapshot_jpeg(snapshot_img, quality):
    """Return JPEG bytes across CanMV firmware image return types."""
    try:
        encoded = snapshot_img.compress(quality=quality)
        jpeg = bytes(encoded)
        if jpeg.startswith(b"\xff\xd8") and jpeg.endswith(b"\xff\xd9"):
            return jpeg
    except Exception:
        pass

    # Some CanMV builds return an Image wrapper from compress(). Saving and
    # reading the JPEG uses the stable Image API and gives us a real buffer.
    snapshot_img.save(SNAPSHOT_TMP_PATH, quality=quality)
    with open(SNAPSHOT_TMP_PATH, "rb") as f:
        return f.read()


# ══════════════════════════════════════════════════════════════
#  主程序
# ══════════════════════════════════════════════════════════════

if __name__ == "__main__":
    print("[SmartDesk] init...")
    fpioa = FPIOA()
    btn = Button(fpioa, 34, 0)

    # UART
    uart = None
    uart_ready = False
    try:
        fpioa.set_function(40, FPIOA.UART1_TXD)
        fpioa.set_function(41, FPIOA.UART1_RXD)
        uart = UART(UART.UART1, baudrate=UART_BAUDRATE,
                     bits=UART.EIGHTBITS, parity=UART.PARITY_NONE,
                     stop=UART.STOPBITS_ONE)
        print("[UART] OK")
    except Exception as e:
        print("[UART] skip:", e)

    if uart:
        uart_ready = esp_connect(uart)

    gc.collect()

    # 加载模型
    print("[1/5] anchors...")
    anchors = np.fromfile(ANCHORS_PATH, dtype=np.float).reshape((ANCHOR_LEN, DET_DIM))

    print("[2/5] pipeline...")
    sensor = Sensor(width=1280, height=960)
    stream_channel = 0
    try:
        # Keep channel 0 at full resolution for AI and use a lightweight VGA
        # channel for the remote monitor. Some firmware builds do not keep
        # the secondary channel after PipeLine.create(), so the send path
        # below has a guarded fallback to channel 0.
        sensor.reset()
        sensor.set_framesize(Sensor.VGA, chn=STREAM_CHANNEL)
        sensor.set_pixformat(Sensor.RGB565, chn=STREAM_CHANNEL)
        stream_channel = STREAM_CHANNEL
        print("[CAM] stream channel %d: %dx%d" %
              (STREAM_CHANNEL, STREAM_WIDTH, STREAM_HEIGHT))
    except Exception as e:
        print("[CAM] VGA channel unavailable:", e)
    pl = PipeLine(rgb888p_size=RGB888P_SIZE, display_size=DISPLAY_SIZE, display_mode="lcd")
    pl.create(sensor=sensor)

    print("[3/5] face det...")
    face_det = FaceDetApp(FACE_DET_KMODEL, DET_INPUT_SIZE, anchors,
                          CONFIDENCE_THRESHOLD, NMS_THRESHOLD,
                          RGB888P_SIZE, DISPLAY_SIZE)
    face_det.config_preprocess()

    print("[4/5] landmark...")
    face_lm = FaceLandMarkApp(FACE_LANDMARK_KMODEL, LANDMARK_INPUT_SIZE,
                               RGB888P_SIZE, DISPLAY_SIZE)

    print("[5/5] pose...")
    face_pose = FacePoseApp(FACE_POSE_KMODEL, POSE_INPUT_SIZE,
                             RGB888P_SIZE, DISPLAY_SIZE)

    scorer = FocusScorer()
    posture_det = PostureDetector()
    anomaly_det = AnomalyDetector()

    gc.collect()
    print("[SmartDesk] started!")
    print("[BTN] K0 (GPIO34) ready - press to return menu")

    frame_count = 0
    last_send = time.ticks_ms()
    last_alert_send = time.ticks_ms()
    t_start = time.ticks_ms()
    flash_until = 0  # 闪光结束时间
    last_score = 50  # 保留上次专注度分数
    last_posture = "Normal"  # 保留上次坐姿
    snapshot_id = 0
    last_periodic_snapshot = time.ticks_ms()
    last_esp_retry = time.ticks_ms() - 5000

    try:
        while True:
            os.exitpoint()
            img = pl.get_frame()
            now = time.ticks_ms()

            if uart and uart_ready:
                try:
                    if uart.any():
                        status = uart.read()
                        if status and (b"CLOSED" in status or b"ERROR" in status):
                            print("[ESP] link status:", status)
                            uart_ready = False
                except Exception as e:
                    print("[ESP] read error:", e)
                    uart_ready = False

            if uart and not uart_ready and time.ticks_diff(now, last_esp_retry) > 5000:
                uart_ready = esp_connect(uart)
                last_esp_retry = time.ticks_ms()

            # ===== 检测 =====
            det_boxes = face_det.run(img)
            num_faces = len(det_boxes) if det_boxes else 0
            has_face = num_faces > 0

            euler = [0, 0, 0]
            ear_val = 0.3
            score = last_score  # 使用上次的分数
            ps = {"posture": 0, "name": last_posture, "duration": 0}
            x, y, w, h = 0, 0, 0, 0

            if has_face:
                det = det_boxes[0]
                face_lm.config_preprocess(det)
                landmarks = face_lm.run(img)
                face_pose.config_preprocess(det)
                euler = face_pose.run(img)
                ear_val = compute_ear(landmarks)
                score = scorer.update(euler, ear_val, True)
                last_score = score  # 保存分数
                x, y, w, h = map(lambda v: int(round(v, 0)), det[:4])
                fy = (y + h / 2) / RGB888P_SIZE[1]
                ps = posture_det.update(euler[0], euler[1], euler[2], fy)
                last_posture = ps["name"]  # 保存坐姿
            else:
                scorer.update([0, 0, 0], 0.3, False)
                # 无人脸时分数缓慢下降
                last_score = max(0, last_score - 0.5)

            # ===== 异常检测 =====
            gc.collect()  # 回收内存准备检测
            alerts = anomaly_det.check(has_face, euler, score, ps, ear_val, now)

            # 发送报警
            if alerts and uart_ready and time.ticks_diff(now, last_alert_send) > 5000:
                for a in alerts:
                    msg = ujson.dumps({
                        "type": "alert",
                        "alert": a["type"],
                        "name": a["name"],
                        "level": a["level"],
                        "score": round(score, 0),
                        "posture": ps["name"],
                        "pitch": round(euler[0], 1),
                        "yaw": round(euler[1], 1)
                    }) + "\n"
                    uart.write(msg)
                    print("[ALERT] %s %s" % (a["level"], a["name"]))
                last_alert_send = now

            # 定时/异常抓拍。定时抓拍让远程页面持续有现场画面。
            snapshot_by_alert = anomaly_det.need_snapshot(alerts, now)
            snapshot_by_timer = time.ticks_diff(now, last_periodic_snapshot) > SNAPSHOT_INTERVAL_MS
            if uart_ready and (snapshot_by_alert or snapshot_by_timer):
                try:
                    if snapshot_by_alert:
                        snapshot_alert = alerts[0]["type"]
                        snapshot_name = alerts[0]["name"]
                        snapshot_kind = "alert"
                        jpeg_quality = 18
                    else:
                        snapshot_alert = "periodic"
                        snapshot_name = "Periodic Snapshot"
                        snapshot_kind = "periodic"
                        jpeg_quality = 14

                    # Capture the low-resolution stream channel when the
                    # firmware kept it alive; fall back to the AI channel if
                    # this board build only exposes channel 0.
                    if stream_channel:
                        try:
                            snapshot_img = sensor.snapshot(chn=stream_channel)
                        except Exception as e:
                            print("[CAM] stream channel fallback:", e)
                            stream_channel = 0
                            snapshot_img = sensor.snapshot()
                    else:
                        snapshot_img = sensor.snapshot()
                    # Keep the capture path compatible with this CanMV image
                    # build, which does not expose Image.resize().
                    jpeg = encode_snapshot_jpeg(snapshot_img, STREAM_JPEG_QUALITY)
                    del snapshot_img
                    snapshot_id = (snapshot_id + 1) & 0xffff
                    # Binary frame: magic + frame id + size + CRC32 + JPEG.
                    # This avoids Base64 overhead and lets the receiver reject
                    # a damaged frame instead of displaying a broken image.
                    jpeg_crc = ubinascii.crc32(jpeg)
                    frame_header = b"SDJ1" + bytes([
                        (snapshot_id >> 24) & 0xff,
                        (snapshot_id >> 16) & 0xff,
                        (snapshot_id >> 8) & 0xff,
                        snapshot_id & 0xff,
                        (len(jpeg) >> 24) & 0xff,
                        (len(jpeg) >> 16) & 0xff,
                        (len(jpeg) >> 8) & 0xff,
                        len(jpeg) & 0xff,
                        (jpeg_crc >> 24) & 0xff,
                        (jpeg_crc >> 16) & 0xff,
                        (jpeg_crc >> 8) & 0xff,
                        jpeg_crc & 0xff,
                    ])
                    uart.write(frame_header)
                    # Pace the stream so the ESP8266 AT firmware does not
                    # overrun its UART receive buffer.
                    chunk_size = UART_CHUNK_SIZE
                    for i in range(0, len(jpeg), chunk_size):
                        chunk = jpeg[i:i+chunk_size]
                        uart.write(chunk)
                        time.sleep_ms(UART_CHUNK_DELAY_MS)
                    time.sleep_ms(UART_POST_FRAME_DELAY_MS)
                    del jpeg
                    if snapshot_by_timer:
                        last_periodic_snapshot = time.ticks_ms()
                    flash_until = now + 1000  # 闪光持续1秒
                    print("[SNAPSHOT] sent: %s" % snapshot_name)
                except Exception as e:
                    print("[SNAPSHOT] error:", e)
                    if snapshot_by_timer:
                        last_periodic_snapshot = time.ticks_ms()
                    gc.collect()

            # ===== 定时数据上报 =====
            if uart_ready and time.ticks_diff(now, last_send) > POSE_INTERVAL_MS:
                msg = ujson.dumps({
                    "type": "pose",
                    "pitch": round(euler[0], 1),
                    "yaw": round(euler[1], 1),
                    "roll": round(euler[2], 1),
                    "score": round(score, 0),
                    "ear": round(ear_val, 2),
                    "posture": ps["name"],
                    "alert": len(alerts) > 0
                }) + "\n"
                uart.write(msg)
                last_send = now

            # ===== 绘制显示 =====
            pl.osd_img.clear()
            dnp = np.zeros((DISPLAY_SIZE[1], DISPLAY_SIZE[0], 4), dtype=np.uint8)
            di = image.Image(DISPLAY_SIZE[0], DISPLAY_SIZE[1], image.ARGB8888,
                             alloc=image.ALLOC_REF, data=dnp)

            # 人脸框 (画所有人脸)
            if has_face:
                sx = DISPLAY_SIZE[0] / RGB888P_SIZE[0]
                sy = DISPLAY_SIZE[1] / RGB888P_SIZE[1]
                for i, det in enumerate(det_boxes):
                    dx, dy, dw, dh = map(lambda v: int(round(v, 0)), det[:4])
                    x1, y1 = int(dx * sx), int(dy * sy)
                    x2, y2 = int((dx + dw) * sx), int((dy + dh) * sy)
                    box_color = (255, 0, 0, 255) if alerts else (0, 255, 0, 255)
                    di.draw_rectangle(x1, y1, x2 - x1, y2 - y1, color=box_color, thickness=2)
                    # 标注人脸编号
                    if num_faces > 1:
                        di.draw_string_advanced(x1, y1 - 20, 16, "#%d" % (i + 1), color=(255, 255, 0, 255))

            # 信息面板
            di.draw_string_advanced(10, 10, 22, "Smart Desk Vision", color=(0, 255, 255, 255))

            # 人脸数量 (多人警告)
            if num_faces > 1:
                di.draw_string_advanced(10, 35, 18, "Faces: %d (WARNING!)" % num_faces, color=(255, 0, 0, 255))
            elif num_faces == 1:
                di.draw_string_advanced(10, 35, 18, "Faces: 1", color=(0, 255, 0, 255))
            else:
                di.draw_string_advanced(10, 35, 18, "Faces: 0", color=(255, 255, 255, 255))

            # 姿态角
            di.draw_string_advanced(10, 55, 18, "Pitch:%+.0f Yaw:%+.0f Roll:%+.0f" % (euler[0], euler[1], euler[2]),
                                    color=(255, 255, 255, 255))
            di.draw_string_advanced(10, 75, 18, "EAR: %.2f" % ear_val, color=(255, 255, 255, 255))

            # 专注度 (始终显示)
            sc = (0, 255, 0, 255) if score >= 70 else (255, 255, 0, 255) if score >= 40 else (255, 0, 0, 255)
            di.draw_string_advanced(10, 95, 18, "Focus: %.0f" % score, color=sc)
            di.draw_rectangle(120, 99, 120, 14, color=(100, 100, 100, 255), thickness=1)
            fw = int(120 * score / 100)
            if fw > 0:
                di.draw_rectangle(120, 99, fw, 14, color=sc, thickness=-1)

            # 坐姿
            pc = (0, 255, 0, 255) if ps["posture"] == 0 else (255, 0, 0, 255)
            di.draw_string_advanced(10, 118, 18, "Posture: %s" % ps["name"], color=pc)

            # 报警状态
            if alerts:
                alert_names = [a["name"] for a in alerts]
                alert_text = "ALERT: " + ", ".join(alert_names)
                di.draw_string_advanced(10, 140, 18, alert_text, color=(255, 0, 0, 255))

            # 拍照提示 (闪光效果持续1秒)
            if now < flash_until:
                di.draw_string_advanced(200, 200, 36, "PHOTO!", color=(255, 255, 0, 255))
                di.draw_rectangle(0, 0, DISPLAY_SIZE[0], DISPLAY_SIZE[1],
                                  color=(255, 255, 255, 150), thickness=-1)

            pl.osd_img.copy_from(di)
            pl.show_image()

            # 日志
            frame_count += 1
            if frame_count % 30 == 0:
                elapsed = time.ticks_diff(now, t_start) / 1000
                fps = frame_count / elapsed if elapsed > 0 else 0
                if has_face:
                    al = " ALERT:" + alerts[0]["name"] if alerts else ""
                    print("[V] %.1fFPS score=%.0f %s%s" % (fps, score, ps["name"], al))
                else:
                    print("[V] %.1fFPS no face" % fps)

            gc.collect()

            # 按钮返回主菜单 (K0键)
            if btn.is_pressing():
                print("[BTN] K0 pressed!")
                time.sleep_ms(200)  # 消抖
                if btn.is_pressing():
                    print("[BTN] returning to menu...")
                    try:
                        backup_path = "/sdcard/CanMV Sample/main.py"
                        main_path = "/sdcard/main.py"
                        # 检查备份文件是否存在
                        with open(backup_path, "rb") as f:
                            code = f.read()
                        print("[BTN] backup found, size:", len(code))
                        with open(main_path, "wb") as f:
                            f.write(code)
                        print("[BTN] main.py restored, rebooting...")
                        time.sleep_ms(100)
                        machine.reset()
                    except Exception as e:
                        print("[BTN] error:", e)
                        # 如果备份不存在，直接重启
                        machine.reset()

    except Exception as e:
        sys.print_exception(e)
    finally:
        face_det.deinit()
        face_lm.deinit()
        face_pose.deinit()
        pl.destroy()
        print("[SmartDesk] stopped")
