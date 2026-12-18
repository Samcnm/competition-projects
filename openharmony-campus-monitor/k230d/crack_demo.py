# -*- coding: utf-8 -*-
"""
K230D 裂缝检测 demo —— YOLO11n-seg + 红框 + 实时宽度(mm)

跑起来的效果：摄像头对着墙，屏幕把每条裂缝用红框框住，框上方标注宽度(mm)。

为什么用分割模型而不是检测模型：
    要量"宽度"。检测框给的是 bbox，斜裂缝的 bbox 短边被长度主导
    （45° 时长短两边都约等于 L*0.707），根本不能当宽度。
    分割 mask 才能定位裂缝、定方向。

宽度怎么算（2026-10-18 改成灰度剖面 FWHM，原来那套 area/length 已废）：
    废掉的原因：kmodel 的 mask 原型输出是 (1,32,80,80)，比 320 输入粗
    4 倍，映射回 640 画面后一个原型格 = 8x8 像素。0.5 等值线不可能窄于
    1 个原型格，所以 mask 宽度被硬卡在 15~25px，而 DeepCrack 真值裂缝
    全宽中位数只有 8.4px。MM_PER_PX 标定救不了——真值到读数的映射在
    细裂缝区是平的，不是线性的。

    现在的做法（crack_width.py，算法在 PC 的 val_width.py 上验过）：
        mask 降级成"定位器 + 定向器"，宽度改在原始灰度图上量。
        1. mask 二阶中心矩求主轴，按朝向选逐行/逐列；
        2. 逐线取 mask 最长连续段的中点得中心线（跟着曲率走）；
        3. 沿中心线法向以 0.5px 步长双线性采样灰度剖面；
        4. 半高宽（FWHM）作为该点宽度，交点线性插值做到亚像素；
        5. 所有点取中位数。
    中位数抗离群：裂缝分叉处法向会横跨两条裂缝，单点会偏大。

    mask 画粗不污染读数——这是整个方案成立的前提，已实测：GT mask
    膨胀 8px 读数只变 +0.02px，膨胀 16px 变 +0.05px。板上 mask 正是
    原型上采样出来的胖块，属于被验证过的情形。

    PC 验证结论（val_width.py / synth_width.py / test_flat.py）：
        DeepCrack 237 张全测出，中位误差 -0.35px；GT<=15px 的 199 张
        中位 +0.15 / -0.32px。合成图中位 +0.060px、最大 0.664px。
        平坦背景无噪声零参照测试中位 +0.028px。
        板上版与 PC 版在 237 张上逐位相同（最大差 0.000000px）。

    帧从哪来（实测自板上 libs/PipeLine.py，不是猜的）：
        PipeLine 把 CAM_CHN_ID_2 设成 PIXEL_FORMAT_RGB_888_PLANAR，
        get_frame() 返回 snapshot(chn=2).to_numpy_ref()。所以字节布局
        是平面的：R [0,HW)、G [HW,2HW)、B [2HW,3HW)，行宽 W。
        img 是 ulab ndarray，没有 get_pixel / to_grayscale / ai_to_pix，
        但 bytearray(img) 能一次拿到整帧 3*H*W 字节，取值就是普通下标。
        yolo.display_size 是 [ALIGN_UP(640,16),480]=[640,480]，masks 形状
        (1,480,640,4)，和帧同一个坐标系，不需要任何折算。

px -> mm 标定（重要，读数可不可信全看这一步）：
    物理上 width_mm = width_px * D / f，D 是相机到墙的距离，f 是焦距(像素)。
    两者都难直接拿到，所以在现场用尺子标定一次：
        在正常工作距离下，把尺子（或任意已知宽度的东西）放进取景框，
        看它占多少像素 known_px，则 MM_PER_PX = known_mm / known_px。
    这个常数只在该距离有效。距离变了读数按比例失真——这是针孔相机的
    固有性质，不是 bug。要么固定安装距离，要么每次挪位置后重新标定。

    known_px 要在"屏幕"上量，因为读数就是按屏幕坐标算出来的。
    这条链是：sensor 640x480 --ai2d letterbox--> 模型 320x320
    --后处理--> 屏幕。本板实测 pl.get_display_size() 是 640x480，
    和 AI 帧同尺寸，所以屏幕一个像素和 640 画面一个像素是同一个
    物理尺寸，在屏上量还是在 640 画面上量都一样，没有折算系数。
    （原先按"800x480 屏 + 左右黑边"推的 0.8 因子不适用，已作废。）

用法：
    直接跑。两个未知量都已经用 probe_kmodel.py（官方 fruit kmodel）实测确认：
        1. 输出布局 —— results[0] (1,39,2100)、results[1] (1,32,80,80)，
           两个输出都是 NCHW，所以只需 crack_seg_k230_nchw.kmodel。
        2. mask 通道编码 —— alpha 通道就是有效标志，MASK_ALPHA_MIN=0。
    PROBE=1  仍保留作诊断用：对着裂缝停住，打印 results/masks 形状和
              每个检出的四通道统计。布局或编码再出问题时用它。
    PROBE=0  正式跑。
"""
import os
import sys
import gc
import math
import time
import image
# ulab 的 numpy。libs.Utils 的 * 导入不一定带它，而下面 measure_mask
# 全靠 np.sum/np.max/np.nonzero，不显式导入就是 NameError。
import ulab.numpy as np

