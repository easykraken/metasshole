// #include <Arduino.h>
// #include "RF24.h"
// #include <SPI.h>
// // #include <ezButton.h>
// #include <WiFi.h>
// #include "esp_random.h"

// SPIClass *sp = nullptr;
// SPIClass *hp = nullptr;

// RF24 radio(16, 15, 16000000);  // HSPI
// RF24 radio1(22, 21, 16000000); // VSPI

// unsigned int flag = 0;
// unsigned int flagv = 0;
// int ch = 45;
// int ch1 = 45;

// #define BEHAVIOR_MODE 2
// // ezButton toggleSwitch(33);

// void two()
// {
//   if (flagv == 0)
//     ch1 += 4;
//   else
//     ch1 -= 4;
//   if (flag == 0)
//     ch += 2;
//   else
//     ch -= 2;

//   if ((ch1 > 79) && (flagv == 0))
//     flagv = 1;
//   else if ((ch1 < 2) && (flagv == 1))
//     flagv = 0;

//   if ((ch > 79) && (flag == 0))
//     flag = 1;
//   else if ((ch < 2) && (flag == 1))
//     flag = 0;

//   radio.setChannel(ch);
//   radio1.setChannel(ch1);
//   Serial.printf("SWEEP: ch=%d ch1=%d\n", ch, ch1);
// }

// void one()
// {
//   radio1.setChannel(random(80));
//   radio.setChannel(random(80));
//   delayMicroseconds(random(60));
//   Serial.printf("HOP: ch=%d ch1=%d\n", radio.getChannel(), radio1.getChannel());
// }

// void initSP()
// {
//   sp = new SPIClass(VSPI);
//   sp->begin();
//   if (radio1.begin(sp))
//   {
//     Serial.println("SP Started !!!");
//     radio1.setAutoAck(false);
//     radio1.stopListening();
//     radio1.setRetries(0, 0);
//     radio1.setPALevel(RF24_PA_MAX, true);
//     radio1.setDataRate(RF24_2MBPS);
//     radio1.setCRCLength(RF24_CRC_DISABLED);
//     radio1.printPrettyDetails();
//     radio1.startConstCarrier(RF24_PA_MAX, ch1);
//   }
//   else
//   {
//     Serial.println("SP couldn't start !!!");
//   }
// }

// void initHP()
// {
//   hp = new SPIClass(HSPI);
//   hp->begin();
//   if (radio.begin(hp))
//   {
//     Serial.println("HP Started !!!");
//     radio.setAutoAck(false);
//     radio.stopListening();
//     radio.setRetries(0, 0);
//     radio.setPALevel(RF24_PA_MAX, true);
//     radio.setDataRate(RF24_2MBPS);
//     radio.setCRCLength(RF24_CRC_DISABLED);
//     radio.printPrettyDetails();
//     radio.startConstCarrier(RF24_PA_MAX, ch);
//   }
//   else
//   {
//     Serial.println("HP couldn't start !!!");
//   }
// }

// void setup()
// {
//   Serial.begin(115200);
//   WiFi.mode(WIFI_OFF); // Safely frees RAM on HUZZAH32
//   // toggleSwitch.setDebounceTime(50); // Removed

//   initHP();
//   initSP();

//   randomSeed(esp_random()); // Hardware entropy
// }

// void loop()
// {
// #if BEHAVIOR_MODE == 2
//   two();
// #else
//   one();
// #endif
//   delay(2); // Allow NRF24 SPI register update to settle
// }


#include <Adafruit_NeoPixel.h>

// Define the NeoPixel pin and number of pixels
#define PIN_NEO_PIXEL 0      // Pin 0 for the onboard NeoPixel on many Adafruit ESP32 boards
#define PIXEL_COUNT 1        // There is one onboard NeoPixel

// Parameter 1 = number of pixels in strip
// Parameter 2 = Arduino pin number (most boards use 0)
// Parameter 3 = pixel type flags, add NEO_KHZ800 (800 KHz) or NEO_KHZ400 (400 KHz) as appropriate
Adafruit_NeoPixel pixels(PIXEL_COUNT, PIN_NEO_PIXEL, NEO_GRB + NEO_KHZ800);

void setup() {
  // Initialize serial communication
  Serial.begin(115200);
  // Initialize the NeoPixel strip object
  pixels.begin();
  // Set the brightness (optional, 0-255)
  //pixels.setBrightness(50); // Set brightness to ~20% (50/255)
  // Turn off all pixels initially
  pixels.show();
}

void loop() {
  // Set the first pixel (index 0) to red (R, G, B)
  pixels.setPixelColor(0, pixels.Color(0, 255, 200));
  pixels.show();   // Update the NeoPixel to show the color
  delay(500);      // Wait for 500 milliseconds

  // Turn the pixel off
  pixels.clear();  // Set all pixel colors to off
  pixels.show();   // Update the NeoPixel
  delay(500);      // Wait for 500 milliseconds
}