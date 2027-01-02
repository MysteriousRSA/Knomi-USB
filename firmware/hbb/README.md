# Stealth Studio firmware for the BTT HBB Fe

This firmware connects the seven keys and LEDs on the RP2040 HBB Fe to the Stealth Studio bridge over USB. The bridge stores bindings and sends printer actions through Moonraker.

## Build

Install CMake, a native C++ compiler for `pioasm`, and the Arm GNU embedded toolchain with Newlib. From the Knomi-USB repository root:

```sh
git clone --branch 2.2.0 --depth 1 https://github.com/raspberrypi/pico-sdk.git /path/to/pico-sdk
git -C /path/to/pico-sdk submodule update --init lib/tinyusb
cmake -S firmware/hbb -B /tmp/stealth-hbb-build -DPICO_SDK_PATH=/path/to/pico-sdk -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/stealth-hbb-build
```

`stealth_hbb.bin` is a Katapult application linked at `0x10004000`. It requires USB Katapult already installed with a 16 KiB application offset. Use the HBB's own serial ID for every flash command.

## Flash from Klipper

Disconnect the HBB from the running Klipper configuration before changing its firmware. If it is included in `printer.cfg`, remove the include and reload Klipper while idle so it releases the port.

```sh
python3 ~/katapult/scripts/flashtool.py -d /dev/serial/by-id/usb-Klipper_rp2040_<HBB_SERIAL>-if00 -r
ls -l /dev/serial/by-id/
python3 ~/katapult/scripts/flashtool.py -d /dev/serial/by-id/<HBB_KATAPULT_ID> -f /tmp/stealth-hbb-build/stealth_hbb.bin
```

For subsequent updates, stop the Studio bridge to release the HBB USB port. Set the HBB port to 1200 baud to reopen Katapult, then flash the newly enumerated Katapult device. The same procedure can flash a Klipper application built for this board and offset if you want to revert.

```sh
stty -F /dev/serial/by-id/usb-Stealth_Studio_HBB_<HBB_SERIAL>-if00 1200
```

The [host README](../../host/README.md#btt-hbb) lists the Studio bindings.