# 这个脚本在 /sdcard/crack_yolo/ 下，而 libs 在 /sdcard/libs/，
# crack_width.py 就在本目录。MicroPython 只在**直接跑文件**时才把脚本
# 所在目录放进 sys.path；用 exec(open(...).read()) 启动（CanMV IDE 的
# 运行按钮就是这么干的）时不会放，于是 crack_width 和 libs 都 ImportError。
# 两个目录都显式补上。
for _p in ("/sdcard", "/sdcard/crack_yolo"):
    if _p not in sys.path:
        sys.path.append(_p)

from libs.PipeLine import PipeLine
from libs.YOLO import YOLO11
from libs.Utils import *

# 灰度剖面测宽。crack_width 要用 np.nonzero，而它自己不 import ulab
# （PC 上跑等价性测试时用的是 numpy），所以在这里把模块级函数绑进去。
import crack_width
crack_width.bind_numpy(np)

# K230D -> WS63 节点2 串口链路。裂缝宽度经 UART1 送给节点，
# 由节点做阈值判定 + 本地声光 + 上云。init 失败不能拖垮 demo——
# 排线排错的时候本地照跑，屏幕上照样显示，只是不发数据。
try:
    import k230_link
except Exception as _e:
    k230_link = None
    print("[link] import fail:", _e)

# ---------------------------------------------------------------- 可调参数
# 输出布局已用官方 fruit kmodel 实测确认（probe_kmodel.py 的输出）：
#     results[0] shape=(1, 39, 2100)   -> (1, C, N)      NCHW
#     results[1] shape=(1, 32, 80, 80) -> (1, C, H, W)  NCHW
# 两个输出都是 NCHW，所以只需 NCHW 这一份。NHWC 那份不编也编不出来——
# k230 靶 + output_layout="NHWC" 会触发 .NET Assertion Failed 直接崩进程。
KMODEL_PATH = "/sdcard/crack_yolo/crack_seg_k230_nchw.kmodel"
LABELS = ["crack"]
MODEL_INPUT = [320, 320]      # 必须和训练时的 imgsz 一致
RGB888P = [640, 480]          # AI 通道帧尺寸；640x480 保全视场，再 letterbox 到 320
DISPLAY_MODE = "lcd"          # 板载 ST7701
# conf 门限。crack-seg-03（加了 600 张 SDNET2018 无裂缝混凝土当负样本）
# 在 dataset_v2 val（237 正 + 200 负）上按 box IoU>=0.5 实测的工作曲线：
#     conf   召回     精度     误报帧(200张无裂缝混凝土)
#     0.001  61.2%   4.5%    21
#     0.05   37.3%   17.1%   8
#     0.10   28.4%   24.9%   5      <- 取这里
#     0.15   23.0%   31.7%   5
#     0.25   15.8%   42.7%   3
#     0.35    9.3%   48.6%   3
#     0.50    2.2%   43.1%   1
# 旧模型 crack-seg-02 在 conf=0.35 只有 9.7% 召回；03 把阈值压到 0.10 后
# 召回翻到 28.4%，误报帧率只从 1.5% 升到 2.5%。阈值是这个模型上唯一
# 还没吃到的增益——漏检比多几个框更致命，所以取 0.10 而不是 0.35。
CONF_THRESH = 0.10
NMS_THRESH = 0.45
MASK_THRESH = 0.5
MAX_BOXES = 20

