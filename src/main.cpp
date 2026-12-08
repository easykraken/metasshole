// Copyright 2026 Mechaneyes
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include <Arduino.h>
#include <freertos/queue.h>
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SH110X.h>
#include <Adafruit_DRV2605.h>
#include <esp_sleep.h>

// --- CONFIGURATION ---
const char *META_MAC_PREFIXES[] = {
    "2C:26:17",
    "48:05:60",
    "50:99:03",
    "78:C4:FA",
    "80:F3:EF",
    "84:57:F7",
    "88:25:08",
    "94:F9:29",
    "B4:17:A8",
    "C0:DD:8A",
    "CC:A1:74",
    "D0:B3:C2",
    "D4:D6:59",
    "F4:4E:35",
};
const uint16_t META_COMPANY_IDS[] = {
    0x01AB, // Meta Platforms, Inc.
    0x058E, // Meta Platforms Technologies, LLC
    0x0D53, // Luxottica Group S.p.A
};
const uint16_t META_SERVICE_UUID = 0xFD5F;
const char *META_NAME_HINTS[] = {
    "ray-ban",
    "rayban",
    "meta glasses",
    "luxottica",
    "Qqqq",
};

// --- SETTINGS ---
bool discoveryMode = true; // Print every device seen to Serial
int scanTime = 1;          // BLE scan duration in seconds
bool scanningEnabled = true;
BLEScan *pBLEScan;
volatile bool scanInProgress = false; // True while an async BLE scan is running
volatile bool scanFinished = false;   // Set by the scan-complete callback

// --- OLED SETUP ---
Adafruit_SH1107 display = Adafruit_SH1107(64, 128, &Wire);
bool displayEnabled = false;

// --- HAPTIC SETUP ---
Adafruit_DRV2605 drv;

// Haptic test profiles — change this one number to compare feel
// 0 = original: single Buzz 1 (effect 47), 1500ms cooldown
// 1 = stronger single buzz: Buzz 4 (effect 50), 1500ms cooldown
// 2 = triple burst of effect 50, 1500ms cooldown
// 3 = triple burst of effect 50, cooldown shortens as target gets closer
// 4 = RTP mode: fixed intensity, simple on/off intervals while target is present
#define HAPTIC_PROFILE 4

const uint8_t HAPTIC_EFFECT_STRONG = 50; // Buzz 4 - 100% (stronger than 47)
const uint8_t HAPTIC_BURST_PULSES = 3;
const unsigned long HAPTIC_COOLDOWN_MS = 1500;      // off-time between buzzes (ms)
const unsigned long HAPTIC_COOLDOWN_CLOSE_MS = 400; // used by profile 3 when RSSI is strong

// RTP-mode tuning (Profile 4) — simple interval buzzer
// Useful RTP range is roughly 0x00-0x7F. Adafruit's example uses 0x40 as "strong".
// intensity = 0x00;  // off
// intensity = 0x20;  // gentle
// intensity = 0x30;  // moderate
// intensity = 0x40;  // strong (Adafruit example "strong pulse")
// intensity = 0x50;  // very strong
// intensity = 0x60;  // likely max useful
// 0x70 maybe outside practical max?
const uint8_t HAPTIC_RTP_INTENSITY = 0x70;
const unsigned long HAPTIC_RTP_PULSE_MS = 250; // on-time per buzz (ms)

unsigned long lastHapticTime = 0;
unsigned long hapticPulseStartedAt = 0;
bool hapticPulseActive = false;
bool hapticReady = false;

// --- GLOBAL STATE TRACKING ---
struct TargetDetection
{
  char mac[18];
  char name[32];
  int rssi;
};
QueueHandle_t targetDetectionQueue = nullptr;

String currentTargetMac = "";
String currentTargetName = "";
int currentTargetRssi = -127;
bool targetDetectedInThisScan = false; // Reset when a new scan starts
bool targetActive = false;

// Variables to track what was LAST drawn to prevent flicker
String lastDrawnMac = "";
int lastDrawnRssi = -127;

