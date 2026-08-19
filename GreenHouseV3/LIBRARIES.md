# GreenHouse V3 — Arduino libraries

Dependencies for `GreenHouseV3.ino` (install via Library Manager or git):

| Library | Purpose |
|---------|---------|
| ESPAsyncWebServer | HTTP dashboard |
| AsyncTCP (ESP32) | Async TCP transport |
| ArduinoJson 6.x or 7.x | JSON for `/data` and WebSocket payloads |
| WebSockets (Links2004) | `WebSocketsServer` on port 81 |
| TFT_eSPI | On-device TFT (configure `User_Setup.h` for your panel) |
| DFRobot_SHT20 | Temperature / humidity |
| VL6180X (Pololu or compatible) | Water level / ToF |
| Blynk | Optional cloud dashboard |
| NTPClient | Clock |
| UrlEncode | CallMeBot query encoding |
| elapsedMillis | Non-blocking timers |

**Board:** ESP32 Dev Module (or pin-compatible module with enough GPIO).

**Partition:** Sketch + LittleFS (`data/`). PSRAM is optional; firmware allocates a sensor ring buffer in PSRAM when present, otherwise heap or a single-slot fallback.

**Secrets:** Copy `secrets.example.h` → `secrets.h` (gitignored). Never commit real tokens.

Confirm exact library versions against your working Arduino install before CI or reproducible builds.
