#!/usr/bin/env python3
# Enciende la camara trasera (OV8830) con la secuencia del driver de HP, lee su identificador por I2C y la apaga.
#   corriente MSIC 0xD6 <- 0xFF, 5 ms, reloj 1 {1, 0x07}, 5 ms, reset (GPO1 81) 0, 2 ms, 1, 20 ms
# Al apagar, al reves: reloj {1, 0}, reset 0, MSIC 0xD6 <- 0x24. Argumento: segundos que se queda encendida.
import ctypes
import fcntl
import mmap
import os
import struct
import sys
import time

MSIC, RELOJ, PIN = 0xD6, 1, 81
assert MSIC == 0xD6  # 0xD7 es la linea de la frontal: no se toca desde aqui

mem = os.open('/dev/mem', os.O_RDWR | os.O_SYNC)
r = (ctypes.c_uint32 * 1024).from_buffer(mmap.mmap(mem, 4096, mmap.MAP_SHARED, mmap.PROT_READ | mmap.PROT_WRITE, offset=0xFF11C000))
CMD, STS, SPTR, DPTR, WBUF, RBUF = (x // 4 for x in (0x00, 0x04, 0x08, 0x0C, 0x80, 0x90))


def di(*a):
    print(*a, flush=True)


def scu(nombre, wbuf, orden):
    if r[STS] & 1:
        raise RuntimeError('SCU ocupado antes de ' + nombre)
    r[WBUF] = wbuf
    r[CMD] = orden
    t = time.monotonic()
    while r[STS] & 1:
        if time.monotonic() - t > 3:
            raise RuntimeError('SCU ocupado 3 s en %s: STS %08x' % (nombre, r[STS]))
        time.sleep(0.0002)
    if r[STS] & 2:
        raise RuntimeError('SCU error en %s: STS %08x' % (nombre, r[STS]))
    return r[RBUF] & 0xFF


def msic_lee():
    return scu('leer MSIC', MSIC, 2 << 16 | 1 << 12 | 0xFF)


def msic_pon(v):
    scu('escribir MSIC', MSIC | v << 16, 3 << 16 | 0xFF)


def reloj(si):
    scu('reloj', RELOJ | (0x07 << 8 if si else 0), 2 << 16 | 0xE6)


chip = os.open('/dev/gpiochip1', os.O_RDWR)
req = bytearray(364)
struct.pack_into('<I', req, 0, PIN)
struct.pack_into('<I', req, 256, 1 << 1)  # salida, valor inicial 0: camara en reset
req[324:331] = b'camara0'
struct.pack_into('<I', req, 356, 1)
fcntl.ioctl(chip, 0xC16CB403, req)
linea = struct.unpack_from('<i', req, 360)[0]


def reset(v):
    fcntl.ioctl(linea, 0xC040B409, bytearray([v]) + bytearray(63))


class Msg(ctypes.Structure):
    _fields_ = [('addr', ctypes.c_uint16), ('flags', ctypes.c_uint16), ('len', ctypes.c_uint16), ('buf', ctypes.POINTER(ctypes.c_uint8))]


class Datos(ctypes.Structure):
    _fields_ = [('msgs', ctypes.POINTER(Msg)), ('n', ctypes.c_uint32)]


i2c = os.open('/dev/i2c-4', os.O_RDWR)


def lee(reg, n, dir_=0x10):
    a = (ctypes.c_uint8 * 2)(reg >> 8, reg & 255)
    b = (ctypes.c_uint8 * n)()
    m = (Msg * 2)(Msg(dir_, 0, 2, a), Msg(dir_, 1, n, b))
    fcntl.ioctl(i2c, 0x0707, Datos(m, 2))
    return bytes(b)


fallo = 0
antes = msic_lee()
di('antes: MSIC %02x = %02x' % (MSIC, antes))
if antes != 0x24:
    sys.exit('no estaba apagada como esperaba: no sigo')
try:
    msic_pon(0xFF)
    time.sleep(0.005)
    di('corriente: MSIC %02x = %02x' % (MSIC, msic_lee()))
    reloj(True)
    time.sleep(0.005)
    reset(0)
    time.sleep(0.002)
    reset(1)
    time.sleep(0.020)
    di('reloj y reset puestos')
    try:
        di('identificador (0x300A): %s   revision (0x302A): %s' % (lee(0x300A, 2).hex(), lee(0x302A, 1).hex()))
    except OSError as e:
        fallo = 1
        di('la camara no contesta:', e)
    time.sleep(float(sys.argv[1]) if len(sys.argv) > 1 else 0)
finally:
    for nombre, f in (('reloj', lambda: reloj(False)), ('reset', lambda: reset(0)), ('corriente', lambda: msic_pon(0x24))):
        try:
            f()
        except Exception as e:
            di('AL APAGAR,', nombre, e)
        time.sleep(0.005)
    di('apagada: MSIC %02x = %02x' % (MSIC, msic_lee()))
sys.exit(fallo)
