# Bioreactor Integration

Frames are defined in `stirrer_project/protocol.h`, with a CRC8 (Dallas/Maxim) on both links. Invalid frames, and setpoints above 100 %, are ignored.

## Command (master to stirrer, 5 bytes)

| Field | Value |
| :--- | :--- |
| `start_byte` | 0xAA |
| `version` | 0x02 |
| `target_speed` | 0 to 100 % |
| `command` | 1: take control, 0: release |
| `crc8` | on the first 4 bytes |

- **Repeat the command every second.** Without a valid command for 5 s the stirrer stops (`LINK LOST`), over ESP-NOW **and** serial. It resumes when commands return.
- Release with a non-zero speed keeps running under local control. Release with 0 stops.
- After a fault, the master must send 0 % once before it can restart. After a local stop (`STOPPED`), only a press on the knob clears it.
- One master at a time: while one link has control, the other is ignored.

## Telemetry (stirrer to master, 17 bytes, every second)

| Field | Type | Value |
| :--- | :--- | :--- |
| `start_byte`, `version` | uint8 | 0xBB, 0x02 |
| `mode` | uint8 | 0 IDLE, 1 LOCAL, 2 REMOTE_LOCKED, 3 STOPPED, 4 FAN_STALL, 5 DECOUPLED, 6 TIMER_DONE, 7 SERIAL_CTL, 8 OVERSPEED, 9 CALIBRATING, 10 LINK_LOST, 11 CAL_FAILED |
| `setpoint` | uint8 | % |
| `bar_rpm` | int16 | -1 if there is no usable Hall sensor |
| `fan_rpm` | int16 | |
| `current_ma` | uint16 | 0xFFFF: no sensor fitted |
| `temp_c` | int16 | 0.1 °C, -32768: no sensor fitted |
| `timer_rem` | uint32 | seconds |
| `crc8` | uint8 | |

## Links

- **Serial:** GPIO 4 (RX) and 5 (TX), 115200 baud, 3.3 V levels, common ground.
- **ESP-NOW pairing:** by default no master is accepted. Set the stirrer MAC (printed on its serial port at boot) in the client, power the client, then power the stirrer with the knob held down. The first valid master is stored. Pairing filters on the MAC address and does not encrypt the link.
- Both boards use WiFi channel 1 (`ESPNOW_CHANNEL`). A master connected to a WiFi network follows that network's channel, which must then be the same.
