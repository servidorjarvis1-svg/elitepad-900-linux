#!/usr/bin/env python3
"""Play three short beeps on the speakers of an HP ElitePad 900 G1 (Atom Z2760).

Audio DSP (LPE) -> SSP3 -> Realtek RT5640 -> speakers, all from user space.
Bring-up probe, not a driver: there is no ALSA card. Tested on one machine only.
Needs root, /dev/mem without CONFIG_IO_STRICT_DEVMEM, /dev/i2c-5, hugetlbfs
support, and somebody next to the power button.

    lpe-dsp.py cycle                  once per boot
    lpe-dsp.py reset
    lpe-dsp.py load realtek_fw_sst.bin
    lpe-play.py silent                same path, all zeros: run this one first
    lpe-play.py tone                  1 kHz at -24, -18 and -12 dBFS, speaker at -12 dB

"reset" and "load" are needed before every run.

Two things are not obvious:

* The DSP sends requests to the SCU (SHIM 0x70) and the SCU of this machine never
  answers. The CPU has to do it: acknowledge every request, and for DDR_LINK_UP
  and DDR_LINK_DOWN also send the same id back through SHIM 0x68. Without the
  acknowledge the firmware sleeps for good while opening the stream; without the
  message back the stream starts but no sample is ever read.

* No master clock reaches the codec. Its PLL runs from the bit clock instead:
  2.4 MHz (50 per frame) to 24.576 MHz, as bytcr_rt5640.c does on Bay Trail.
"""
import ctypes
import fcntl
import importlib.util
import math
import mmap
import os
import struct
import sys
import time

spec = importlib.util.spec_from_file_location('lpe_dsp', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'lpe-dsp.py'))
lpe = importlib.util.module_from_spec(spec)
spec.loader.exec_module(lpe)
shim, rd, wr = lpe.shim, lpe.rd, lpe.wr
box = lpe.window(lpe.MAILBOX, 0x2000)

ISRSC, IPCSC, IPCLPESC, CLKCTL, CSR2 = 0x48, 0x68, 0x70, 0x78, 0x80
BUSY, DONE, LARGE = 1 << 31, 1 << 30, 1 << 13
DDR_LINK_UP, DDR_LINK_DOWN = 0xC0, 0xC1                         # DSP -> SCU
ALLOC, FREE, DROP, START = 0x20, 0x21, 0x26, 0x30               # CPU -> DSP
FW_INIT_CMPLT, PERIOD_ELAPSED = 0x81, 0x97                      # DSP -> CPU
STREAM = 1
RATE, FRAG, RING = 48000, 9600, 480000                          # 50 ms and 2.5 s, stereo, 16 bits
HUGE = 4 << 20
CODEC_BUS, CODEC_ADDR = '/dev/i2c-5', 0x1C

t0 = time.monotonic()
seen = {}


def say(*a):
    print('%8.1f ms' % ((time.monotonic() - t0) * 1000), *a, flush=True)


# ---- codec -----------------------------------------------------------------
class Msg(ctypes.Structure):
    _fields_ = [('addr', ctypes.c_uint16), ('flags', ctypes.c_uint16), ('len', ctypes.c_uint16), ('buf', ctypes.POINTER(ctypes.c_uint8))]


class Data(ctypes.Structure):
    _fields_ = [('msgs', ctypes.POINTER(Msg)), ('n', ctypes.c_uint32)]


I2C_RDWR = 0x0707
i2c = os.open(CODEC_BUS, os.O_RDWR)


def cread(reg):
    a, b = (ctypes.c_uint8 * 1)(reg), (ctypes.c_uint8 * 2)()
    fcntl.ioctl(i2c, I2C_RDWR, Data((Msg * 2)(Msg(CODEC_ADDR, 0, 1, a), Msg(CODEC_ADDR, 1, 2, b)), 2))
    return b[0] << 8 | b[1]


def cwrite(reg, val):
    b = (ctypes.c_uint8 * 3)(reg, val >> 8, val & 255)
    fcntl.ioctl(i2c, I2C_RDWR, Data((Msg * 1)(Msg(CODEC_ADDR, 0, 3, b)), 1))


SPK_VOL, MUTED, MINUS_12_DB = 0x01, 0xD0D0, 0x1010
PRIVATE = ((0x3D, 0x3600), (0x12, 0x0AA8), (0x14, 0x0AAA), (0x21, 0xE0E0), (0x23, 0x1804))      # init_list of rt5640.c
SAVED = (0x01, 0x2A, 0x46, 0x47, 0x48, 0x49, 0x61, 0x63, 0x64, 0x65, 0x66, 0x70, 0x80, 0x81, 0x82, 0x8C, 0xFA)
saved, saved_private = {}, {}


