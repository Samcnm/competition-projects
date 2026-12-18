# -*- coding: utf-8 -*-
"""裂缝宽度测量（灰度剖面 FWHM）—— 板上版。

PC 版 val_width.py 已在 DeepCrack 237 张测试图上验证过，结论：
    中位误差 -0.35px；GT<=15px 的 199 张中位 +0.15 / -0.32px；
    合成图中位 +0.060px、最大 0.664px；
    GT mask 膨胀 8px 读数只变 +0.02px、膨胀 16px 变 +0.05px
        —— mask 画粗不污染读数，这是整个方案能在板上成立的前提。
改这里任何一个常量，都必须同步改 val_width.py 并重跑那三个验证，
否则板上读数和 PC 结论就对不上了。

为什么不用 mask 量宽度：
    crack_seg kmodel 的 mask 原型输出是 (1,32,80,80)，比 320 输入粗 4 倍，
    映射回 640 画面后一个原型格 = 8x8 像素。0.5 等值线不可能窄于 1 个
    原型格，所以板上 mask 宽度被硬卡在 15~25px，MM_PER_PX 标定救不了
    （真值->读数的映射在细裂缝区是平的，不是线性的）。
    mask 因此降级成"定位器 + 定向器"，宽度改在原始灰度图上量。

帧的字节布局（实测自板上 /sdcard/libs/PipeLine.py，不是猜的）：
    PipeLine.create() 把 CAM_CHN_ID_2 设成 PIXEL_FORMAT_RGB_888_PLANAR，
    get_frame() 返回 sensor.snapshot(chn=2).to_numpy_ref()。
    所以字节布局是**平面**的：
        R 平面 [0, H*W)、G 平面 [H*W, 2*H*W)、B 平面 [2*H*W, 3*H*W)
        平面内行优先，行宽 W。字节下标 = c*H*W + y*W + x。
    板上 img 是 ulab ndarray，没有 get_pixel / to_grayscale / ai_to_pix，
    但 bytearray(img) 能一次拿到整帧 3*H*W 字节，取值就变成普通下标。
    通道顺序无所谓——灰度取三通道平均。

坐标空间：
    yolo.display_size = [ALIGN_UP(640,16), 480] = [640,480]，
    masks 形状 (1,480,640,4)，后处理输出就在这个空间；
    帧也是 640x480。两边同一个坐标系，不需要任何折算。
"""
import math

# ---------------------------------------------------------------- 常量
# 与 val_width.py 保持一致
SAMPLE_STEP = 0.5
MIN_CONTRAST = 8.0
MIN_ROW_PIX = 2
EDGE_FRAC = 0.12
WIN_LADDER = (12.0, 24.0, 48.0)
MIN_MASK_PIX = 20        # mask 像素少于此数不定中心线
MIN_POINTS = 3           # 有效测点少于此数不出读数
# 中心线点太多时按步长抽。每个点要 49 样本 x 4 角 x 3 通道 = 588 次取值，
# 200 个点就是 11 万次，板上跑不动。中位数 30~40 个点就已经很稳
# （PC 版验证时逐点误差的中位数就是在几百个点上算的）。
MAX_POINTS = 40
ONE_THIRD = 1.0 / 3.0


# ---------------------------------------------------------------- 小工具
def _median(a):
    """Python list 的中位数。ulab 的 median 对 list 不好使，自己排序。"""
    m = len(a)
    if m == 0:
        return None
    s = sorted(a)
    if m & 1:
        return float(s[m >> 1])
    return 0.5 * (s[(m >> 1) - 1] + s[m >> 1])


def _cross_left(ts, v, i, lvl):
    """谷底左侧第一次 >= lvl 的位置（线性插值）。找不到返回 None。

    括号对必须是 (j, j+1)：j 是第一个 >= lvl 的样本，内侧的 j+1 一定
    < lvl，所以 (lvl-v[j]) 和 (v[j+1]-v[j]) 同号，比值落在 [0,1]，
    结果必然夹在两者之间，不可能跑出采样窗。
    曾经写成 (j, j-1)：j-1 在更外侧、剖面在那边不受约束，两者接近相等时
    插值无界外推（实测 +-12 的窗里算出 t=23.75）。
    """
    n = len(v)
    for j in range(i, 0, -1):
        if v[j] >= lvl:
            d = v[j + 1] - v[j]
            if -1e-9 < d < 1e-9:
                return ts[j]
            return ts[j] + (lvl - v[j]) / d * (ts[j + 1] - ts[j])
    return None


