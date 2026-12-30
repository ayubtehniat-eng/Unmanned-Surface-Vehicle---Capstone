# GPS and compass on the STM32 (Tehniyat)

STM32F3 Discovery program that reads a GPS module and two compasses, and a live dashboard for the Mac. The dashboard can also guide you on foot to a chosen point. It builds on `Tehniyat_Firmware_STM32-Compass/`.

## Wiring

| Part | Board pin |
|---|---|
| GPS TX / RX | PA3 / PA2 (USART2, 38400 baud) |
| GPS module's compass, two wires | PA9 and PA10 (either way round, the program tries both) |
| GPS power | 5V and GND |
| USB-serial adapter (CP2102) RX | PC4 (USART1 TX, 115200 baud) |
| Board's own compass (LSM303AGR) | already on the board |

## What each part does

| File | Job |
|---|---|
| `Core/Src/gps.c` | Receives the GPS messages |
| `Core/Src/compass.c` | Heading from the board's compass, corrected for tilt |
| `Core/Src/module_compass.c` | Finds and reads the GPS module's compass. Each reading is checked twice, because the wires sometimes lose a bit |
| `Core/Src/main.c` | Sends the GPS messages and the heading (`$HCHDM`) to the computer |
| `dashboard/dashboard.py` | Live dashboard at http://localhost:8765 |
| `dashboard/plot_gps.py` | Reads the GPS messages, and a simple plot window |

## Run it

```bash
./flash.sh                        # build and load onto the board
python3 dashboard/dashboard.py    # then open http://localhost:8765
```

Needs `arm-none-eabi-gcc`, CMake, Ninja, OpenOCD and Python 3 (plus `matplotlib` for the `plot_gps.py` window). The dashboard runs on a Mac. Checks: `python3 dashboard/dashboard.py --test` and `python3 dashboard/plot_gps.py --test`.

## Walking to a point

For a target *e* metres east and *n* metres north:

- distance: d = √(e² + n²)
- bearing: β = atan2(e, n)
- turn: β − heading, wrapped to between −180° and 180°

β is measured from true north and the compass from magnetic north, so 1.3° (`DECL` in `dashboard.html`) is added to the heading. "Arrived" means within 3 m, because the position wanders by 1 to 2 m.

## Results so far (30 December 2026)

- GPS standing still outdoors for 5 minutes: 300 of 300 readings, average spread (RMS) 1.1 m, largest 2.1 m, 12 satellites.
- GPS module's compass: answers as an HMC5883L and follows movement. No false readings in 1,245.
- Not done yet: a full turn test of the module's compass, and a real walk to a point (simulated walks only).

## Location data

The dashboard saves `gps_log_*.csv` files, which show where you were. Git ignores them. Please do not add them, because this repository is public.