// --- HUZZAH32 WIRING NOTE ---
// This scanner-only build is meant to run on an Adafruit HUZZAH32 with just
// an I2C SH1107 OLED and a DRV2605L haptic driver. No nRF24 modules are required.
//
// OLED SH1107 I2C: SDA = GPIO23, SCL = GPIO22
// DRV2605L Haptic  I2C: SDA = GPIO23, SCL = GPIO22 (shared with OLED)
//
// The original HUZZAH32 has no onboard pushbuttons. The OLED FeatherWing
// provides Button A on GPIO15 for display on/off, Button B on GPIO32 for
// scanning pause/resume, and Button C on GPIO14 for deep sleep/wake.
//
// --- BUTTON CONFIG ---
#define BUTTON_A 15
#define BUTTON_B 32
#define BUTTON_C 14
const int BUTTON_A_PIN = BUTTON_A;
const int BUTTON_B_PIN = BUTTON_B;
const int BUTTON_C_PIN = BUTTON_C;

// --- BUTTON STATE ---
bool buttonAPressed = false;
bool buttonBPressed = false;
bool buttonCPressed = false;
unsigned long lastDebounceTimeA = 0;
unsigned long lastDebounceTimeB = 0;
unsigned long lastDebounceTimeC = 0;
const long debounceDelay = 50;

// --- OLED FUNCTION ---
void updateOLEDTarget(String name, String mac, int rssi, bool fullRefresh)
{
  if (!displayEnabled)
    return;

  // 1. Handle the "Full Refresh" (When a new device is found or we just started)
  if (fullRefresh)
  {
    display.clearDisplay();
    display.setTextColor(SH110X_WHITE);

    // Header
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.println("!!TARGET IDENTIFIED!!");

    // Target Name and MAC
    display.setCursor(0, 13);
    display.setTextSize(2);
    display.println(name);
    display.setTextSize(1);
    display.setCursor(0, 33);
    display.println(mac);

    // Draw the "Empty" Bar Outline (The background of the meter)
    display.drawRect(0, 55, 85, 8, SH110X_WHITE);

    // Add the RSSI label so it's visible immediately on first detection
    display.setCursor(0, 45);
    display.print("RSSI: ");
  }
  // 2. Handle the "Partial Update" (The "Rotating" RSSI effect)
  else
  {
    // We use WHITE text with a BLACK background to "erase" the old numbers
    // without clearing the whole screen.
    display.setTextColor(SH110X_WHITE, SH110X_BLACK);

    // Clear the bar area by drawing a black rectangle over it
    display.fillRect(0, 55, 85, 8, SH110X_BLACK);

    // Clear the RSSI text area
    display.setCursor(0, 45);
    display.print("RSSI: ");
  }

  // --- DRAW THE DYNAMIC SIGNAL BAR ---
  // Map RSSI from -100 (weak) to -30 (strong) to a bar width of 0 to 85 pixels
  int barWidth = map(rssi, -100, -30, 0, 85);
  barWidth = constrain(barWidth, 0, 85); // Ensure it stays within bounds

  // Draw the filled part of the bar
  display.fillRect(0, 55, barWidth, 8, SH110X_WHITE);

  // Redraw the outline to keep it looking sharp
  display.drawRect(0, 55, 85, 8, SH110X_WHITE);

  // --- DRAW THE RSSI NUMBER ---
  // Positioned at x=90 to sit to the right of the 85-pixel bar
  display.setCursor(90, 55);
  display.print(rssi);
  display.print("dBm  "); // Extra spaces at the end "clean up" old digits

  display.display();
}

void updateHapticPulse()
{
#if HAPTIC_PROFILE == 4
  if (hapticPulseActive && millis() - hapticPulseStartedAt >= HAPTIC_RTP_PULSE_MS)
  {
    drv.setRealtimeValue(0);
    hapticPulseActive = false;
  }
#endif
}