def _cross_right(ts, v, i, lvl):
    """谷底右侧第一次 >= lvl 的位置。交点必然落在 (ts[j-1], ts[j]) 里。"""
    n = len(v)
    for j in range(i, n - 1):
        if v[j] >= lvl:
            d = v[j - 1] - v[j]
            if -1e-9 < d < 1e-9:
                return ts[j]
            return ts[j] + (lvl - v[j]) / d * (ts[j - 1] - ts[j])
    return None


def fwhm(ts, v):
    """暗谷半高宽。ts 是等间隔样本坐标（list），v 是强度（list）。

    bg 取窗两端各 EDGE_FRAC 的中位数，fg 取谷底，level=(bg+fg)/2，
    从最小点向两侧找第一次越过 level 的位置，线性插值。

    fg 不用 min(v)：噪声会把最小值压低 1.5~2 个 sigma，level 跟着低，
    两侧交点内移，读数系统性偏窄（合成图上偏 0.34px）。改成取"粗半高线
    以下那批样本"的中位数——梯形谷底是平的，中位数就是真谷底，无偏。
    """
    n = len(v)
    if n < 5:
        return None
    edge = int(n * EDGE_FRAC)
    if edge < 2:
        edge = 2
    bg = 0.5 * (_median(v[:edge]) + _median(v[n - edge:]))

    i0 = 0
    vmin = v[0]
    for i in range(1, n):
        if v[i] < vmin:
            vmin = v[i]
            i0 = i
    if bg - vmin < MIN_CONTRAST:
        return None
    lvl0 = 0.5 * (bg + vmin)
    core = [q for q in v if q < lvl0]
    fg = _median(core) if len(core) >= 2 else vmin
    if bg - fg < MIN_CONTRAST:
        return None
    lvl = 0.5 * (bg + fg)

    left = _cross_left(ts, v, i0, lvl)
    right = _cross_right(ts, v, i0, lvl)
    if left is None or right is None:
        return None          # 谷宽超出采样窗，不猜
    w = right - left
    return w if w > 0.3 else None


def edge_in_valley(v):
    """谷是否可能宽于当前窗（该放大重测）。两个判据都是 fwhm 返回 None
    的伴生症状：
    1. 一侧窗边明显比另一侧暗 —— 那一侧的谷肩还在窗外。用 min() 判，
       用 max() 会漏掉单侧溢出。
    2. 整窗没有对比度 —— 要么整窗都在谷里（该放大），要么是平整墙面
       （放大也无害，反正量不出宽度）。
    """
    a = v[0]
    b = v[-1]
    if min(a, b) < 0.5 * (a + b):
        return True
    mx = a
    mn = a
    for q in v:
        if q > mx:
            mx = q
        elif q < mn:
            mn = q
    return (mx - mn) < MIN_CONTRAST


# ---------------------------------------------------------------- 采样
def sample_line(b, ps, ps2, W, H, bx, by, nx, ny, hw, out):
    """沿 (bx,by)+t*(nx,ny) 采样灰度，t in [-hw, hw] 步长 SAMPLE_STEP。
    结果写进 out（调用方给的 list，复用避免反复分配）。
    任一样本出界返回 -1，否则返回样本数。"""
    step = SAMPLE_STEP
    n = int(2.0 * hw / step + 0.5) + 1
    if len(out):
        del out[:]
    for i in range(n):
        t = -hw + i * step
        x = bx + nx * t
        y = by + ny * t
        # 出界判据必须和 PC 版一致：PC 判的是浮点坐标
        # px.max() > W-1.5，不是 floor 之后的整数。用 x0 > W-2 会多收
        # 最后 0.5px 的点，两份读数的中心线点集不同，对不上。
        if x < 0.0 or y < 0.0 or x > W - 1.5 or y > H - 1.5:
            return -1
        x0 = int(math.floor(x))
        y0 = int(math.floor(y))
        fx = x - x0
        fy = y - y0
        o = y0 * W + x0
        g00 = (b[o] + b[ps + o] + b[ps2 + o]) * ONE_THIRD
        o1 = o + 1
        g10 = (b[o1] + b[ps + o1] + b[ps2 + o1]) * ONE_THIRD
        o2 = o + W
        g01 = (b[o2] + b[ps + o2] + b[ps2 + o2]) * ONE_THIRD
        o3 = o2 + 1
        g11 = (b[o3] + b[ps + o3] + b[ps2 + o3]) * ONE_THIRD
        w00 = (1.0 - fx) * (1.0 - fy)
        w10 = fx * (1.0 - fy)
        w01 = (1.0 - fx) * fy
        out.append(g00 * w00 + g10 * w10 + g01 * w01 +
                   g11 * (fx * fy))
    return n


