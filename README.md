# Oral-B iO Quadrant Display

A small standalone display that shows which part of your mouth to brush, with a 2-minute countdown. It is designed to listen to an Oral-B iO brush over Bluetooth, so no phone, Wi-Fi or server is needed.

## Features
- Four quadrants shown as a ring around the screen
- Large countdown timer in the centre
- Orange warning when pressing too hard
- Beeps when the quadrant changes and when you finish
- Demo mode for testing without a toothbrush

## Status
- Display: working
- Ring layout and beeps: not fully tested
- Bluetooth connection to the iO6: not tested yet

## Hardware
- LCDWiki E32R28T (ESP32, 2.8" 320x240 display)
- Optional: small speaker or piezo on the speaker connector
- Oral-B iO6 toothbrush

## Setup
1. Install the Arduino IDE with ESP32 board support.
2. In the Library Manager, install **NimBLE-Arduino** (by h2zero, version 2.x) and **LovyanGFX** (by lovyan03).
3. Open `oralb_display.ino`.
4. Select the board **ESP32 Dev Module** and click Upload.

## Settings (top of the code)
| Setting | What it does |
|---|---|
| `DEMO_MODE` | `1` = simulated brushing, `0` = real toothbrush |
| `PANEL_ST7789` | `0` = ILI9341 display, `1` = ST7789 display |
| `ROTATION` | Turns the picture (`1` or `3`) |
| `BEEP_ENABLED` | Turns sound on or off |
| `USE_LED` | Shows the quadrant colour on the rear LED |

## Note
This is a hobby project and is not affiliated with Oral-B.
