#include <Arduino.h>
#include "RF24.h"
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include <SPI.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SH110X.h>

// --- CONFIGURATION ---
String targetMAC = "F7:CC:E1:EB:05:A8";
String targetName = "rhythm";

// --- SETTINGS ---
bool discoveryMode = false; // Initialized as requested by user review
int scanTime = 1;
bool targetOnScreen = false;
BLEScan *pBLEScan;
bool scanningEnabled = false; // Start disabled, as per user request
volatile bool scanInProgress = false; // True while an async BLE scan is running
volatile bool scanFinished = false;   // Set by the scan-complete callback

// --- OLED SETUP ---
Adafruit_SH1107 display = Adafruit_SH1107(64, 128, &Wire);

// --- GLOBAL STATE TRACKING ---
String currentTargetMac = "";
String currentTargetName = "";
int currentTargetRssi = -127;
bool targetDetectedInThisScan = false; // Reset every loop

// Variables to track what was LAST drawn to prevent flicker
String lastDrawnMac = "";
int lastDrawnRssi = -127;

// --- BUTTONS CONFIG ---
const int CE_PIN = 25;  // A1  (radio 1 CE)
const int CSN_PIN = 26; // A0  (radio 1 CSN)
const int CE2_PIN = 27;  // D27 (radio 2 CE)
const int CSN2_PIN = 33; // D33 (radio 2 CSN)
int COUNT = 0;

#define BUTTON_A 15
#define BUTTON_B 32
#define BUTTON_C 14

const int BUTTON_A_PIN = BUTTON_A;
const int BUTTON_B_PIN = BUTTON_B;
const int BUTTON_C_PIN = BUTTON_C;

// --- BUTTON STATE VARIABLES ---
unsigned long lastDebounceTimeA = 0;
unsigned long lastDebounceTimeB = 0;
unsigned long lastDebounceTimeC = 0;
const long debounceDelay = 50;

// Both radios share the default SPI bus (SCK/MO/MI); each has its own CE/CSN.
RF24 radio(CE_PIN, CSN_PIN);
RF24 radio2(CE2_PIN, CSN2_PIN);
bool radioReady = false;  // True only if radio.begin() succeeded
bool radioReady2 = false; // True only if radio2.begin() succeeded

// --- JAMMER STATE ---
bool isJamming = false;    // True while constant-carrier noise is active
unsigned int jamFlag = 0;  // Radio 1 sweep direction (0 = climbing, 1 = descending)
unsigned int jamFlag2 = 0; // Radio 2 sweep direction
int jamCh = 45;            // Radio 1 current carrier channel
int jamCh2 = 20;           // Radio 2 current carrier channel (offset from radio 1)

// Sweep coverage strategy. FULL walks the whole 2.4GHz band (wide, low dwell);
// BLE_ADV parks only on the 3 BLE advertising channels (narrow, high dwell).
enum SweepMode
{
  SWEEP_FULL = 0,
  SWEEP_BLE_ADV = 1,
  SWEEP_MODE_COUNT = 2
};
int sweepMode = SWEEP_FULL;

// BLE advertising channels 37/38/39 = 2402/2426/2480 MHz -> nRF24 ch 2/26/80.
const uint8_t bleAdvChannels[] = {2, 26, 80};
uint8_t bleAdvIndex = 0;

const char *sweepModeName(int mode)
{
  return (mode == SWEEP_BLE_ADV) ? "BLE-ADV" : "FULL";
}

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

  // Determine status text and color based on state (simplified blinking)
  const char *statusText = active ? "SCANNING" : "PAUSED";
  const bool isBlinking = !active; // Only blink when PAUSED for better visual feedback? Or always? Let's keep it simple.

  display.print("STATUS: ");
  display.println(statusText);

  if (strcmp(statusText, "SCANNING") == 0)
  {
    display.println("----------------");
    display.setCursor(0, 20);
    display.println("Hunting Target...");
  }
  else if (strcmp(statusText, "PAUSED") == 0)
  {
    display.println("----------------");
    display.setCursor(0, 20);
    display.println("Waiting for Input...");
  }

  display.display();
}

