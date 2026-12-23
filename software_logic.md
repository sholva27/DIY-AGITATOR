# Software Logic

| File | Role |
| :--- | :--- |
| `config.h` | Pins, speeds, gains, safety delays |
| `protocol.h` | Frames, CRC8, parser (identical copy in the client folder) |
| `stirrer_core.h` | State machine, regulation, safeties. No Arduino dependency |
| `stirrer_project.ino` | Interrupts, tasks, screen, communications |

## Tasks

| Core | Task | Role |
| :--- | :--- | :--- |
| 1 | `ControlTask`, 100 Hz | Only owner of the state machine. Regulation, safeties, outputs |
| 0 | `InterfaceTask`, about 100 Hz | Button, encoder, screen (5 Hz), serial, telemetry (1 Hz), storage |

Other tasks send events through a queue and read a copy of the state. A watchdog restarts the board if `ControlTask` hangs for 3 s; the pull-down on GPIO 7 then cuts the 12 V.

## Speed measurement

The period is averaged over two full turns, because tachometer edges are not evenly spaced within one turn. Pulses closer than 3 ms are rejected as noise.

## Regulation

- PI controller plus feed-forward from the calibration table.
- The process variable is always the **fan** speed. Regulating on the bar would push the fan to full power as soon as the bar decouples.
- Start at 30 % PWM, never 100 %, then a 150 rpm/s ramp in both directions.
- If the tachometer goes silent, the power is frozen until the stall alarm.

## Tests

```sh
sh test/run_tests.sh   # logic, on a PC, with a simulated fan and bar
pio run                # firmware
```

The tests cover fans of 1200, 2000 and 3000 rpm, fast to slow, and every alarm. They use a first-order fan model and do not replace a bench test.