# ---------------------------------------------------------------- mask 部分
def _principal_angle(rr, cc, n):
    """mask 主轴角（弧度）。二阶中心矩最大特征方向。"""
    sx = 0.0
    sy = 0.0
    for i in range(n):
        sx += cc[i]
        sy += rr[i]
    mx = sx / n
    my = sy / n
    uxx = 0.0
    uyy = 0.0
    uxy = 0.0
    for i in range(n):
        dx = cc[i] - mx
        dy = rr[i] - my
        uxx += dx * dx
        uyy += dy * dy
        uxy += dx * dy
    return 0.5 * math.atan2(2.0 * uxy / n, (uxx - uyy) / n)


def _axis_centers(rr, cc, n, axis):
    """逐线取 mask 最长连续段的中点。

    axis=1：逐行，索引是 y，质心是 x（主轴近竖直的裂缝）
    axis=0：逐列，索引是 x，质心是 y（主轴近水平的裂缝）
    返回 (idx, cen) 或 None。

    为什么取最长段而不是全局中位数：一条扫描线可能横跨两条独立裂缝，
    全局中位数会落到两条裂缝之间的背景上，那里没有裂缝可测。
    """
    lines = {}
    for i in range(n):
        k = rr[i] if axis == 1 else cc[i]
        v = cc[i] if axis == 1 else rr[i]
        lst = lines.get(k)
        if lst is None:
            lines[k] = [v]
        else:
            lst.append(v)

    idx = []
    cen = []
    for k in sorted(lines.keys()):
        w = lines[k]
        m = len(w)
        best_s = 0
        best_e = -1
        s = 0
        for j in range(1, m):
            if w[j] - w[j - 1] > 1:
                if j - 1 - s > best_e - best_s:
                    best_s, best_e = s, j - 1
                s = j
        if m - 1 - s > best_e - best_s:
            best_s, best_e = s, m - 1
        if best_e - best_s + 1 < MIN_ROW_PIX:
            continue
        idx.append(k)
        # 连续段的中点：段内像素等距时和中位数相同，段被斜切变长时
        # 中点才是几何中心
        cen.append(0.5 * (float(w[best_s]) + float(w[best_e])))
    if len(idx) < 5:
        return None
    return idx, cen


def _centerline(rr, cc, n):
    """按主轴朝向选质心方向。返回 ((idx, cen), axis) 或 None。

    刻意不旋转图像：旋转会重采样灰度，半像素偏移配合双线性会把 1px 宽
    的斜坡抹宽，实测让 FWHM 系统性偏大 ~1px。在原图上直接沿线采样
    没有这个问题。
    """
    if n < 20:
        return None
    th = _principal_angle(rr, cc, n)
    t = th % math.pi
    axis = 1 if (math.pi * 0.25 <= t < math.pi * 0.75) else 0
    c = _axis_centers(rr, cc, n, axis)
    if c is None:
        return None
    return c, axis, th


