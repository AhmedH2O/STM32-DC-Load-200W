# Bill of Materials — Egypt Pricing (Dec 2026)

Local Egyptian retail pricing referenced from **RAM Electronics**, **Future Electronics Egypt**, and **Lampatronics** (USD converted at `~53.8 EGP/USD`).

| # | Component | Qty | Unit (EGP) | Subtotal (EGP) | Approx. USD | Local Source / Notes |
| :-: | :--- | :-: | :-: | :-: | :-: | :--- |
| 1 | STM32F103C8T6 Blue Pill | 1 | 180–225 | 200 | $3.72 | Future Electronics / RAM |
| 2 | IRFZ44N N-Channel MOSFET (`55 V`, `49 A`) | 4 | 18 | 72 | $1.34 | RAM Electronics (bare-tab) |
| 3 | LM358 Dual Op-Amp | 2 | 10 | 20 | $0.37 | Future Electronics / RAM |
| 4 | 16×2 HD44780 Character LCD (1602) | 1 | 65 | 65 | $1.21 | RAM Electronics |
| 5 | LM317T 1.5 A Linear Regulator | 1 | 6 | 6 | $0.11 | RAM Electronics (`12 V → 5 V`) |
| 6 | 10 kΩ NTC Thermistor (`B=3950`) | 1 | 3 | 3 | $0.06 | Free Electroncis |
| 7 | 1 Ω Shunt Resistors (`10∥` per MOSFET = `0.1 Ω`) | 40 | ~0.75 | 30 | $0.56 | Local resistor packs |
| 8 | 2N2222 + 2N2907 + 2× 1N5819 Schottky | 1 set | ~20 | 20 | $0.37 | High-side fan driver + `PA4` clamp |
| 9 | 20 kΩ Pot, 2× Tactile Buttons, Passives, Perfboard, Heavy Wire, Thermal Paste | 1 lot | ~90 | 90 | $1.67 | `5k/9k/2.2k`, `100k/5k`, `100 nF`, `100 Ω`, `500 Ω` |
| 10 | CPU Aluminum Heatsink + 12 V 3-Wire Fan | 1 | 0 (or 200) | 0 | $0.00 | Salvaged PC cooler (`~200 EGP` used) or small one at ram for 145 EGP|
| | **Total (Salvaged Cooler)** | | | **~506 EGP** | **~$9.40** | |
| | **Total (With Used PC Cooler)** | | | **~706 EGP** | **~$13.15** | |

### Optional Tools / Upgrades
* **ST-Link V2 Programmer:** ~140 EGP (`~$2.60`, RAM Electronics) — reusable across STM32 builds.
* **Higher-Voltage MOSFET Upgrade:** Swap `IRFZ44N` (`55 V`) for `IRFP250N` / `IRFP260N` (`200 V`, TO-247) and adjust `V_LOAD` divider if testing `>50 V` buses.
