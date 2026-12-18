#!/bin/bash
# 本项目唯一的构建入口：网关 + 节点1 + 节点3。
#
# 2026-11-05 起节点1 也要编：它不再是占位分支。MPU6050 模块 + SW-420 已经接上，
# 原来读的 SHT20/AP3216C 套件里根本没有，节点1 从落地那天起上报的就是一座
# 0℃/0%RH 的假楼。现在倾角/振动/加速度三个通道第一次真的有数据。
#
# 节点2 不编也不烧：本轮只动了 HW1 和 HW3 两个分支，裂缝节点（HW2）的代码路径
# 一行没改，行为完全一致，桌面上的 bhm_node2_all.fwpkg 仍然和源码同步。
# 注意 hal_bsp_mpu6050.c 现在对所有节点都编（CMakeLists 里无条件列着），
# 所以 node2 的二进制体积会变，但跑起来和板上那份一模一样。
#
# 沿用两条防呆：build.py 退出码必须自己接（管道退出码取自 tail
# 永远是 0，2026-11-02 就这样把三个节点固件误标成同一个包）；复制前用分支签名串
# 校验包内容（-F 必须加，签名里带 []）。
set -eo pipefail
export PATH="/c/HiSpark Studio/tools/Windows/ninja:/c/HiSpark Studio/tools/Windows/cc_riscv32_win_env:$PATH"
cd /c/w/src

NODE_HDR=application/samples/Farsight/sle_07_bhm_node/bhm_node.h
CFG=build/config/target_config/ws63/menuconfig/acore/ws63_liteos_app.config
CFGDIR=build/config/target_config/ws63/menuconfig/acore
OUT=/c/Users/10989/Desktop/bhm_firmware
PKG=output/ws63/fwpkg/ws63-liteos-app/ws63-liteos-app_all.fwpkg

# 进来先把原值记下来，收尾原样还回去。写死成 3 会和 build_node.sh 的"还原成
# 进来时的值"打架：两个脚本谁后跑谁说了算，桌面上的包和源码里的节点头就这么对不上。
# 别用 grep -oP：本机 locale 下 GNU grep 会报 "-P supports only unibyte and
# UTF-8 locales"，脚本第一行就退。
ORIG="$(sed -n 's/^#define BHM_NODE_ID \([0-9][0-9]*\).*/\1/p' "$NODE_HDR")"
echo "================ 源码里 BHM_NODE_ID 原是 $ORIG ================"

# ---- 1. 网关 ----
echo "================ BUILD GATEWAY ================"
cp "$CFGDIR/ws63_liteos_app.config.gw" "$CFG"
rm -rf output/ws63/acore/ws63-liteos-app
if ! python build.py ws63-liteos-app > /tmp/bhm_gw_alarm.log 2>&1; then
    echo "!!!!! GATEWAY BUILD FAILED"
    grep -n "error:" /tmp/bhm_gw_alarm.log | head -30
    tail -30 /tmp/bhm_gw_alarm.log
    exit 1
fi
tail -3 /tmp/bhm_gw_alarm.log
grep -aqF "[bhm] gateway up" "$PKG" || { echo "!!!!! gateway signature missing"; exit 1; }
# 新增日志串必须真的编进包里，否则板上跑的还是旧逻辑
grep -aqF "node offline" "$PKG" || { echo "!!!!! offline alarm string missing"; exit 1; }
# 2026-11-11 新增：裂缝有效位。少了它平台上还是分不清"测到 0mm"和"没数据"。
grep -aqF '"crack2_valid":%u' "$PKG" || { echo "!!!!! crack2_valid report missing"; exit 1; }
# 2026-11-12 改成单设备接入：子设备主题必须彻底消失；新字段 crack_mm / buzzer 必须在。
if grep -aqF '/sys/gateway/sub_devices/' "$PKG"; then echo "!!!!! sub-device topic still present"; exit 1; fi
grep -aqF '"crack_mm":%s' "$PKG" || { echo "!!!!! crack_mm property missing"; exit 1; }
grep -aqF '"buzzer":%u' "$PKG" || { echo "!!!!! buzzer property missing"; exit 1; }
grep -aqF '"node_online_mask":%u' "$PKG" || { echo "!!!!! node_online_mask missing"; exit 1; }
cp "$PKG" "$OUT/bhm_gateway_alarm.fwpkg"
echo "gateway ok -> $OUT/bhm_gateway_alarm.fwpkg"

