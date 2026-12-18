@echo off
setlocal enabledelayedexpansion

set "BURN=C:\HiSpark Studio\tools\BurnToolCmd\BurnToolCmd.exe"
set "FW=C:\Users\10989\Desktop\bhm_firmware\bhm_node2_all.fwpkg"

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
echo   BURN NODE 2 FIRMWARE  -- crack node, VL53L1X ToF on I2C1
echo   BUILD: 2026-11-06 15:16, md5 df21faeb6050691f08498ecdc593e11b
echo   CHANGED: Rebuilt only because hal_bsp_ssd1306.c changed -- ssd1306_init()
echo            now returns the result of its first I2C write instead of a
echo            hardcoded success, so "oled init:0x0" is a real answer on every
echo            node. For THIS node it is a functional no-op: the OLED at 0x3C
echo            is the established wiring here, it answers, and the first write
echo            returns 0 exactly as before. Reflashing is optional.
echo   CHANGED: SW-420 now uses the pulse FSM and is sampled every 200ms,
echo            same as node 1 and node 3. The previous package kept the
echo            continuous-style VIB channel (1000/4000/6000ms), which
echo            could not reach any vibration level no matter how the
echo            thresholds were tuned -- the switch only conducts for tens
echo            to hundreds of milliseconds and a 1s sample misses it.
echo            The g_last_frame_j fix is still in this build.
echo   CHANGED: g_last_frame_j now seeded at uart init, so link can no
echo            longer read 1 before the first frame arrives. The old
echo            package printed link:1 rx:0 bad:0 once at every boot.
echo.
echo   The crack route is VL53L1X laser ToF on I2C1, addr 0x29.
echo   K230D has been changed to run standalone and is NO LONGER wired to
echo   this node, so crack_width stays 0 and only crack_width2 carries data.
echo.
echo   SENSORS ON THIS NODE:
echo     VL53L1X  laser ToF, I2C1, addr 0x29, crack -^> crack_width2
echo              VCC = 3V3, GND shared, SDA/SCL share the bus with the OLED
echo     SW-420    vibration switch, GPIO_13 = EXB J3-5
echo     OLED      SSD1306 0x3C on I2C1
echo     Buzzer    GPIO_3 PWM ch3 (onboard, shared by all three nodes)
echo.
echo   ^^!^^!^^! WHAT THE ToF CAN AND CANNOT SEE -- READ BEFORE TRUSTING IT ^^!^^!^^!
echo     The VL53L1X data sheet (DocID031281 Rev 3, section 3.3) gives a
echo     MINIMUM RANGE of 4 cm: closer than that a target is detected but
echo     the measurement is not accurate. Tables 6/7/8 give +/-20mm dark
echo     field and +/-25mm ambient light error.
echo     The crack on this model is 0-20 mm wide and the sensor sits FLAT
echo     against the material, so the entire range is smaller than the
echo     sensor's own error. The ToF therefore CANNOT yield a true crack
echo     width -- it only answers "is the crack open or not".
echo     A constant 0 mm with the lens flat on the material is CORRECT,
echo     not a fault. That is also why adding a sheet of white paper
echo     changes nothing: the lens already touches the surface.
echo     The alarm criterion is "nonzero means alarm":
echo       crack2 = 0        -^> crack closed, channel stays at level 0
echo       crack2 = nonzero  -^> crack open, L1
echo     Only ONE level is configured on purpose: splitting 0-20 mm into
echo     three bands would sort noise, not crack width.
echo     To get a real width later: move the lens back to at least 50mm
echo     from the surface (standoff / sleeve / bracket), then set the
echo     CRACK_B enter values back to 300/1000/3000 in bhm_alarm.c.
echo.
echo   EXB J7 JUMPER: leave it alone. J7 only mattered for UART2 RX (IO7)
echo     back when the K230D fed crack frames over serial. The ToF route
echo     uses I2C, so the jumper position no longer changes anything.
echo.
echo   I2C1 BUS ON THIS NODE (two devices, both must answer):
echo     OLED    0x3C -- boot prints "oled init:0x0", nonzero = socket empty
echo     VL53L1X 0x29 -- boot prints "vl53l1x init:0 (0 = one online)"
echo   A single VL53L1X MUST go through vl53l1x_init_one(0x29).
echo   vl53l1x_init2() uses both xshut params as "hold reset" AND "init
echo   this one" at the same time -- passing 0xFF for both inits NEITHER.
echo.
echo   TELEMETRY LOGS ARE THROTTLED now (both this node and the gateway):
echo     an unchanged line is no longer reprinted. Expect one heartbeat line
echo     per 60s while idle, and an immediate line the moment any reading
echo     changes. This is deliberate -- the old print-every-frame behaviour
echo     buried the useful lines (register, offline, alarm level change,
echo     I2C failure). seq and node_id are excluded from the comparison.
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
echo   3. Wait for EITHER of these lines:
echo        "Please power off, then power on the device"
echo        "Please reset the device"
echo      (the tool prints the FIRST one; do not wait for a specific wording)
echo   4. The moment you see it, RELEASE the button.
echo   5. Do not touch it again. Do NOT unplug the USB cable.
echo   If nothing appears within ~15 seconds, release the button anyway and
echo   press it once more -- the tool keeps retrying.
echo.
pause

