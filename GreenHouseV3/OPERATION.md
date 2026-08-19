# GreenHouse V3 — Operation Guide

## Pin map (GPIO)

| Function | Pin |
|----------|-----|
| MQ135 air quality | 2 |
| Soil moisture (analog) | 1 |
| Humidifier | 4 |
| Fan (PWM) | 5 |
| Pump | 6 |
| Heater | 7 |
| TFT SPI CS | 10 |
| TFT SPI MOSI | 11 |
| TFT SPI SCK | 12 |
| Grow light (PWM) | 15 |
| Menu (red) | 38 |
| Down | 39 |
| Up | 40 |
| Plus (yellow) | 41 |
| Minus | 42 |

SHT20 and VL6180X use I2C (default Wire pins on your ESP32 module).

---

## Buttons

| Button | Short press | Long press |
|--------|-------------|------------|
| **Menu (red)** | Toggle config menu / main view | Hold 3 s → reboot |
| **Plus (yellow)** | Toggle fan (main view) | Hold 2 s → switch Controller ↔ Incubator |
| **Down** | Cycle config pages (menu) / toggle pump (main) | — |
| **Up** | Toggle humidifier (main) / adjust fan night speed (menu page 2) | — |
| **Plus / Minus** | Adjust values on active config page | — |

### Factory reset

Hold **Plus** low while powering on (checked once at boot) to restore EEPROM defaults.

---

## Operating modes

### Controller (default)

- Heater maintains `temperatureLower` … `temperatureUpper` when enabled.
- Humidifier maintains `humidityLower` … `humidityUpper` when enabled.
- Pump runs on schedule at `hourPumpMorning` and `hourPumpNight` for `pumpTime` seconds each day.
- Pump and humidifier auto-lock when water level ≤ 20% or soil moisture is too high (pump only).
- Grow light and fan follow day/night hours from EEPROM.

### Incubator

- Heater holds ~27–28 °C (fixed setpoints in firmware).
- Pump and humidifier forced off.
- Fan and light controlled manually (yellow short = fan; Blynk for light/brightness).

Mode is saved to EEPROM and restored after reboot.

---

## Web dashboard

- Open `http://<device-ip>/` on the LAN.
- Live updates via WebSocket port 81; falls back to HTTP `/data` polling every 2 s.
- JSON fields: `t`, `h`, `a`, `m`, `w` (sensors), `cl` (clock), `ht`, `hu`, `p`, `l`, `f`, `al` (actuator/alarm flags).

---

## Blynk virtual pins

| Pin | Purpose |
|-----|---------|
| V0–V4 | Temperature, humidity, moisture, water, air |
| V5 | Alarm indicator |
| V6 | Fan |
| V7 | Pump enable |
| V8 | Humidifier enable |
| V9 | Incubator light |
| V10 | Incubator brightness |
| V11 | Alarm reset |

Sensor values push every 5 minutes (or on change).

---

## WhatsApp alerts (optional)

1. Register with [CallMeBot](https://www.callmebot.com/blog/free-api-whatsapp-messages/).
2. Set `WHATSAPP_PHONE` and `WHATSAPP_API_KEY` in `secrets.h`.
3. Leave both empty to disable (recommended until configured).

Alerts fire on threshold breaches with a 5-minute cooldown. Clearing alarms does not send a reset message (avoids spam).

---

## Test after flash

Use this section as a bench checklist after recompiling and flashing firmware (and after uploading LittleFS `data/`).

| Step | What to verify | Pass criteria |
|------|----------------|---------------|
| 1 | Serial monitor @ 115200 | Wi-Fi status logged; no crash/reboot loop |
| 2 | Sensor buffer | Log shows PSRAM, heap, or single-slot fallback — not a silent hang |
| 3 | NTP / clock | TFT and web UI show correct local time within a few minutes |
| 4 | Sensors | Temp/humidity, moisture, air PPM, water % change when environment changes |
| 5 | Heater | Below `temperatureLower` → heater on (if enabled); above upper → off |
| 6 | Humidifier | Below `humidityLower` → on (if enabled and water OK); locks when water low |
| 7 | Pump schedule | At `hourPumpMorning` / `hourPumpNight`, pump runs `pumpTime` seconds once per day |
| 8 | Pump safety | Pump locks when water ≤ 20% or soil moisture too high |
| 9 | Fan / light | Fan toggles on yellow short press; light follows day/night hours |
| 10 | Config menu | Red → menu; Down cycles pages; Plus/Minus adjust values; exit saves EEPROM |
| 11 | Incubator mode | Yellow hold 2 s; heater ~27–28 °C; pump/humidifier forced off |
| 12 | Web UI | `http://<ip>/` gauges live; `/data` returns JSON |
| 13 | WebSocket | Gauges update without full page reload (port 81) |
| 14 | Blynk | V0–V4 sensors; V6–V10 controls; V11 clears alarm |
| 15 | Factory reset | Power on with Plus held → defaults restored (optional destructive test) |

**Tip:** Set `#define DEBUG 1` in `GreenHouseV3.ino` for verbose serial output during bring-up, then set back to `0` for production.

---

## Troubleshooting

| Symptom | Check |
|---------|--------|
| Blank TFT after flash | TFT_eSPI `User_Setup.h` must match your display wiring |
| No Wi-Fi | `secrets.h` SSID/password; serial log at 115200 baud |
| Web UI empty gauges | Upload LittleFS `data/`; confirm `/data` returns JSON |
| Pump never runs | `FLAG_PUMP` enabled (Blynk V7 or Down button); water level > 20%; NTP synced |
| PSRAM warning in log | Normal on modules without PSRAM; controller still runs |
| Blynk offline | Wi-Fi connected; auth token matches template |

Enable debug: set `#define DEBUG 1` at top of `GreenHouseV3.ino` and reflash.
