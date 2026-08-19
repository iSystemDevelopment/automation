# GreenHouse V3

ESP32 greenhouse / grow-room controller with on-device TFT UI, LittleFS web dashboard (WebSockets), EEPROM settings, and optional **Blynk** remote view.

| Field | Value |
|-------|--------|
| Version | 3.0.1 |
| License | MIT |
| MCU | ESP32 (Arduino) |
| Author | Arkadiusz Buczek · DIODAC ELECTRONICS / iSystem |

---

## Features

- Temperature / humidity (SHT20), soil moisture, air quality (MQ135), water level (VL6180X)
- Actuators: pump, heater, humidifier, fan (PWM), grow light
- TFT menu + LED/gauge web UI under `data/`
- NTP time, optional CallMeBot WhatsApp alerts
- Blynk virtual pins for remote gauges (optional)
- **Controller** and **Incubator** operating modes (persisted in EEPROM)

---

## Setup

1. Install Arduino ESP32 core + libraries listed in [LIBRARIES.md](LIBRARIES.md).
2. Copy credentials template:

```text
secrets.example.h  →  secrets.h
```

3. Fill `BLYNK_*`, `WIFI_SSID`, `WIFI_PASSWORD` in `secrets.h`. Optionally set `WHATSAPP_PHONE` and `WHATSAPP_API_KEY` for alerts.
4. Flash `GreenHouseV3.ino` and upload LittleFS `data/` (index.html, script.js, style.css) with the ESP32 Sketch Data Upload tool or PlatformIO `littlefs`.

See [OPERATION.md](OPERATION.md) for buttons, modes, pump schedule, and troubleshooting.

---

## Test after flash

Run this checklist after every firmware or LittleFS reflash (before leaving the bench):

1. **Serial (115200 baud)** — boot log shows Wi-Fi connected (or timeout + retry), sensor buffer allocated, LittleFS mounted.
2. **TFT main view** — clock, temperature, humidity, water/moisture/air readings update every few seconds.
3. **Actuators (Controller mode)** — pump enable via Down button or Blynk V7; heater/humidifier respond to thresholds when enabled.
4. **Pump schedule** — at configured morning/night hour, pump runs for `pumpTime` seconds (needs NTP sync).
5. **Incubator mode** — hold yellow (Plus) 2 s; heater holds ~27–28 °C; pump/humidifier stay off.
6. **Web dashboard** — open `http://<device-ip>/`; gauges update ~1/s; actuator indicators match hardware.
7. **Blynk (optional)** — virtual pins V0–V4 reflect live sensors; alarm V5 clears with V11.
8. **WhatsApp (optional)** — only if `WHATSAPP_*` set in `secrets.h`; otherwise confirm no outbound HTTP errors in log.

If anything fails, see [OPERATION.md — Troubleshooting](OPERATION.md#troubleshooting).

---

## Dashboard files

```
data/
  index.html   Local web UI
  script.js    Gauge / WebSocket client
  style.css    Theme
```

Serve from LittleFS root (`/`, `/script.js`, `/style.css`). WebSocket listens on port **81**; HTTP on port **80**.

---

## v3.0.1 changes

- PSRAM optional: falls back to heap or single-slot buffer instead of aborting `setup()`
- Pump schedule uses per-day bucket + duration timer (no longer misses exact second ticks)
- Incubator heater turns off on high **temperature** (not humidity)
- Alarm logic no longer spams WhatsApp when conditions are stable
- WebSocket broadcasts throttled to 1 Hz; `script.js` uses `wss://` when page is HTTPS
- Mode (Controller/Incubator) restored from EEPROM on boot

---

## License & headers

MIT — see repository [LICENSE](../LICENSE). Source files carry MIT copyright headers.

---

## Contact

diodac.electronics@gmail.com · https://isystem.app
