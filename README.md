<div align="center">

**English** · [Español](README.es.md)

# BinaryGlove

**Smart Braille wearable keyboard with BLE HID, on-device TinyML (`int8`) word prediction, and offline Spanish speech synthesis on ESP32-S3**

[![MCU](https://img.shields.io/badge/MCU-ESP32--S3%20N16R8-1E3A5F?style=flat-square&logo=espressif&logoColor=white)](#hardware--pinout)
[![TinyML](https://img.shields.io/badge/TinyML-NPLM%20int8%20(403.7%20KB)-0D9488?style=flat-square)](#tinyml-language-model--benchmarks)
[![BLE HID](https://img.shields.io/badge/Connectivity-Bluetooth%20LE%20HID-2563EB?style=flat-square&logo=bluetooth&logoColor=white)](#key-features)
[![Audio](https://img.shields.io/badge/Offline%20TTS-I2S%20MAX98357A%20%2B%20eSpeak%20NG-7C3AED?style=flat-square)](#system-architecture)
[![Inspired by](https://img.shields.io/badge/Based%20on-Gloveraille-475569?style=flat-square&logo=github)](https://github.com/NaitMalekYoussef/Gloveraille)

[Features](#key-features) ·
[Architecture](#system-architecture) ·
[Hardware & Pinout](#hardware--pinout) ·
[TinyML & Benchmarks](#tinyml-language-model--benchmarks) ·
[Installation](#installation--flashing) ·
[Credits](#credits--acknowledgments)

</div>

---

## Overview

**BinaryGlove** is a 100 % standalone assistive-technology wearable built around the **ESP32-S3** that enables Spanish Braille typing on any PC, tablet, or smartphone over **Bluetooth Low Energy (BLE HID)** without requiring host-side software.

Every intelligent capability runs **fully offline on the ESP32-S3**:

- **On-device neural word prediction & autocomplete (`TinyML int8`)** using a 3-word context window over a clean 5,000-word Spanish vocabulary.
- **Persistent on-device personalization (`SPIFFS`)** that learns the user's own vocabulary (including custom bigrams and out-of-vocabulary words).
- **Offline Spanish voice feedback** via an **I2S MAX98357A** amplifier and **eSpeak NG** (announces suggestions, word echo, and full-line rereading).
- **Adaptive 12-channel capacitive touch sensing** (bare thumb touches conductive pads with no finger GND return), engineered to stay stable both over USB and on a floating 18650 Li-ion battery with a DC-DC boost converter.

> **Original project credit:** BinaryGlove is inspired by and built upon the open-source **[Gloveraille](https://github.com/NaitMalekYoussef/Gloveraille)** project by **Youssef Nait Malek** ([`@NaitMalekYoussef`](https://github.com/NaitMalekYoussef)). See [Credits & Acknowledgments](#credits--acknowledgments) for details.

---

## Key Features

| Subsystem | Capabilities |
|---|---|
| **Spanish Braille Input** | Full Spanish alphabet (`a–z`, `ñ`, `áéíóúü`), digits (`0–9`), punctuation, **Caps Lock**, continuous backspace on hold, and smart punctuation (auto-removes trailing space before `.,?!:;`). |
| **Adaptive Capacitive Touch** | 12 independent touch channels with 3-sample median filtering, boot calibration (16 samples), dynamic hysteresis, `25 ms` debounce, slow idle baseline tracking, and PC-free recalibration (`GPIO12 + GPIO14` held for `3 s`). |
| **TinyML Predictor (`int8`)** | Neural Probabilistic Language Model (NPLM, `375,048` parameters) quantized to `int8` (`403.7 KB` in Flash), asymmetric accent tolerance (auto-correcting UTF-8 prefix on accept), anti-loop penalties, and `30.76 ms` mean latency. |
| **On-Device Learning (SPIFFS)** | Persists `/perfil_usuario.bin` (with `"BGLV"` header and 32-bit FNV-1a checksum) storing sparse unigram counts, up to `256` personal bigrams (LRU), and up to `64` out-of-vocabulary (OOV) words (suggested after ≥ 2 uses). |
| **Offline I2S Speech** | Non-blocking Spanish TTS (`voice_es`) via **eSpeak NG** on **MAX98357A**, including a Newlib Latin-1 `wctype` override for natural pronunciation of `áéíóúüñ`, word echo on commit, and phrase rereading. |
| **BLE HID Keyboard** | Pairs directly as **`BinaryGlove`** (*Latin American Spanish* host keyboard layout) via `NimBLE` + `HijelHID_BLEKeyboard`. |

---

## System Architecture

### Hardware & Firmware Architecture

<p align="center">
  <img src="docs/assets/system_architecture.png" alt="BinaryGlove ESP32-S3 System Architecture" width="100%">
</p>

### Functional Block Diagram & Power Path

<p align="center">
  <img src="docs/assets/block_diagram.svg" alt="BinaryGlove System Block Diagram" width="100%">
</p>

---

## Hardware & Pinout

### Bill of Materials (BOM)

- **Microcontroller:** ESP32-S3 DevKit N16R8 (`16 MB` Flash / `8 MB` OPI PSRAM)
- **I2S Audio:** **MAX98357A** Class-D amplifier + `4–8 Ω` (`1 W`) speaker connected differentially between `SPK+` and `SPK−` *(never tie either speaker lead to `GND`)*
- **Autonomous Power:** **18650** Li-ion cell (`3.7 V`) + **TP4056** USB-C charger/protection board + slide ON/OFF switch + **MT3608** DC-DC boost converter regulated to `5 V`
- **Wearable Interface:** Right-hand glove fitted with 12 conductive touch pads (tips, middle phalanges, and bases of index, middle, ring, and pinky fingers; bare thumb)

### Visual Pinout & Amplifier Wiring

<p align="center">
  <img src="docs/assets/glove_pinout.svg" alt="BinaryGlove right-hand pinout and MAX98357A wiring" width="92%">
</p>

> Also available as a standalone browser view in [`docs/glove_pinout.html`](docs/glove_pinout.html).

### Technical Hardware Drawing

<p align="center">
  <img src="docs/assets/glove_technical_drawing.svg" alt="BinaryGlove Technical Hardware Drawing" width="100%">
</p>

### GPIO Pin Mapping

Holding the right hand horizontally (palm facing you, fingers pointing left):

| Function | GPIO | Physical Position |
|---|---:|---|
| Braille dots **1, 2, 3** | `1`, `5`, `9` | Tips: index, middle, ring |
| Braille dots **4, 5, 6** | `2`, `6`, `10` | Middle phalanx: index, middle, ring |
| Confirm letter / Space (no dots active) | `4` | Base of index finger |
| Toggle **Caps Lock** | `2` + `10` → `4` | Mark dots 4 & 6, then confirm |
| Confirm digit / Backspace (hold for repeat) | `7` | Base of middle finger |
| Edit pending pattern / Enter (no dots active) | `11` | Base of ring finger |
| Request or cycle up to 3 word suggestions | `12` | Tip of pinky |
| Accept current suggestion | `13` | Middle of pinky |
| Dismiss suggestion / Mute TTS / Reread line | `14` | Base of pinky |
| Save SPIFFS profile & recalibrate sensors (hold `3 s`) | `12` + `14` | Tip + base of pinky |
| MAX98357A I2S bus (`BCLK`, `LRC/WS`, `DIN`) | `16`, `17`, `18` | Digital audio output |

---

## TinyML Language Model & Benchmarks

The embedded model in [`firmware/BinaryGlove/modelo_es.h`](firmware/BinaryGlove/modelo_es.h) is a **Neural Probabilistic Language Model (NPLM)** trained in PyTorch on **399,541 cleaned Spanish Tatoeba sentences** (`92 %` train / `4 %` validation / `4 %` test split, seed `42`) and row-wise symmetrically quantized to **`int8`**:

```text
Context [w_{t-3}, w_{t-2}, w_{t-1}]
  └─► Shared Embeddings (5,000 × 64, weight tying) ──► Concat (192)
        └─► Linear(192 → 192) → LayerNorm → SiLU
              └─► Linear(192 → 64) → LayerNorm
                    └─► Dynamic int16 h2 × int8 Embeddings + bias ──► Top-3
```

### Symmetric `float32` → `int8` Quantization Impact

<p align="center">
  <img src="docs/assets/tinyml_quantization.png" alt="Impact of Symmetric int8 Quantization on ESP32-S3" width="95%">
</p>

| Metric (prefix-free next-word prediction, 5,000 classes) | `float32` (PC) | `int8` (ESP32-S3) | Delta |
|---|---:|---:|---:|
| Weight footprint in Flash | `1,465.0 KB` | **`403.7 KB`** | **3.63× smaller (−72.4 %)** |
| Perplexity | `77.71` | **`77.73`** | `+0.02` (+0.026 %) |
| Top-1 Accuracy | `18.47 %` | **`18.48 %`** | `+0.01 pp` |
| Top-3 Accuracy | `32.17 %` | **`32.15 %`** | `−0.02 pp` |

### Experimental Validation on Real Hardware (ESP32-S3)

<p align="center">
  <img src="docs/assets/hardware_results.png" alt="Experimental Validation on Real ESP32-S3 Hardware" width="100%">
</p>

In a paired benchmark of 8 Spanish sentences (`260–261` characters) executed directly on the ESP32-S3:
- **Motor effort reduction:** from `1,288` down to **`607` capacitive touches** (**−52.9 %**; `4.95` → `2.33` touches/char).
- **Keystroke Savings Rate (KSR):** **`68.3 %`** of output characters completed by the predictor.
- **Typing speed:** from `3.71 WPM` to **`10.44 WPM`** (**2.80× faster**, −64.3 % typing time).
- **TinyML inference latency:** **`30.76 ms`** mean with prefix (`67.45 ms` session max; `69.48 ms` prefix-free across all 5,000 classes), well below the `150 ms` interactive threshold.

---

## Repository Structure

```text
BinaryGlove/
├── README.md                          # Main documentation (English)
├── README.es.md                       # Spanish documentation
├── CREDITS.md                         # Project credits, dataset licenses & libraries
├── firmware/
│   ├── BinaryGlove/                   # Main Arduino sketch (compile all files together)
│   │   ├── BinaryGlove.ino            # Entry point: BLE HID, adaptive touch, voice, SPIFFS, telemetry
│   │   ├── functions.ino              # Spanish Braille decoder, Caps Lock & smart punctuation
│   │   ├── VERSION_3_VOZ_BG.ino       # Offline I2S TTS (MAX98357A + eSpeak NG)
│   │   ├── Predictor.h                # TinyML inference & user-profile interface
│   │   ├── Predictor.cpp              # int8 inference (dotInt16Int8), accent tolerance & online learning
│   │   └── modelo_es.h                # Quantized weights & 5,000-word Spanish vocabulary (auto-generated)
│   └── Prueba_Hardware/
│       └── Prueba_Hardware.ino        # Hardware diagnostic sketch (pads, shorts, I2S, Flash, PSRAM, SPIFFS)
├── training/
│   ├── generar_modelo.py              # PyTorch pipeline to train, evaluate & export modelo_es.h
│   └── requirements.txt               # Python dependencies
└── docs/
    ├── glove_pinout.html              # Interactive pinout diagram (English)
    ├── pinout_guante.html             # Interactive pinout diagram (Spanish)
    └── assets/                        # Architecture diagrams, drawings & benchmark charts (EN + es/)
```

---

## Installation & Flashing

### 1. Arduino IDE Setup

1. In **Boards Manager**, install **`esp32` by Espressif Systems `3.3.12`**.
2. Select **ESP32S3 Dev Module** (N16R8) with:
   - **Flash Size:** `16MB`
   - **PSRAM:** `OPI PSRAM`
   - **Partition Scheme:** `Huge APP (3MB No OTA/1MB SPIFFS)` *(compiled binary is ~2.18 MiB, ≈ 72.7 % of `app0`)*
   - **USB CDC On Boot:** `Enabled` *(if using native USB for Serial Monitor)*
3. In **Library Manager**, install:
   - **`HijelHID_BLEKeyboard`** `0.6.0`
   - **`NimBLE-Arduino`** `2.5.2`
   - **`BackgroundAudio`** `1.4.4`
   *(SPIFFS is bundled with the ESP32 Arduino core.)*

### 2. Optional Hardware Diagnostics

Before flashing the main firmware, you can upload [`firmware/Prueba_Hardware/Prueba_Hardware.ino`](firmware/Prueba_Hardware/Prueba_Hardware.ino) to verify all 12 touch pads, check for solder bridges between adjacent pins, and test I2S audio, Flash, PSRAM, and SPIFFS.

### 3. Flashing & Bluetooth Pairing

1. Open [`firmware/BinaryGlove/BinaryGlove.ino`](firmware/BinaryGlove/BinaryGlove.ino) in Arduino IDE (keeping all files inside `firmware/BinaryGlove/` together).
2. Compile and upload to your ESP32-S3.
3. Pair the Bluetooth device **`BinaryGlove`** on your host PC, tablet, or smartphone.
4. Set the host keyboard layout to **Spanish (Latin America)** so `ñ` and accented characters map accurately.

> **Boot memory note:** Inside `setup()`, BLE is initialized before I2S/eSpeak NG and SPIFFS to reserve contiguous internal SRAM and prevent heap fragmentation.

---

## Serial Monitor Commands (`115200 baud`)

| Command | Action |
|---|---|
| `t` | Runs an offline voice test («hola»). |
| `s` | Lists up to the top 15 user-learned words stored in SPIFFS. |
| `r` | Resets the personal user profile stored in SPIFFS. |
| `v` | Prints live filtered capacitive touch readings (`value / baseline`) for all 12 pins. |
| `c` | Immediately recalibrates touch baselines. |
| `e` | Toggles spoken word echo when finishing a manually typed word (enabled by default). |
| `m` / `M` | Displays (`m`) or resets (`M`) session metrics (touches, suggestions, TinyML latency & KSR %). |

---

## Retraining the TinyML Model

To retrain the neural model or customize vocabulary/hyperparameters and regenerate [`firmware/BinaryGlove/modelo_es.h`](firmware/BinaryGlove/modelo_es.h):

```bash
pip install -r training/requirements.txt
python training/generar_modelo.py --epocas 8
```

The script automatically downloads the Spanish Tatoeba corpus into `training/` if missing (or accepts `--corpus PATH` for a local TSV), evaluates `float32` vs `int8`, and exports `firmware/BinaryGlove/modelo_es.h`.

---

## Credits & Acknowledgments

- **Original Project:** BinaryGlove builds directly upon the inspiration and open-source Braille Bluetooth glove concept created by **Youssef Nait Malek** ([`@NaitMalekYoussef`](https://github.com/NaitMalekYoussef)) in **[Gloveraille](https://github.com/NaitMalekYoussef/Gloveraille)**. Huge thanks for pioneering open-source wearable Braille assistive technology.
- **Datasets & Open-Source Libraries:** Training uses word frequencies from **[wordfreq](https://github.com/rspeer/wordfreq)** (`CC BY-SA 4.0`) and Spanish sentences from **[Tatoeba](https://tatoeba.org/en/downloads)** (`CC BY 2.0 France`), alongside **NimBLE-Arduino**, **HijelHID_BLEKeyboard**, and **BackgroundAudio / eSpeak NG**. See [`CREDITS.md`](CREDITS.md) for full license attributions.
