# 4-Channel Programmable DC Electronic Load (STM32F103, ~200W / 15A)

A bare-metal, low-cost (~506 EGP / ~$9.40) 4-channel constant-current DC electronic load built on an **STM32F103C8T6 (Blue Pill)** and four parallel **IRFZ44N** analog current-sink stages. Designed as a bench test instrument for power converters and solar MPPT/boost stages, featuring Spirito high-voltage derating, a timed >200 W thermal throttle, Coarse/Fine potentiometer control, and a hardware I2C1 slave interface for automated test rigs.

![Prototype Front](images/prototype_front.jpg)

## Key Specifications

| Parameter | Value / Implementation |
| :--- | :--- |
| **Topology** | 4× independent LM358 + IRFZ44N analog CC loops sharing a 2-stage PWM `V_REF` |
| **Operating Range** | `0–50 V` continuous (`51–53 V` active throttle, `54 V` OV trip), `0–15 A` max |
| **Power Rating** | `150 W` continuous / `200 W` burst (`45 s` timer → auto-throttles to `150 W`) |
| **Spirito Derating** | Linear loaded envelope: `210 W @ ≤25 V` down to `100 W (2.0 A) @ 50 V` |
| **Current Shunts** | `0.1 Ω` per channel (`10 × 1 Ω` in parallel per MOSFET) |
| **MCU & Firmware** | STM32F103C8T6, bare-metal register C (`8 MHz` HSI, zero HAL bloat, `20 kHz` PWM) |
| **Cooling** | Salvaged CPU heatsink (live bare-tab `LOAD+`), `2N2222`/`2N2907` high-side PWM fan + tach RPM + `10 kΩ` NTC |
| **Remote Interface** | `I2C1` Slave (`0x42`, `100 kHz`, `PB6`/`PB7`) toggled via 7-second dual-button hold |
| **Build Cost (Egypt)** | **~506 EGP (~$9.40 USD)** with salvaged cooler ([Full Egypt BOM](BOM_Egypt.md)) |

## Hardware Architecture

* **Analog Current Loops:** Four independent `LM358` halves drive four `IRFZ44N` gates (`100 Ω` gate stoppers, `500 Ω` feedback from `0.1 Ω` shunt tops) so all four MOSFETs actively share current regardless of $V_{GS(\text{th})}$ mismatch.
* **Bare-Tab Heatsink:** Because all four MOSFET drains share `LOAD+`, the TO-220 tabs mount bare with thermal paste directly to the CPU heatsink for minimal case-to-sink thermal resistance. *(Caution: heatsink is electrically live at `LOAD+`; the fin-mounted NTC is mica-insulated and all logic/fan hardware is kept clear.)*
* **PWM `V_REF` Filter:** `PA8` (`20 kHz` `TIM1_CH1`) → `5 kΩ` → (`100 nF`) → `9 kΩ` → (`2.2 kΩ ‖ 100 nF`) → `4× LM358 IN+`, producing a clean `~0–0.44 V` DC reference (`~15 A` full scale).
* **Star Grounding:** All four shunt bottoms tie directly to `LOAD−`, with separate return paths for analog (`LM358` + `V_REF`), logic (Blue Pill + LCD), and `12 V`/fan power meeting only at `LOAD−`.

![Internal Build](images/prototype_internal.jpg)

## Firmware Features & Protections

* **No False Open-Circuit Capping:** Power and Spirito limits only enforce while `LOAD = ON`, allowing sagging supplies or solar panels to pull down naturally along their I–V curves.
* **Timed >200 W Thermal Throttle:** Power `≥ 198 W` accumulates a `45 s` bucket, then automatically throttles the cap to `150 W` (`THRT` banner + alert) until power drops `≤ 130 W` for `20 s` or the load is turned OFF.
* **Active `51 V+` Voltage Throttle:** Debounced (`150 ms`) against transients; linearly ramps max current from `2.0 A` at `51.0 V` down to `0 A` at `53.0 V` (`VLIM`), with a hard `FLT:OVVOLT` latch at `54.0 V`.
* **Per-Channel & Thermal Safety:** Independent per-channel over-current (`4.8 A/ch`), total OC (`18 A`), channel-imbalance fault (`>1.4 A` spread), heatsink over-temp (`80 °C`, `65 °C` recovery), and a `>100 W` LCD + LED alert.
* **Coarse / Fine Potentiometer Control:** Software-filtered `20 kΩ` pot (`PA6`) toggles between `50 mA` coarse steps (`0–15 A`) and `10 mA` fine trim (`1 mA/count`) without dropping the load or jumping current.

