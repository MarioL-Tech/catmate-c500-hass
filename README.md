# catmate-c500-hass

ESP32-H2 Zigbee firmware for the Cat Mate C500 feeder. Application logic is written in Zig; ESP-IDF and Espressif's Zigbee SDK provide the platform and radio stack.

The feeder connects through Zigbee2MQTT and exposes a **Turn** button and a **Buzzer** switch to Home Assistant. The position sensor is used internally to stop the tray at the next slot.

> **Hardware status:** The setup has been tested on the feeder. Some component specifications and sensor pinout details still need to be documented; check them against the parts you use. Test changes with the feeder empty and supervised.

## Hardware setup

### Parts and tools

- Cat Mate C500 feeder and three AA batteries.
- ESP32-H2 mini development board.
- MOSFET trigger module suitable for the battery voltage and a 3.3 V control signal.
- Passive buzzer, breadboard or suitable prototyping board, and connecting wires.
- The feeder's existing slotted optical position sensor; a replacement is needed only if the original is damaged. An ITR9606 is a possible replacement, pending pinout and fit verification.
- Resistors for the sensor circuit, with values chosen after its specifications have been verified.
- Screwdriver, multimeter, and wire cutters or soldering equipment.

Disconnect all power and remove the batteries before opening the feeder. Keep wires long enough to reconnect and label them before cutting or desoldering.

### 1. Remove the controller assembly

Remove the controller assembly from the feeder.

<img src="assets/img-step-1.png" alt="Cat Mate C500 with the controller assembly visible" width="600">

### 2. Remove the controller's circuit board

Remove the two marked screws from the controller assembly, then lift out its circuit board.

<img src="assets/img-step-2-screws.png" alt="Screws securing the circuit board" width="600">

### 3. Remove the display

Remove the two marked screws on the circuit board to remove the display.

<img src="assets/circuit-board-display-screws.png" alt="Screws securing the display" width="600">

### 4. Disconnect the cables

Remove the cables from the circuit board by cutting them or, after disassembling the display, desoldering them from the board.

The arrows mark the three groups of solder joints to desolder:

<img src="assets/circuit-board-solder-joints.png" alt="Solder joints for disconnecting the cables" width="600">

### 5. Connect the replacement electronics

The diagram shows the tested setup. The sensor pinout and resistor values are not yet documented, so verify them against your components before wiring.

The feeder already has an integrated slotted optical sensor (optocoupler) for detecting the tray position. The ITR9606 shown in the diagram is a proposed replacement if the original sensor is damaged; it is not an additional sensor required for every feeder.

<img src="assets/wiring-draft.svg" alt="Wiring diagram for the ESP32-H2, battery, motor, MOSFET module, buzzer and optical sensor" width="800">

The diagram shows the ESP32-H2 board USB connector at the top and the right-hand header in the order shown by the board's supplied pinout. The battery-positive VCC rail and regulated 3V3 are **not the same rail**. Wire crossings connect only where a dot is shown.

| Connection | Intended wiring |
| --- | --- |
| Battery | Positive to ESP32-H2 `5V` and MOSFET `VIN+`; negative to common GND and MOSFET `VIN−` |
| Motor | MOSFET `OUT+` and `OUT−`; ESP32-H2 GPIO10 to `PWM+`, common GND to module `GND` |
| Buzzer | GPIO11 and GND; check whether direct GPIO drive is suitable |
| Position sensor | 3.3 V sensor circuit to GPIO12; confirm the sensor pinout and resistor values first |

Before building the circuit, check these points against your components:

1. Three AA batteries supply approximately 4.5 V nominal. Confirm that the ESP32-H2 board's 5V input and the MOSFET module operate reliably across the battery voltage range; motor startup may cause a voltage dip. Verify motor flyback protection and add it if needed.
2. Verify the buzzer's specifications and GPIO current requirements; add a suitable driver if needed.
3. Identify the optical sensor's pins and verify its physical fit. The illustrated circuit assumes an IR LED and NPN phototransistor: the LED needs a series current-limiting resistor, and the collector needs a pull-up to 3.3 V. Select the resistor values from the actual sensor's specifications. Do not assume its shared connection or physical pinout from the drawing.
4. Use appropriate drivers, common ground and external pull-downs on the active-high motor and buzzer controls so they remain off during reset. Ensure GPIO12 never receives a voltage above 3.3 V.

### 6. Flash, pair and test

After the wiring has been verified, [build and flash the firmware](#flashing-and-monitoring), then [install the Zigbee2MQTT converter and join the network](#zigbee). Before running the motor, use the serial monitor to check GPIO12 at and between tray positions. Confirm the alignment polarity and, if necessary, rebuild with `-Dposition-active-low=true`.

Test a turn with the feeder empty, under supervision, and with power readily disconnectable. Check that the tray stops at the next slot. Only reassemble and use the feeder after validating the wiring, sensor polarity and motor behavior. See [Hardware behavior](#hardware-behavior) for the firmware's safety limits.

## Development

```sh
nix develop path:.
zig build firmware
```

The firmware entry point is `src/firmware.zig`. `firmware/main/zigbee.c` adapts the ESP Zigbee SDK 2.1.0 C API to the Zig application; `firmware/main/hardware.c` configures GPIO and runs the dedicated motor task. The application image, bootloader and partition table are generated in `firmware/build/`.

## Hardware behavior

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
