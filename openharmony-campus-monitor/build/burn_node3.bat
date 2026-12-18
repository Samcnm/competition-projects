@echo off
setlocal enabledelayedexpansion

set "BURN=C:\HiSpark Studio\tools\BurnToolCmd\BurnToolCmd.exe"
set "FW=C:\Users\10989\Desktop\bhm_firmware\bhm_node3_all.fwpkg"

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

echo ============================================================
echo   BURN NODE 3 FIRMWARE ^(AHT20 + MQ-2 + PIR + GL5516^)
echo   BUILD: 2026-11-06 15:13, md5 1b24ef52697ed8724c4d0cc20cfead03
echo   CHANGED: no functional change on this node. The two bugs fixed this
echo            round are both gateway-side, but the shared bhm_buzzer.c /
echo            bhm_alarm.c changed comments, so all four packages were
echo            rebuilt together -- burn this one WITH the gateway. Verified
echo            to contain the log strings "oled init" and
echo            "alarm led selftest done" (if either is missing the LED
echo            never flashes).
echo   CHANGED: Rebuilt only because hal_bsp_ssd1306.c changed -- ssd1306_init()
echo            now returns the result of its first I2C write instead of a
echo            hardcoded success, so "oled init:0x0" is a real answer on every
echo            node. For THIS node it is a functional no-op: the OLED at 0x3C
echo            is the established wiring here, it answers, and the first write
echo            returns 0 exactly as before. Reflashing is optional.
echo   CHANGED: the previous package could not be built at all -- the HW3
echo            OLED block had a duplicated tail (an extra copy of the tilt
echo            line plus a stray closing brace), so bhm_node.c stopped with
echo            "expected identifier or '(' before '}'" at line 563. That
echo            duplication is removed.
echo            SW-420 is now sampled every 200ms and uses the pulse FSM,
echo            same as node 1.
echo   NOTE: this build DOES contain MPU6050 + SW-420 in the HW3 branch.
echo         The user has the MPU6050 module mounted on the wall, so this
echo         is intended. Tilt thresholds are the structural-survey figures
echo         0.2 / 0.5 / 1.0 deg (bhm_alarm.c [3] row = 20/50/100), NOT the
echo         bench-top 0.5/1.0/2.0 -- the desk surface alone eats 0.2 deg,
echo         which is why the old values were wider.
echo         MPU6050: I2C1 = J3-1 (IO16) SCL / J3-2 (IO15) SDA, addr 0x68
echo                  or 0x69 (ADO is a flywire, driver probes both).
echo                  VCC must be 5V (J3-12 = USB_5V), NOT 3V3 (J3-11):
echo                  the GY-521 has its own 3.3V LDO fed from the VCC pin.
echo                  GND = J3-10, must be shared. Pull-ups are onboard
echo                  (4.7k), do not add any.
echo         SW-420  : J3-5 = IO13, same pin as node 1 and node 2.
echo   Board: EXB + HOME stacked      Node ID: 3
echo   After burn, expect:
echo     [bhm] node up, id:3, looking for BHM-GW
echo     [bhm] i2c bus1 init:0x0
echo     [bhm] AHT20 init:0x0
echo     [bhm] mpu6050 init:0x0
echo     [bhm] adc init:0x0
echo     [bhm] smoke gpio8 dir:0x0
echo     [bhm] pir gpio14 dir:0x0
echo     [bhm] vib gpio13 mode:0x0 pull:0x0 dir:0x0
echo     [bhm] tel seq:N ... crack:^<MQ-2 mV^> temp:26xx hum:4xxx light:^<mV^> flags:00
echo ============================================================
echo.
REM ---- auto-detect the board's COM port (CH340, non-Bluetooth) ----
REM Bluetooth ports in SERIALCOMM are all named \Device\BthModem*, so findstr /v drops them.
REM With several boards plugged in the for loop overwrites DETECTED with the last match,
REM so list every candidate and let the human pick instead of silently burning the wrong board.
set "DETECTED="
set /a IDX=0
for /f "tokens=3" %%a in ('reg query HKLM\HARDWARE\DEVICEMAP\SERIALCOMM ^| findstr /v BthModem ^| findstr REG_SZ') do (
    set /a IDX+=1
    echo   [!IDX!] %%a
    set "DETECTED=%%a"
)
if defined DETECTED (
    echo   non-Bluetooth ports above; default = !DETECTED!
) else (
    echo   No serial port detected. Is the board plugged in?
)
echo.

set /p PORT=Serial port [press Enter for %DETECTED%] :
if "%PORT%"=="" set "PORT=%DETECTED%"

if "%PORT%"=="" (
    echo [ERROR] no serial port given. Plug in the board and retry.
    pause
    exit /b 1
)

REM ---- pre-check: being listed in SERIALCOMM does not mean the port is alive.
REM After the board's USB drops, the registry keeps a ghost entry: CreateFile succeeds
REM but SetCommState fails, and the burn tool only says "SetCommState failed", which
REM tells you nothing. Say it plainly here instead.
REM If the burn dies with SetCommState failed, the CH340 bridge is hung: run
REM   python port_probe.py COM9
REM and if it says DEAD, unplug the USB from the PC side, wait 5s, plug it back.
set "PORTOK="
for /f "tokens=3" %%a in ('reg query HKLM\HARDWARE\DEVICEMAP\SERIALCOMM ^| findstr /v BthModem ^| findstr REG_SZ') do if /i "%%a"=="%PORT%" set "PORTOK=1"
if not defined PORTOK (
    echo [ERROR] %PORT% is not a live serial port right now.
    echo         The board is unplugged, or the USB dropped mid-session.
    echo         Unplug the cable, wait 5 seconds, plug it back in firmly,
    echo         wait for the Windows connect sound, then retry.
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
echo   Expect: [bhm] node up, id:3, looking for BHM-GW
echo   Or capture:  python tools\cap_serial.py 40 node3_alarm.txt %PORT%
echo   flags bit2 = PIR ^(GPIO_14 high = someone moved^)
echo   flags bit3 = smoke ^(MQ-2 DOUT low = alarm^)
echo   flags bit4 = buzzer sounding on this node
echo   flags bit5 = a threshold channel is in alarm state
echo   OLED row 0 shows STATUS: NORMAL or ALARM Ln CHANNEL value
echo ============================================================
pause
