#!/usr/bin/env python3
"""Power, load and start the audio DSP (LPE) of Intel Clover Trail (Atom Z2760).

Bring-up probe, not a driver. Tested on an HP ElitePad 900 G1 only. Needs root,
/dev/mem without CONFIG_IO_STRICT_DEVMEM, and somebody next to the power button.

    lpe-dsp.py status
    lpe-dsp.py nop             PMU command with nothing changed: does it answer?
    lpe-dsp.py cycle           power LSS 8 and 25 off and on again
    lpe-dsp.py reset           DSP in reset, value used by the Windows driver
    lpe-dsp.py pattern         write and read back a few words of IRAM and DRAM
    lpe-dsp.py load FIRMWARE   copy a $SST image with the CPU and verify all of it
    lpe-dsp.py start           run the DSP, wait for its message, back to reset

Run them in that order. The firmware is not included: take realtek_fw_sst.bin
from the Windows driver of your own device.

Never read 0xFFAE0000-0xFFAE3FFF (the first _CRS window of INTC33B3): it hangs
the CPU. Do not touch IRAM or DRAM unless the DSP is in reset.
"""
import ctypes
import mmap
import os
import struct
import sys
import time

PMU, SHIM = 0xFF11D000, 0xFFAE8000
IRAM, DRAM, RAM_SIZE = 0xFFB00000, 0xFFB80000, 0x80000
MAILBOX, MAILBOX_RCV = 0xFFFF1000, 0x800

PM_STS, PM_CMD, PM_SSC, PM_SSS = 0x00, 0x04, 0x20, 0x30
PM_STS_BUSY = 0x100
SET_CFG_IMMEDIATE = 0x201       # same word as mainline intel-mid/pwr.c; 0x2201 leaves the PMU busy for good
AUDIO_LSS = (8, 25)             # DSP + fabric + RAM bank 0, RAM bank 1

CSR, ISRX, ISRD, IMRX, IPCX, IPCD = 0x00, 0x18, 0x20, 0x28, 0x38, 0x40
CSR_RESET = 0x04830882

fd = os.open('/dev/mem', os.O_RDWR | os.O_SYNC)


