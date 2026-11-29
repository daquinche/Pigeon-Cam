# Balcony Pigeon Camera (ESP32-CAM + PIR)

A low-cost, motion-triggered camera trap for recording visits of urban feral pigeons (*Columba livia*) to a balcony. Built as a pilot for testing automated, unattended behavioural data collection in free-living birds.

## What it does

1. On power-up, it starts the camera, mounts the microSD card and, if possible, briefly connects to WiFi to fetch the real date and time. WiFi is switched off again immediately afterwards.
2. It takes one **test photo** so the framing can be checked every day.
3. It waits for the PIR motion sensor to warm up.
4. Every time the PIR detects the **start of a new movement**, it takes a short **burst of photos** (default: 5 photos, 0.7 s apart).
5. Every photo and every power-up is written to a CSV log file on the SD card (`events.csv`), ready for analysis in R or Python.

No flash is used, so the birds are not disturbed.

<img width="1200" height="1600" alt="image" src="https://github.com/user-attachments/assets/d6fe238e-ced3-4f67-ae73-03ceb7c3e29d" />
The device in use on the balcony, with a pigeon on the ledge in front of it.


## Hardware

| Part | Notes |
|---|---|
| ESP32-CAM (AI Thinker) with OV2640 camera | Main board: camera, SD card slot, WiFi |
| HC-SR501 PIR motion sensor | Detects moving warm bodies |
| microSD card | 32 GB or smaller, formatted as FAT/FAT32 |
| 5 V power source | USB power bank or USB charger |
| Breadboard and jumper wires | |
| USB-to-serial adapter | Only needed for uploading code. In this build, an ESP32 DevKit with its own chip held in reset (EN → GND) is used as the adapter |
| Clear IP65 enclosure| For outdoor use |

## Wiring

### While running

| From | To |
|---|---|
| 5 V supply (+) | Breadboard + rail |
| 5 V supply (−) | Breadboard − rail |
| ESP32-CAM **5V** | + rail |
| ESP32-CAM **GND** (left side, next to 5V) | − rail |
| PIR **VCC** | + rail |
| PIR **GND** | − rail |
| PIR **OUT** | ESP32-CAM **GPIO 3** (labelled U0RXD) |

### While uploading code

| From | To |
|---|---|
| Adapter **TX** | ESP32-CAM **GPIO 3** (U0RXD). Unplug PIR OUT first |
| Adapter **RX** | ESP32-CAM **GPIO 1** (U0TXD) |
| ESP32-CAM **GPIO 0** | GND (puts the board in upload mode) |

Then press the **RST** button on the ESP32-CAM and click **Upload** in the Arduino IDE. If it hangs on `Connecting....`, unplug and replug the USB cable and try again.

After uploading: remove the GPIO 0 wire and the adapter TX wire, plug PIR OUT back into GPIO 3, and press **RST**.

## Software setup

1. Install the [Arduino IDE](https://www.arduino.cc/en/software).
2. In **Boards Manager**, install **esp32 by Espressif Systems**.
3. Select the board **AI Thinker ESP32-CAM**.
4. Open `pigeon_cam.ino` and enter your WiFi name and password at the top (`WIFI_SSID`, `WIFI_PASS`).
5. Upload as described above.

All libraries used are included with the ESP32 board package.

### Settings

At the top of `pigeon_cam.ino`:

| Setting | Default | Meaning |
|---|---|---|
| `WARMUP_MS` | 60000 | PIR warm-up after power-up (ms). Use 5000 for quick desk tests |
| `BURST_COUNT` | 5 | Photos per motion event |
| `BURST_GAP_MS` | 700 | Pause between photos in a burst (ms) |

## Output

### Files on the SD card

```
events.csv                log of all events
boot0001_test.jpg         one test photo per power-up
ev00001_1_motion.jpg      first photo of motion event 1
ev00001_2_burst.jpg       2nd photo of the same event
...
ev00001_5_burst.jpg       last photo of the burst
```

Sorting by file name groups all photos of one event together. Counters are stored permanently on the board, so file names never repeat, even after power loss.

### `events.csv` columns

| Column | Meaning |
|---|---|
| `type` | `boot`, `test`, `motion` (1st photo of an event) or `burst` |
| `event_no` | Running number of the motion event (0 for boot/test) |
| `shot` | Position of the photo within the burst (1 to `BURST_COUNT`) |
| `datetime` | Real date and time. Empty if WiFi was not available |
| `t_s` | Seconds since power-up. Always available |
| `file` | Name of the photo file |

Example:

```
type,event_no,shot,datetime,t_s,file
boot,0,0,2026-11-18 08:15:02,3.1,
test,0,0,2026-11-18 08:15:04,4.9,/boot0005_test.jpg
motion,12,1,2026-11-18 09:42:17,5523.4,/ev00012_1_motion.jpg
burst,12,2,2026-11-18 09:42:18,5524.2,/ev00012_2_burst.jpg
```

If `datetime` is empty, real times can be reconstructed from `t_s` and a manual note of when the device was switched on.

## Status LED (red, back of the board)

| Pattern | Meaning |
|---|---|
| Slow blink, once per second | PIR warming up |
| Very short blink | Photo taken |
| Fast blinking, non-stop | Camera error: check the camera ribbon cable |
| Long blinks, non-stop | SD card error: reinsert or reformat the card |

## Lessons learned

- **Don't connect the PIR to GPIO 13.** On the ESP32-CAM, GPIO 13 is also wired to the SD card. When the PIR pulls it LOW, the SD card fails to start or writes fail. GPIO 3 avoids this.
- **Check your GND pins.** On some ESP32-CAM boards, one of the GND pins on the right-hand side is not actually connected. Use the GND pin next to 5V on the left.
- **Start-up order matters: camera first, then SD card, then WiFi.** WiFi fragments the internal memory. If it runs first, the camera or the SD card can fail with `malloc failed` or `0x101` errors.
- **WiFi needs a solid power supply.** WiFi draws short current peaks. With a weak power path (long jumpers, breadboard), the connection may fail. The code then continues without the real time.
- **The HC-SR501 needs ~30–60 s to warm up** after power-up and may trigger randomly during this time.
- **The PIR detects movement, not presence.** A bird sitting still will not trigger it.
- **Some USB cables are charge-only** and cannot be used for uploading code.
