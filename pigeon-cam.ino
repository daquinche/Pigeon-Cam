/*
 * ============================================================================
 *  Balcony Pigeon Camera Trap (ESP32-CAM + PIR)
 * ============================================================================
 *
 *  Motion-triggered camera trap: when the PIR sensor detects the start of a
 *  movement, the ESP32-CAM takes a burst of photos and logs each one to
 *  events.csv on the SD card.
 *
 *  See README.md for hardware, wiring, upload steps, output format and
 *  lessons learned.
 *
 *  Board setting in Arduino IDE: "AI Thinker ESP32-CAM"
 *  PIR OUT -> GPIO 3 (U0RXD). Do NOT use GPIO 13 (conflicts with SD card).
 * ============================================================================
 */

#include "esp_camera.h"     // Camera driver
#include "FS.h"             // File system base
#include "SD_MMC.h"         // SD card in SD_MMC mode (built-in slot)
#include <Preferences.h>    // Small permanent storage for counters
#include <WiFi.h>           // WiFi (only used once, to get the time)
#include "time.h"           // Date and time functions

// ============================================================================
//  USER SETTINGS
// ============================================================================

// --- WiFi: only used at start-up to fetch the current date and time. ---
// Replace with your own network name and password before uploading.
// NEVER commit your real password to a public repository.
#define WIFI_SSID   "YOUR_WIFI_NAME"
#define WIFI_PASS   "YOUR_WIFI_PASSWORD"

// Time zone rule for Germany / Central Europe.
// Handles summer/winter time automatically.
#define TZ_INFO     "CET-1CEST,M3.5.0,M10.5.0/3"

// --- Behaviour ---
#define WARMUP_MS     60000   // PIR warm-up time after power-up (ms).
                              // Use 5000 for quick tests at the desk.
#define BURST_COUNT   5       // Number of photos per motion event.
#define BURST_GAP_MS  700     // Pause between photos in a burst (ms).

// ============================================================================
//  PIN DEFINITIONS
// ============================================================================

// Camera pins for the AI Thinker ESP32-CAM.
// These are fixed by the board design - do not change them.
#define PWDN_GPIO_NUM   32
#define RESET_GPIO_NUM  -1
#define XCLK_GPIO_NUM    0
#define SIOD_GPIO_NUM   26
#define SIOC_GPIO_NUM   27
#define Y9_GPIO_NUM     35
#define Y8_GPIO_NUM     34
#define Y7_GPIO_NUM     39
#define Y6_GPIO_NUM     36
#define Y5_GPIO_NUM     21
#define Y4_GPIO_NUM     19
#define Y3_GPIO_NUM     18
#define Y2_GPIO_NUM      5
#define VSYNC_GPIO_NUM  25
#define HREF_GPIO_NUM   23
#define PCLK_GPIO_NUM   22

// Other pins
#define PIR_PIN       3   // PIR output. GPIO 3 = U0RXD (see "lessons learned").
#define LED_PIN      33   // Small red status LED on the back of the board.
                          // Note: this LED is "active LOW" (LOW = on).
#define FLASH_PIN     4   // Big white flash LED. Kept OFF on purpose:
                          // a flash would disturb the birds.

// ============================================================================
//  GLOBAL VARIABLES
// ============================================================================

Preferences prefs;        // Permanent storage (survives power loss)
int  eventNo   = 0;       // Running number of motion events
int  bootNo    = 0;       // Running number of power-ups
int  lastPir   = LOW;     // PIR state in the previous loop (to detect changes)
bool hasTime   = false;   // True if we got the real time via WiFi

// ============================================================================
//  HELPER FUNCTIONS
// ============================================================================

// Blink the red status LED once for the given number of milliseconds.
void blinkLed(int ms) {
  digitalWrite(LED_PIN, LOW);    // LOW = LED on
  delay(ms);
  digitalWrite(LED_PIN, HIGH);   // HIGH = LED off
}

// Connect to WiFi, fetch the current time from the internet (NTP),
// then switch WiFi off again to save power and memory.
// If anything fails, we simply continue without the real time.
void syncTime() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("Connecting to WiFi");

  // Try for up to 15 seconds.
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    // Ask internet time servers for the current time.
    configTzTime(TZ_INFO, "pool.ntp.org", "time.google.com");
    struct tm t;
    if (getLocalTime(&t, 10000)) {   // wait up to 10 s for an answer
      hasTime = true;
      Serial.printf("Time received: %04d-%02d-%02d %02d:%02d:%02d\n",
        t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
        t.tm_hour, t.tm_min, t.tm_sec);
    } else {
      Serial.println("WARNING: Could not get the time");
    }
  } else {
    Serial.println("WARNING: WiFi not available, continuing without real time");
  }

  // Turn WiFi off. From here on the board keeps time on its own.
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