// ————————————————————————————————————o————————————————————————————————————o targetMAC -->
// ————————————————————————————————————o Searched based on targetMAC —>
// (Callbacks remain unchanged)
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

// Report a single radio's init verdict and return whether it's usable.
static bool probeRadio(RF24 &r, const char *tag)
{
  bool begun = r.begin();
  bool ready = begun && r.isChipConnected();
  if (ready)
    Serial.printf("[%s] OK — responding on SPI.\n", tag);
  else if (begun)
    Serial.printf("[%s] begin() ok but not connected — flaky bus (POWER: add "
                  "10-100uF cap across V+/GND) or loose SPI wire.\n", tag);
  else
    Serial.printf("[%s] begin() FAILED — nothing answering. Check SCK/MO/MI "
                  "(shared) and this radio's CE/CSN.\n", tag);
  return ready;
}

// Initialize (or re-initialize) both nRF24s on the shared SPI bus.
// Deselects BOTH chip-selects first: a floating CSN on the shared bus corrupts
// the other radio's transactions, so both must be driven HIGH before probing.
bool initRadio()
{
  pinMode(CSN_PIN, OUTPUT);  digitalWrite(CSN_PIN, HIGH);
  pinMode(CSN2_PIN, OUTPUT); digitalWrite(CSN2_PIN, HIGH);
  pinMode(CE_PIN, OUTPUT);   digitalWrite(CE_PIN, LOW);
  pinMode(CE2_PIN, OUTPUT);  digitalWrite(CE2_PIN, LOW);

  radioReady = probeRadio(radio, "RADIO1");
  radioReady2 = probeRadio(radio2, "RADIO2");

  if (!radioReady && !radioReady2)
    Serial.println("[RADIO] No radios up. Verify V+ on 3V (never 5V), "
                   "R1 CE=25/CSN=26, R2 CE=27/CSN=33.");

  return radioReady || radioReady2;
}

void setup()
{
  // Initialize Serial communication
  Serial.begin(115200);
  delay(1000);

  Serial.println("==========================================");
  Serial.println("nRF24L01+ Test Sketch Initialized.");

  // --- OLED SETUP ---
  if (!display.begin(0x3C, true))
  {
    Serial.println("ERROR: OLED failed! Check wiring/address.");
  }
  else
  {
    Serial.println("SUCCESS: OLED initialized.");
  }

  // setRotation(2) for 180 degrees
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
  pinMode(BUTTON_B_PIN, INPUT_PULLUP);
  pinMode(BUTTON_C_PIN, INPUT_PULLUP);
  
  // Test if buttons are working
  Serial.println("Testing button inputs...");
  delay(2000); // Give time to press buttons
  
  // Print initial button states
  int testA = digitalRead(BUTTON_A_PIN);
  int testB = digitalRead(BUTTON_B_PIN);
  int testC = digitalRead(BUTTON_C_PIN);
  Serial.print("Initial button states - A:");
  Serial.print(testA);
  Serial.print(", B:");
  Serial.print(testB);
  Serial.print(", C:");
  Serial.println(testC);

  isJamming = false; // Start with jammer disarmed

  // --- NRF24L01+ Setup --
  initRadio(); // Sets radioReady and prints a diagnostic verdict

  // BLE Scan Initialization
  BLEDevice::init("");
  pBLEScan = BLEDevice::getScan();
  pBLEScan->setAdvertisedDeviceCallbacks(new MyAdvertisedDeviceCallbacks());
  pBLEScan->setActiveScan(true);
  pBLEScan->setInterval(100);
  pBLEScan->setWindow(99);
  Serial.println("BLE Scan Initialized.");
}

