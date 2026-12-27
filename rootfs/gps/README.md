# GPS receiver (BCM47511A0)

The receiver is the blob-free one in [zhafknight/android_device_samsung_n80xx-common](https://github.com/zhafknight/android_device_samsung_n80xx-common/tree/7929e99b930a247077fdf3d0dfcfb87b19a30c97/hals/gnss)
(Apache-2.0), written for the Samsung Galaxy Note 10.1. Only the board part here is ours.

    git clone https://github.com/zhafknight/android_device_samsung_n80xx-common && cd android_device_samsung_n80xx-common/hals/gnss
    git checkout 7929e99b930a247077fdf3d0dfcfb87b19a30c97
    patch Receiver.cpp < receiver-elitepad.patch && cp .../main.cpp .
    g++ -std=c++20 -O1 -msse2 -mfpmath=sse -I. main.cpp CodeLoop.cpp Ecpu.cpp LnavAssembler.cpp Meif.cpp Receiver.cpp navigation/*.cpp -lpthread -o gps-elitepad
    ./gps-elitepad 600        # add -p to print the position

It needs `clv-uart` with the interrupt watchdog. No position obtained yet, see `results/gps-bluetooth-2026-12-27.txt`.
