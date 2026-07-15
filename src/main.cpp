#include <Arduino.h>
#include "RF24.h"

// --- CONFIGURATION & OBJECTS ---
const int CE_PIN = 27;
const int CSN_PIN = 27;
int COUNT = 0;

RF24 radio(CE_PIN, CSN_PIN);

void setup()
{
  // Initialize Serial communication
  Serial.begin(115200);
  while (!Serial) { 
    ; // Wait for serial port to connect
  }
  Serial.println("==========================================");
  Serial.println("nRF24L01+ Test Sketch Initialized.");

  // --- NRF24L01+ Setup --
  radio.begin(); // Initialize the radio hardware connection
  
  radio.setChannel(108);

  Serial.println("nRF24L01+ Radio Initialized.");
  Serial.println("Ready to send/receive data.");
}

void loop()
{
  // 1. --- Receiver Logic (MUST run every loop) ---
  char receivedText[32] = ""; 

  // Check if the radio is actively listening for packets
  if (radio.available()) {
    Serial.print("\n*** RECEIVED PACKET ***\n"); 
    // Read incoming data into our buffer
    radio.read(&receivedText, sizeof(receivedText));
    
    // --- COUNTER LOGIC ---
    COUNT++; // Increment the counter by 1

    Serial.print("Received: ");
    Serial.print(receivedText);     // Print the text received
    Serial.print(" | Packet #");    // Print a separator
    Serial.println(COUNT);          // Print the counter value and a new line
  }

  // 2. --- Sender Logic (Runs every 2 seconds) ---
  static unsigned long lastSendTime = 0;
  const long interval = 2000; 

  if (millis() - lastSendTime >= interval)
  {
    lastSendTime = millis();

    // Data to transmit
    char text[32] = "Hello from nRF!";

    // Start transmission
    const char pipeName[] = "TEST_PIPE";
    radio.openWritingPipe((uint8_t *)pipeName);
    
    // Send the data
    bool success = radio.write(&text, sizeof(text));

    if (success) {
      Serial.println("\n--- Data sent successfully! ---");
    } else {
      Serial.println("\n!!! Transmission failed. !!!");
    }

    delay(500); // Delay for stability
  }
}