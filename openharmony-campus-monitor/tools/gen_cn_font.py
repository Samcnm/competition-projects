#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
生成 SSD1306 用的 16x16 中文字模，输出 C 数组 + 预览 PNG。

字模格式必须和 hal_bsp_ssd1306.c 里 ssd1306_show_mix() 的取法一致：
    每个汉字 32 字节 = 前 16 字节（上半个字，页 y 的 8 行）
                    + 后 16 字节（下半个字，页 y+1 的 8 行）
    每字节一列，bit0 是该列最上面一行（SSD1306 页式寻址，列行式）。

字体用系统自带的 SimHei（黑体）：笔画粗、16px 下不糊，等线/宋体在这个尺寸会断笔画。
只生成节点3 OLED 用得到的那十几个字，不整个 GB2312 往里塞——一个字 32 字节，
塞一张表就是几十 KB，flash 和构建时间都不值得。
"""
import sys
from PIL import Image, ImageDraw, ImageFont

FONT = "C:/Windows/Fonts/simhei.ttf"
SIZE = 16
OUT_C = sys.argv[1] if len(sys.argv) > 1 else "ssd1306_cn_font.h"
OUT_PNG = sys.argv[2] if len(sys.argv) > 2 else "cn_font_preview.png"

# 节点3 OLED 用到的全部汉字。
#   正常 / 告警 / 级 / 烟雾 -> 第0行告警状态
#   温度 / 湿度 / 气体 / 光照 / 人体 -> 读数标签
#   有 / 无 -> 人体红外状态
#   节点 / 启动 -> 开机那一行
# 节点3 OLED 扩展（2026-11-05）：
#   气体 / 光照 / 人体 -> 调试期用过的标签，保留
# 网关 OLED 扩展（2026-11-05）：
#   网 / 关 / 在 / 线 / 离 / 连 / 接 -> 连接状态页
#   裂 / 缝 / 倾 / 斜 / 振 / 环 / 境 / 合 / 成 -> 四种硬件形态的短名
#   加 / 速 / 角 -> 加速度与倾角通道的数值标签
# 节点2 OLED 扩展（2026-11-05，单颗 VL53L1X）：
#   测 / 距 / 效 -> 第3行"测距 有效/无效"
CHARS = "".join(dict.fromkeys(
    "正常告警级烟雾温度湿气光人有无节点启动"
    "网关在线离连接裂缝倾斜振环境合成加速角"
    "测距效"
))


def render(ch, font):
    """把一个汉字渲染成 16x16 的 1 位图，居中。"""
    img = Image.new("1", (SIZE, SIZE), 0)
    d = ImageDraw.Draw(img)
    bbox = d.textbbox((0, 0), ch, font=font)
    w, h = bbox[2] - bbox[0], bbox[3] - bbox[1]
    if w > SIZE or h > SIZE:
        raise SystemExit("字形超出 16x16：%r bbox=%r" % (ch, bbox))
    d.text(((SIZE - w) // 2 - bbox[0], (SIZE - h) // 2 - bbox[1]), ch, font=font, fill=1)
    return img


def to_bytes(img):
    """16x16 位图 -> 32 字节（上 16 + 下 16），每字节一列。"""
    px = img.load()
    out = []
    for half in (0, 1):
        for x in range(SIZE):
            b = 0
            for r in range(8):
                if px[x, half * 8 + r]:
                    b |= 1 << r
            out.append(b)
    return out


def main():
    font = ImageFont.truetype(FONT, SIZE)
    glyphs = [(ch, to_bytes(render(ch, font))) for ch in CHARS]

    # 预览图：每个字旁边留 1 像素缝，放大 3 倍方便肉眼判断糊不糊
    scale = 3
    cols = 8
    rows = (len(glyphs) + cols - 1) // cols
    prev = Image.new("L", (cols * (SIZE + 1) * scale, rows * (SIZE + 1) * scale), 255)
    dp = ImageDraw.Draw(prev)
    for i, (ch, _) in enumerate(glyphs):
        cx = (i % cols) * (SIZE + 1) * scale
        cy = (i // cols) * (SIZE + 1) * scale
        dp.text((cx + 1, cy + 1), ch, font=font, fill=0)
    prev.save(OUT_PNG)

    lines = []
    lines.append("/* 自动生成，别手改。生成器：bhm_firmware/gen_cn_font.py（SimHei 16px） */")
    lines.append("/* 汉字 -> 32 字节点阵，取法见 ssd1306_show_mix() */")
    lines.append("")
    lines.append("typedef struct {")
    lines.append("    uint16_t cp;              /* Unicode 码点，UTF-8 解码后查这张表 */")
    lines.append("    unsigned char bmp[32];    /* 前 16 字节上半页，后 16 字节下半页 */")
    lines.append("} ssd1306_cn_glyph_t;")
    lines.append("")
    lines.append("#define SSD1306_CN_NUM %d" % len(glyphs))
    lines.append("")
    lines.append("static const ssd1306_cn_glyph_t g_cn_font[SSD1306_CN_NUM] = {")
    for ch, b in glyphs:
        cp = ord(ch)
        lines.append("    { 0x%04X, { /* %s */" % (cp, ch))
        for half in (0, 1):
            row = ", ".join("0x%02X" % v for v in b[half * 16:(half + 1) * 16])
            lines.append("        %s," % row)
        lines.append("    } },")
    lines.append("};")
    lines.append("")
    with open(OUT_C, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    print("wrote %s (%d glyphs) and %s" % (OUT_C, len(glyphs), OUT_PNG))


if __name__ == "__main__":
    main()