// Write the current date and time as "YYYY-MM-DD HH:MM:SS" into buf.
// If we never got the real time, write an empty string instead.
void formatTime(char* buf, size_t len) {
  struct tm t;
  if (hasTime && getLocalTime(&t, 0)) {
    strftime(buf, len, "%Y-%m-%d %H:%M:%S", &t);
  } else {
    buf[0] = '\0';
  }
}

// Set up and start the camera.
// Returns true if the camera started successfully.
bool startCamera() {
  camera_config_t c;
  c.ledc_channel = LEDC_CHANNEL_0;
  c.ledc_timer   = LEDC_TIMER_0;
  c.pin_d0 = Y2_GPIO_NUM;  c.pin_d1 = Y3_GPIO_NUM;
  c.pin_d2 = Y4_GPIO_NUM;  c.pin_d3 = Y5_GPIO_NUM;
  c.pin_d4 = Y6_GPIO_NUM;  c.pin_d5 = Y7_GPIO_NUM;
  c.pin_d6 = Y8_GPIO_NUM;  c.pin_d7 = Y9_GPIO_NUM;
  c.pin_xclk     = XCLK_GPIO_NUM;
  c.pin_pclk     = PCLK_GPIO_NUM;
  c.pin_vsync    = VSYNC_GPIO_NUM;
  c.pin_href     = HREF_GPIO_NUM;
  c.pin_sccb_sda = SIOD_GPIO_NUM;
  c.pin_sccb_scl = SIOC_GPIO_NUM;
  c.pin_pwdn     = PWDN_GPIO_NUM;
  c.pin_reset    = RESET_GPIO_NUM;
  c.xclk_freq_hz = 20000000;            // Camera clock: 20 MHz
  c.pixel_format = PIXFORMAT_JPEG;      // Save photos as JPEG
  c.grab_mode    = CAMERA_GRAB_LATEST;  // Always use the newest frame

  // Most ESP32-CAM boards have extra memory (PSRAM).
  // With PSRAM we can use full resolution; without it, a smaller size.
  if (psramFound()) {
    c.frame_size   = FRAMESIZE_UXGA;    // 1600 x 1200 pixels
    c.jpeg_quality = 10;                // 0-63, lower = better quality
    c.fb_count     = 2;                 // Two frame buffers
    c.fb_location  = CAMERA_FB_IN_PSRAM;
  } else {
    c.frame_size   = FRAMESIZE_SVGA;    // 800 x 600 pixels
    c.jpeg_quality = 12;
    c.fb_count     = 1;
    c.fb_location  = CAMERA_FB_IN_DRAM;
  }
  return esp_camera_init(&c) == ESP_OK;
}

// Add one line to events.csv.
// Columns: type, event_no, shot, datetime, t_s, file
//   type     : "boot", "test", "motion" (1st photo of an event) or "burst"
//   event_no : running number of the motion event (0 for boot/test)
//   shot     : position of the photo within the burst (1..BURST_COUNT)
//   datetime : real date and time (empty if WiFi was not available)
//   t_s      : seconds since power-up (always available)
//   file     : name of the photo file on the SD card
void logEvent(const char* type, int event, int shot, const char* file) {
  char timeStr[24];
  formatTime(timeStr, sizeof(timeStr));
  File f = SD_MMC.open("/events.csv", FILE_APPEND);
  if (f) {
    f.printf("%s,%d,%d,%s,%.1f,%s\n",
             type, event, shot, timeStr, millis() / 1000.0, file);
    f.close();
  }
}

// Take one photo and save it to the SD card under the given file name.
// The photo is only logged if it was written completely.
void takePhoto(const char* path, const char* type, int event, int shot) {
  camera_fb_t *fb = esp_camera_fb_get();   // Grab a frame from the camera
  if (!fb) {
    Serial.println("ERROR: Could not take photo");
    return;
  }

  File f = SD_MMC.open(path, FILE_WRITE);
  if (f) {
    size_t written = f.write(fb->buf, fb->len);
    f.close();
    // Check that every byte of the photo was actually saved.
    if (written == fb->len) {
      logEvent(type, event, shot, path);
      Serial.printf("%s  t=%.1f s\n", path, millis() / 1000.0);
    } else {
      Serial.printf("ERROR: Incomplete write (%u / %u bytes)\n",
                    written, fb->len);
    }
  } else {
    Serial.println("ERROR: Could not open file");
  }

  esp_camera_fb_return(fb);   // Give the frame buffer back to the camera
  blinkLed(50);               // Short blink = photo taken
}

