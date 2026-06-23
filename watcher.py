#!/usr/bin/env python3
"""
3D print failure detector.
Polls the ESP32 camera every INTERVAL seconds, asks a vision model
whether the print is failing, and pauses the printer via PrusaLink
after FAIL_THRESH consecutive failures.
"""

import base64
import os
import sys
import time
import requests

# ── Config ────────────────────────────────────────────────────────────────
CAMERA_URL    = os.environ.get("CAMERA_URL",    "http://192.168.1.x/capture")
PRUSALINK_URL = os.environ.get("PRUSALINK_URL", "http://192.168.1.y:8080")
PRUSALINK_KEY = os.environ.get("PRUSALINK_KEY", "")
OMNIROUTE_URL = os.environ.get("OMNIROUTE_URL", "https://omniroute.dev.crrm.io/v1/chat/completions")
OMNIROUTE_KEY = os.environ.get("OMNIROUTE_KEY", "")
MODEL         = os.environ.get("MODEL",         "openrouter/google/gemini-2.5-flash")
INTERVAL      = int(os.environ.get("INTERVAL",  "15"))
FAIL_THRESH   = int(os.environ.get("FAIL_THRESH","2"))

if not PRUSALINK_KEY or not OMNIROUTE_KEY:
    sys.exit("Error: set PRUSALINK_KEY and OMNIROUTE_KEY environment variables before running.")

PROMPT = """\
You are monitoring a Prusa MK3S 3D printer.
Examine the photo and decide if the print is failing.

Signs of FAILURE:
- Spaghetti — tangled strands of filament floating in air or piled on the bed
- The printed object has detached from the bed, tipped over, or collapsed
- Extruder is printing into empty air with no part beneath it
- Massive blobs or dense stringing obscuring the model

Signs of OK:
- Normal structured layers building upward
- Minor stringing, small zits, or slight imperfections — still OK
- Nozzle, frame, bed clips, or wiring visible in shot — OK
- Bed is empty (print finished or not started) — OK

Reply with exactly one word: OK or FAIL.
If the image is too dark, blurry, or the print area is not visible — reply OK."""

# ── Helpers ───────────────────────────────────────────────────────────────
def grab_frame() -> bytes | None:
    try:
        r = requests.get(CAMERA_URL, timeout=8)
        r.raise_for_status()
        return r.content
    except Exception as e:
        print(f"  [cam] {e}")
        return None


def ask_vision(jpeg: bytes) -> str:
    b64 = base64.b64encode(jpeg).decode()
    payload = {
        "model": MODEL,
        "max_tokens": 5,
        "messages": [{
            "role": "user",
            "content": [
                {"type": "text",      "text": PROMPT},
                {"type": "image_url", "image_url": {"url": f"data:image/jpeg;base64,{b64}"}},
            ],
        }],
    }
    try:
        r = requests.post(
            OMNIROUTE_URL,
            headers={"Authorization": f"Bearer {OMNIROUTE_KEY}"},
            json=payload,
            timeout=30,
        )
        r.raise_for_status()
        answer = r.json()["choices"][0]["message"]["content"].strip().upper()
        return answer
    except Exception as e:
        print(f"  [llm] {e}")
        return "OK"  # fail open — don't pause on API error


def printer_state() -> str:
    try:
        r = requests.get(
            f"{PRUSALINK_URL}/api/v1/status",
            headers={"X-Api-Key": PRUSALINK_KEY},
            timeout=5,
        )
        return r.json()["printer"]["state"]
    except Exception:
        return "UNKNOWN"


def pause_printer():
    try:
        r = requests.post(
            f"{PRUSALINK_URL}/api/v1/job",
            headers={"X-Api-Key": PRUSALINK_KEY},
            json={"action": "pause"},
            timeout=5,
        )
        if r.status_code in (200, 204):
            print("  [prusa] *** PAUSED ***")
        else:
            print(f"  [prusa] pause → {r.status_code}: {r.text}")
    except Exception as e:
        print(f"  [prusa] {e}")


# ── Main loop ─────────────────────────────────────────────────────────────
def main():
    print(f"Print watcher started")
    print(f"  Camera:    {CAMERA_URL}")
    print(f"  PrusaLink: {PRUSALINK_URL}")
    print(f"  Model:     {MODEL}")
    print(f"  Interval:  {INTERVAL}s, pause after {FAIL_THRESH} consecutive FAILs")
    print()

    consecutive_fails = 0

    while True:
        state = printer_state()
        if state != "PRINTING":
            if consecutive_fails:
                consecutive_fails = 0
            print(f"  [{time.strftime('%H:%M:%S')}] printer={state} — idle, skipping")
            time.sleep(INTERVAL)
            continue

        frame = grab_frame()
        if frame is None:
            time.sleep(INTERVAL)
            continue

        verdict = ask_vision(frame)
        ts = time.strftime("%H:%M:%S")

        if "FAIL" in verdict:
            consecutive_fails += 1
            print(f"  [{ts}] FAIL  ({consecutive_fails}/{FAIL_THRESH})")
            if consecutive_fails >= FAIL_THRESH:
                print(f"  [{ts}] *** FAILURE CONFIRMED — pausing printer ***")
                pause_printer()
                consecutive_fails = 0
        else:
            print(f"  [{ts}] OK" + ("  (streak reset)" if consecutive_fails else ""))
            consecutive_fails = 0

        time.sleep(INTERVAL)


if __name__ == "__main__":
    main()