void triggerHaptic()
{
  if (!hapticReady)
    return;

  unsigned long cooldown = HAPTIC_COOLDOWN_MS;
#if HAPTIC_PROFILE == 3
  // Closer target = shorter cooldown. Map RSSI -90..-30 to 1500..400ms.
  cooldown = map(currentTargetRssi, -90, -30, HAPTIC_COOLDOWN_MS, HAPTIC_COOLDOWN_CLOSE_MS);
  cooldown = constrain(cooldown, HAPTIC_COOLDOWN_CLOSE_MS, HAPTIC_COOLDOWN_MS);
#endif

  unsigned long now = millis();
  if (now - lastHapticTime >= cooldown)
  {
    lastHapticTime = now;

#if HAPTIC_PROFILE == 0
    drv.setWaveform(0, 47);
    drv.setWaveform(1, 0);
    Serial.println("[HAPTIC] Profile 0 - single Buzz 1 (47)");
    drv.go();
#elif HAPTIC_PROFILE == 1
    drv.setWaveform(0, HAPTIC_EFFECT_STRONG);
    drv.setWaveform(1, 0);
    Serial.println("[HAPTIC] Profile 1 - single Buzz 4 (50)");
    drv.go();
#elif HAPTIC_PROFILE == 2
    drv.setWaveform(0, HAPTIC_EFFECT_STRONG);
    drv.setWaveform(1, HAPTIC_EFFECT_STRONG);
    drv.setWaveform(2, HAPTIC_EFFECT_STRONG);
    drv.setWaveform(3, 0);
    Serial.println("[HAPTIC] Profile 2 - triple burst (50)");
    drv.go();
#elif HAPTIC_PROFILE == 3
    drv.setWaveform(0, HAPTIC_EFFECT_STRONG);
    drv.setWaveform(1, HAPTIC_EFFECT_STRONG);
    drv.setWaveform(2, HAPTIC_EFFECT_STRONG);
    drv.setWaveform(3, 0);
    Serial.printf("[HAPTIC] Profile 3 - triple burst, RSSI %d, cooldown %lums\n",
                  currentTargetRssi, cooldown);
    drv.go();
#elif HAPTIC_PROFILE == 4
    // RTP mode: fixed intensity, simple on/off intervals.
    // Tweak HAPTIC_RTP_INTENSITY up top: try 0x20, 0x30, 0x40, 0x50, 0x60.
    drv.setRealtimeValue(HAPTIC_RTP_INTENSITY);
    hapticPulseStartedAt = now;
    hapticPulseActive = true;
    Serial.printf("[HAPTIC] Profile 4 - RTP intensity 0x%02X (%d), on %lums, off %lums\n",
                  HAPTIC_RTP_INTENSITY, HAPTIC_RTP_INTENSITY,
                  HAPTIC_RTP_PULSE_MS, cooldown);
#else
    drv.setWaveform(0, 47);
    drv.setWaveform(1, 0);
    Serial.println("[HAPTIC] Unknown profile - default Buzz 1 (47)");
    drv.go();
#endif
  }
}

void showScanning(bool active)
{
  if (!displayEnabled)
    return;

  // The loop now runs fast (non-blocking scan), so avoid redrawing this
  // static screen every iteration: only redraw when the state changes or
  // at most a few times per second.
  static int lastActive = -1;
  static unsigned long lastDraw = 0;
  unsigned long currentTime = millis();
  if (active == lastActive && currentTime - lastDraw < 300)
  {
    return;
  }
  lastActive = active;
  lastDraw = currentTime;

  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SH110X_WHITE);
  display.setCursor(0, 0);

  const char *statusText = active ? "HUNTING" : "PAUSED";

  // display.print("STATUS: ");
  // display.println(statusText);

  // display.println("----------------");
  display.setCursor(0, 8);
  if (active)
  {
    display.println("Be vewy, vewy quiet.");
    display.println("");
    display.println("I'm hunting");
    display.println("");
    display.println("Metassholes");
  }
  else
  {
    display.println("Waiting for Input...");
  }

  display.display();
}

