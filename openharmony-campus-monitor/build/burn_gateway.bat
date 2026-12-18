@echo off
setlocal enabledelayedexpansion

set "BURN=C:\HiSpark Studio\tools\BurnToolCmd\BurnToolCmd.exe"
set "FW=C:\Users\10989\Desktop\bhm_firmware\bhm_gateway_alarm.fwpkg"

if not exist "%BURN%" (
    echo [ERROR] burn tool not found: %BURN%
    pause
    exit /b 1
)
if not exist "%FW%" (
    echo [ERROR] firmware not found: %FW%
    pause
    exit /b 1
)

REM NOTE: keep this file pure ASCII. The console codepage is GBK here, so UTF-8
REM Chinese comments get mis-decoded and the broken bytes end up executed as
REM commands. Comments below are English on purpose.

REM ---- list every serial port (several boards are usually plugged in at once) ----
set "PORTS="
for /f "tokens=3" %%a in ('reg query HKLM\HARDWARE\DEVICEMAP\SERIALCOMM ^| findstr /v BthModem ^| findstr REG_SZ') do set "PORTS=!PORTS! %%a"

echo ============================================================
echo   BURN GATEWAY FIRMWARE ^(SLE server + WiFi STA + MQTT/IoTDA^)
echo   BUILD: 2026-11-06 15:09, md5 04711eb6a0dd89627c8928ffbb5748f1
echo   CHANGED: two gateway-only bugs reported 2026-11-06 after on-board use.
echo            1) Buzzer keeps ringing after the node recovers. ROOT CAUSE:
echo               bhm_buzzer_poll() is the only function in bhm_buzzer.c that
echo               calls uapi_pwm_stop_group(), and the gateway never called
echo               it -- bhm_gw_ui_poll() only called bhm_buzzer_alarm_poll(),
echo               which starts beeps, and nothing ever reaped them. After the
echo               first beep the PWM group output a square wave forever. The
echo               nodes never had this bug (bhm_node.c calls bhm_buzzer_poll()
echo               every 200ms). FIX: bhm_gw_ui_poll() now calls
echo               bhm_buzzer_poll() right before alarm_poll, and level==0
echo               stops the group at once instead of waiting the beep out.
echo            2) OLED garbled after a node goes abnormal. ROOT CAUSE:
echo               ssd1306_show_mix() only writes pixels to GDDRAM and never
echo               clears the row. The connection page runs up to 114px wide
echo               but the alarm page "ALARM L3" is only 50px, so writing it
echo               straight on top left half a glyph of the previous page on
echo               the right. FIX: same trick as node-side bhm_oled_pad_line
echo               -- pad every line with spaces to 128px before writing. The
echo               space glyph is all zero, so those columns go dark.
echo   CHANGED: shared bhm_alarm.c VIB channel is now pulse-style with a
echo            200ms tick, matching the nodes. The gateway MUST be rebuilt
echo            together with the nodes -- running the old gateway against
echo            new node firmware gives "node pulse-style, gateway
echo            continuous-style" and the two disagree on the alarm level.
echo   After burn, expect:
echo     [bhm] gateway up, name:BHM-GW
echo     [bhm] node table online:N linked:N
echo     [iotda] mqtt connected
echo     [iotda] sub_devices/add ...
echo     [bhm] alarm id:N type:xx level:N ...   (only when a threshold trips)
echo ============================================================
echo.
if defined PORTS (
    echo Serial ports seen:%PORTS%
) else (
    echo No serial port detected. Is the board plugged in?
)
echo.

set /p PORT=Serial port - type it yourself, e.g. COM6 :
if "%PORT%"=="" (
    echo [ERROR] no serial port given.
    pause
    exit /b 1
)

echo.
echo Using port %PORT%  baud 115200
echo.
echo ^^!^^!^^! HOW TO TIME THE RESET ^^!^^!^^!
echo   1. Press and HOLD the RESET button on the board. Do not release.
echo   2. Press Enter here to start the burn tool.
echo   3. The moment "Please reset the device" appears, RELEASE the button.
echo   4. Do not touch it again. Do NOT unplug the USB cable.
echo.
pause

"%BURN%" --burn -n ws63 -m serial %PORT% --baudRate 115200 0 0 -f "%FW%"

echo.
echo ============================================================
echo   Burn finished. Open %PORT% at baud 115200 and press RESET once.
echo   Expect: [bhm] gateway up, name:BHM-GW
echo   Or capture:  python tools\cap_serial.py 40 gw_alarm.txt %PORT%
echo ============================================================
pause