# 有效 mask 的标志。已用官方 fruit kmodel 实测确认（probe_kmodel.py 输出）：
#     四通道非零像素数完全相同（131323），背景是 (0,0,0,0)，
#     mask 像素是常量色 (A=127, R=220, G=20, B=60)。
# 所以 alpha 通道就是有效标志：mask 上 127、背景 0。
# 填 -1（四通道任一非零）结果完全一样，但要额外读三个通道，没必要。
# 另外这意味着 mask 是 C 后处理按 mask_thresh 硬阈值画的常量色块，
# 没有抗锯齿软边——area/length 算平均宽度不会被边缘过渡带干扰。
MASK_ALPHA_MIN = 0

# px -> mm。实测标定：实物 6 cm 在画面上约 50 px -> 60/50 = 1.2 mm/px。
# 注意这个标定把物理分辨率下限抬到 1.2 mm/px：0.3 mm 裂缝只有 0.25 px，
# 1 mm 只有 0.83 px，都测不到；>=5 mm 才开始有意义的读数。
# 要测更细的裂缝必须缩短工作距离（1 px <= 0.3 mm 需要视场 <=192 mm，
# 相机离墙约 20~30 cm），然后重新标定这个值。
MM_PER_PX = 1.2
# 标定辅助：True 时不检测，只打印画面里最宽 mask 的像素跨度
PROBE = 0
# 扫描步长。必须是 1，不要调大——见 measure_mask 里的说明。
# 实测（test_stride.py，轴对齐矩形）：
#     真实宽 5px: stride=1 -> 5.00   stride=2 -> 6.00(+20%)  stride=4 -> 7.99(+60%)
#     真实宽 4px: stride=1 -> 4.00   stride=3 -> 6.00(+50%)  stride=4 -> None(抽成空)
# 偏差是系统性的，方向取决于抽样栅格和 mask 边界的相位，不可预测。
SCAN_STRIDE = 1


def measure_mask(maskbuf, disp_w, disp_h, bbox, stride):
    """
    在 bbox 内量 mask 的 (长度px, 平均宽度px, 最大宽度px, 面积px, 角度)。
    全部走 ulab 向量化，不写逐像素 Python 循环。

    maskbuf 是调用方传进来的 yolo.masks[0]，形状 (disp_h, disp_w, 4)，
    已经是三维了。所以下面一律只写三个下标——写四个会
    IndexError: too many indices。
    """
    x, y, w, h = bbox
    x0 = max(0, int(x)); y0 = max(0, int(y))
    x1 = min(disp_w, int(x + w)); y1 = min(disp_h, int(y + h))
    if x1 - x0 < 4 or y1 - y0 < 4:
        return None

    # 取 alpha 通道的二维切片
    sub = maskbuf[y0:y1, x0:x1, MASK_ALPHA_MIN] if MASK_ALPHA_MIN >= 0 \
        else maskbuf[y0:y1, x0:x1]
    # ulab 的 ndarray 没有 .min()/.max() 方法，只有模块级 np.min()/np.max()。
    # 写 arr.max() 会上板就 AttributeError: 'ndarray' object has no attribute 'max'。
    if int(np.max(sub)) <= 0:
        return None
    m = sub > 0
    if MASK_ALPHA_MIN < 0:
        # 四通道时任一通道非零算有效
        m = (maskbuf[y0:y1, x0:x1, 0] > 0) | \
            (maskbuf[y0:y1, x0:x1, 1] > 0) | \
            (maskbuf[y0:y1, x0:x1, 2] > 0) | \
            (maskbuf[y0:y1, x0:x1, 3] > 0)

    # 步长抽样。只能 stride=1：m[::s,::s] 之后 np.sum(m)*s*s 把面积放大
    # s^2 倍，但抽样栅格和 mask 边界的相位决定实际命中几个像素，两者对不上。
    # 宽度只有几个像素时偏差极大（实测 +20%~+60%），极端情况下 mask 被抽空
    # 直接返回 None，框画了但不显示数字。向量化的 np.sum 本身不慢，
    # 没有为了省时间抽样的必要。
    if stride > 1:
        m = m[::stride, ::stride]
    hh, ww = m.shape

    rowcnt = np.sum(m, axis=1)      # 每行有效像素数
    colcnt = np.sum(m, axis=0)      # 每列有效像素数
    area = float(np.sum(m)) * (stride * stride)

    rows = np.nonzero(rowcnt)[0]
    cols = np.nonzero(colcnt)[0]
    if len(rows) < 2 or len(cols) < 2:
        return None
    v_ext = float(rows[-1] - rows[0] + 1) * stride
    h_ext = float(cols[-1] - cols[0] + 1) * stride

    length = math.sqrt(h_ext * h_ext + v_ext * v_ext)
    if length < 8:
        return None
    angle = math.degrees(math.atan2(h_ext, v_ext)) % 180.0
    width_mean = area / length
    # 最大宽度：取有效行里像素数的最大值，按角度折算成垂直宽度
    mx_row = float(np.max(rowcnt)) * stride
    s = abs(math.sin(math.radians(angle)))
    width_max = mx_row * s if s > 0.15 else mx_row
    return dict(length=length, width_mean=width_mean, width_max=width_max,
                area=area, angle=angle, h_ext=h_ext, v_ext=v_ext)