# ---- 2/3. 节点 ----
# 每个节点独有的分支签名串：只有对应硬件形态才会编进二进制。
sig_of() {
    case "$1" in
        1) echo "mpu6050 init" ;;
        3) echo "AHT20 init" ;;
    esac
}

# 本轮新增、必须真的编进包里的日志串，按节点分开（空格分隔，可多个）。
# 坑：源码里是 printf("[bhm] vib gpio%d mode:...")，%d 在二进制里不会被替换，
# 所以搜 "vib gpio13" 永远命中 0 次（2026-11-05 三个包全是 0，白查半天）。
# 必须搜格式串本身 "vib gpio%d"。
# 2026-11-09 告警灯改成 WS2812B 驱动：ws2812 gpio%d 证明 bhm_ws2812_init 编进去了，
# ws2812 selftest done 证明上电三色自检也在——少任何一条板上都不会亮。
# （旧版搜的 "alarm led gpio%d" 已随静态 GPIO 实现一起删除。）
extra_of() {
    case "$1" in
        1) echo "vib gpio%d ws2812 gpio%d" ;;
        3) echo "oled init ws2812 selftest done" ;;
    esac
}

# 编译失败或签名缺失时都要把节点头还回去，抽成函数免得每处复制一行 sed
restore_hdr() {
    sed -i "s/^#define BHM_NODE_ID .*/#define BHM_NODE_ID $ORIG/" "$NODE_HDR"
}

for N in 1 3; do
    echo "================ BUILD NODE $N ================"
    sed -i "s/^#define BHM_NODE_ID .*/#define BHM_NODE_ID $N/" "$NODE_HDR"
    grep -n "^#define BHM_NODE_ID" "$NODE_HDR"
    cp "$CFGDIR/ws63_liteos_app.config.node" "$CFG"
    rm -rf output/ws63/acore/ws63-liteos-app

    LOG=/tmp/bhm_node${N}_alarm.log
    if ! python build.py ws63-liteos-app > "$LOG" 2>&1; then
        # 失败也必须还原节点头。原来这里直接 exit 1，跳过了收尾的还原——
        # 2026-11-06 节点3 编译失败（OLED 块重复粘贴）时 BHM_NODE_ID 就留在 3
        # 没还回去，之后每次构建脚本都报"源码里原是 3"，桌面上的包和源码
        # 节点头就是这么对上的。
        restore_hdr
        echo "!!!!! BUILD NODE $N FAILED - 保留桌面上旧的 bhm_node${N}_all.fwpkg 不动"
        echo "      BHM_NODE_ID restored to $ORIG"
        grep -n "error:" "$LOG" | head -30
        tail -30 "$LOG"
        exit 1
    fi
    tail -3 "$LOG"

    SIG="$(sig_of "$N")"
    if ! grep -aqF "$SIG" "$PKG"; then
        restore_hdr
        echo "!!!!! SIGNATURE CHECK FAILED for node $N: '$SIG' not in $PKG"
        echo "      BHM_NODE_ID restored to $ORIG"
        exit 1
    fi
    # 新增日志串必须真的编进包里，否则板上跑的还是旧逻辑
    for E in $(extra_of "$N"); do
        if ! grep -aqF "$E" "$PKG"; then
            restore_hdr
            echo "!!!!! node $N: '$E' missing from package"
            echo "      BHM_NODE_ID restored to $ORIG"
            exit 1
        fi
    done
    cp "$PKG" "$OUT/bhm_node${N}_all.fwpkg"
    echo "node $N ok: $SIG + $(extra_of "$N")"
done

# 收尾：节点头还原成进来时的值，和源码树保持一致（别写死成 3，见上面 ORIG）
sed -i "s/^#define BHM_NODE_ID .*/#define BHM_NODE_ID $ORIG/" "$NODE_HDR"
echo "ALL ALARM BUILDS DONE, BHM_NODE_ID restored to $ORIG"
ls -la "$OUT"/bhm_gateway_alarm.fwpkg "$OUT"/bhm_node1_all.fwpkg "$OUT"/bhm_node3_all.fwpkg
md5sum "$OUT"/bhm_gateway_alarm.fwpkg "$OUT"/bhm_node1_all.fwpkg "$OUT"/bhm_node3_all.fwpkg