// ————————————————————————————————————o————————————————————————————————o Meta signatures -->
// ————————————————————————————————————o Match Meta BLE advertisement data —>
class MyAdvertisedDeviceCallbacks : public BLEAdvertisedDeviceCallbacks
{
  void onResult(BLEAdvertisedDevice advertisedDevice)
  {
    String foundMAC = String(advertisedDevice.getAddress().toString().c_str());
    String foundName = String(advertisedDevice.getName().c_str());
    int rssi = advertisedDevice.getRSSI();

    foundMAC.toUpperCase();

    // --- 1. MAC PREFIX CHECK ---
    bool matchesMacPrefix = false;
    for (const char *prefix : META_MAC_PREFIXES)
    {
      if (foundMAC.startsWith(prefix))
      {
        matchesMacPrefix = true;
        break;
      }
    }

    // --- 2. COMPANY ID CHECK ---
    bool matchesCompanyId = false;
    if (advertisedDevice.haveManufacturerData())
    {
      std::string manufacturerData = advertisedDevice.getManufacturerData();
      if (manufacturerData.length() >= 2)
      {
        const uint8_t *data = reinterpret_cast<const uint8_t *>(manufacturerData.data());
        uint16_t companyId = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
        for (uint16_t metaCompanyId : META_COMPANY_IDS)
        {
          if (companyId == metaCompanyId)
          {
            matchesCompanyId = true;
            break;
          }
        }
      }
    }

    // --- 3. SERVICE UUID CHECK ---
    bool matchesService = advertisedDevice.isAdvertisingService(BLEUUID(META_SERVICE_UUID));

    // --- 4. NAME HINT CHECK ---
    String normalizedName = foundName;
    normalizedName.toLowerCase();
    bool matchesName = false;
    for (const char *nameHint : META_NAME_HINTS)
    {
      String normalizedHint = String(nameHint);
      normalizedHint.toLowerCase();
      if (normalizedName.indexOf(normalizedHint) >= 0)
      {
        matchesName = true;
        break;
      }
    }

    // --- FINAL DECISION ---
    // We only count a MAC Prefix match if the address is public.
    // Everything else remains a simple "OR" match.
    bool isPublicAddress = advertisedDevice.getAddressType() == BLE_ADDR_TYPE_PUBLIC;
    bool isMetaDevice = (matchesMacPrefix && isPublicAddress) || matchesCompanyId || matchesService || matchesName;

    if (isMetaDevice)
    {
      // 1. TARGET FOUND: Queue the latest detection for the main loop
      String targetName = (foundName == "" || foundName == "Unknown") ? "Target" : foundName;
      TargetDetection detection = {};
      strncpy(detection.mac, foundMAC.c_str(), sizeof(detection.mac) - 1);
      strncpy(detection.name, targetName.c_str(), sizeof(detection.name) - 1);
      detection.rssi = rssi;
      if (targetDetectionQueue != nullptr)
      {
        xQueueOverwrite(targetDetectionQueue, &detection);
      }

      const char *matchReason = matchesCompanyId ? "company ID" : matchesService ? "service UUID"
                                                              : matchesName      ? "device name"
                                                                                 : "MAC prefix";
      Serial.printf("[TARGET] Name: %s | MAC: %s | RSSI: %d | Match: %s\n",
                    targetName.c_str(), foundMAC.c_str(), rssi, matchReason);
    }
    else if (discoveryMode)
    {
      // 2. DISCOVERY: Serial ONLY
      String displayName = (foundName == "" || foundName == "Unknown") ? "Unknown" : foundName;
      Serial.printf("[DISCOVERY] Name: %s | MAC: %s | RSSI: %d\n",
                    displayName.c_str(), foundMAC.c_str(), rssi);
    }
  }
};

void processTargetDetection()
{
  if (targetDetectionQueue == nullptr)
    return;

  TargetDetection detection;
  if (xQueueReceive(targetDetectionQueue, &detection, 0) != pdTRUE)
    return;

  targetDetectedInThisScan = true;
  currentTargetMac = String(detection.mac);
  currentTargetName = String(detection.name);
  currentTargetRssi = detection.rssi;
}