def _probe_kmodel(yolo):
    """把 kmodel 的输入输出形状和 dtype 打出来。

    这是为了区分"kmodel 输出布局编错了"和"mask 通道取错了"两种故障：
    布局错了 dets 会是噪声或为空，但形状照样能打出来；
    mask 通道取错了 dets 正常但宽度算不出来。两者现象不同，先看这个。

    已用官方 fruit kmodel 实测过（见 probe_kmodel.py 的输出）：
        kpu api 里没有 get_input_shape/get_input_desc，只有
        inputs_desc / outputs_desc，且不确定是属性还是方法，两种都试。
        真正的布局判据是 yolo.results —— 那是 get_output_tensor().to_numpy()
        的原始结果（AIBase.inference），没被后处理碰过：
            results[0] shape=(1, 39, 2100)   -> (1, C, N)  NCHW
            results[1] shape=(1, 32, 80, 80) -> (1, C, H, W) NCHW
        所以 output_layout 填 NCHW 是对的，NHWC 那份不用编。
    """
    kpu = yolo.kpu
    try:
        api = [m for m in dir(kpu) if not m.startswith("_")]
        print("kpu api: %s" % " ".join(sorted(api)))
    except Exception as e:
        print("kpu api 取不到:", e)
    print("inputs_size=%d outputs_size=%d"
          % (kpu.inputs_size(), kpu.outputs_size()))
    for name in ("inputs_desc", "outputs_desc"):
        obj = getattr(kpu, name, None)
        if obj is None:
            print("  %s = 无此属性" % name)
            continue
        if callable(obj):
            try:
                obj = obj()
            except Exception as e:
                print("  %s() ERR(%s)" % (name, e))
                continue
        print("  %s = %s" % (name, obj))
    # 原始 kmodel 输出，布局判据看这个
    for i in range(len(yolo.results)):
        r = yolo.results[i]
        print("  results[%d] shape=%s dtype=%s" % (i, r.shape, r.dtype))


