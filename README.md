# catmate-c500-hass

ESP32-H2 Zigbee firmware for the Cat Mate C500 feeder. Application logic is written in Zig; ESP-IDF and Espressif's Zigbee SDK provide the platform and radio stack.

## Development

```sh
nix develop path:.
zig build firmware
```

The firmware entry point is `src/firmware.zig`. `firmware/main/zigbee.c` adapts the ESP Zigbee SDK 2.1.0 C API to the Zig application; `firmware/main/hardware.c` configures GPIO and runs the dedicated motor task. The application image, bootloader and partition table are generated in `firmware/build/`.

## Hardware

| GPIO | Function | Firmware assumption |
| --- | --- | --- |
| 10 | Motor driver control | High = on |
| 11 | Buzzer driver control | 440 Hz PWM when on; low when off |
| 12 | Slot position sensor | High = aligned by default |

The GPIOs are logic signals, not motor or buzzer power supplies. Use appropriate drivers, common ground and external pull-downs on the active-high controls so they remain off during reset. The sensor signal must be compatible with 3.3 V logic; do not connect a 5 V output directly to GPIO12. Do not install version 4, which assumed active-low outputs.

Turn requires an aligned tray at the start, drives the motor until the current position is left and the next stable position arrives, and stops after at most 10 seconds if the sensor fails. Position changes must remain stable for 20 ms. Presses while a turn is pending or moving are rejected, not queued. The buzzer is an independent on/off switch driving a hardware-generated 440 Hz square wave at 50% duty for the passive-buzzer test; both outputs start off. Updates are refused while either actuator is on, and turns and buzzer activation are refused during an OTA download.

The position polarity and timing are provisional until verified with the real feeder. The serial console logs GPIO12's raw level and alignment state. If alignment is active-low, build with `-Dposition-active-low=true` (and a new OTA version when publishing an image). Confirm the raw sensor level at and between slots before issuing a turn; test empty, supervised, with power readily disconnectable.

## Flashing and monitoring

Connect the ESP32-H2 development board or serial adapter and identify its port, for example with `ls /dev/serial/by-id/`.

```sh
zig build flash -Dport=/dev/ttyACM0
zig build monitor -Dport=/dev/ttyACM0
```

Replace `/dev/ttyACM0` with the actual serial port. Use the ESP-IDF monitor's reset command (Ctrl+T, Ctrl+R) to observe the startup output:

```text
Cat Mate C500
Zigbee: looking for a network
```

## Zigbee

Enable permit join in Zigbee2MQTT and boot the ESP32-H2. On a successful first join it logs `Zigbee: joined network`. Network information persists in NVS, so on subsequent boots it can restore its network.

The device identifies itself as `CatMateC500` by `CatMate DIY`. It has two Home Automation endpoints:

| Capability | Endpoint | Zigbee cluster | Command or attribute |
| --- | --- | --- | --- |
| Turn | 1 | `genOnOff` (`0x0006`) | `on` (`0x01`), momentary action |
| Buzzer | 2 | `genOnOff` (`0x0006`) | `on` / `off`, `onOff` state |
| Firmware update | 1 | `genOta` (`0x0019`) | OTA Upgrade client |

### Zigbee2MQTT converter

The external converter is [`catmate-c500.mjs`](zigbee2mqtt/external_converters/catmate-c500.mjs).

Install it through **Settings → Dev console → External Converters**: create a converter named `catmate-c500.mjs`, paste the file contents and save. Alternatively, copy the file into Zigbee2MQTT's `external_converters/` data directory. Zigbee2MQTT must have `advanced.enable_external_js` enabled.

With Home Assistant integration enabled in Zigbee2MQTT, the device exposes a **Turn** button and a **Buzzer** switch via MQTT discovery. The slot sensor is internal to the firmware. No custom Home Assistant component is required. The converter exposes only Turn on older firmware until the buzzer endpoint is discovered by interview.

MQTT properties:

| Topic suffix | Payload |
| --- | --- |
| `/set` | `{"turn":"PRESS"}` |
| `/set` | `{"buzzer":"ON"}` or `{"buzzer":"OFF"}` |
| `/get` | `{"buzzer":""}` |
| Device state | `{"buzzer":"ON"}` or `{"buzzer":"OFF"}` |

Turn is a momentary command, not a switch state. The converter requests immediate delivery without automatic recovery; a timeout does not prove that the feeder did not turn.

Converter tests use Node.js and the same library versions as Zigbee2MQTT 2.14.2:

```sh
cd zigbee2mqtt
npm ci --ignore-scripts
npm test
```

Host-side tests, including simulated Zigbee commissioning callbacks, run with `zig build test`.

## Over-the-air firmware updates

The first OTA-capable firmware needs to be flashed over USB because it changes the bootloader and partition table. The 4 MB flash layout has two 1,984 KiB app slots and preserves the original NVS partition. If migrating from the earlier single-app build, save the ignored `firmware/sdkconfig` elsewhere and remove it so ESP-IDF regenerates it from `sdkconfig.defaults`.

```sh
zig build flash -Dota-version=7 -Dport=/dev/ttyACM0
```

Install the updated external converter (`ota: true`). Re-interview the feeder in Zigbee2MQTT if it still has an old endpoint description. Check that its OTA cluster is visible and that it is running the selected version.

For subsequent application updates, increment the file version:

```sh
zig build ota -Dota-version=8
```

This produces `firmware/build/ota/catmate-8.ota` and `index.json`. The packager reads the version from the compiled application itself and refuses to replace a different image of the same version. Use the same version, position polarity and optimisation setting when monitoring an installed build.

In Zigbee2MQTT, supply the `.ota` file as a custom firmware update for the feeder. Alternatively, place the image and index in the Zigbee2MQTT data directory and set `ota.zigbee_ota_override_index_location` to `index.json`. The index contains the image metadata and SHA-512 checksum. See the [Zigbee2MQTT OTA documentation](https://www.zigbee2mqtt.io/guide/usage/ota_updates.html#using-custom-firmware-files-or-index).

The client downloads into the inactive slot and validates the complete image and its version before selecting it for boot. ESP-IDF rollback is enabled; the new application confirms its boot after successful Zigbee initialization on a restored network or a successful join. A reset before confirmation permits rollback. OTA updates only replace the application, not the bootloader or partition table.

The manufacturer code `0xfff1` is a development/test identity, not a registered vendor identity. Use only our own images on a trusted Zigbee network; image validation does not constitute cryptographic firmware authentication.

Verify a packaged image with the actual Zigbee-herdsman OTA parser:

```sh
cd zigbee2mqtt
npm run test:ota
```