// --- JAMMER CONTROL ---
// Put one radio into constant-carrier mode on the given channel.
static void configJamRadio(RF24 &r, int ch)
{
  r.setAutoAck(false);
  r.stopListening();
  r.setRetries(0, 0);
  r.setPALevel(RF24_PA_MAX, true);
  r.setDataRate(RF24_2MBPS);
  r.setCRCLength(RF24_CRC_DISABLED);
  r.startConstCarrier(RF24_PA_MAX, ch);
}

// Start emitting on every radio that's up. The carriers are later swept across
// channels by jamSweep(). Caller must stop the BLE scan first (same 2.4GHz band).
void startJamming()
{
  // radioReady latches at boot; a brownout there would lock jamming out for the
  // whole session. Retry init on arm so a recovered/late radio can still come up.
  if (!radioReady && !radioReady2)
  {
    Serial.println("[SYSTEM] No radio ready — retrying init before arming...");
    if (!initRadio())
    {
      Serial.println("[WARN] No radio responding — cannot jam.");
      return;
    }
  }

  if (radioReady)
    configJamRadio(radio, jamCh);
  if (radioReady2)
    configJamRadio(radio2, jamCh2);

  isJamming = true;
  Serial.printf("\n[SYSTEM] Jammer ARMED — %d radio(s), mode %s.\n",
                (radioReady ? 1 : 0) + (radioReady2 ? 1 : 0), sweepModeName(sweepMode));
}

void stopJamming()
{
  if (radioReady)
    radio.stopConstCarrier();
  if (radioReady2)
    radio2.stopConstCarrier();
  isJamming = false;
  Serial.println("\n[SYSTEM] Jammer DISARMED.");
}

// Move the active carriers one step. startConstCarrier() is left running;
// setChannel() simply retunes each (same technique as blue-noise).
void jamSweep()
{
  if (sweepMode == SWEEP_BLE_ADV)
  {
    // Cycle the 3 BLE advertising channels; the two radios sit on adjacent
    // channels so 2 of the 3 are always covered simultaneously.
    const uint8_t n = sizeof(bleAdvChannels) / sizeof(bleAdvChannels[0]);
    bleAdvIndex = (bleAdvIndex + 1) % n;
    jamCh = bleAdvChannels[bleAdvIndex];
    jamCh2 = bleAdvChannels[(bleAdvIndex + 1) % n];
    if (radioReady)
      radio.setChannel(jamCh);
    if (radioReady2)
      radio2.setChannel(jamCh2);
    return;
  }

  // SWEEP_FULL: two carriers roam the band at different rates (steps of 2 and 4)
  // so the band is covered faster and more evenly than a single carrier could.
  if (jamFlag == 0)
    jamCh += 2;
  else
    jamCh -= 2;
  if ((jamCh > 79) && (jamFlag == 0))
    jamFlag = 1;
  else if ((jamCh < 2) && (jamFlag == 1))
    jamFlag = 0;

  if (jamFlag2 == 0)
    jamCh2 += 4;
  else
    jamCh2 -= 4;
  if ((jamCh2 > 79) && (jamFlag2 == 0))
    jamFlag2 = 1;
  else if ((jamCh2 < 2) && (jamFlag2 == 1))
    jamFlag2 = 0;

  if (radioReady)
    radio.setChannel(jamCh);
  if (radioReady2)
    radio2.setChannel(jamCh2);
}

