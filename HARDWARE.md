# Hardware and Operation

Pinout, schematic and parts values: [CABLAGE.md](CABLAGE.md).

## Hall sensor (optional)

The stir bar is magnetically synchronous: when it is coupled it turns at exactly the fan speed. A Hall sensor therefore only helps if it sees the **bar** and not the drive magnets, which are much stronger. Mount it on the side of the flask, as high and as far from the fan hub as possible.

The calibration, done without the bar, checks this automatically. If the sensor still pulses, it is seeing the drive magnets: the screen shows `BAR: no sensor`, and decoupling detection stays off. Move the sensor and calibrate again.

Use a unipolar sensor (A3144 type, one pulse per turn). For an omnipolar one, set `HALL_PPR` to 2.

## Controls

| Action | Effect |
| :--- | :--- |
| Turn | Setpoint, 1 % per detent. Never starts the motor. |
| Short press | Start / stop. On an alarm: acknowledge, without restarting. |
| Hold 1 s | Open the timer setting (5 min per detent). Hold 1 s again to save it. |
| Hold 3 s, motor stopped | Calibration prompt. Press to start, turn to cancel. |
| Any press in remote mode | Immediate stop. The master cannot restart until a second press. |
| Any press while calibrating | Immediate stop. |
| Hold at power-up | ESP-NOW pairing, for 60 s. |

A timer changed while the motor runs restarts from its full duration when saved. After a power cut the setpoint is kept, but the motor stays off.

## Calibration

**Remove the flask and the bar: the fan goes up to 100 %.** It takes 40 s to 2.5 min and measures nine points from 20 % to 100 % PWM, then stores them. It is needed for:
- the setpoint scale: 100 % is 1500 rpm (`RPM_LIMIT`), or 95 % of the fan maximum if that is lower;
- the lowest reachable speed;
- validating the Hall sensor.

`CAL FAILED` usually means `PWM_INVERTED` does not match the wiring.

## Alarms

| Screen | Cause |
| :--- | :--- |
| `FAN STALL` | No tachometer pulse for about 2 s, or no rotation 3 s after starting |
| `DECOUPLED` | The bar had been tracked, then lost sync for 1.5 s |
| `OVERSPEED` | Fan far above its setpoint for 3 s |
| `LINK LOST` | No valid command from the master for 5 s |
| `CAL FAILED` | Speed does not rise with PWM |
