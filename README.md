# ESP32 LiPo Charge Controller

ESP32 firmware that automates charging of a 3S–6S LiPo pack on an iMAX B6-style charger. It reads pack voltage through the balance lead with an INA219, switches the charger's power with an SSR, presses the charger's START button through an optocoupler, notifies a drone over ESP-NOW, and serves a live log page over WiFi.

> ⚠️ **LiPo charging is a fire risk.** Charge in a LiPo bag or fireproof box, never unattended on a flammable surface. This controller is a convenience layer: the charger's own cell-count check and voltage cutoff are your real safety net. Use at your own risk.

## How it works

1. Waits until the INA219 sees a battery (`CELL_COUNT × 3.0 V`).
2. Takes a trimmed-mean reading (20 samples, 4 high and 4 low dropped) and checks the pack is in range.
3. Notifies the drone (`CHARGING_START`), turns the SSR on, waits for the charger to boot, then presses START twice (start, then confirm cell count).
4. Every 10 s it takes an averaged reading. At `TARGET_VOLTAGE` it presses START to stop, cuts the SSR and sends `CHARGING_STOP`.
5. Hard stop if the pack reaches `CELL_COUNT × 4.2 V`. Emergency stop (SSR cut, `CHARGING_FAULT`) after 3 bad sensor reads in a row.

## Repo layout

```
esp32-lipo-charger/
├── platformio.ini
├── src/main.cpp
├── include/
│   ├── config.h             <- CELL_COUNT, thresholds, pins, timing
│   ├── dashboard.h          <- web log page
│   └── secrets.example.h    <- copy to secrets.h (git-ignored)
├── LICENSE
└── README.md
```

## Components

| Part | Spec / notes |
|---|---|
| ESP32 dev board | Classic ESP32 (ESP32-WROOM DevKit). Powered over USB or 5 V, **not** from the pack |
| INA219 module | I2C, used for voltage only. **Bus input max 26 V**, fine for 6S (25.2 V) but only 0.8 V margin |
| SSR | DC-output type (SSR-DD), rated above charger input voltage and current. Check its minimum trigger voltage, since some need more than 3.3 V |
| Optocoupler | PC817 or similar, plus ~330 Ω resistor on the LED side |
| LiPo charger | iMAX B6-style (balance charger with START button). Input about 11–18 V DC, power-limited to roughly 50–80 W |
| DC power supply | Matches the charger's input range and current |
| LiPo pack | 3S–6S with balance lead. Example used here: 6S 15000 mAh, charged at 1 A |
| Optional | TVS diode (SMAJ24A) across the INA219 input, LiPo bag |

## Wiring

All grounds are common **except** the optocoupler output side, which stays isolated.

### ESP32 ↔ INA219

| INA219 | ESP32 |
|---|---|
| VCC | 3.3 V |
| GND | GND |
| SDA | GPIO21 |
| SCL | GPIO22 |

### INA219 voltage sense

