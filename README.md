# print-watcher

3D print failure detector using an ESP32-S3 camera module, a vision LLM, and PrusaLink.

The ESP32 streams live camera footage to its 3.5" display and serves JPEG snapshots over HTTP. A Python watcher polls the snapshot endpoint, asks a vision model whether the print is failing, and pauses the printer via the PrusaLink API after N consecutive failures.

## Hardware

| Part | Details |
|------|---------|
| MCU | Freenove ESP32-S3-WROOM-N16R8 (16 MB flash, 8 MB OPI PSRAM) |
| Camera | OV2640 (onboard, 480×320 JPEG) |
| Display | ILI9488 3.5" SPI TFT 480×320 |
| Printer | Prusa MK3S with PrusaLink |

## Display wiring

| Display pin | ESP32 GPIO |
|-------------|-----------|
| VCC | 3.3V |
| GND | GND |
| CLK / SCK | 45 |
| MOSI / SDA | 1 |
| CS | 21 |
| DC / RS | 47 |
| RST | 14 |
| BL / LED | 38 |

## Firmware setup

```bash
cp include/secrets.h.example include/secrets.h
# edit secrets.h with your WiFi credentials
pio run --target upload
```

## Watcher setup

```bash
pip install requests

export CAMERA_URL="http://<esp32-ip>/capture"
export PRUSALINK_URL="http://<prusa-ip>:8080"
export PRUSALINK_KEY="your-prusalink-api-key"
export OMNIROUTE_URL="https://your-omniroute-endpoint/v1/chat/completions"
export OMNIROUTE_KEY="your-api-key"

python watcher.py
```

### Optional env vars

| Variable | Default | Description |
|----------|---------|-------------|
| `MODEL` | `openrouter/google/gemini-2.5-flash` | Vision model |
| `INTERVAL` | `15` | Seconds between checks |
| `FAIL_THRESH` | `2` | Consecutive FAILs before pausing |

## HTTP endpoints

| Endpoint | Description |
|----------|-------------|
| `/` | Browser preview with embedded stream |
| `/capture` | Single JPEG snapshot |
| `/stream` | MJPEG stream (~12 fps) |

## How it works

1. ESP32 captures a JPEG frame from the OV2640
2. Watcher POSTs it base64-encoded to the vision model with a structured prompt
3. Model replies `OK` or `FAIL`
4. After `FAIL_THRESH` consecutive `FAIL` responses, watcher sends `POST /api/v1/job {"action":"pause"}` to PrusaLink
5. Watcher only checks while printer state is `PRINTING`; errors fail open (no pause)