void setup()
{
  // Initialize Serial communication
  Serial.begin(115200);
  delay(1000);

  Serial.println("==========================================");
  Serial.println("BLE Target Scanner Initialized.");

  // --- OLED SETUP ---
  // HUZZAH32 default I2C is SDA=GPIO23, SCL=GPIO22. Set explicitly so the
  // display uses the correct pins regardless of board-default assumptions.
  Wire.setPins(23, 22);
  if (!display.begin(0x3C, true))
  {
    Serial.println("ERROR: OLED failed! Check wiring/address.");
  }
  else
  {
    Serial.println("SUCCESS: OLED initialized.");
  }

  display.setRotation(1);
  display.clearDisplay();
  if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT0)
  {
    display.setTextSize(1);
    display.setTextColor(SH110X_WHITE);
    display.setCursor(46, 28);
    display.println("Waking");
    display.display();
    delay(1100);
  }
  else
  {
    display.display();
  }
  display.oled_command(SH110X_DISPLAYOFF);

  // --- Button Setup ---
  pinMode(BUTTON_A_PIN, INPUT_PULLUP);
  pinMode(BUTTON_B_PIN, INPUT_PULLUP);
  pinMode(BUTTON_C_PIN, INPUT_PULLUP);

  // --- HAPTIC SETUP ---
  // DRV2605L shares the same I2C bus as the OLED (SDA=GPIO23, SCL=GPIO22).
  if (!drv.begin(&Wire))
  {
    Serial.println("ERROR: DRV2605 haptic driver not found! Check I2C wiring.");
  }
  else
  {
    drv.selectLibrary(1); // Library 1 is for ERM (pancake vibration) motors
#if HAPTIC_PROFILE == 4
    drv.setMode(DRV2605_MODE_REALTIME); // Real-Time Playback (RTP) for raw PWM intensity
    Serial.printf("SUCCESS: DRV2605 haptic driver initialized (RTP mode, profile %d).\n",
                  HAPTIC_PROFILE);
#else
    drv.setMode(DRV2605_MODE_INTTRIG); // Internal trigger for waveform-library effects
    Serial.printf("SUCCESS: DRV2605 haptic driver initialized (waveform mode, profile %d).\n",
                  HAPTIC_PROFILE);
#endif
    hapticReady = true;
  }

  // --- BLE Scan Initialization ---
  targetDetectionQueue = xQueueCreate(1, sizeof(TargetDetection));
  if (targetDetectionQueue == nullptr)
  {
    Serial.println("ERROR: Could not create target detection queue.");
  }
  BLEDevice::init("");
  pBLEScan = BLEDevice::getScan();
  pBLEScan->setAdvertisedDeviceCallbacks(new MyAdvertisedDeviceCallbacks());
  pBLEScan->setActiveScan(true);
  pBLEScan->setInterval(100);
  pBLEScan->setWindow(99);
  Serial.println("BLE Scan Initialized.");
}

void enterDeepSleep()
{
  scanningEnabled = false;
  scanFinished = false;
  if (scanInProgress)
  {
    pBLEScan->stop();
    scanInProgress = false;
  }

  if (hapticReady)
  {
#if HAPTIC_PROFILE == 4
    drv.setRealtimeValue(0);
    hapticPulseActive = false;
#else
    drv.stop();
#endif
  }

  display.oled_command(SH110X_DISPLAYON);
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SH110X_WHITE);
  display.setCursor(31, 28);
  display.println("Hibernating");
  display.display();
  delay(1100);

  displayEnabled = false;
  display.oled_command(SH110X_DISPLAYOFF);

  Serial.println("\n[SYSTEM] Deep sleep - press Button C to wake");
  Serial.flush();
  esp_sleep_enable_ext0_wakeup((gpio_num_t)BUTTON_C_PIN, 0);
  esp_deep_sleep_start();
}

