#!/bin/bash
# 构建单个节点固件。用法： ./build_node.sh 1|2|3
#
# 取代原来 build_node2.sh / build_node3.sh / build_nodes.sh 三份只差一个数字的克隆。
# 节点2 是裂缝节点（K230D + SW-420），节点1 是倾角振动（MPU6050 + SW-420），
# 节点3 是环境（HOME 板）。
#
# 防呆设计，全部是被坑过才加的：
# 1) build.py 的退出码必须自己接。写 `python build.py ... | tail -25` 时管道退出码
#    取自 tail，永远是 0，set -e 捕获不到失败，于是把上一次构建残留的 fwpkg 复制成
#    新包——2026-11-02 就这样把节点3 的固件误标成 node1/node2，三个包 md5 完全
#    相同。现在全量日志落盘，失败就 exit 1。
# 2) 复制前校验包内容签名。三个节点的分支字符串互斥，烧错节点的固件很难发现。
#    -F 是必须的：签名里带 []，不加 -F 时 grep 把 [vl53] 当字符类，永远匹配不到
#    字面量，会把好包误判成坏包（2026-11-02 踩过）。
# 3) BHM_NODE_ID 编完必须还原。源码里留着 2、桌面上放着 node1 的包，下次手改
#    就会漏——这是"改固件先确认板上版本"翻车的经典路径。
set -eo pipefail
export PATH="/c/HiSpark Studio/tools/Windows/ninja:/c/HiSpark Studio/tools/Windows/cc_riscv32_win_env:$PATH"
cd /c/w/src

N="${1:-}"
if [ "$N" != "1" ] && [ "$N" != "2" ] && [ "$N" != "3" ]; then
    echo "用法: $0 1|2|3"; exit 1
fi

NODE_HDR=application/samples/Farsight/sle_07_bhm_node/bhm_node.h
CFG=build/config/target_config/ws63/menuconfig/acore/ws63_liteos_app.config
CFGDIR=build/config/target_config/ws63/menuconfig/acore
OUT=/c/Users/10989/Desktop/bhm_firmware
PKG=output/ws63/fwpkg/ws63-liteos-app/ws63-liteos-app_all.fwpkg

# 每个节点独有的分支签名串：只有对应硬件形态才会编进二进制。
# node2 那条 2026-11-05 换过——原来是 "[vl53] init done"，VL53L1X 整条路线拆除后
# 改成 UART 链路起来时打的那行。
sig_of() {
    case "$1" in
        1) echo "mpu6050 init" ;;
        2) echo "k230d uart2 ok" ;;
        3) echo "AHT20 init" ;;
    esac
}

# 进来先把原值记下来，收尾原样还回去。别用 grep -oP：这台机器的 locale 下
# GNU grep 直接报 "-P supports only unibyte and UTF-8 locales"，脚本第一行就死。
ORIG="$(sed -n 's/^#define BHM_NODE_ID \([0-9][0-9]*\).*/\1/p' "$NODE_HDR")"
echo "================ BUILD NODE $N (源码里原是 $ORIG) ================"

sed -i "s/^#define BHM_NODE_ID .*/#define BHM_NODE_ID $N/" "$NODE_HDR"
grep -n "^#define BHM_NODE_ID" "$NODE_HDR"

cp "$CFGDIR/ws63_liteos_app.config.node" "$CFG"
rm -rf output/ws63/acore/ws63-liteos-app

LOG=/tmp/bhm_node${N}_build.log
if ! python build.py ws63-liteos-app > "$LOG" 2>&1; then
    # 失败也要把节点头还原，否则下一次构建的是上一个节点
    sed -i "s/^#define BHM_NODE_ID .*/#define BHM_NODE_ID $ORIG/" "$NODE_HDR"
    echo "!!!!! BUILD NODE $N FAILED - 保留桌面上旧的 bhm_node${N}_all.fwpkg 不动"
    grep -n "error:" "$LOG" | head -20
    tail -20 "$LOG"
    exit 1
fi
tail -3 "$LOG"

SIG="$(sig_of "$N")"
if ! grep -aqF "$SIG" "$PKG"; then
    sed -i "s/^#define BHM_NODE_ID .*/#define BHM_NODE_ID $ORIG/" "$NODE_HDR"
    echo "!!!!! SIGNATURE CHECK FAILED for node $N: '$SIG' not in $PKG"
    echo "      refusing to copy - the package is not node $N firmware."
    exit 1
fi

cp "$PKG" "$OUT/bhm_node${N}_all.fwpkg"
ls -la "$OUT/bhm_node${N}_all.fwpkg"
echo "signature ok: $SIG"

# 收尾：还原节点头，和源码树保持一致
sed -i "s/^#define BHM_NODE_ID .*/#define BHM_NODE_ID $ORIG/" "$NODE_HDR"
echo "NODE$N BUILD DONE, BHM_NODE_ID restored to $ORIG"