def _probe_mask(yolo, pl, disp_w, disp_h):
    """跑若干帧，把 results 形状、masks 形状、以及每个检出在
    A/R/G/B 四个通道上的 min/max/sum 打出来。

    masks 是 (1, disp_h, disp_w, 4) 的 uint8 ARGB8888。
    判读方法：
        A 通道 sum>0 且 R/G/B 接近 0  -> 有效标志在 alpha，MASK_ALPHA_MIN=0
        四通道 sum 都 >0 且量级接近   -> 任一通道非零即有效，MASK_ALPHA_MIN=-1
        四通道全是 0                  -> mask 根本没写进缓冲区，得回去查后处理
    """
    for i in range(len(yolo.results)):
        r = yolo.results[i]
        print("  results[%d] shape=%s dtype=%s" % (i, r.shape, r.dtype))
    print("  masks shape=%s dtype=%s" % (yolo.masks.shape, yolo.masks.dtype))

    for _ in range(40):
        img = pl.get_frame()
        res = yolo.run(img)
        dets = res[0] if res and res[0] else []
        print("  本帧 %d 个检出 ids=%s" % (len(dets), res[1] if len(res) > 1 else "?"))
        if not dets:
            gc.collect()
            continue
        buf = yolo.masks[0]
        for j in range(len(dets)):
            x, y, w, h = map(lambda v: int(round(v, 0)), dets[j])
            x0 = max(0, x); y0 = max(0, y)
            x1 = min(disp_w, x + w); y1 = min(disp_h, y + h)
            if x1 - x0 < 4 or y1 - y0 < 4:
                print("    det%d bbox=(%d,%d,%d,%d) 太小，跳过"
                      % (j, x, y, w, h))
                continue
            print("    det%d bbox=(%d,%d,%d,%d) 区域 %dx%d"
                  % (j, x, y, w, h, x1 - x0, y1 - y0))
            for c in range(4):
                s = buf[y0:y1, x0:x1, c]
                print("      ch%d: min=%d max=%d sum=%d 非零=%d"
                      % (c, int(np.min(s)), int(np.max(s)), int(np.sum(s)),
                         int(np.sum(s > 0))))
            # 再打几个真实像素值，编码一眼就能看出来
            try:
                step_y = max(1, (y1 - y0) // 8)
                step_x = max(1, (x1 - x0) // 8)
                n = 0
                for py in range(y0, y1, step_y):
                    for px in range(x0, x1, step_x):
                        print("      px(%d,%d) = (%d,%d,%d,%d)"
                              % (px, py,
                                 int(buf[py, px, 0]), int(buf[py, px, 1]),
                                 int(buf[py, px, 2]), int(buf[py, px, 3])))
                        n += 1
                        if n >= 12:
                            break
                    if n >= 12:
                        break
            except Exception as e:
                print("      像素样本取不到:", e)
        gc.collect()
        return
    print("  40 帧内没有任何检出，先解决检不出的问题，再看 mask 编码")


def main():
    print("=== 裂缝检测 demo ===")
    print("kmodel:", KMODEL_PATH)
    print("模型输入:", MODEL_INPUT, "| AI 帧:", RGB888P,
          "| 显示模式:", DISPLAY_MODE)
    print("MM_PER_PX =", MM_PER_PX, "(0 = 未标定，只显示像素)")
    if k230_link is not None:
        try:
            k230_link.init()
        except Exception as _e:
            # UART 构造失败只影响上行，不影响本地显示。打印出来就行，
            # 别 raise——排线阶段最常见的就是这里失败，demo 哑掉反而看不出画面。
            print("[link] init fail:", _e)

    pl = PipeLine(rgb888p_size=RGB888P, display_mode=DISPLAY_MODE)
    pl.create()
    disp = pl.get_display_size()
    disp_w, disp_h = disp[0], disp[1]
    print("显示分辨率: %dx%d" % (disp_w, disp_h))

    yolo = YOLO11(task_type="segment", mode="video", kmodel_path=KMODEL_PATH,
                  labels=LABELS, rgb888p_size=RGB888P,
                  model_input_size=MODEL_INPUT, display_size=[disp_w, disp_h],
                  conf_thresh=CONF_THRESH, nms_thresh=NMS_THRESH,
                  mask_thresh=MASK_THRESH, max_boxes_num=MAX_BOXES,
                  debug_mode=0)
    yolo.config_preprocess()

    # bbox 坐标和 mask 缓冲区都在 yolo.display_size 这个空间里，不是
    # pl.get_display_size()。YOLO11 会把 display_size[0] 做 ALIGN_UP(,16)，
    # masks 也按 align 后的尺寸分配；用没 align 的去索引会整体错位。
    disp_w, disp_h = yolo.display_size[0], yolo.display_size[1]
    print("mask/bbox 坐标空间: %dx%d" % (disp_w, disp_h))

    if PROBE:
        print("PROBE 模式：对着裂缝停住，看下面打出的统计")
        _probe_kmodel(yolo)
        _probe_mask(yolo, pl, disp_w, disp_h)
        return

    # ---------------- 正式跑 ----------------
    # 有检出就每帧打细节；没检出只每 30 帧一个心跳。
    # 曾经写成"只在 frames%15==0 且在有检出时打印"，前 15 帧串口完全静默，
    # 脚本明明在跑却看起来像卡死。但也不能反过来每帧都打：实测 912 帧里
    # 900 行是"无检出"，有用的检出行全被埋掉。所以留心跳、砍噪声。
    print("开始检测...")
    frames = 0
    hits = 0
    while True:
        img = pl.get_frame()
        res = yolo.run(img)
        osd = pl.osd_img
        osd.clear()

        # 先收回执再发新帧。顺序反过来的话，节点这一帧的 ACK 要到下一个
        # 200ms 才被读走，链路判活会一直贴着超时线抖。
        if k230_link is not None:
            k230_link.poll_ack()

        # 一帧里可能有多个检出，而节点只收一个宽度值。取最宽的那条：
        # 裂缝监测关注的是最不利情况，取第一条的话画面里出现第二条更宽的
        # 裂缝时上报值反而变小。单位换算成 0.01mm 在这里一次做掉，
        # 节点侧拿到就是最终值，不再缩放。
        best_centi = -1
        best_mm = 0.0

        dets = res[0] if res and res[0] else []
        if dets:
            hits += 1
            buf = yolo.masks[0]
            # 整帧拷一份。img 是 snapshot().to_numpy_ref()，指的是 sensor
            # 缓冲区，下次 get_frame() 就覆盖，所以必须趁这一帧拷走。
            # 只在有检出时拷：无检出的帧占 900/912，白拷 900 次 900KB
            # 纯属浪费。拷完立刻 del，别让它活到下一帧。
            frame = bytearray(img)
            for i in range(len(dets)):
                x, y, w, h = map(lambda v: int(round(v, 0)), dets[i])
                # 红框
                osd.draw_rectangle(x, y, w, h, color=(255, 0, 0), thickness=3)
                mk = measure_mask(buf, disp_w, disp_h, (x, y, w, h),
                                  SCAN_STRIDE)
                if mk is None:
                    print("  f%d det%d bbox=(%d,%d,%d,%d) mask 空或太小"
                          % (frames, i, x, y, w, h))
                    continue
                # 宽度在原始灰度图上量。mk 只用来定位和定向。
                t0 = time.ticks_ms()
                wd = crack_width.measure_width_gray(
                    frame, disp_w, disp_h, buf, MASK_ALPHA_MIN,
                    (x, y, w, h))
                wms = time.ticks_diff(time.ticks_ms(), t0)
                if wd is None:
                    print("  f%d det%d bbox=(%d,%d,%d,%d) 灰度测宽失败"
                          "（对比度不足或测点太少）mask长%.0f 角%.0f"
                          % (frames, i, x, y, w, h, mk["length"],
                             mk["angle"]))
                    continue
                if MM_PER_PX > 0:
                    txt = "%.2f mm" % (wd["width_median"] * MM_PER_PX)
                else:
                    txt = "%.1f px" % wd["width_median"]
                # 取最宽的一条。负数是"这一帧还没有任何成功测量"的哨兵，
                # 第一次成功测量一定是正的，比较不会误判。
                if MM_PER_PX > 0 and wd["width_median"] * MM_PER_PX > best_mm:
                    best_mm = wd["width_median"] * MM_PER_PX
                    best_centi = int(round(best_mm * 100))
                osd.draw_string_advanced(x, max(0, y - 26), 24, txt,
                                         color=(255, 0, 0))
                print("  f%d det%d bbox=(%d,%d,%d,%d) 宽(灰度)%.2fpx"
                      "(%.2fmm) 半窗%.0f 点%d/%d stride%d mask%d %dms "
                      "均%.2f std%.2f 角%.0f | mask长%.0f 角%.0f 面积%.0f"
                      % (frames, i, x, y, w, h, wd["width_median"],
                         wd["width_median"] * MM_PER_PX,
                         wd["half_win_median"], wd["n_points"],
                         crack_width.MAX_POINTS, wd["stride"], wd["n_mask"],
                         wms, wd["width_mean"], wd["width_std"],
                         wd["angle_deg"], mk["length"], mk["angle"],
                         mk["area"]))
            del frame
        elif frames % 30 == 0:
            print("  f%d 无检出（累计 %d 帧有检出）" % (frames, hits))

        # 上行。每帧都调，内部按 200ms 节流，所以实际发 5Hz。
        # valid=0（没检出/测宽失败/未标定）也照样发：节点需要靠这个知道
        # "K230D 活着但这一帧没数据"，否则链路判活超时之前它一直显示旧宽度。
        if k230_link is not None:
            if best_centi >= 0:
                k230_link.send_crack(best_centi, True)
            else:
                k230_link.send_crack(0, False)

        pl.show_image()
        frames += 1
        # 每帧都收。官方示例也是每帧 gc.collect()，diagnostic 脚本同样；
        # crack_demo 原来写每 30 帧，没必要为省这点时间冒内存风险。
        gc.collect()


main()