def put(reg, val):
    cwrite(reg, val)
    serve()                                 # the DSP cannot wait for us


def speaker_on():
    for i, val in PRIVATE:
        put(0x6A, i)
        saved_private[i] = cread(0x6C)
        put(0x6C, val)
    put(0x63, saved[0x63] | 0xA810)         # references first, fast mode 12 ms later
    wait(None, 0.012)
    put(0x63, saved[0x63] | 0xE818)
    put(0xFA, saved[0xFA] | 1)
    put(0x70, 0x8008)                       # slave, I2S, 24 bits
    put(0x81, 254 << 7 | 3)                 # 2.4 MHz * 256 / (5 * 5) = 24.576 MHz
    put(0x82, 3 << 12)
    put(0x64, saved[0x64] | 0x200)          # PLL on
    put(0x80, 1 << 14 | 1 << 12)            # system clock = PLL, PLL input = BCLK1
    put(0x61, 0x9801)                       # I2S1, both DACs, class D amplifier
    put(0x65, 0x3000)                       # speaker mixers
    put(0x66, 0xC000)                       # speaker volume
    put(0x2A, 0x1414)                       # DAC1 -> stereo mixer
    put(0x46, 0x0036)                       # DAC1 -> speaker mixer, left and right
    put(0x47, 0x0036)
    put(0x48, 0xE800)                       # volume -> output, left and right
    put(0x49, 0x2800)
    put(0x8C, saved[0x8C] | 0x100)          # power down on over current
    put(SPK_VOL, MUTED)
    wait(None, 0.03)
    put(SPK_VOL, MINUS_12_DB)


def speaker_off():
    cwrite(SPK_VOL, MUTED)
    time.sleep(0.03)
    for reg in (0x66, 0x65, 0x61):
        cwrite(reg, saved[reg])
    for i, val in saved_private.items():
        cwrite(0x6A, i)
        cwrite(0x6C, val)
    cwrite(0x6A, 0)
    for reg in (0x80, 0x64, 0x82, 0x81, 0x70, 0x2A, 0x46, 0x47, 0x48, 0x49, 0x8C, 0xFA, 0x63, 0x01):
        cwrite(reg, saved[reg])


# ---- samples ---------------------------------------------------------------
def samples(tone):
    s = bytearray(RING)
    if tone:
        n = RATE // 4
        for start, db in ((0.7, -24), (1.15, -18), (1.6, -12)):
            for k in range(n):
                ramp = min(1, k / 960, (n - 1 - k) / 960)
                v = int(32767 * 10 ** (db / 20) * ramp * math.sin(2 * math.pi * 1000 * k / RATE))
                struct.pack_into('<hh', s, (int(start * RATE) + k) * 4, v, v)
    return bytes(s)


