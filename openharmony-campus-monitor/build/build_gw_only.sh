#!/bin/bash
# 只重编网关。2026-11-06 本轮只改了 bhm_mqtt.c（补 pir / vib_switch 两个属性）
# 和 wifi/wifi_connect.c（扫描不到 AP 时把空口里的 SSID 列出来），两个文件都是
# 网关独有，节点 CMakeLists 不编它们，所以三个节点的包一个都不用动。
#
# 沿用 build_alarm.sh 的两条防呆：build.py 退出码自己接（管道退出码取自 tail
# 永远是 0）；复制前用分支签名串校验包内容（-F 必须加，签名里带 [] 和引号）。
set -eo pipefail
export PATH="/c/HiSpark Studio/tools/Windows/ninja:/c/HiSpark Studio/tools/Windows/cc_riscv32_win_env:$PATH"
cd /c/w/src

CFGDIR=build/config/target_config/ws63/menuconfig/acore
CFG=$CFGDIR/ws63_liteos_app.config
OUT=/c/Users/10989/Desktop/bhm_firmware
PKG=output/ws63/fwpkg/ws63-liteos-app/ws63-liteos-app_all.fwpkg

echo "================ BUILD GATEWAY ================"
cp "$CFGDIR/ws63_liteos_app.config.gw" "$CFG"
rm -rf output/ws63/acore/ws63-liteos-app
if ! python build.py ws63-liteos-app > /tmp/bhm_gw_only.log 2>&1; then
    echo "!!!!! GATEWAY BUILD FAILED"
    grep -n "error:" /tmp/bhm_gw_only.log | head -30
    tail -30 /tmp/bhm_gw_only.log
    exit 1
fi
tail -3 /tmp/bhm_gw_only.log

# 原有签名
grep -aqF "[bhm] gateway up" "$PKG" || { echo "!!!!! gateway signature missing"; exit 1; }
grep -aqF "node offline" "$PKG" || { echo "!!!!! offline alarm string missing"; exit 1; }
# 本轮新增：WiFi 诊断串。扫不到 AP 时它把空口里的 SSID 全列出来，
# 少了这条板上还是只打一句 "Can not find AP"，现场照样看不出频段/名字问题。
grep -aqF '[wifi] want ssid:' "$PKG" || { echo "!!!!! wifi scan diagnostic missing"; exit 1; }
# 本轮新增：两个开关量属性。格式串必须原样搜，%u 在二进制里不会被替换。
grep -aqF '"pir":%u' "$PKG" || { echo "!!!!! pir property missing"; exit 1; }
grep -aqF '"vib_switch1":%u' "$PKG" || { echo "!!!!! vib_switch1 property missing"; exit 1; }
grep -aqF '"vib_switch2":%u' "$PKG" || { echo "!!!!! vib_switch2 property missing"; exit 1; }
# 2026-11-09 告警灯改成 WS2812B 驱动，网关这块 EXB 板同样要点灯
grep -aqF "ws2812 gpio%d" "$PKG" || { echo "!!!!! ws2812 driver missing"; exit 1; }
grep -aqF "ws2812 selftest done" "$PKG" || { echo "!!!!! ws2812 selftest missing"; exit 1; }
# 2026-11-11 裂缝有效位独立小报文（见 bhm_mqtt.c publish_telemetry）
grep -aqF '"crack2_valid":%u' "$PKG" || { echo "!!!!! crack2_valid report missing"; exit 1; }
# 2026-11-12 改成单设备接入：子设备主题必须彻底消失，属性和告警都发到
# 本机 sys/properties/report；同时新字段 crack_mm / buzzer 必须编进包里。
if grep -aqF '/sys/gateway/sub_devices/' "$PKG"; then echo "!!!!! sub-device topic still present"; exit 1; fi
grep -aqF '/sys/properties/report' "$PKG" || { echo "!!!!! device property topic missing"; exit 1; }
grep -aqF '"crack_mm":%s' "$PKG" || { echo "!!!!! crack_mm property missing"; exit 1; }
grep -aqF '"buzzer":%u' "$PKG" || { echo "!!!!! buzzer property missing"; exit 1; }
# 2026-11-12 新增：节点在线位图（bit0..2 = 节点1..3）
grep -aqF '"node_online_mask":%u' "$PKG" || { echo "!!!!! node_online_mask missing"; exit 1; }
# 负面校验：节点独有的分支串不应该出现在网关包里
for s in "AHT20 init" "mpu6050 init" "vib gpio%d"; do
    if grep -aqF "$s" "$PKG"; then echo "!!!!! node-only string leaked: $s"; exit 1; fi
done

cp "$PKG" "$OUT/bhm_gateway_alarm.fwpkg"
python - <<'EOF'
import hashlib, os
p = r'C:\Users\10989\Desktop\bhm_firmware\bhm_gateway_alarm.fwpkg'
print('size %d  md5 %s' % (os.path.getsize(p),
      hashlib.md5(open(p,'rb').read()).hexdigest()))
EOF
echo "gateway ok -> $OUT/bhm_gateway_alarm.fwpkg"
