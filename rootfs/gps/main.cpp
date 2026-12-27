// SPDX-License-Identifier: Apache-2.0
// gps-elitepad: BCM47511 of the HP ElitePad 900 on ttyS1, GPO1 pins 12 (reset) and 76 (enable).
// Prints no coordinates unless called with -p.
#include "Receiver.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
using namespace bcm47511;
static int pins = -1;
static volatile sig_atomic_t quit_;
static void set(int en, int rst) {
    gpiohandle_data d{}; d.values[0] = en; d.values[1] = rst; ioctl(pins, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &d);
}
extern "C" int openBoardC() {
    int fd = open("/dev/ttyS1", O_RDWR | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
    if (fd < 0) return fd;
    termios t{}; tcgetattr(fd, &t); cfmakeraw(&t); t.c_cflag = CS8 | CREAD | CLOCAL | CRTSCTS; cfsetspeed(&t, B115200);
    tcsetattr(fd, TCSANOW, &t);
    set(0, 0); usleep(200000); tcflush(fd, TCIOFLUSH); set(1, 0); usleep(50000); set(1, 1); usleep(100000);
    return fd;
}
int main(int argc, char** argv) {
    bool show = argc > 2 && !strcmp(argv[2], "-p");
    long secs = argc > 1 ? atol(argv[1]) : 60;
    int c = open("/dev/gpiochip1", O_RDONLY | O_CLOEXEC);
    gpiohandle_request r{}; r.lineoffsets[0] = 76; r.lineoffsets[1] = 12; r.lines = 2; r.flags = GPIOHANDLE_REQUEST_OUTPUT;
    strcpy(r.consumer_label, "gps");
    if (c < 0 || ioctl(c, GPIO_GET_LINEHANDLE_IOCTL, &r) < 0) { perror("gpio"); return 1; }
    pins = r.fd; signal(SIGINT, [](int) { quit_ = 1; }); signal(SIGTERM, [](int) { quit_ = 1; });
    Receiver rx; ReceiverCallbacks cb;
    cb.onLocation = [show](const Fix& f) {
        if (show) printf("FIX %.6f %.6f %.0f m, %u sats, +-%.0f m\n", f.position.latitudeDegrees, f.position.longitudeDegrees, f.position.altitudeMeters, f.position.satellites, f.position.horizontalAccuracyMeters);
        else printf("FIX (hidden), %u sats, +-%.0f m\n", f.position.satellites, f.position.horizontalAccuracyMeters);
        fflush(stdout);
    };
    cb.onSvStatus = [](const std::vector<SvStatus>& v) {
        static int n; if (v.empty() || n++ % 10) return;
        for (auto& s : v) printf("  sat %d %.0f dB%s", s.prn, s.cn0DbHz, s.hasEphemeris ? " eph" : ""); puts(""); fflush(stdout);
    };
    rx.setSvStatusEnabled(true);
    int e = rx.start(cb); printf("start %d: %s\n", e, rx.dumpStatus().c_str()); fflush(stdout);
    for (long i = 0; !e && i < secs && !quit_; i++) { sleep(1); if (i % 15 == 14) { printf("%lds %s\n", i + 1, rx.dumpStatus().c_str()); fflush(stdout); } }
    rx.stop(); set(0, 0); return e ? 1 : 0;
}