def ring(data):
    """One 4 MB page: contiguous memory without a kernel module. The DSP only reads it."""
    m = mmap.mmap(-1, HUGE, mmap.MAP_PRIVATE | mmap.MAP_ANONYMOUS | 0x40000)            # MAP_HUGETLB
    m[:len(data)] = data
    va = ctypes.addressof(ctypes.c_char.from_buffer(m))
    with open('/proc/self/pagemap', 'rb') as f:
        def phys(off):
            f.seek((va + off) // 4096 * 8)
            e = struct.unpack('<Q', f.read(8))[0]
            assert e >> 63, 'page not present'
            return (e & (1 << 55) - 1) * 4096
        p = phys(0)
        assert p and p % HUGE == 0 and all(phys(o) == p + o for o in range(0, HUGE, 65536)), 'not contiguous'
    return m, p


# ---- messages --------------------------------------------------------------
def serve():
    req = rd(shim, IPCLPESC)
    if req & BUSY:                                              # we play the SCU
        wr(shim, ISRSC, 2)
        wr(shim, IPCLPESC, req & 0x3FFFFFFF | DONE)
        time.sleep(0.002)
        if req & 0xFF in (DDR_LINK_UP, DDR_LINK_DOWN):
            wr(shim, IPCSC, BUSY | req & 0xFF)
            end = time.monotonic() + 0.05
            while rd(shim, IPCSC) & BUSY and time.monotonic() < end:
                time.sleep(0.0002)
            wr(shim, IPCSC, rd(shim, IPCSC) & ~DONE)
    # Look at the message bits themselves: ISRX does not show what IMRX masks.
    if rd(shim, lpe.IPCX) & DONE:
        wr(shim, lpe.ISRD, 0)
        wr(shim, lpe.IPCX, rd(shim, lpe.IPCX) & ~DONE)
        wr(shim, lpe.ISRD, 0)
        wr(shim, lpe.ISRX, 1)
    h = rd(shim, lpe.IPCD)
    if h & BUSY:
        n = min(h >> 16 & 0x3FFF, 256) if h & LARGE else 0
        d = b''.join(struct.pack('<I', rd(box, 0x800 + k)) for k in range(0, n, 4))
        wr(shim, lpe.ISRD, 0)
        wr(shim, lpe.IPCD, h & 0xFFFF | DONE)
        wr(shim, lpe.ISRD, 0)
        wr(shim, lpe.ISRX, 2)
        seen[h & 0xFF] = seen.get(h & 0xFF, 0) + 1
        return h & 0xFF, d


def wait(ident, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        r = serve()
        if r and r[0] == ident:
            return r[1]
        time.sleep(0.0005)
    if ident is not None:
        raise RuntimeError('no answer to %02x' % ident)


def send(ident, data=b''):
    head = BUSY | STREAM << 8 | ident
    if data:
        head |= (len(data) + 4) << 16 | LARGE
    end = time.monotonic() + 1
    while rd(shim, lpe.IPCX) & BUSY:
        serve()
        if time.monotonic() > end:
            raise RuntimeError('the DSP does not take the previous message')
    if data:
        m = struct.pack('<I', head) + data
        for k in range(0, len(m), 4):
            wr(box, k, struct.unpack_from('<I', m, k)[0])
    wr(shim, lpe.IPCX, head)


def counter():
    return rd(box, 0x1800 + 0x4C * STREAM)


def play(phys):
    for reg in (IPCSC, IPCLPESC, ISRSC):                        # leftovers of the previous run
        wr(shim, reg, 0)
    wr(shim, CLKCTL, rd(shim, CLKCTL) | 7 << 16)                # as the Intel driver does on Clover Trail+
    wr(shim, CSR2, rd(shim, CSR2) | 6)
    for reg, val in ((lpe.IPCD, DONE), (lpe.IMRX, 3), (lpe.ISRX, 3)):
        wr(shim, lpe.ISRD, 0)
        wr(shim, reg, val)
    wr(shim, lpe.CSR, rd(shim, lpe.CSR) & ~0x380)
    wr(shim, lpe.CSR, rd(shim, lpe.CSR) & ~0x402 | 1)
    wait(FW_INIT_CMPLT, 3)
    wr(shim, lpe.IMRX, 0)
    say('firmware running')

    # struct snd_sst_alloc_params, filled in as the Windows driver does for playback
    p = struct.pack('<BBBBBBH', 1, 1, 0, 0, 3, 1, 0)
    p += struct.pack('<BBBBI8B', 2, 16, 0, 0, RATE, 0, 1, *[0xFF] * 6)
    p += struct.pack('<HHI', 1, 0, FRAG) + struct.pack('<II', phys, RING) + bytes(56)
    send(ALLOC, p)
    res = struct.unpack_from('<H', wait(ALLOC, 2), 10)[0]
    say('stream open, result %d' % res)
    if res:
        return
    send(START, bytes(4))
    start = time.monotonic()
    speaker_on()
    say('codec set')
    wait(None, start + 1.95 - time.monotonic())
    n, s = counter(), time.monotonic() - start
    say('%d bytes read in %.2f s, %d periods' % (n, s, seen.get(PERIOD_ELAPSED, 0)))
    cwrite(SPK_VOL, MUTED)
    send(DROP)
    wait(DROP, 1)
    send(FREE)
    wait(FREE, 1)


def main():
    if sys.argv[1:] not in (['silent'], ['tone']):
        sys.exit(__doc__)
    lpe.need_reset()
    assert (cread(0xFE), cread(0xFF)) == (0x10EC, 0x6231), 'not an RT5640'
    saved.update((r, cread(r)) for r in SAVED)
    assert saved[SPK_VOL] & 0x8080 == 0x8080 and saved[0x66] == 0, 'the speaker is already in use'
    pages = '/proc/sys/vm/nr_hugepages'
    before = open(pages).read()
    if int(before) < 1:
        open(pages, 'w').write('1')
    clkctl, csr2 = rd(shim, CLKCTL), rd(shim, CSR2)
    qos = os.open('/dev/cpu_dma_latency', os.O_WRONLY)
    os.write(qos, struct.pack('=i', 0))
    try:
        mem, phys = ring(samples(sys.argv[1] == 'tone'))        # keep mem alive until the DSP is in reset
        play(phys)
    finally:
        speaker_off()
        wr(shim, lpe.CSR, lpe.CSR_RESET)
        wr(shim, CLKCTL, clkctl)
        wr(shim, CSR2, csr2)
        os.close(qos)
        open(pages, 'w').write(before)                          # the page goes back when we exit
        say('codec back as it was: %s, DSP in reset' % all(cread(r) == v for r, v in saved.items()))


if __name__ == '__main__':
    main()
