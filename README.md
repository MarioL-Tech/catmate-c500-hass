# catmate-c500-hass

ESP32-H2 firmware for the Cat Mate C500 feeder, written in Zig and linked with ESP-IDF.

## Development

```sh
nix develop path:.
zig build firmware
```

The firmware entry point is `src/firmware.zig`. ESP-IDF supplies the platform startup, drivers and final image build. The application image, bootloader and partition table are generated in `firmware/build/`.

## Flashing and monitoring

Connect the ESP32-H2 development board or serial adapter and identify its port, for example with `ls /dev/serial/by-id/`.

```sh
zig build flash -Dport=/dev/ttyACM0
zig build monitor -Dport=/dev/ttyACM0
```

Replace `/dev/ttyACM0` with the actual serial port. Use the ESP-IDF monitor's reset command (Ctrl+T, Ctrl+R) to observe the startup output:

```text
Hello from Zig on ESP32-H2!
```

Host-side tests remain available through `zig build test`.