// ============================================================================
//  SETUP: runs once at power-up
// ============================================================================

void setup() {
  Serial.begin(115200);

  // Status LED off, flash LED off.
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);
  pinMode(FLASH_PIN, OUTPUT);
  digitalWrite(FLASH_PIN, LOW);

  // --- Step 1: camera (needs the most memory, so it goes first) ---
  if (!startCamera()) {
    Serial.println("ERROR: Camera failed to start");
    // Fast blinking forever = camera error (check the camera ribbon cable).
    while (true) { blinkLed(100); delay(100); }
  }
  Serial.println("Camera ready");

  // --- Step 2: SD card ---
  // The second argument "true" = 1-bit mode. This uses fewer pins and
  // keeps the flash LED (GPIO 4) from flickering during SD writes.
  if (!SD_MMC.begin("/sdcard", true)) {
    Serial.println("ERROR: SD card not found");
    // Slow blinking forever = SD card error (reinsert or reformat the card).
    while (true) { blinkLed(1000); delay(1000); }
  }
  digitalWrite(FLASH_PIN, LOW);   // Make sure the flash stays off
  Serial.println("SD card ready");

  // --- Step 3: get the real time via WiFi (optional) ---
  syncTime();

  // --- PIR sensor input ---
  // INPUT_PULLDOWN keeps the pin LOW if the PIR is not connected,
  // so we don't get false triggers.
  pinMode(PIR_PIN, INPUT_PULLDOWN);

  // --- Load counters from permanent storage ---
  // These survive power loss, so file names never repeat.
  prefs.begin("cam", false);
  eventNo = prefs.getInt("e", 0);
  bootNo  = prefs.getInt("b", 0) + 1;
  prefs.putInt("b", bootNo);

  // --- Create the log file with a header line if it doesn't exist yet ---
  if (!SD_MMC.exists("/events.csv")) {
    File f = SD_MMC.open("/events.csv", FILE_WRITE);
    if (f) { f.println("type,event_no,shot,datetime,t_s,file"); f.close(); }
  }
  logEvent("boot", 0, 0, "");

  // --- Test photo ---
  // Throw away a few frames first so the camera can adjust exposure.
  for (int i = 0; i < 5; i++) {
    camera_fb_t *fb = esp_camera_fb_get();
    if (fb) esp_camera_fb_return(fb);
    delay(200);
  }
  char path[40];
  sprintf(path, "/boot%04d_test.jpg", bootNo);
  takePhoto(path, "test", 0, 0);

  // --- Wait for the PIR to warm up ---
  // Slow blinking during warm-up.
  Serial.println("PIR warming up...");
  unsigned long start = millis();
  while (millis() - start < WARMUP_MS) { blinkLed(100); delay(900); }
  Serial.println("Ready, waiting for motion");

  lastPir = digitalRead(PIR_PIN);
}

// ============================================================================
//  LOOP: runs again and again, forever
// ============================================================================

void loop() {
  int pir = digitalRead(PIR_PIN);   // HIGH = motion, LOW = no motion

  // We only react when the PIR changes from LOW to HIGH,
  // i.e. at the START of a new movement. This avoids taking photos
  // non-stop while the PIR output stays HIGH.
  if (pir == HIGH && lastPir == LOW) {
    eventNo++;
    prefs.putInt("e", eventNo);     // Save the counter permanently
    Serial.printf("--- Event %d ---\n", eventNo);

    // Take a burst of photos.
    // Photo 1 is labelled "motion", the rest "burst", so all photos of
    // one event are grouped together when sorted by file name.
    for (int i = 1; i <= BURST_COUNT; i++) {
      char path[40];
      const char* type = (i == 1) ? "motion" : "burst";
      sprintf(path, "/ev%05d_%d_%s.jpg", eventNo, i, type);
      takePhoto(path, type, eventNo, i);
      if (i < BURST_COUNT) delay(BURST_GAP_MS);
    }
  }

  lastPir = pir;
  delay(50);   // Check the PIR about 20 times per second
}
