K230D -> WS63 node2 : crack width over UART
===========================================

FILES
-----
  k230_link.py      the link module. Frame build/parse, CRC, ACK, link liveness.
  k230_pinprobe.py  run this ONCE before wiring to find the PH connector pin order.
  crack_demo.py     the demo, already hooked to k230_link (sends the widest crack).
  crack_width.py    FWHM width measurement on the raw grayscale image.


WIRING  (TX/RX are CROSSED)
---------------------------
  K230D PH-connector UART1_TXD pin  -->  WS63 GPIO_8  (UART2_RX, EXB portA pin 10)
  K230D PH-connector UART1_RXD pin  <--  WS63 GPIO_7  (UART2_TX, EXB portA pin 9)
  K230D GND                         ---  WS63 GND    (EXB J3 pin 10)

  Baud 115200 8N1 on both sides.

  DO NOT FORGET on the WS63 side: the EXB J7 jumper cap must move from 2-3
  to 1-2. PortA pin 9 = IO7 is the UART2 RX and J7 decides whether IO7
  reaches the header at all. Skip this and you will receive zero bytes
  while every line of code, every baud rate and every K230D setting is
  correct. The log will say link:0 rx:0 bad:0 forever.


THE K230D PHYSICAL CONNECTOR -- READ THIS
-----------------------------------------
GPIO40/41 are NOT on a 2.54mm header. The DNK230D has exactly one PH
connector: PH_1x04_P2.00mm (2.00mm pitch, single row, 4 pins). All four of
GPIO40/41/44/45 come out of it. Alientek's own "Experiment 8 UART" example
uses UART1 = GPIO40/41 and UART2 = GPIO44/45, which is exactly those four
pins -- that is the confirmation.

  1. 2.00mm pitch. Ordinary 2.54mm dupont leads will NOT fit. Use a PH2.0
     4P housing with crimp terminals, or solder the wires straight on.
  2. There is NO GND pin among the four. Take GND from a 2.54mm header pin
     silkscreened GND (buzz it out against the USB shell to be sure).
  3. The pin ORDER is documented NOWHERE -- not in the IO table, not in the
     footprint library, and the schematic PDF uses subsetted fonts so its
     text cannot be extracted. DO NOT GUESS IT.
     Run k230_pinprobe.py: it drives GPIO40/41/44/45 one at a time, holds
     each at 3.3V for 3 seconds and prints which one. Measure the four pins
     with a multimeter (black probe on GND). Takes about two minutes.


FRAME FORMAT  (both directions, same shape)
-------------------------------------------
  5A A5 LEN TYPE PAYLOAD[LEN] CRC8

  CRC-8/SMBUS: poly 0x07, init 0x00, no reflect, no xorout.
  Covers TYPE..PAYLOAD only -- not the header, not LEN, not the CRC itself.

  LEN counts the PAYLOAD ONLY, NOT the TYPE byte. The WS63 state machine
  reads LEN+1 bytes after LEN (TYPE and payload land in one buffer so the
  CRC span is contiguous). If you send LEN=4 instead of 3, the node eats
  the CRC as payload and then stalls waiting for a CRC that already went
  by -- zero frames ever get through, with no error anywhere.
  This exact bug was hit and fixed in this version; see _build_crack.

  K230D -> node : 5A A5 03 01 <lo> <hi> <valid> <crc>     (8 bytes)
                  lo/hi = crack width, uint16 little endian, unit 0.01 mm
                  valid = 1 a real measurement this frame, 0 = not detected
                  valid=0 is still sent, so the node can tell "alive but no
                  data" from "board is gone".

  node -> K230D : 5A A5 00 81 <crc>                       (5 bytes)
                  one ACK per good frame received. K230D uses it to decide
                  whether the node is online; 3 s without one = link down.


WHAT THE NODE PRINTS
--------------------
Once per second:

  [bhm] k230d link:1 crack:325(0.01mm) vib gpio13 raw:0 rx:4123 bad:0

  link  1 = a complete frame arrived within the last 2 s, 0 = none for 2 s
  crack width in 0.01 mm, i.e. 325 = 3.25 mm
  rx    good frames since boot
  bad   CRC-failed or malformed frames. bad climbing while rx stays flat
        almost always means the two data wires are swapped.

No wire connected is a normal state: link:0 crack:0 rx:0 bad:0. The node
still boots, still buzzes its self-test, still shows the OLED; the crack
channel simply never opens, so the gateway holds the crack alarm at level 0.


THRESHOLDS (crack width)
------------------------
  L1 0.3 mm   GB 50010 crack-control attention limit
  L2 1.0 mm   JGJ 125
  L3 3.0 mm   JGJ 125

The old 5/10/15 mm numbers belonged to the deleted VL53L1X route and were
an order of magnitude too coarse for a camera measurement.

WATCH OUT: MM_PER_PX in crack_demo.py is 1.2, calibrated as "a 6 cm object
spans about 50 px". A 0.3 mm crack is 0.25 px on that scale -- unmeasurable.
You need >= 5 mm before the reading means anything. To make the 0.3 mm band
actually reachable, move the camera to 20-30 cm from the wall and recalibrate
MM_PER_PX. Until then L1 is blocked by the physical resolution floor, which
is a calibration problem, not a threshold problem.
