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
const char *META_NAME_HINTS[] = {
    "ray-ban",
    "rayban",
    "meta glasses",
    "luxottica",
    "Qqqq",
};

const uint16_t META_COMPANY_ID = 0x01AB;
const uint16_t META_TECHNOLOGIES_COMPANY_ID = 0x058E;
const uint16_t LUXOTTICA_COMPANY_ID = 0x0D53;
const uint16_t META_QUEST_SERVICE_UUID = 0xFD5F;
const uint16_t META_SERVICE_UUIDS[] = {0xFEB7, 0xFEB8};
const char META_GLASSES_TOKEN[] = "META_RB_GLASS";

const uint8_t CONFIDENCE_MAC = 35;
const uint8_t CONFIDENCE_META = 45;
const uint8_t CONFIDENCE_LUXOTTICA = 49;
const uint8_t CONFIDENCE_NAME = 70;
const uint8_t CONFIDENCE_TOKEN = 72;
const uint8_t STRONG_MATCH_CONFIDENCE = CONFIDENCE_NAME;

// The token's framing is not field-validated. Enabling this is an experiment,
// not a confirmation that a device is recording.
bool enableExperimentalGlassesToken = false;

// --- SETTINGS ---
bool discoveryMode = true; // Print every advertisement and its raw payload to Serial
int scanTime = 1;          // BLE scan duration in seconds
const uint8_t TARGET_GRACE_SCANS = 2;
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
// 0 = original: single Buzz 1 (effect 47), 1500ms strong-match cooldown
// 1 = stronger single buzz: Buzz 4 (effect 50), 1500ms strong-match cooldown
// 2 = triple burst of effect 50, 1500ms strong-match cooldown
// 3 = triple burst of effect 50, strong-match cooldown shortens as target gets closer
// 4 = RTP mode: fixed intensity, simple on/off intervals while target is present
#define HAPTIC_PROFILE 4

const uint8_t HAPTIC_EFFECT_STRONG = 50; // Buzz 4 - 100% (stronger than 47)
const uint8_t HAPTIC_BURST_PULSES = 3;
const unsigned long HAPTIC_COOLDOWN_MS = 1500;      // off-time between strong-match buzzes (ms)
const unsigned long WEAK_HAPTIC_COOLDOWN_MS = 5000; // weaker cadence for uncertain matches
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
  char label[20];
  int rssi;
  uint8_t confidence;
};
QueueHandle_t targetDetectionQueue = nullptr;

String currentTargetMac = "";
String currentTargetLabel = "";
uint8_t currentTargetConfidence = 0;
int currentTargetRssi = -127;
bool targetDetectedInThisScan = false; // Reset when a new scan starts
bool targetActive = false;
uint8_t scansWithoutTarget = 0;

