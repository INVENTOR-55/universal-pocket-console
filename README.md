# ESP32 Arcade & Nightstand Console

A compact handheld arcade console and nightstand clock housed in a gray enclosure with a top red toggle switch, built on an ESP32 microcontroller. It combines retro single-player games, local Wi-Fi multiplayer, nine utilities, a sunrise nightstand mode, and wireless OTA diagnostics.

📖 **User Manual (Czech):** [czech_manual_universal-pocket-console.pdf](czech_manual_universal-pocket-console.pdf)

<img src="images/00.jpg" alt="Console running the menu with the rainbow LED strip" width="280" />

## Gallery

| Preview | Description |
| :--- | :--- |
| <img src="images/00.jpg" alt="Console running" width="160" /> | **00.jpg** – Front view with the menu on the OLED display, lit NeoPixel strip, and control buttons. |
| <img src="images/01.jpg" alt="Front panel unpowered" width="160" /> | **01.jpg** – Front panel showing the OLED display, LED bar, and four pushbuttons at rest. |
| <img src="images/02.jpg" alt="Rear view of the enclosure" width="160" /> | **02.jpg** – Rear housing with four corner screws and the red toggle switch on top. |
| <img src="images/03.jpg" alt="Side profile with USB-C module" width="160" /> | **03.jpg** – Side view showing the USB-C charging module mounted on the side of the box. |

## Hardware & Pinout

| Component | Pin / Bus | Notes from Code & Build |
| :--- | :--- | :--- |
| **Microcontroller** | ESP32 | Built in Arduino IDE with `Preferences`, `WiFi`, and `ArduinoOTA` |
| **OLED Display** | I2C (`SDA = GPIO 8`, `SCL = GPIO 9`, addr `0x3C`) | `128x64` display via `Adafruit_SSD1306` |
| **RTC Module** | I2C (`SDA = GPIO 8`, `SCL = GPIO 9`, addr `0x68`) | DS3231 / DS1307 support with automatic CET/CEST DST rules |
| **LED Strip** | `GPIO 11` | `8` pixels (`NEO_GRB + NEO_KHZ800`), logical order reversed via `setPx()` |
| **Buzzer** | `GPIO 21` | Sound effects, game jingles, melodies, and alarm tones |
| **Buttons (4x)** | `GPIO 4` (left), `GPIO 5` (right), `GPIO 6` (down), `GPIO 7` (up) | Active-low (`INPUT_PULLUP`) |
| **Power / USB-C** | Side module + toggle switch | External USB-C module on the side and top toggle switch |

## Features & Modes

### 1. Single-Player Games (8 Games)
Each game includes a custom jingle and saves **TOP 3** high scores to `Preferences` (`arcade_6g`):
* **1. TETRIS** – Piece rotation, soft drop, line clearing, and score progression.
* **2. PACMAN** – Maze dots, level clear bonus, and ghost movement.
* **3. DINOSAUR** – Jumping, ducking, and increasing obstacle speed.
* **4. INVADERS** – Classic alien rows, player shots, and muzzle flash LED feedback.
* **5. BREAKOUT** – Paddle bounce angle control, multi-row bricks, and 3 lives.
* **6. HAD** – Snake with screen wrapping, speed scaling, and LED progress.
* **7. MARIO** – Side-scrolling platformer with pipes, enemies, pits, and coins.
* **8. AUTA** – Four-lane highway driving with braking, turbo boost, and traffic.

### 2. Local Multiplayer (D-Pad vs. Mobile)
The console spins up a `ESP32-ARCADE` Wi-Fi access point with DNS captive redirect and a browser controller served at `192.168.4.1` (up, down, left, right, and fire):
* **1. PONG 2P** – Console D-pad against a phone controller, first to 5 points.
* **2. TRON DUEL** – Light-cycle trails where hitting walls, trails, or the opponent ends the round.
* **3. TANKY 1v1** – Head-to-head tank battle around a center barrier with 3 HP each.

### 3. Utilities (9 Tools)
* **1. HODINY** – Four clock faces (`DIGITAL`, `ANALOG`, `BINARNI`, `VELKE+LED`), NTP/RTC time sync, manual hour/minute adjustment, and automatic CET/CEST daylight saving (`CET-1CEST,M3.5.0,M10.5.0/3`).
* **2. BUDIK** – Persistent alarm time and enable state in `Preferences` with audio and LED alerts.
* **3. STOPKY** – Start/stop, reset, and up to 3 lap times (`L1`–`L3`).
* **4. CASOVAC** – Countdown timer (`1`–`99` minutes) with a progress bar on the LED strip.
* **5. KOSTKA/MINCE** – Animated six-sided die (`D6`) and coin flip (`PANNA` / `OREL`).
* **6. KALKULACKA** – Basic arithmetic (`+`, `-`, `*`, `/`, decimals, multiplication/division precedence, `=`, `C`).
* **7. LED EFEKTY** – 24 lighting effects (`DUHA`, `KITT`, `POLICIE`, `OHEN`, `DECH`, `JISKRY`, `CHASE`, `WIPE`, `PLAZMA`, `KOMETA`, `STROBO`, `VLNA`, `KYVADLO`, `MAJAK`, `METEOR`, `BLESK`, `PULZ`, `SCAN`, `SKOK`, `SPIRALA`, `DUHA CH`, `OHNOST`, `SONAR`, `SYNTH`) across 6 speed steps (`0.25x` to `3.0x`).
* **8. MELODIE** – Player for 20 built-in tunes with OLED animations and frequency-mapped LEDs.
* **9. NOCNI STOLEK** – Large clock digits, 4 independent alarms (`B1`–`B4`), a 10-minute gradual sunrise ramp before an alarm, and a warm nightstand lamp with hold-to-dim brightness saved to `Preferences`.

### 4. Diagnostics & OTA
* Hold **UP (`^`)** during boot (after `DRZ ^ PRO DIAG...` appears) for roughly `0.7 s` to enter diagnostic mode.
* Shows Wi-Fi status and local IP, live states of all 4 buttons, per-game TOP 3 score clearing, and `ArduinoOTA` for over-the-air firmware updates.

## Controls
* **Menus**: `^` / `v` to navigate, `>` to open/start, `<` in the main menu to toggle sound.
* **Exit a game or utility**: Hold `LEFT` + `RIGHT` together for about `1 s` to return to the previous menu.

## Suggested Repository Layout

```text
.
├── images/
│   ├── 00.jpg
│   ├── 01.jpg
│   ├── 02.jpg
│   └── 03.jpg
├── czech_manual_universal-pocket-console.pdf
├── firmware.ino
└── README.md
