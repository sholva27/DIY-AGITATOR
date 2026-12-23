# DIY Magnetic Stirrer for Lab & Bioreactor

A hobby-grade magnetic stirrer built on a 4-wire PC fan and an ESP32-S3, with closed-loop speed control and remote control for a bioreactor.

**Status:** the firmware compiles and its logic is tested in simulation. It has not been validated on hardware yet. Speed is not metrologically verified: check it with an optical tachometer before any protocol where rpm matters. Do not use with flammable solvents or unattended.

## Quick start

1. **Wire** the board following [CABLAGE.md](CABLAGE.md), including its commissioning steps.
2. **Flash** `stirrer_project/stirrer_project.ino`:
   - Arduino IDE: *esp32 by Espressif* package **3.0 or later**, an ESP32-S3 board, libraries *Adafruit SSD1306* and *Adafruit GFX*;
   - or PlatformIO: `pio run -t upload`.
3. **Calibrate** without flask or bar ([HARDWARE.md](HARDWARE.md)).

## Features

- PI speed control with soft start and 150 rpm/s ramps
- Hardware 12 V cut-off, stall, overspeed and link-loss alarms at every setpoint
- Stir-bar decoupling detection, if the Hall sensor passes the calibration check
- Timer, stored setpoint and calibration
- ESP-NOW (paired master) and serial control, CRC8 on both

## Documentation

- [Wiring and commissioning](CABLAGE.md)
- [Operation, calibration, alarms](HARDWARE.md)
- [Software logic and tests](software_logic.md)
- [Bioreactor integration](Bioreactor%20integration.md) and [client example](bioreactor_client_example/bioreactor_client_example.ino)
- [Debugging](debugging.md), [parts list for Algeria](shopping_list_dz.md), [roadmap](roadmap.md)