# ---------------------------------------------------------------- 主入口
def measure_width_gray(frame, W, H, maskbuf, ch, bbox):
    """在原始灰度帧上量裂缝宽度。

    frame   : bytearray，整帧平面 RGB888，长度 H*W*3
    W, H    : 帧宽高（640, 480）
    maskbuf : yolo.masks[0]，形状 (H, W, 4) 的 ulab 数组，**全显示坐标**
    ch      : 取哪个通道当 mask。0 = alpha，官方 fruit kmodel 实测确认
              alpha 就是有效标志（mask 上 127、背景 0）
    bbox    : (x, y, w, h)，检测框，全显示坐标

    返回 dict(width_median, width_mean, width_std, n_points, angle_deg,
              n_mask, ms) 或 None。mask 只用于定向和定位，宽度全部来自
    frame 的灰度。

    直接收三维 maskbuf 而不是让调用方先切二维：maskbuf[y0:y1, x0:x1, ch]
    这个切片写法在板上已经验证可用（measure_mask 用的就是它），
    而 maskbuf[:, :, ch] 是不是视图没验证过，万一是拷贝就白搭 300KB。
    """
    ps = W * H
    ps2 = ps + ps

    bx0, by0, bw, bh = bbox
    x0 = int(bx0)
    y0 = int(by0)
    x1 = int(bx0 + bw)
    y1 = int(by0 + bh)
    if x0 < 0:
        x0 = 0
    if y0 < 0:
        y0 = 0
    if x1 > W:
        x1 = W
    if y1 > H:
        y1 = H
    if x1 - x0 < 4 or y1 - y0 < 4:
        return None

    # mask 裁到 bbox。用 np.nonzero 一次拿到所有有效像素的行列，
    # 比逐行 nonzero 少建几百个小数组。
    sub = maskbuf[y0:y1, x0:x1, ch]
    pix = np_nonzero(sub)
    npix = len(pix[0])
    if npix < MIN_MASK_PIX:
        return None
    rr = [int(v) for v in pix[0]]
    cc = [int(v) for v in pix[1]]
    # 裁出来的坐标加回偏移，回到全显示坐标（采样要用帧的绝对坐标）
    if x0 or y0:
        for i in range(npix):
            cc[i] += x0
            rr[i] += y0

    cl = _centerline(rr, cc, npix)
    if cl is None:
        return None
    (idx, cen), axis, th = cl

    # 质心序列平滑，压掉单线噪声，让切线稳。
    # 必须在抽稀**之前**做：抽稀之后 5 点窗口横跨 5*stride 条原始线，
    # 弯裂缝上平滑后的质心会滞后真实中心，采样线偏出谷心 -> 剖面不对称 ->
    # 读数偏窄，而且偏多少随 stride 变。实测 stride=12 时中位漂移
    # -0.278px、最大 5.4px；改成先平滑再抽稀后中位漂移降到 +0.04px。
    #
    # 边缘处理必须和 PC 版逐位一致：PC 是 np.pad(cen,2,mode="edge") 之后
    # 和 ones(5)/5 卷积，等价于"越界的下标钳到端点、分母仍然是 5"——
    # 也就是 cen[0] 在 i=0 处被算三次。曾经写成"窗口截断、分母取实际
    # 长度"，头尾各两点的平滑值不同，采样线偏一点，实测合成图上
    # 19/132 例读数差最多 0.0175px、测点数差 +-1。分母也必须是 5，
    # 不是实际个数。
    m = len(cen)
    if m >= 5:
        cen_s = []
        last = m - 1
        for i in range(m):
            s = 0.0
            for j in range(i - 2, i + 3):
                if j < 0:
                    j = 0
                elif j > last:
                    j = last
                s += cen[j] * 0.2
            cen_s.append(s)
    else:
        cen_s = cen

    # 中心线点太多就抽稀。中位数对点数不敏感，40 个点足够。
    # 必须在平滑之后，见上面。
    npts = len(idx)
    stride = 1
    while npts // stride > MAX_POINTS:
        stride += 1
    if stride > 1:
        idx = idx[::stride]
        cen_s = cen_s[::stride]

    widths = []
    hw_used = []
    v = []
    ts = []
    n = len(idx)
    for i in range(n):
        k0 = idx[i]
        c0 = cen_s[i]
        # 局部切线 -> 法向
        if 0 < i < n - 1:
            di = idx[i + 1] - idx[i - 1]
            if di < 1:
                di = 1
            d = (cen_s[i + 1] - cen_s[i - 1]) / float(di)
        else:
            d = 0.0
        if axis == 1:      # 近竖直：索引是 y，质心是 x
            nx, ny = 1.0, -d
            px, py = c0, float(k0)
        else:              # 近水平：索引是 x，质心是 y
            nx, ny = -d, 1.0
            px, py = float(k0), c0
        nrm = math.sqrt(nx * nx + ny * ny)
        if nrm < 1e-9:
            continue
        nx /= nrm
        ny /= nrm

        w = None
        for hw in WIN_LADDER:
            cnt = sample_line(frame, ps, ps2, W, H, px, py, nx, ny, hw, v)
            if cnt < 0:
                # 出界就停：再放大只会更出界。宁可少一个点，
                # 也不要把图外当成背景。
                break
            if len(ts) != cnt:
                del ts[:]
                for q in range(cnt):
                    ts.append(-hw + q * SAMPLE_STEP)
            w = fwhm(ts, v)
            hw_used.append(hw)
            if w is not None or not edge_in_valley(v):
                break
        if w is not None:
            widths.append(w)

    if len(widths) < MIN_POINTS:
        return None
    return dict(width_median=_median(widths),
                width_mean=sum(widths) / float(len(widths)),
                width_std=_std(widths),
                n_points=len(widths),
                n_mask=npix,
                angle_deg=math.degrees(th) % 180.0,
                half_win_median=_median(hw_used) if hw_used else 0.0,
                stride=stride)


def _std(a):
    m = len(a)
    if m < 2:
        return 0.0
    mu = sum(a) / float(m)
    s = 0.0
    for q in a:
        d = q - mu
        s += d * d
    return math.sqrt(s / (m - 1))


# ulab 的 nonzero 返回 tuple。为了不在这里 import ulab（调用方已经有 np），
# 用一个小间接：调用前把 np.nonzero 绑到本模块。
np_nonzero = None


def bind_numpy(np_mod):
    """把 ulab.numpy 绑进来。crack_demo 已经 import 了，这里不重复 import
    （MicroPython 的模块缓存能处理重复 import，但显式绑定更好排查）。"""
    global np_nonzero
    np_nonzero = np_mod.nonzero