| INA219 | Connect to |
|---|---|
| VIN+ | **Top pin of the balance connector** (full pack voltage, pin `N+1` for an `N`S plug) |
| VIN− | Tie directly to VIN+ (don't leave floating) |
| GND | Common ground, pack negative (balance pin 1) |

Verify with a multimeter first: the pin must read the **full** pack voltage (about 22–25 V on a charged 6S). On the wrong pin the code sees a partial pack and keeps charging.

Connect the sense wire only after the pack is plugged in. Don't hot-plug it.

### SSR (charger power switch)

| SSR | Connect to |
|---|---|
| Input + | GPIO26 |
| Input − | GND |
| Output | In series with the charger's DC supply **positive** line (supply + → SSR → charger +) |

### Optocoupler (START button)

| Opto | Connect to |
|---|---|
| LED anode | GPIO33 through ~330 Ω |
| LED cathode | GND |
| Transistor output | Across the two contacts of the charger's START button (check polarity with a multimeter) |

### Charger ↔ pack

- Main charge lead to the pack's main connector (check polarity)
- Balance lead to the pack's balance port. The INA219 sense wire taps the same top pin in parallel.

```
 DC supply (+) ──► SSR ──► Charger (+)          ESP32 GPIO26 ──► SSR input
 DC supply (−) ─────────► Charger (−)           ESP32 GPIO33 ──► 330Ω ──► Opto LED ──► GND
                                                Opto output ──► across charger START button
 Charger ══ main lead ══► Pack
 Charger ══ balance ════► Pack ──(top pin)──► INA219 VIN+ / VIN−
                          Pack (−) ─────────► INA219 GND ─ ESP32 GND (common)
 ESP32 ◄──── I2C (GPIO21 SDA / GPIO22 SCL) ────► INA219
```

## Charger setup (iMAX B6 style)

1. Mode: **LiPo BALANCE** (use the balance lead).
2. Current: set to your charge rate (example: **1.0 A**).
3. Voltage: set the pack type for your cell count (table below).
4. Save it in a **battery memory slot**, so a power cycle from the SSR doesn't lose it.
5. On start, the screen shows `R: nSER S: nSER`. The charger refuses to start if the detected and set cell counts differ. The firmware presses START twice for this reason.

## Changing the cell count (3S / 4S / 5S / 6S)

Edit one line in `include/config.h`:

```cpp
#define CELL_COUNT 6   // 3, 4, 5 or 6
```

Every threshold is derived from it:

| Cells | Charger setting | INA219 max at full | "Battery present" | Min to charge | Target stop | Hard stop | Sensor fault window |
|---|---|---|---|---|---|---|---|
| 3S | 11.1 V | 12.6 V | 9.0 V | 9.9 V | 12.5 V | 12.6 V | below 6 V or above 13.5 V |
| 4S | 14.8 V | 16.8 V | 12.0 V | 13.2 V | 16.6 V | 16.8 V | below 8 V or above 18 V |
| 5S | 18.5 V | 21.0 V | 15.0 V | 16.5 V | 20.8 V | 21.0 V | below 10 V or above 22.5 V |
| 6S | 22.2 V | 25.2 V | 18.0 V | 19.8 V | 25.0 V | 25.2 V | below 12 V or above 27 V |

Checklist when switching:

1. Change `CELL_COUNT`, rebuild and flash.
2. On the charger, set the matching pack type (voltage column above) and update the memory slot.
3. Move INA219 VIN+ to the **top balance pin** of the new pack (pin `N+1`).
4. Check the pin with a multimeter against the pack voltage.
5. On the first run, compare the log voltage with the multimeter and the charger display.

Notes:

- Max supported is 6S. The INA219 bus input is rated 26 V, so the compile fails above 6S. For more, use an INA226 (36 V) or a resistor divider into an ADC pin.
- A full 5S pack (21 V) is above the 6S minimum (19.8 V). On a 6S build a 5S pack would pass the software check, and only the charger's `R/S` mismatch refusal stops it. Never rely on the software for cell-count detection.
- Per-cell values (`CELL_TARGET_V`, `CELL_MIN_V`, …) are at the top of `config.h` if you want a gentler target, such as 4.10 V per cell for storage-friendly charging.

## Configuration

| Setting (`config.h`) | Default | Meaning |
|---|---|---|
| `CELL_COUNT` | 6 | Cells in series |
| `CELL_TARGET_V` | 4.166 | Per-cell stop voltage (6S = 25.0 V) |
| `CELL_FULL_V` | 4.20 | Per-cell hard stop |
| `TARGET_CONFIRM` | 1 | Consecutive averaged reads at target before stopping (2 filters noise better) |
| `MAX_CONFIRM` | 2 | Consecutive reads at hard-stop voltage |
| `MONITOR_INTERVAL` | 10000 | Control check period (ms) |
| `ENABLE_UDP_MIRROR` | 1 | Broadcast each log line on UDP port 12345 |

The charge current is **not** controlled by the ESP32. It's whatever is set on the charger.

## Build and flash

Requires [PlatformIO](https://platformio.org/). It uses the pioarduino platform (Arduino-ESP32 core 3.x), which the ESP-NOW callback signature needs.

```bash
git clone https://github.com/<your-username>/esp32-lipo-charger.git
cd esp32-lipo-charger
cp include/secrets.example.h include/secrets.h   # edit WiFi + drone MAC
pio run -t upload
pio device monitor
```

On boot the serial monitor prints the dashboard address (`http://<ip>`). The same log is on the page, and on UDP port 12345 (for example `nc -ul 12345`).

## First-run checklist

1. Edit `include/secrets.h`, then flash with the pack disconnected.
2. Confirm the charger settings and memory slot.
3. Connect pack, then INA219 sense wire.
4. Compare the log voltage with a multimeter. A 0.1 V error shifts the stop point by 0.1 V.
5. Stay next to it for the first full cycle and check that the stop triggers at the target.

## Known limitations

- The ESP32 only *presses* the charger's START button. If the press fails or the INA219 dies, the charger's own termination is the backup.
- The INA219 reads voltage only here. A sense wire on the balance lead gives no charge current. For current logging, put the shunt in the main charge lead.
- WiFi is connected once in `setup()`. If the hotspot drops, the web log stops but charge control continues.
- ESP-NOW and WiFi share a channel. The drone must be on the same channel as the router/hotspot.

## Pushing to GitHub

```bash
cd esp32-lipo-charger
git init
git add .
git commit -m "Initial commit: ESP32 LiPo charge controller"
git branch -M main
git remote add origin https://github.com/<your-username>/esp32-lipo-charger.git
git push -u origin main
```

`include/secrets.h` is git-ignored, so your WiFi password stays out of the repo.

## License

MIT, see [LICENSE](LICENSE).
