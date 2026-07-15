#include <Arduino.h>
#include "RF24.h"

// --- CONFIGURATION & OBJECTS ---
const int CE_PIN = 27;
const int CSN_PIN = 27;
int COUNT = 0;

#define BUTTON_A 15
#define BUTTON_B 32
#define BUTTON_C 14

const int BUTTON_A_PIN = BUTTON_A; // Pin for enabling sender
const int BUTTON_B_PIN = BUTTON_B; // Pin for disabling sender

RF24 radio(CE_PIN, CSN_PIN);
bool isSenderActive = false; // State variable to control transmission

void setup()
{
  // Initialize Serial communication
  Serial.begin(115200);
  while (!Serial)
  {
    ; // Wait for serial port to connect
  }
  Serial.println("==========================================");
  Serial.println("nRF24L01+ Test Sketch Initialized.");

  // --- Button Setup ---
  pinMode(BUTTON_A_PIN, INPUT_PULLUP);
  pinMode(BUTTON_B_PIN, INPUT_PULLUP);
  isSenderActive = false; // Start with sending disabled

  // --- NRF24L01+ Setup --
  radio.begin(); // Initialize the radio hardware connection

  radio.setChannel(108);

  Serial.println("nRF24L01+ Radio Initialized.");
  Serial.println("Ready to send/receive data.");
}

void loop()
{
  // 0. --- Button Input Handling (Run every loop) ---
  static unsigned long lastAPress = 0;
  static unsigned long lastBPress = 0;
  const long debounceDelay = 50; // Debounce time in milliseconds

  // Read buttons with debouncing logic
  bool aPressed = false;
  if (millis() - lastAPress > debounceDelay)
  {
    aPressed = (!digitalRead(BUTTON_A_PIN));
    lastAPress = millis();
  }

  bool bPressed = false;
  if (millis() - lastBPress > debounceDelay)
  {
    bPressed = (!digitalRead(BUTTON_B_PIN));
    lastBPress = millis();
  }

  // Logic: Enable on A press, Disable on B press
  // Use 'if' structure to ensure only one action triggers per loop cycle based on the debounced state.
  if (aPressed && !isSenderActive)
  {
    isSenderActive = true;
    Serial.println("\n[SYSTEM] Sender Activated by Button A.");
  }
  else if (bPressed && isSenderActive)
  {
    isSenderActive = false;
    Serial.println("\n[SYSTEM] Sender Deactivated by Button B.");
  }

  // 2. --- Sender Logic (Runs every 2 seconds, but only if active) ---
  static unsigned long lastSendTime = 0;
  const long interval = 2000;

  if (millis() - lastSendTime >= interval && isSenderActive) // Only run if time elapsed AND sender is active
  {
    lastSendTime = millis();

    // Data to transmit
    char text[32] = "Hello from nRF!";

    // Start transmission
    const char pipeName[] = "TEST_PIPE";
    radio.openWritingPipe((uint8_t *)pipeName);

    // Send the data
    bool success = radio.write(&text, sizeof(text));

    if (success)
    {
      Serial.println("\n--- Data sent successfully! ---");
    }
    else
    {
      Serial.println("\n!!! Transmitting !!!");
    }

    delay(500); // Delay for stability
  }
}