# Debugging Guide

## 1. OLED Display not working
- **Check I2C Address:** Run an I2C scanner sketch. Default is usually `0x3C`.
- **Voltage:** Ensure the OLED is receiving 3.3V.
- **Wiring:** Swap SDA and SCL wires to test.

## 2. Fan doesn't change speed
- **Speed goes the wrong way, `OVERSPEED` or `CAL FAILED`:** `PWM_INVERTED` in `config.h` does not match the wiring (1 with the transistor stage, 0 if the GPIO is wired directly).
- **Power:** Verify the fan has a dedicated 12V supply.

## 3. RPM reads 0
- **Pull-up Resistor:** The Tachometer pin MUST have a 10k pull-up resistor to 3.3V.
- **Pin Interrupts:** Check if the correct GPIO (GPIO 13) is connected to the Fan's Tacho wire (usually green or white).

## 4. ESP32 Reboots / Crashes
- **Power Spike:** Use a large capacitor (100uF - 470uF) across the 12V power rails to handle motor noise.

## 5. ESP-NOW Not Connecting
- **Pairing:** The stirrer ignores every master until it is paired (hold the knob at power-up, master already on).
- **MAC Address:** The stirrer prints its MAC on the serial port at boot. Enter it in the client.
- **WiFi Channel:** Both ESP32s must be on the same WiFi channel.
