#!/usr/bin/env python3
"""Print the graphics clock that the P-Unit of Clover Trail reports. Run as root.

PWRGT_STS is register 0x61 of port 4 on the message bus (0xD0 command, 0xD4 data in the config space of 00:00.0).
The bits are described in the gburst driver that Intel published for Clover Trail+; on the Z2760 they agree with the
timer of the GPU. Only reads. The camera driver uses the same two registers, so don't run it in a loop.
"""
import os
import struct

RATE = {0: "400 MHz", 1: "533 MHz", 9: "350 MHz (throttled)", 10: "300 MHz (throttled)", 11: "250 MHz (throttled)",
        12: "200 MHz (throttled)", 13: "150 MHz (throttled)", 14: "100 MHz (throttled)", 15: "50 MHz (throttled)"}
fd = os.open("/sys/bus/pci/devices/0000:00:00.0/config", os.O_RDWR)
os.pwrite(fd, struct.pack("<I", 0x10 << 24 | 4 << 16 | 0x61 << 8 | 0xF0), 0xD0)
sts = struct.unpack("<I", os.pread(fd, 4, 0xD4))[0]
print(f"PWRGT_STS {sts:08x}: asked for {RATE.get(sts >> 24 & 15, '?')}, running at {RATE.get(sts >> 20 & 15, '?')}")