// --- BUTTON HANDLING FUNCTION ---
void handleButtons()
{
  static bool buttonAPressed = false;
  static bool buttonBPressed = false;
  static bool buttonCPressed = false;

  int currentButtonA = digitalRead(BUTTON_A_PIN);
  int currentButtonB = digitalRead(BUTTON_B_PIN);
  int currentButtonC = digitalRead(BUTTON_C_PIN);

  // Button A: Toggle scanning (active low)
  if (currentButtonA == LOW)
  {
    if (!buttonAPressed)
    {
      buttonAPressed = true;
      delay(50); // Debounce delay
      if (digitalRead(BUTTON_A_PIN) == LOW)
      {
        if (isJamming)
        {
          // While jamming, A cycles the sweep coverage strategy.
          sweepMode = (sweepMode + 1) % SWEEP_MODE_COUNT;
          Serial.printf("\n[SYSTEM] Sweep mode: %s\n", sweepModeName(sweepMode));
        }
        else
        {
          scanningEnabled = !scanningEnabled;
          Serial.printf("\n[SYSTEM] BLE Scanning %s\n", scanningEnabled ? "Resumed" : "Paused");
          lastDrawnMac = ""; // Clear display data on state change
        }
      }
    }
  }
  else
  {
    buttonAPressed = false;
  }

  // Button B: Arm jammer (force-arm allowed) (active low)
  if (currentButtonB == LOW)
  {
    if (!buttonBPressed)
    {
      buttonBPressed = true;
      delay(50); // Debounce delay
      if (digitalRead(BUTTON_B_PIN) == LOW)
      {
        if (!isJamming)
        {
          if (!targetDetectedInThisScan)
          {
            Serial.println("\n[SYSTEM] Force-arming jammer (no target currently on screen).");
          }
          // Stop BLE first — scanning and jamming can't share the 2.4GHz band.
          scanningEnabled = false;
          if (scanInProgress)
          {
            pBLEScan->stop();
            scanInProgress = false;
          }
          pBLEScan->clearResults();
          startJamming();
        }
        else
        {
          Serial.println("\n[SYSTEM] Button B pressed (jammer already armed)");
        }
      }
    }
  }
  else
  {
    buttonBPressed = false;
  }

  // Button C: Disarm jammer and resume hunting (active low)
  if (currentButtonC == LOW)
  {
    if (!buttonCPressed)
    {
      buttonCPressed = true;
      delay(50); // Debounce delay
      if (digitalRead(BUTTON_C_PIN) == LOW)
      {
        if (isJamming)
        {
          stopJamming();
          scanningEnabled = true; // resume hunting
          lastDrawnMac = "";      // force a fresh OLED redraw
        }
        else
        {
          Serial.println("\n[SYSTEM] Button C pressed (jammer already disarmed)");
        }
      }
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

// Static "JAMMING" screen showing the last-known target. Throttled so the
// fast sweep loop doesn't hammer the I2C bus every iteration.
void showJamming()
{
  static unsigned long lastDraw = 0;
  unsigned long currentTime = millis();
  if (currentTime - lastDraw < 200)
  {
    return;
  }
  lastDraw = currentTime;

  display.clearDisplay();
  display.setTextColor(SH110X_WHITE);
  display.setTextSize(2);
  display.setCursor(0, 0);
  display.println("JAMMING");

  display.setTextSize(1);
  display.setCursor(0, 22);
  display.print("Target: ");
  display.println(currentTargetName == "" ? "(none)" : currentTargetName);
  display.setCursor(0, 33);
  display.println(currentTargetMac == "" ? "--" : currentTargetMac);

  display.setCursor(0, 44);
  display.print("Mode: ");
  display.print(sweepModeName(sweepMode));
  display.print(" x");
  display.println((radioReady ? 1 : 0) + (radioReady2 ? 1 : 0));

  display.setCursor(0, 55);
  display.print("ch ");
  display.print(jamCh);
  if (radioReady2)
  {
    display.print("/");
    display.print(jamCh2);
  }
  display.display();
}

void loop()
{
  // --- Button Input Handling (NON-BLOCKING) ---
  handleButtons();

  // --- Jamming Mode ---
  // While armed, BLE is off and the radio emits a swept constant carrier.
  // Everything below is skipped so we don't touch the BLE stack.
  if (isJamming)
  {
    jamSweep();
    showJamming();
    delay(2); // let the nRF24 SPI register update settle between hops
    return;
  }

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