### Controls & LED Patterns

| Input | Action |
| :--- | :--- |
| **Tap `BTN1` (`PB9`)** | Load **ON / OFF** (or clear latched fault) |
| **Tap `BTN2` (`PB8`)** | Toggle **Page 1** (`CH1–CH4`, `V`, `I`, `W`) / **Page 2** (`SET/FIN`, `NTC`, `RPM`, `%`) |
| **Quick Click `BTN1 + BTN2`** | Toggle **Coarse** (`50 mA`) ↔ **Fine** (`10 mA`) pot adjustment |
| **Hold `BTN1 + BTN2` (7+ s)** | Toggle **Standalone** ↔ **I2C1 Slave (`0x42`)** |

* **`PC13` Status LED:** Slow blink = Idle OFF • Solid ON = Active `<100 W` • Double-flash/1s = `>100 W` • Triple-flash/1s = Throttled/Limited (`PLIM`/`SPIR`/`THRT`/`VLIM`) • Fast `120 ms` strobe = Fault.

## Pinout (`STM32F103C8T6`)

| Pin | Function | Peripheral | Hardware Connection |
| :--- | :--- | :--- | :--- |
| `PA0`–`PA3` | `I_CH4,2,3,1` | `ADC1_IN0..3` | Shunt tops (`0.1 Ω`) via `4.7 kΩ` + `100 nF` to GND |
| `PA4` | `V_LOAD` | `ADC1_IN4` | `LOAD+` voltage divider + `100 nF` + `1N5819` clamp to `3.3 V` |
| `PA5` | `TEMP_NTC` | `ADC1_IN5` | `5 kΩ` pull-up to `3.3 V` + `10 kΩ` NTC (`B=3950`) to GND |
| `PA6` | `POT_IN` | `ADC1_IN6` | `20 kΩ` pot + `10 kΩ` divider + `100 nF` (`0–67%` scale) |
| `PA8` | `V_REF_PWM` | `TIM1_CH1` | `20 kHz` PWM → `5k / 9k / 2.2k` + `2× 100 nF` RC filter |
| `PA9` | `FAN_PWM` | `TIM1_CH2` | `20 kHz` PWM → `2N2222` / `2N2907` high-side driver + `1N5819` |
| `PA10` | `FAN_TACH` | `EXTI10` | 3-wire fan tach (internal pull-up, falling edge) |
| `PB6` / `PB7` | `I2C1_SCL/SDA` | `I2C1` | External 3-pin header (`SCL`, `SDA`, `GND`) + `5 kΩ` pull-ups to `3.3 V` |
| `PB9` / `PB8` | `BTN1` / `BTN2` | `GPIO_IN_PU` | Tactile buttons to GND |
| `PB14`,`PB15`,`PA7`,`PB0`,`PB1`,`PB10` | `LCD` | `GPIO_OUT` | `RS`, `E`, `D4`, `D5`, `D6`, `D7` (4-bit write-only) |

## I2C1 Slave Protocol (`0x42`, `100 kHz`, Little-Endian)

* **Write (Master → Load, 4 bytes):** `[0]` flags (`bit0`=LoadON, `bit1`=ClearFault, `bit2`=FanManual) • `[1..2]` `target_mA` (`uint16`) • `[3]` `fan_pct` (`0..100`)
* **Read (Load → Master, 18 bytes):** `[0..1]` `v_load_mV` • `[2..3]` `i_total_mA` • `[4..11]` `i_ch1..4_mA` • `[12..13]` `temp_dC` (`int16`) • `[14..15]` `fan_rpm` • `[16]` `status_flags` • `[17]` `fan_pct`

## Bench Verification & Calibration

* **10-min continuous load test:** `10.8 A` at `107 W` held steady with fin-mounted NTC near `~30 °C`; voltage and current track DMM closely across the range.
* **3-constant trim (`firmware/Src/main.c`):**
  * `VLOAD_FS_MV = current * (DMM_V / LCD_V)`
  * `I_SHUNT_FS_MA = current * (DMM_A / LCD_I)`
  * `I_FULLSCALE_MA` = actual DMM current in mA at `100%` PWM on a low-voltage supply.

![Bench Load Test](images/test_bench.jpg)

## License

MIT License — see [LICENSE](LICENSE).
