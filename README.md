# **ESP32_PRO_SYSTEM — XX0PH3B91**

## 📌 Overview

This project implements a **BLE-controlled embedded system** on **ESP32 (ESP-IDF v5.3.x + FreeRTOS)** that supports:

* **BLE-based audio upload**
* **LittleFS file storage**
* **I2S audio playback**
* **Motor control with NVS persistence**
* **Real-time LED VU meter**
* **Physical switch override**

The system is designed to be stable (no WDT resets), non-blocking, and suitable for product-style firmware.

---

## 🔵 Device Identity (Exact from Code)

| Item                                  | Value                          |
| ------------------------------------- | ------------------------------ |
| **BLE Device Name**                   | `ESP32_PRO_SYSTEM`             |
| **GATT Service UUID (16-bit)**        | `0x00FF`                       |
| **GATT Characteristic UUID (16-bit)** | `0xFF01`                       |
| **Properties**                        | Write + Write Without Response |
| **Max BLE payload handled**           | 512 bytes                      |

> ✔ These are **exactly as defined in your `main.c`** (`SERVICE_UUID = 0x00FF`, `CHAR_UUID = 0xFF01`).

---

## 📡 BLE Protocol

### Packet Structure 

Each BLE write must follow **your firmware format**:

```
Byte 0  → COMMAND TYPE
Byte 1-3 → IGNORED BY FIRMWARE
Byte 4+ → DATA PAYLOAD
```

The firmware computes:

```
pkt.type = value[0];
pkt.len  = write_len - 4;
data[]   = value + 4;
```

### Supported Commands

| Type (Byte 0) | Meaning            | Behavior in firmware                    |
| ------------- | ------------------ | --------------------------------------- |
| **0x01**      | Audio upload chunk | Appends raw WAV data to `/fs/audio.raw` |
| **0x03**      | Motor command      | Closes audio file + prepares playback   |
| Data byte `1` | FAST               | Sets duty = **800**                     |
| Data byte `2` | SLOW               | Sets duty = **300**                     |

> ❗ **Important:**
>
> * First audio chunk **must begin with `"RI"`** (WAV header check).
> * All subsequent chunks are written raw.

---

## 💾 Storage (LittleFS + NVS)

### LittleFS (flash filesystem)

* Mount point: **`/fs`**
* Audio file path: **`/fs/audio.raw`**
* Behavior:

  * BLE writes create/overwrite this file
  * On motor command (`0x03`), the file is reopened for playback

### NVS (Non-volatile storage)

* Namespace: **`"motor"`**
* Key: **`"speed"`**
* Stores last motor duty cycle
* Restored automatically at boot

---

## 🔁 Runtime Behavior 

### On **BLE command `0x03`**

* Closes BLE audio write
* Saves motor speed to NVS
* Opens `/fs/audio.raw` for playback
* Motor starts for **1 second** (`MOTOR_TIME_MS = 1000`)

### On **physical switch ON**

* Restarts audio from beginning (`rewind`)
* Starts motor
* Enables LED VU meter

### On **physical switch OFF**

* Stops motor
* Clears LEDs
* Resets I2S buffer
* Disables audio output

---

## 🎚️ Motor Parameters 

| Parameter     | Value          |
| ------------- | -------------- |
| GPIO          | 4              |
| PWM mode      | LEDC low-speed |
| Frequency     | 20 kHz         |
| Resolution    | 10-bit         |
| **FAST duty** | 800            |
| **SLOW duty** | 300            |
| **Auto-stop** | 1 second       |

---

## 🎧 Audio (I2S) — exact configuration

| Item        | Value                                        |
| ----------- | -------------------------------------------- |
| Sample rate | 8000 Hz                                      |
| Format      | 16-bit mono                                  |
| Interface   | I2S standard                                 |
| Pins        | BCLK=11, WS=12, DOUT=10                      |
| Gain        | `AUDIO_GAIN = 6` (software clipping applied) |

---

## 💡 LED VU Meter

* GPIO: **18**
* LEDs: **8 WS2812**
* Green → lower half
* Red → upper half
* Smoothed using attack/decay filters

---

## 🧵 FreeRTOS Task Model (accurate)

| Task       | Priority | Role                     |
| ---------- | -------- | ------------------------ |
| `ble_proc` | 6        | Processes BLE packets    |
| `audio`    | 5        | Reads file + streams I2S |
| `motor`    | 5        | PWM + timeout control    |
| `switch`   | 5        | Physical input handling  |

Communication uses a **FreeRTOS queue (depth 8)**.

---

## 🏗️ Build & Flash

```bash
git clone https://github.com/<your-username>/ESP32-XX0PH3B91.git
cd ESP32-BLE-Audio-Motor
idf.py set-target esp32s3
idf.py build
idf.py flash
idf.py monitor
```

---

## 📂 Recommended Repo Structure

```
ESP32-BLE-Audio-Motor/
│
├── main/
│   ├── main.c
│   └── CMakeLists.txt
│
├── littlefs/
│   └── audio.raw
│
├── partitions.csv
├── CMakeLists.txt
├── idf_component.yml
├── .gitignore
└── README.md   ← (this file)
```

---
---

## 👤 Author

**BOTNINE.INC**

---

---
