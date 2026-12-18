@echo off
setlocal enabledelayedexpansion

set "BURN=C:\HiSpark Studio\tools\BurnToolCmd\BurnToolCmd.exe"
set "FW=C:\Users\10989\Desktop\bhm_firmware\bhm_node1_all.fwpkg"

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
echo   BURN NODE 1 FIRMWARE ^(MPU6050 tilt/accel + SW-420 vibration + OLED^)
echo   BUILD: 2026-11-06 15:11, md5 4475c324cb0f23fd5dcb700bc8f1a479
echo   CHANGED: no logic change on this node. The two bugs fixed this round
echo            are both gateway-side, but the shared bhm_buzzer.c /
echo            bhm_alarm.c changed comments, so all four packages were
echo            rebuilt together -- burn this one WITH the gateway. Verified
echo            to contain the log strings "mpu6050 init", "vib gpio%%d" and
echo            "alarm led gpio%%d".
echo   CHANGED: tare baseline + fix a uint32 overflow in atan2_centi. The two
echo            must be burned together:
echo            1) Auto-tare about 5s after power-on: 5 consecutive vibration
echo               amplitudes ^<=150mg make the current posture the zero-tilt
echo               baseline; pitch then = angle turned away from baseline
echo               (0..180 deg) and roll is always 0. This fixes "module glued
echo               on crooked, stuck at 0.9 deg inside the L1 hysteresis
echo               deadband and locked in alarm forever". Tilt thresholds
echo               change with it to 20/45/80 deg (flat 0 deg is silent,
echo               lying down 90 deg is L3).
echo            2) mpu6050_atan2_centi had uint32_t z = (num ^<^< 16) / den,
echo               which overflows. The tare path feeds cross/dot products of
echo               magnitude 6.7e7; once num reaches 65536, num ^<^< 16 spills
echo               out of uint32 and z drops from 65536 down to a few dozen,
echo               so the polynomial degenerates into a constant. Symptom:
echo               0 deg and 90 deg read correctly (num happens to be near 0
echo               in those two directions) but 1..89 deg all collapse to
echo               0.0x deg or jump straight to 90 deg. Now uses a 64-bit
echo               intermediate.
echo            ---------- older changelog entries below ----------
echo   CHANGED: THE ROOT CAUSE. The MPU-6050 powers up ASLEEP (PWR_MGMT_1
echo            reads 0x40, bit6 = SLEEP) and every accel/gyro register
echo            reads 0 while it sleeps. The old init order was:
echo              read WHO_AM_I -- mismatch -- run the accel-magnitude
echo              fallback -- only THEN write PWR_MGMT_1 = 0x00 to wake.
echo            So the fallback measured a sleeping part and always got 0.
echo            The 2026-11-06 on-board fingerprint proved it:
echo              fp 0x68 00=81 13=00 19=00 1A=00 1B=00 1C=00 6B=40 75=72
echo              acc x:0 y:0 z:0
echo            6B=40 is exactly the untouched power-on SLEEP state; the
echo            config registers 19/1A/1B/1C are all factory defaults, i.e.
echo            nobody ever wrote them; acc all zero = asleep. The wake
echo            write now happens FIRST, before any check that depends on
echo            the data registers. That write doubles as the best probe:
echo            no slave returns ACK_ERR.
echo   CHANGED: MPU6050 read method switched back to the one the SDK's own
echo            sample uses. An earlier build used uapi_i2c_master_writeread()
echo            restart reads (write pointer without STOP, then repeated
echo            start). The SDK sample demo/201_accelerometers/bsp_mpu6050.c
echo            instead does a complete write transaction (WITH STOP)
echo            followed by a complete read transaction; the MPU-6050 keeps
echo            its register pointer across transactions. Now identical.
echo            0x68 ACKs while 0x69 returns ACK_ERR 0x80001314 -- that
echo            asymmetry already rules out "module unpowered / GND not
echo            shared / SDA-SCL swapped": all four wires are fine.
echo   CHANGED: if the WHO_AM_I byte still mismatches after waking, the
echo            accel magnitude sqrt(ax^^2+ay^^2+az^^2) landing in
echo            0.75g..1.25g (12288..20480 LSB) accepts the device. That
echo            quantity does not depend on how the board is oriented, and
echo            it proves three things at once -- the part is alive, the
echo            register pointer was selected, and the read method is right.
echo            When it fires you get these lines:
echo              [mpu] addr 0x68 WHO_AM_I 0x72, not MPU6050
echo              [mpu] fp 0x68 00=.. 13=.. 19=.. 1A=.. 1B=.. 1C=.. 6B=.. 75=..
echo              [mpu] raw .. .. .. .. .. .. .. .. .. .. .. .. .. ..
echo              [mpu] acc x:.. y:.. z:.. temp:.. (0.01 degC, 0 = asleep)
echo              [mpu] ^|a^| 16384 LSB, 1g = 16384 LSB
echo              [mpu] addr 0x68 accepted: ^|a^|=1g, whoami 0x72 ignored
echo            One axis near +-16384 and the other two near 0 in the acc
echo            line means the module is good and you are done. A nonzero
echo            temp line is extra proof the part is really awake.
echo   CHANGED: MPU6050 is now probed BEFORE the OLED. The OLED is optional
echo            on this node; when the LCD1 seat is empty, the failed write
echo            to 0x3C leaves the I2C bus started-but-not-stopped (the SDK
echo            poll path returns at the address phase and never issues a
echo            STOP), and the MPU probe was being run right behind that.
echo            The module now gets the first shot at a clean bus.
echo   CHANGED: the real I2C errcode is printed for every failed probe, and
echo            a not-yet-online MPU6050 is re-probed every 5 seconds. You
echo            can rewire, repower or reseat the module and just watch the
echo            serial port -- no reflash, no reset needed.
echo   CHANGED: Node 1 now has an OLED. The HW1 branch called no screen code
echo            at all before, so tilt / accel / vibration could only be
echo            read over serial with a PC attached.
echo            The screen sits on the same I2C1 bus as the MPU6050 at 0x3C
echo            ^(EXB board LCD1 seat^). ssd1306_init now returns the result
echo            of its first write instead of a hardcoded success, so the
echo            boot line "oled init:0x0" is a real answer: 0x0 = a screen
echo            answered, anything else = the seat is empty and the node
echo            skips all screen refresh rather than flooding the log.
echo   CHANGED: SW-420 is now sampled every 200ms on the main-loop tick
echo            instead of once a second, and the VIB channel uses a pulse
echo            FSM. The old build could not reach any vibration alarm level
echo            no matter how the thresholds were tuned -- see below.
echo            Also fixed a duplicated OLED code block in the HW3 branch
echo            that made node 3 fail to compile at all.
echo   CHANGED: the driver now scans the whole I2C1 bus at boot and prints one
echo            errcode per address, using only the 1-byte write + 1-byte read
echo            that is already proven to work on this board. This is the first
echo            line to read, because it separates three faults that used to
echo            look identical:
echo              68=OK(..)  69=ACK_ERR  3C=OK(..)  38=ACK_ERR
echo                = healthy bus, module answering, screen present.
echo              ALL FOUR TIMEOUT
echo                = the bus itself is dead. Nothing to do with the module.
echo              68=ACK_ERR 69=ACK_ERR 3C=OK(..)
echo                = bus is fine, the module is not powered / not wired.
echo            69=ACK_ERR is NORMAL (ADO is pulled low on the GY-521, so
echo            nothing lives at 0x69) and 38=ACK_ERR is NORMAL (no AHT20 here).
echo            3C=ACK_ERR = the LCD1 seat is empty, by design not a fault.
echo   CHANGED: bus self-healing. TIMEOUT (0x80001313) and ACK_ERR (0x80001314)
echo            are opposite faults and get opposite treatment. ACK_ERR means
echo            nobody answered -- the bus is healthy, leave it alone. TIMEOUT
echo            means no DONE interrupt within 3ms; the SDK poll path issues no
echo            STOP when it bails out at the address phase, so the bus stays
echo            "started but never finished" and every later transaction times
echo            out too. That is exactly what the 10:36 build showed: both
echo            0x68 and 0x69 TIMEOUT. The fix is to pull the controller all
echo            the way down and back up -- uapi_i2c_deinit clears the hal init
echo            flag, so the following uapi_i2c_master_init takes the full
echo            regs_init + reset_all_regs + cfg_clk path instead of the
echo            "already initialised, just set baudrate" shortcut. It runs
echo            automatically, no reset and no reflash:
echo              [mpu] probe 0x68 wake write -^> TIMEOUT, recovering bus
echo              [mpu] bus1 deinit:OK
echo              [mpu] bus1 reinit:OK
echo              [mpu] bus1 scan 68=OK(..) ...
echo   CHANGED: the errcode is printed as a word (ACK_ERR / TIMEOUT / NOT_INIT)
echo            instead of a bare hex number, so the three cases are readable
echo            at a glance in the serial log.
echo   Board: EXB only, no HOME stack      Node ID: 1
echo.
echo   ^^!^^!^^! GY-521 WIRING -- READ BEFORE PLUGGING ANYTHING IN ^^!^^!^^!
echo     The module is a GY-521 breakout. From its own schematic:
echo       VCC  MUST be 5V. The board has an onboard 3.3V LDO fed from the
echo            VCC pin; feeding it 3.3V starves that LDO and the chip never
echo            comes up. Take 5V from EXB J3-12 ^(USB_5V^) or any 5V rail.
echo            Do NOT take it from J3-11, that is 3V3.
echo       GND  MUST be shared with the WS63 board -- EXB J3-10.
echo       SCL  -^> EXB J3-1 = GPIO_16 = IO16
echo       SDA  -^> EXB J3-2 = GPIO_15 = IO15
echo            NOT the other way round. J3-1 is SCL and J3-2 is SDA; this
echo            is proven by the EXB netlist ^(PIJ301-^>NLSCL, PIJ302-^>NLSDA^).
echo            An older revision of the pinout doc had these swapped.
echo       Pull-ups: NONE needed. The GY-521 carries 4.7k on both SDA and
echo            SCL already ^(R4/R5, up to the LDO's 3.3V^).
echo       ADO:  pulled low by an onboard 4.7k ^(R6^), so the address is
echo            0x68. The driver probes 0x68 and 0x69 both anyway.
echo.
echo   SENSORS ON THIS NODE:
echo     MPU6050  module on I2C1 bus1, addr 0x68 ^(see wiring above^).
echo     SW-420   vibration switch, GPIO_13 = EXB J3-5
echo     OLED     SSD1306 at 0x3C on the same I2C1 bus ^(EXB board LCD1^).
echo              OPTIONAL on this node. If the seat is empty the node still
echo              boots, still reads both sensors, still buzzes -- it just
echo              prints "oled init:" nonzero and shows nothing.
echo     Buzzer   GPIO_3 PWM ch3 ^(onboard, shared by all three nodes^)
echo   NOTHING ELSE. No MQ-2, no PIR on this node.
echo.
echo   THIS NODE USED TO BE A PLACEHOLDER. Until 2026-11-05 the HW1 branch
echo   read SHT20 + AP3216C, chips that are not in the kit at all, so it
echo   reported a building of 0 degC and 0%%RH from the day it was flashed.
echo   Those drivers are deleted; MPU6050 + SW-420 are real now.
echo.
echo   EXPECT ON BOOT, in this order:
echo     [bhm] node up, id:1, looking for BHM-GW
echo     [bhm] i2c bus1 init:0x0
echo     [mpu] bus1 scan 68=.. 69=.. 3C=.. 38=..
echo       ^^!^^! READ THIS LINE FIRST ^^!^^!  It probes every address on bus1
echo       with the 1-byte write + 1-byte read that already works on this
echo       board, and prints one errcode per address. How to read it:
echo         68=OK(..)              the module is alive and answering
echo         68=ACK_ERR             nobody answers at 0x68 -^> module not
echo                                 powered / GND not shared / SDA-SCL swapped
echo         68=TIMEOUT             the whole bus is stuck, not the module
echo         69=ACK_ERR             NORMAL, ADO is pulled low so 0x69 is empty
echo         3C=OK(..)              a screen answered, OLED will show data
echo         3C=ACK_ERR             LCD1 seat empty -^> by design, not a fault
echo         38=ACK_ERR             NORMAL, no AHT20 on this node
echo       ALL FOUR TIMEOUT  = the bus itself is dead, nothing to do with
echo                             the module. The firmware will try to heal it
echo                             by itself -- watch for the lines below.
echo       ONLY 68/69 FAILING = the bus is fine, look at the module wiring.
echo     [bhm] mpu6050 init:0x0
echo       Followed by:
echo         [mpu] online addr 0x68, whoami 0x68, bus1
echo       That is the fixed case -- data starts flowing immediately.
echo       If instead you see the fingerprint block, the module is still
echo       answering but the WHO_AM_I byte is wrong:
echo         [mpu] addr 0x68 WHO_AM_I 0x72, not MPU6050
echo         [mpu] fp 0x68 00=.. 13=.. 19=.. 1A=.. 1B=.. 1C=.. 6B=.. 75=..
echo         [mpu] raw .. .. .. .. .. .. .. .. .. .. .. .. .. ..
echo         [mpu] acc x:.. y:.. z:.. temp:.. (0.01 degC, 0 = asleep)
echo         [mpu] ^|a^| NNNN LSB, 1g = 16384 LSB
echo       ^|a^| inside 12288..20480 -^> accepted automatically and data
echo       flows anyway. Outside that -^> whatever sits at 0x68 is not a
echo       6-axis IMU and the fp line is the evidence to send back.
echo       Read the fp line like this, it tells you the part's state:
echo         6B=40  = power-on SLEEP, nobody ever woke it
echo         6B=00  = awake and configured
echo         19/1A/1B/1C all 00 = factory defaults, never written
echo       If 6B is 00 but ^|a^| is still 0, the wake write went out and the
echo       part did not act on it -- that is a real hardware problem.
echo     If the bus was stuck you will also see these. They are the firmware
echo     healing itself -- no reset, no reflash, just keep watching:
echo       [mpu] probe 0x68 wake write -^> TIMEOUT, recovering bus
echo       [mpu] bus1 deinit:OK
echo       [mpu] bus1 reinit:OK
echo       [mpu] bus1 scan 68=OK(..) 69=ACK_ERR 3C=OK(..) 38=ACK_ERR
echo     Bus-level errcodes, for completeness:
echo       0x80001314 ACK_ERR  = nobody answered at that address.
echo       0x80001313 TIMEOUT = bus stuck; a slave holds SDA down, or the
echo            pull-ups are missing / far too weak.
echo       0x80001300 NOT_INIT = uapi_i2c_master_init failed; look at the
echo            "i2c bus1 init" line instead.
echo     [bhm] oled init:0x0
echo       0x0 = a screen answered at 0x3C. Anything else = the LCD1 seat is
echo       empty; the node then shows nothing and stops touching the screen,
echo       which is the designed behaviour, not a fault.
echo     [bhm] vib gpio13 mode:0x0 pull:0x0 dir:0x0
echo       all three must be 0. They are errcode RETURN values, not the
echo       arguments passed in: PIN_PULL_TYPE_UP=3 is what the code asks
echo       uapi_pin_set_pull() for, 0x0 is what comes back. pull:0x0 is
echo       the correct, healthy output -- do not go hunting for 0x3.
echo       A 0 return does NOT prove the pin works -- set_dir never touches
echo       the pinmux, so a missing set_mode also returns 0 but reads back
echo       a constant low level. That exact bug made the whole house model
echo       give no reaction on 2026-11-05.
echo     then 3 buzzer beeps -- the self-test
echo.
echo   ONCE PER SECOND:
echo     [bhm] vib gpio13 raw:0 pitch:xxx roll:xxx acc:xxxxx mg
echo       raw   = SW-420 level, 1 = vibrating right now
echo       pitch/roll in 0.01 deg, acc in mg
echo     A flat all-zero line means the MPU6050 is not answering.
echo.
echo   EVERY 5 SECONDS WHILE THE MPU6050 IS OFFLINE:
echo     [bhm] mpu6050 reprobe 0x68/0x69
echo     [mpu] bus1 scan 68=.. 69=.. 3C=.. 38=..
echo     ...followed by the per-address errcode lines.
echo     Fix the wiring, repower or reseat the module and keep watching --
echo     the moment it answers, this line appears and data starts flowing
echo     with no reflash and no reset:
echo       [mpu] online addr 0x68, whoami 0x68, bus1
echo     The scan line repeats every 5 seconds on purpose: it is the cheapest
echo     way to see whether the bus came back, and whether the screen seat
echo     is populated, without touching anything.
echo.
echo   OLED, 4 lines, refreshed every second even with the gateway offline:
echo     line0  zhengchang / gaojing Ln [ch]  = alarm level + channel
echo     line1  qijiao P.PP/R.RR              = pitch / roll tilt, degrees
echo     line2  jiasudu N mg                  = accel magnitude, mg
echo     line3  zhendong you-zhendong / wu-zhendong = SW-420 state
echo     The Chinese is rendered by the 16x16 font and is correct on screen;
echo     pinyin is written here only because this .bat must stay pure ASCII.
echo     If "oled init:" was nonzero at boot, nothing appears and nothing is
echo     retried -- the seat is empty and that is by design.
echo.
echo   SW-420 IS SAMPLED EVERY 200ms, NOT EVERY 1s.
echo     The vibration switch only conducts for tens to hundreds of
echo     milliseconds. Sampling it once a second misses the whole window
echo     most of the time, so raw stays 0 forever and no alarm level is
echo     ever reached -- that is the "too hard to trigger" symptom.
echo     The threshold numbers were never the problem: one hit already
echo     adds 1000ms, which always cleared enter[1].
echo     So the GPIO read and the alarm evaluation now run on the 200ms
echo     main-loop tick, and the VIB channel uses a pulse FSM that decays
echo     the accumulated active time during silence instead of zeroing it.
echo       L1 = 200ms of accumulated active time  (one sample hit)
echo       L2 = 800ms,  L3 = 2000ms
echo       dropping a level needs 3000ms of silence
echo     Tap the board once and you should get L1 immediately.
echo.
echo   GPIO_8 is left floating on this node -- there is no MQ-2 here.
echo   Sampling it would pin flags to SMOKE and buzz every second forever.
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
REM   python tools\port_probe.py COM9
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
echo   Expect: [bhm] node up, id:1, looking for BHM-GW
echo   Or capture:  python tools\cap_serial.py 40 node1_boot.txt %PORT%
echo   flags bit0 = vibration ^(SW-420 high^)
echo   flags bit5 = a threshold channel is in alarm state
echo.
echo   OLED CHECK: if "oled init:0x0" appeared at boot, the screen should be
echo     showing the normal state on line 0 and live numbers on lines 1-3.
echo     If it showed nonzero, the LCD1 seat is empty -- designed behaviour.
echo.
echo   ALARM THRESHOLDS on this node:
echo     tilt angle  0.5 / 1.0 / 2.0 deg   L1 / L2 / L3
echo       (bench-top values. A desk surface alone eats 0.2 deg, so the
echo        structural-survey figures 0.2/0.5/1.0 would stick at L1
echo        forever. Change all three tilt rows back to 20/50/100 in
echo        bhm_alarm.c when the board goes on a wall.)
echo     vibration  200 / 800 / 2000 ms of accumulated active time
echo ============================================================
pause