// --- BUTTON HANDLING ---
void handleButtons()
{
  int currentButtonA = digitalRead(BUTTON_A_PIN);
  int currentButtonB = digitalRead(BUTTON_B_PIN);
  int currentButtonC = digitalRead(BUTTON_C_PIN);

  // Button A: Toggle display (active low)
  if (currentButtonA == LOW)
  {
    if (!buttonAPressed && (millis() - lastDebounceTimeA) > debounceDelay)
    {
      buttonAPressed = true;
      lastDebounceTimeA = millis();
      displayEnabled = !displayEnabled;
      display.oled_command(displayEnabled ? SH110X_DISPLAYON : SH110X_DISPLAYOFF);
      Serial.printf("\n[SYSTEM] Display %s\n", displayEnabled ? "On" : "Off");
      lastDrawnMac = ""; // Clear display data on state change
    }
  }
  else
  {
    buttonAPressed = false;
  }

  // Button B: Toggle scanning/hunting (active low)
  if (currentButtonB == LOW)
  {
    if (!buttonBPressed && (millis() - lastDebounceTimeB) > debounceDelay)
    {
      buttonBPressed = true;
      lastDebounceTimeB = millis();
      scanningEnabled = !scanningEnabled;
      Serial.printf("\n[SYSTEM] Hunting %s\n", scanningEnabled ? "Resumed" : "Paused");
      lastDrawnMac = "";
    }
  }
  else
  {
    buttonBPressed = false;
  }

  // Button C: Enter deep sleep; the next press wakes and reboots (active low)
  if (currentButtonC == LOW)
  {
    if (!buttonCPressed && (millis() - lastDebounceTimeC) > debounceDelay)
    {
      buttonCPressed = true;
      lastDebounceTimeC = millis();
      enterDeepSleep();
    }
  }
  else
  {
    buttonCPressed = false;
  }
}

// Called by the BLE stack when an async scan finishes. Runs in a separate
// task, so keep it minimal: just flag completion for the main loop.
void scanCompleteCB(BLEScanResults results)
{
  scanFinished = true;
}

void loop()
{
  updateHapticPulse();

  // --- Button Input Handling (NON-BLOCKING) ---
  handleButtons();

  // --- BLE Scan Logic (NON-BLOCKING) ---
  if (scanningEnabled)
  {
    // Kick off a new async scan only when the previous one has finished.
    // Passing a completion callback makes start() return immediately instead
    // of blocking the loop for `scanTime` seconds, so buttons stay responsive.
    if (!scanInProgress)
    {
      targetDetectedInThisScan = false;
      scanFinished = false;
      scanInProgress = true;
      if (!pBLEScan->start(scanTime, scanCompleteCB, false))
      {
        scanInProgress = false; // start failed; retry next loop
      }
    }

    processTargetDetection();

    // Reap a finished scan.
    if (scanFinished)
    {
      scanFinished = false;
      scanInProgress = false;
      if (!targetDetectedInThisScan)
      {
        targetActive = false;
      }
      pBLEScan->clearResults();
    }

    if (targetDetectedInThisScan)
    {
      targetActive = true;
    }

    // Keep the target screen visible between scans until a full scan finds no target.
    if (targetActive)
    {
      if (!displayEnabled)
      {
        displayEnabled = true;
        display.oled_command(SH110X_DISPLAYON);
        Serial.println("\n[SYSTEM] Display On - Target Identified");
        lastDrawnMac = "";
      }

      if (targetDetectedInThisScan)
      {
        triggerHaptic();
      }

      if (currentTargetMac != lastDrawnMac)
      {
        updateOLEDTarget("Metasshole", currentTargetMac, currentTargetRssi, true);
        lastDrawnMac = currentTargetMac;
        lastDrawnRssi = currentTargetRssi;
      }
      else if (abs(currentTargetRssi - lastDrawnRssi) >= 2)
      {
        updateOLEDTarget("Metasshole", currentTargetMac, currentTargetRssi, false);
        lastDrawnRssi = currentTargetRssi;
      }
    }
    else
    {
      showScanning(true);
      lastDrawnMac = "";
    }
  }
  else
  {
    processTargetDetection();

    // Show paused state
    showScanning(false);
    lastDrawnMac = "";
  }
}