"%BURN%" --burn -n ws63 -m serial %PORT% --baudRate 115200 0 0 -f "%FW%"

echo.
echo ============================================================
echo   Burn finished. Open %PORT% at baud 115200 and press RESET once.
echo.
echo   EXPECT ON BOOT, in this order:
echo     [bhm] node up, id:2, looking for BHM-GW
echo     [bhm] i2c bus1 init:0x0
echo     [bhm] oled init:0x0
echo     [bhm] vib gpio13 mode:0x0 pull:0x0 dir:0x0
echo       all three must be 0. They are errcode RETURN values, not the
echo       arguments passed in: PIN_PULL_TYPE_UP=3 is what the code asks
echo       uapi_pin_set_pull() for, 0x0 is what comes back. pull:0x0 is
echo       the correct, healthy output -- do not go hunting for 0x3.
echo       A 0 return does NOT prove the pin works -- set_dir never touches
echo       the pinmux, so a missing set_mode also returns 0 but reads back
echo       a constant low level. That exact bug made the whole house model
echo       give no reaction on 2026-11-05.
echo     [bhm] k230d uart2 ok tx:0x0 rx:0x0 cb:0x0 baud:115200
echo       tx/rx/cb are the two pin_set_mode results and the callback
echo       registration. Any nonzero = pinmux or UART init failed.
echo     then 3 buzzer beeps -- the self-test
echo.
echo   ONCE PER SECOND (the local sample line):
echo     [bhm] k230d link:0 crack:0(0.01mm) tof:0mm st:0x00 sig:9360kcps vib gpio13 raw:0 rx:0 bad:0
echo       tof = distance in mm. st = user status, 0 = valid.
echo       sig = peak signal rate in kcps. It tells the two zero-reading
echo       cases apart: near zero = light path broken, normal = target
echo       simply too close / below minimum range.
echo       link/crack/rx/bad are the K230D serial path and are DEAD now:
echo       they stay 0 forever and that is expected, not a fault.
echo.
echo   NO CRACK SENSOR WIRED YET? That is fine and expected:
echo     tof reads 0, st reads 14 (below range), and the node still boots,
echo     still buzzes, still shows the OLED. The crack channel never
echo     opens, so the gateway holds the crack alarm at level 0.
echo.
echo   OLED, 4 lines, refreshed every second even with the gateway offline:
echo     line0  zhengchang / gaojing Ln [ch]   = alarm level + channel
echo     line1  liefeng N.N mm                 = ToF crack reading
echo     line2  zhendong you-zhendong / wu-zhendong = SW-420 state
echo     line3  ToF xinlv NN kcps              = peak signal rate
echo     The Chinese is rendered by the 16x16 font and is correct on screen;
echo     pinyin is written here only because this .bat must stay pure ASCII.
echo     line1 branches on the last ToF status: valid prints the number,
echo     status 14 prints "liefeng diyu liangcheng" (below range), any
echo     other status prints "liefeng dubu shu wuxiao" (invalid reading).
echo     Do NOT go back to printing crack_width2 blindly -- on this crack
echo     the status is permanently 14 and the value permanently 0, so the
echo     screen would read "liefeng 0.0mm" and look like a real 0 result.
echo.
echo   ALARM THRESHOLDS (crack, ToF, "nonzero means alarm"):
echo     L1 only. enter 1 mm, exit 0.8 mm -- the reading must fall all the
echo     way back to 0 before the channel releases.
echo     There is deliberately no L2/L3: the whole 0-20mm range is smaller
echo     than the sensor's own +/-20/25mm error, so extra bands would sort
echo     noise rather than crack width. The 2 s debounce is what stops
echo     false alarms, not a minimum-distance gate.
echo.
echo   TROUBLESHOOTING:
echo     tof 0, st 14, sig normal  -^> lens is flat on the material. That
echo                            is the CORRECT reading here, not a fault.
echo                            Widen the crack and confirm the number moves.
echo     vl53l1x init nonzero  -^> I2C1 wiring / VCC / GND. Buzz SDA to
echo                            0x29, and check the OLED answers 0x3C too.
echo     oled init nonzero     -^> no screen in the LCD1 socket. Sensors
echo                            keep working regardless.
echo.
echo   Capture for analysis:  python tools\cap_serial.py 15 node2_fix.txt %PORT%
echo ============================================================
pause