// Variables to track what was LAST drawn to prevent flicker
String lastDrawnMac = "";
String lastDrawnLabel = "";
uint8_t lastDrawnConfidence = 0;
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
void updateOLEDTarget(const String &label, const String &mac, int rssi,
                      uint8_t confidence, bool fullRefresh)
{
  if (!displayEnabled)
    return;

  if (fullRefresh)
  {
    display.clearDisplay();
    display.setTextColor(SH110X_WHITE);

    display.setTextSize(1);
    display.setCursor(0, 0);
    display.println(confidence >= STRONG_MATCH_CONFIDENCE ? "GLASSES SIGNATURE" : "WEAK BLE MATCH");

    display.setCursor(0, 13);
    display.setTextSize(2);
    display.println(label);
    display.setTextSize(1);
    display.setCursor(0, 33);
    display.println(mac);

    display.drawRect(0, 55, 85, 8, SH110X_WHITE);
    display.setCursor(0, 45);
    display.print("RSSI: ");
  }
  else
  {
    display.setTextColor(SH110X_WHITE, SH110X_BLACK);
    display.fillRect(0, 55, 85, 8, SH110X_BLACK);
    display.setCursor(0, 45);
    display.print("RSSI: ");
  }

  int barWidth = map(rssi, -100, -30, 0, 85);
  barWidth = constrain(barWidth, 0, 85);

  display.fillRect(0, 55, barWidth, 8, SH110X_WHITE);
  display.drawRect(0, 55, 85, 8, SH110X_WHITE);
  display.setCursor(90, 55);
  display.print(rssi);
  display.print("dBm  ");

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

  const bool strongMatch = currentTargetConfidence >= STRONG_MATCH_CONFIDENCE;
  unsigned long cooldown = strongMatch ? HAPTIC_COOLDOWN_MS : WEAK_HAPTIC_COOLDOWN_MS;
#if HAPTIC_PROFILE == 3
  if (strongMatch)
  {
    cooldown = map(currentTargetRssi, -90, -30, HAPTIC_COOLDOWN_MS, HAPTIC_COOLDOWN_CLOSE_MS);
    cooldown = constrain(cooldown, HAPTIC_COOLDOWN_CLOSE_MS, HAPTIC_COOLDOWN_MS);
  }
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

struct MatchResult
{
  uint8_t confidence = 0;
  const char *label = "";
  const char *reason = "";
  const char *gatedReason = nullptr;
};

void considerMatch(MatchResult &result, uint8_t confidence, const char *label, const char *reason)
{
  if (confidence > result.confidence)
  {
    result.confidence = confidence;
    result.label = label;
    result.reason = reason;
  }
}

bool advertisesServiceUuid(BLEAdvertisedDevice &device, uint16_t uuid)
{
  BLEUUID expected(uuid);
  for (int i = 0; i < device.getServiceUUIDCount(); ++i)
  {
    if (device.getServiceUUID(i).equals(expected))
      return true;
  }
  for (int i = 0; i < device.getServiceDataUUIDCount(); ++i)
  {
    if (device.getServiceDataUUID(i).equals(expected))
      return true;
  }
  return false;
}

bool containsGlassesToken(const uint8_t *data, size_t length)
{
  const size_t tokenLength = sizeof(META_GLASSES_TOKEN) - 1;
  if (length < tokenLength)
    return false;

  for (size_t offset = 0; offset + tokenLength <= length; ++offset)
  {
    if (memcmp(data + offset, META_GLASSES_TOKEN, tokenLength) == 0)
      return true;
  }
  return false;
}

void logAdvertisement(BLEAdvertisedDevice &device, const String &mac, const String &name,
                      const MatchResult &match)
{
  const bool matched = match.confidence > 0;
  const bool gated = !matched && match.gatedReason != nullptr;
  if (!matched && !gated && !discoveryMode)
    return;

  const char *category = matched ? "MATCH" : gated ? "GATED" : "DISCOVERY";
  Serial.printf("[%s] Name: %s | MAC: %s | AddrType: %d | RSSI: %d",
                category, name.length() ? name.c_str() : "Unknown", mac.c_str(),
                device.getAddressType(), device.getRSSI());
  if (matched)
    Serial.printf(" | Match: %s | Confidence: %u", match.reason, match.confidence);
  else if (gated)
    Serial.printf(" | Gate: %s", match.gatedReason);

  Serial.print(" | Payload: ");
  const uint8_t *payload = device.getPayload();
  const size_t payloadLength = device.getPayloadLength();
  for (size_t i = 0; i < payloadLength; ++i)
    Serial.printf("%02X", payload[i]);
  Serial.println();
}

class MyAdvertisedDeviceCallbacks : public BLEAdvertisedDeviceCallbacks
{
  void onResult(BLEAdvertisedDevice advertisedDevice)
  {
    String foundMAC = String(advertisedDevice.getAddress().toString().c_str());
    String foundName = String(advertisedDevice.getName().c_str());
    foundMAC.toUpperCase();
    MatchResult match;

    if (advertisesServiceUuid(advertisedDevice, META_QUEST_SERVICE_UUID))
      match.gatedReason = "service UUID 0xFD5F requires a company-ID glasses token";

    for (uint16_t serviceUuid : META_SERVICE_UUIDS)
    {
      if (advertisesServiceUuid(advertisedDevice, serviceUuid))
      {
        considerMatch(match, CONFIDENCE_META, "Meta UUID", "Meta member service UUID");
        break;
      }
    }

    if (advertisedDevice.haveManufacturerData())
    {
      std::string manufacturerData = advertisedDevice.getManufacturerData();
      if (manufacturerData.length() >= 2)
      {
        const uint8_t *data = reinterpret_cast<const uint8_t *>(manufacturerData.data());
        const size_t dataLength = manufacturerData.length();
        const uint16_t companyId = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
        const bool metaCompany = companyId == META_COMPANY_ID || companyId == META_TECHNOLOGIES_COMPANY_ID;

        if (enableExperimentalGlassesToken && metaCompany &&
            containsGlassesToken(data + 2, dataLength - 2))
        {
          considerMatch(match, CONFIDENCE_TOKEN, "Glasses?", "experimental META_RB_GLASS token");
        }

        if (companyId == META_COMPANY_ID)
          considerMatch(match, CONFIDENCE_META, "Meta/Quest", "Meta company ID 0x01AB");
        else if (companyId == META_TECHNOLOGIES_COMPANY_ID)
          match.gatedReason = "company ID 0x058E requires glasses token";
        else if (companyId == LUXOTTICA_COMPANY_ID)
          considerMatch(match, CONFIDENCE_LUXOTTICA, "Luxottica?", "Luxottica company ID 0x0D53");
      }
    }

    String normalizedName = foundName;
    normalizedName.toLowerCase();
    for (const char *nameHint : META_NAME_HINTS)
    {
      if (normalizedName.indexOf(nameHint) >= 0)
      {
        considerMatch(match, CONFIDENCE_NAME, "Glasses ID", "glasses device-name hint");
        break;
      }
    }

    const bool isPublicAddress = advertisedDevice.getAddressType() == BLE_ADDR_TYPE_PUBLIC;
    if (isPublicAddress)
    {
      for (const char *prefix : META_MAC_PREFIXES)
      {
        if (foundMAC.startsWith(prefix))
        {
          considerMatch(match, CONFIDENCE_MAC, "Meta OUI", "public Meta MAC prefix");
          break;
        }
      }
    }

    if (match.confidence > 0 && targetDetectionQueue != nullptr)
    {
      TargetDetection detection = {};
      strncpy(detection.mac, foundMAC.c_str(), sizeof(detection.mac) - 1);
      strncpy(detection.label, match.label, sizeof(detection.label) - 1);
      detection.rssi = advertisedDevice.getRSSI();
      detection.confidence = match.confidence;
      if (xQueueSend(targetDetectionQueue, &detection, 0) != pdTRUE)
        Serial.println("[QUEUE] Detection dropped; queue full");
    }

    logAdvertisement(advertisedDevice, foundMAC, foundName, match);
  }
};

void processTargetDetection()
{
  if (targetDetectionQueue == nullptr)
    return;

  TargetDetection detection;
  while (xQueueReceive(targetDetectionQueue, &detection, 0) == pdTRUE)
  {
    const bool strongerMatch = detection.confidence > currentTargetConfidence;
    const bool strongerSignal = detection.confidence == currentTargetConfidence &&
                                detection.rssi > currentTargetRssi;
    if (!targetDetectedInThisScan || strongerMatch || strongerSignal)
    {
      currentTargetMac = String(detection.mac);
      currentTargetLabel = String(detection.label);
      currentTargetConfidence = detection.confidence;
      currentTargetRssi = detection.rssi;
    }
    targetDetectedInThisScan = true;
  }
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
  targetDetectionQueue = xQueueCreate(16, sizeof(TargetDetection));
  if (targetDetectionQueue == nullptr)
  {
    Serial.println("ERROR: Could not create target detection queue.");
  }
  BLEDevice::init("");
  pBLEScan = BLEDevice::getScan();
  pBLEScan->setAdvertisedDeviceCallbacks(new MyAdvertisedDeviceCallbacks());
  pBLEScan->setActiveScan(false);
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

    // Reap a finished scan and retain a match briefly through empty scans.
    if (scanFinished)
    {
      scanFinished = false;
      scanInProgress = false;
      if (targetDetectedInThisScan)
      {
        scansWithoutTarget = 0;
      }
      else if (targetActive)
      {
        if (scansWithoutTarget < TARGET_GRACE_SCANS)
          ++scansWithoutTarget;
        if (scansWithoutTarget >= TARGET_GRACE_SCANS)
          targetActive = false;
      }
      pBLEScan->clearResults();
    }

    if (targetDetectedInThisScan)
    {
      targetActive = true;
      scansWithoutTarget = 0;
    }

    if (targetActive)
    {
      if (!displayEnabled)
      {
        displayEnabled = true;
        display.oled_command(SH110X_DISPLAYON);
        Serial.println("\n[SYSTEM] Display On - BLE match");
        lastDrawnMac = "";
      }

      if (targetDetectedInThisScan)
      {
        triggerHaptic();
      }

      if (currentTargetMac != lastDrawnMac || currentTargetLabel != lastDrawnLabel ||
          currentTargetConfidence != lastDrawnConfidence)
      {
        updateOLEDTarget(currentTargetLabel, currentTargetMac, currentTargetRssi,
                         currentTargetConfidence, true);
        lastDrawnMac = currentTargetMac;
        lastDrawnLabel = currentTargetLabel;
        lastDrawnConfidence = currentTargetConfidence;
        lastDrawnRssi = currentTargetRssi;
      }
      else if (abs(currentTargetRssi - lastDrawnRssi) >= 2)
      {
        updateOLEDTarget(currentTargetLabel, currentTargetMac, currentTargetRssi,
                         currentTargetConfidence, false);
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
