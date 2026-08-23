#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SH110X.h>
#include <Adafruit_DRV2605.h>

// --- CONFIGURATION ---
String targetMAC = "F7:CC:E1:EB:05:A8";
String targetName = "rhythm";

// --- SETTINGS ---
bool discoveryMode = true; // Print every device seen to Serial
int scanTime = 1;          // BLE scan duration in seconds
bool scanningEnabled = true;
BLEScan *pBLEScan;
volatile bool scanInProgress = false; // True while an async BLE scan is running
volatile bool scanFinished = false;   // Set by the scan-complete callback

// --- OLED SETUP ---
Adafruit_SH1107 display = Adafruit_SH1107(64, 128, &Wire);

// --- HAPTIC SETUP ---
Adafruit_DRV2605 drv;
const uint8_t HAPTIC_EFFECT = 47;          // Built-in ERM effect: Buzz 1 - 100%
const unsigned long HAPTIC_COOLDOWN_MS = 1500;
unsigned long lastHapticTime = 0;
bool hapticReady = false;

// --- GLOBAL STATE TRACKING ---
String currentTargetMac = "";
String currentTargetName = "";
int currentTargetRssi = -127;
bool targetDetectedInThisScan = false; // Reset every loop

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
// The original HUZZAH32 has no onboard pushbuttons. If you want pause/resume
// control, wire an external momentary button from GPIO15 to GND.
//
// --- BUTTON CONFIG ---
#define BUTTON_A 15
const int BUTTON_A_PIN = BUTTON_A;

// --- BUTTON STATE ---
bool buttonAPressed = false;
unsigned long lastDebounceTimeA = 0;
const long debounceDelay = 50;

// --- OLED FUNCTION ---
void updateOLEDTarget(String name, String mac, int rssi, bool fullRefresh)
{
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

void triggerHaptic()
{
  if (!hapticReady) return;

  unsigned long now = millis();
  if (now - lastHapticTime >= HAPTIC_COOLDOWN_MS)
  {
    lastHapticTime = now;
    drv.setWaveform(0, HAPTIC_EFFECT);
    drv.setWaveform(1, 0); // End-of-waveform marker
    drv.go();
    Serial.println("[HAPTIC] Target detected - buzzing");
  }
}

void showScanning(bool active)
{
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

  const char *statusText = active ? "SCANNING" : "PAUSED";

  display.print("STATUS: ");
  display.println(statusText);

  display.println("----------------");
  display.setCursor(0, 20);
  if (active)
  {
    display.println("Hunting Target...");
  }
  else
  {
    display.println("Waiting for Input...");
  }

  display.display();
}

// ————————————————————————————————————o————————————————————————————————————o targetMAC -->
// ————————————————————————————————————o Searched based on targetMAC —>
class MyAdvertisedDeviceCallbacks : public BLEAdvertisedDeviceCallbacks
{
  void onResult(BLEAdvertisedDevice advertisedDevice)
  {
    String foundMAC = String(advertisedDevice.getAddress().toString().c_str());
    String foundName = String(advertisedDevice.getName().c_str());
    int rssi = advertisedDevice.getRSSI();

    foundMAC.toUpperCase();
    String upperTargetMAC = targetMAC;
    upperTargetMAC.toUpperCase();

    // Match if MAC matches OR if targetName is set and matches (case-insensitive)
    bool isFlipper = (foundMAC == upperTargetMAC) ||
                     (targetName != "" && foundName.equalsIgnoreCase(targetName));

    if (isFlipper)
    {
      // 1. TARGET FOUND: Update globals and Serial
      targetDetectedInThisScan = true;
      currentTargetMac = foundMAC;
      currentTargetName = (foundName == "" || foundName == "Unknown") ? "Target" : foundName;
      currentTargetRssi = rssi;

      Serial.printf("[TARGET] Name: %s | MAC: %s | RSSI: %d\n",
                    currentTargetName.c_str(), currentTargetMac.c_str(), rssi);
    }
    else if (discoveryMode)
    {
      // 2. DISCOVERY: Serial ONLY (Does not affect OLED)
      String displayName = (foundName == "" || foundName == "Unknown") ? "Unknown" : foundName;
      Serial.printf("[DISCOVERY] Name: %s | MAC: %s | RSSI: %d\n",
                    displayName.c_str(), foundMAC.c_str(), rssi);
    }
  }
};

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
  display.setTextSize(1);
  display.setTextColor(SH110X_WHITE);
  display.setCursor(0, 20);
  display.println("Scanner Booting...");
  display.display();
  delay(1500);
  display.clearDisplay();
  display.display();

  // --- Button Setup ---
  pinMode(BUTTON_A_PIN, INPUT_PULLUP);

  // --- HAPTIC SETUP ---
  // DRV2605L shares the same I2C bus as the OLED (SDA=GPIO23, SCL=GPIO22).
  if (!drv.begin(&Wire))
  {
    Serial.println("ERROR: DRV2605 haptic driver not found! Check I2C wiring.");
  }
  else
  {
    drv.selectLibrary(1);          // Library 1 is for ERM (pancake vibration) motors
    drv.setMode(DRV2605_MODE_INTTRIG);
    hapticReady = true;
    Serial.println("SUCCESS: DRV2605 haptic driver initialized.");
  }

  // --- BLE Scan Initialization ---
  BLEDevice::init("");
  pBLEScan = BLEDevice::getScan();
  pBLEScan->setAdvertisedDeviceCallbacks(new MyAdvertisedDeviceCallbacks());
  pBLEScan->setActiveScan(true);
  pBLEScan->setInterval(100);
  pBLEScan->setWindow(99);
  Serial.println("BLE Scan Initialized.");
}

// --- BUTTON HANDLING ---
void handleButtons()
{
  int currentButtonA = digitalRead(BUTTON_A_PIN);

  // Button A: Toggle scanning (active low)
  if (currentButtonA == LOW)
  {
    if (!buttonAPressed && (millis() - lastDebounceTimeA) > debounceDelay)
    {
      buttonAPressed = true;
      lastDebounceTimeA = millis();
      scanningEnabled = !scanningEnabled;
      Serial.printf("\n[SYSTEM] BLE Scanning %s\n", scanningEnabled ? "Resumed" : "Paused");
      lastDrawnMac = ""; // Clear display data on state change
    }
  }
  else
  {
    buttonAPressed = false;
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

    // Reap a finished scan.
    if (scanFinished)
    {
      scanFinished = false;
      scanInProgress = false;
      pBLEScan->clearResults();
    }

    // Update the display from the latest detection state (set by the callback).
    if (targetDetectedInThisScan)
    {
      triggerHaptic();

      if (currentTargetMac != lastDrawnMac)
      {
        updateOLEDTarget(currentTargetName, currentTargetMac, currentTargetRssi, true);
        lastDrawnMac = currentTargetMac;
        lastDrawnRssi = currentTargetRssi;
      }
      else if (abs(currentTargetRssi - lastDrawnRssi) >= 2)
      {
        updateOLEDTarget(currentTargetName, currentTargetMac, currentTargetRssi, false);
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
    // Show paused state
    showScanning(false);
    lastDrawnMac = "";
  }
}
