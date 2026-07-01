#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include <Adafruit_NeoPixel.h>

// --- CONFIGURATION ---
String targetMAC = "F7:CC:E1:EB:05:A8";
String targetName = "rhythm";

// --- SETTINGS ---
bool discoveryMode = false;
int scanTime = 1; // Scan duration in seconds
bool targetDetectedInThisScan = false;
BLEScan *pBLEScan;

// --- NEOPIXEL CONFIG ---
#define PIN_NEO_PIXEL 0
#define PIXEL_COUNT 1
Adafruit_NeoPixel pixels(PIXEL_COUNT, PIN_NEO_PIXEL, NEO_GRB + NEO_KHZ800);

// --- FLASHING LOGIC ---
bool isFlashingOn = false; 
unsigned long lastFlashTime = 0; // Tracks when the LED was last updated
const long FLASH_INTERVAL = 50;  // Time in milliseconds between flashes

// --- GLOBAL STATE TRACKING ---
String currentTargetMac = "";
String currentTargetName = "";
int currentTargetRssi = -127;

// Variables to track what was LAST printed to prevent serial flooding
String lastPrintedMac = "";
int lastPrintedRssi = -127;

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
    bool isTarget = (foundMAC == upperTargetMAC) ||
                     (targetName != "" && foundName.equalsIgnoreCase(targetName));

    if (isTarget)
    {
      // 1. TARGET FOUND: Update globals
      targetDetectedInThisScan = true;
      currentTargetMac = foundMAC;
      currentTargetName = (foundName == "" || foundName == "Unknown") ? "Target" : foundName;
      currentTargetRssi = rssi;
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

void setup()
{
  Serial.begin(115200);
  delay(1000);
  Serial.println("--- SYSTEM STARTING ---");

  // Initialize NeoPixel
  pixels.begin();
  pixels.clear();
  pixels.show();

  Serial.println("Starting BLE Scan...");
  BLEDevice::init("");
  pBLEScan = BLEDevice::getScan();
  pBLEScan->setAdvertisedDeviceCallbacks(new MyAdvertisedDeviceCallbacks());
  pBLEScan->setActiveScan(true);
  pBLEScan->setInterval(100);
  pBLEScan->setWindow(99);
  Serial.println("BLE Scan Active. Waiting for target...");
}

void loop()
{
  targetDetectedInThisScan = false;
  pBLEScan->start(scanTime, false);

  if (targetDetectedInThisScan)
  {
    // --- Target Identification Logic ---
    if (currentTargetMac != lastPrintedMac)
    {
      Serial.println("\n!!! TARGET IDENTIFIED !!!");
      Serial.printf("Name: %s\n", currentTargetName.c_str());
      Serial.printf("MAC: %s\n", currentTargetMac.c_str());
      Serial.printf("RSSI: %d dBm\n", currentTargetRssi);
      Serial.println("------------------------------");

      lastPrintedMac = currentTargetMac;
      lastPrintedRssi = currentTargetRssi;
    }
    else if (abs(currentTargetRssi - lastPrintedRssi) >= 2)
    {
      Serial.printf("[RSSI UPDATE] %d dBm\n", currentTargetRssi);
      lastPrintedRssi = currentTargetRssi;
    }

    // --- FLASHER LOGIC START ---
    unsigned long currentTime = millis();
    
    // Check time passed
    if (currentTime - lastFlashTime >= FLASH_INTERVAL)
    {
      isFlashingOn = !isFlashingOn;
      lastFlashTime = currentTime;

      if (isFlashingOn) {
        pixels.setPixelColor(0, pixels.Color(0, 0, 255));
      } else {
        pixels.clear();
      }
    }
    // --- FLASHER LOGIC END ---
  }
  else
  {
    // Turn OFF NeoPixel when no target found
    pixels.clear();
  }

  // Update the pixel hardware
  pixels.show();

  pBLEScan->clearResults();
  delay(100); 
}