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
bool discoveryMode = true;
int scanTime = 1;            // Reduced from 5 to 1 to make updates more frequent
bool targetOnScreen = false; // Track if target is already displayed
BLEScan *pBLEScan;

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

// --- UPDATED OLED FUNCTION (Target Only + Signal Bar) ---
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
        // display.println("!!! TARGET FOUND !!!");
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

void showScanning()
{
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SH110X_WHITE);
    display.setCursor(0, 0);

    // --- BLINK LOGIC ---
    static bool blinkState = true;
    blinkState = !blinkState; // Toggle state every time function is called

    if (blinkState)
    {
        display.println("STATUS: SCANNING");
    }
    else
    {
        display.println("STATUS:        "); // Print spaces to keep the line height consistent
    }

    display.println("----------------");
    display.setCursor(0, 20);
    display.println("Searching for");
    display.println("Target...");
    display.display();
}

// ————————————————————————————————————o————————————————————————————————————o targetMAC -->
// ————————————————————————————————————o Searched based on targetMAC —>
//
// class MyAdvertisedDeviceCallbacks: public BLEAdvertisedDeviceCallbacks {
//     void onResult(BLEAdvertisedDevice advertisedDevice) {
//         String foundMAC = String(advertisedDevice.getAddress().toString().c_str());
//         String foundName = String(advertisedDevice.getName().c_str());
//         int rssi = advertisedDevice.getRSSI();

//         foundMAC.toUpperCase();
//         String upperTargetMAC = targetMAC;
//         upperTargetMAC.toUpperCase();

//         bool isFlipper = (foundMAC == upperTargetMAC || foundName == targetName);

//         if (isFlipper) {class MyAdvertisedDeviceCallbacks: public BLEAdvertisedDeviceCallbacks {

// ————————————————————————————————————o————————————————————————————————————o targetName -->
// ————————————————————————————————————o Search based on targetName —>
//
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
    Serial.begin(115200);
    delay(1000); // Wait for Serial to stabilize instead of hanging forever
    Serial.println("--- SYSTEM STARTING ---");

    if (!display.begin(0x3C, true))
    {
        Serial.println("ERROR: OLED failed! Check wiring/address.");
    }
    else
    {
        Serial.println("SUCCESS: OLED initialized.");
    }

    // setRotation(2) for 180 degrees
    // Values: 0 (0°), 1 (90°), 2 (180°), 3 (270°)
    display.setRotation(3);

    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SH110X_WHITE);
    display.setCursor(0, 20);
    display.println("Scanner Booting...");
    display.display();
    delay(1500);
    display.clearDisplay();
    display.display();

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
        // Scenario A: New MAC detected -> Full Refresh (Draws everything + Bar Outline)
        if (currentTargetMac != lastDrawnMac)
        {
            updateOLEDTarget(currentTargetName, currentTargetMac, currentTargetRssi, true);
            lastDrawnMac = currentTargetMac;
            lastDrawnRssi = currentTargetRssi;
        }
        // Scenario B: Signal changed -> Partial Refresh (Updates Bar and Number only)
        else if (abs(currentTargetRssi - lastDrawnRssi) >= 2)
        {
            updateOLEDTarget(currentTargetName, currentTargetMac, currentTargetRssi, false);
            lastDrawnRssi = currentTargetRssi;
        }
    }
    else
    {
        showScanning();
        lastDrawnMac = "";
    }

    pBLEScan->clearResults();
    delay(100);
}