def window(base, size=0x1000):
    """32-bit accesses: the DSP RAM only takes whole words."""
    m = mmap.mmap(fd, size, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE, offset=base)
    return (ctypes.c_uint32 * (size // 4)).from_buffer(m)


pmu, shim = window(PMU), window(SHIM)


def rd(regs, off):
    return regs[off // 4]


def wr(regs, off, val):
    regs[off // 4] = val


def status(tag=''):
    print(tag, 'PMU sts %08x sss' % rd(pmu, PM_STS), ' '.join('%08x' % rd(pmu, PM_SSS + 4 * i) for i in range(4)),
          '| CSR %08x ISRX %08x IMRX %08x IPCX %08x IPCD %08x' % tuple(rd(shim, r) for r in (CSR, ISRX, IMRX, IPCX, IPCD)), flush=True)


def pmu_set(states):
    if rd(pmu, PM_STS) & PM_STS_BUSY:
        sys.exit('PMU already busy, not sending anything')
    for i, v in enumerate(states):
        wr(pmu, PM_SSC + 4 * i, v)
    t = time.monotonic()
    wr(pmu, PM_CMD, SET_CFG_IMMEDIATE)
    while rd(pmu, PM_STS) & PM_STS_BUSY:
        if time.monotonic() - t > 2:
            sys.exit('PMU still busy after 2 s')
        time.sleep(0.0005)
    print('PMU done in %.1f ms' % ((time.monotonic() - t) * 1000))


def pmu_states(lss=(), state=0):
    s = [rd(pmu, PM_SSS + 4 * i) for i in range(4)]
    for n in lss:
        s[n // 16] = s[n // 16] & ~(3 << n % 16 * 2) | state << n % 16 * 2
    return s


def need_reset():
    if rd(shim, CSR) != CSR_RESET:
        sys.exit('CSR is %08x, not %08x: run "reset" first' % (rd(shim, CSR), CSR_RESET))


def parse(path):
    d = open(path, 'rb').read()
    sig, size, modules = struct.unpack_from('<4sII', d, 0)
    if sig != b'$SST' or size + 32 != len(d):
        sys.exit('not a $SST image')
    pos, out = 32, []
    for _ in range(modules):
        sig, _size, blocks = struct.unpack_from('<4sII', d, pos)
        if sig != b'$SST':
            sys.exit('bad module header')
        pos += 20
        for _ in range(blocks):
            kind, n, off, _r = struct.unpack_from('<4I', d, pos)
            if kind not in (1, 2) or n % 4 or off % 4 or off + n > RAM_SIZE:
                sys.exit('unexpected block: type %d offset %x size %x' % (kind, off, n))
            out.append((kind, off, struct.unpack_from('<%dI' % (n // 4), d, pos + 16)))
            pos += 16 + n
    return out


def cmd_pattern():
    need_reset()
    bad = 0
    for name, base, offs in (('IRAM', IRAM, (0, 4, 0x1FFFC, 0x20000, 0x39BB4)), ('DRAM', DRAM, (0, 4, 0x3F924, 0x40000, 0x60004))):
        m = window(base, RAM_SIZE)
        saved = {o: rd(m, o) for o in offs}
        for seed in (0x5A000000, 0xA5F00000):
            want = {o: seed ^ (o * 0x11 + 0x1234567 & 0xFFFFFFFF) for o in offs}    # all different: shows aliasing
            for o, v in want.items():
                wr(m, o, v)
            for o, v in want.items():
                got = rd(m, o)
                bad += got != v
                print('%s+%05x wrote %08x read %08x %s' % (name, o, v, got, 'ok' if got == v else 'BAD'), flush=True)
        for o, v in saved.items():
            wr(m, o, v)
    sys.exit('%d words wrong' % bad if bad else 0)


def cmd_load(path):
    blocks = parse(path)
    need_reset()
    ram = {1: window(IRAM, RAM_SIZE), 2: window(DRAM, RAM_SIZE)}
    t = time.monotonic()
    for kind, off, words in blocks:
        m = ram[kind]
        for i, v in enumerate(words, off // 4):
            m[i] = v
    t = time.monotonic() - t
    bad = sum(ram[kind][i] != v for kind, off, words in blocks for i, v in enumerate(words, off // 4))
    print('%d blocks, %d words, copied in %.2f s, %d wrong' % (len(blocks), sum(len(b[2]) for b in blocks), t, bad))
    sys.exit(1 if bad else 0)


def cmd_start():
    need_reset()
    box = window(MAILBOX, 0x2000)
    # isstrtc.sys: drop stale messages and mask both IPC interrupts, then run
    for reg, val in ((IPCD, rd(shim, IPCD) & 0x3FFFFFFF | 0x40000000), (IMRX, rd(shim, IMRX) | 3), (ISRX, rd(shim, ISRX) | 3)):
        wr(shim, ISRD, 0)
        wr(shim, reg, val)
    wr(shim, CSR, rd(shim, CSR) & ~0x380)
    wr(shim, CSR, rd(shim, CSR) & ~0x402 | 1)
    t = time.monotonic()
    while not rd(shim, IPCD) & 0x80000000 and time.monotonic() - t < 5:
        time.sleep(0.001)
    ms, msg = (time.monotonic() - t) * 1000, rd(shim, IPCD)
    status('running:')
    ok = msg & 0x800000FF == 0x80000081         # IPC_IA_FW_INIT_CMPLT
    if ok:
        raw = b''.join(struct.pack('<I', rd(box, MAILBOX_RCV + 4 + 4 * i)) for i in range(10))
        build, minor, major, _type, date, clock, result = struct.unpack_from('<4B16s16sH', raw)
        text = [s.split(b'\0')[0].decode('ascii', 'replace') for s in (date, clock)]
        print('firmware %02x.%02x.%02x (%s %s) answered in %.1f ms, result %d' % (major, minor, build, *text, ms, result))
        ok = result == 0
    else:
        print('no init message after %.0f ms, IPCD %08x' % (ms, msg))
    wr(shim, CSR, CSR_RESET)                    # nobody is serving its messages
    status('reset:')
    sys.exit(0 if ok else 1)


def main():
    a = sys.argv[1:]
    if a == ['status']:
        status()
    elif a == ['nop']:
        pmu_set(pmu_states())
        status()
    elif a == ['cycle']:
        for state in (3, 0):
            pmu_set(pmu_states(AUDIO_LSS, state))
            status('off:' if state else 'on:')
    elif a == ['reset']:
        wr(shim, CSR, CSR_RESET)
        status()
    elif a == ['pattern']:
        cmd_pattern()
    elif len(a) == 2 and a[0] == 'load':
        cmd_load(a[1])
    elif a == ['start']:
        cmd_start()
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
