// Based on blue-noise by Delivers (https://github.com/Delivers/bluenoise)
// Copyright 2024 Delivers
// Modifications Copyright 2026 Mechaneyes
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
#include "RF24.h"
#include <SPI.h>
// #include <ezButton.h>
#include <WiFi.h>
#include "esp_random.h"

SPIClass *sp = nullptr;
SPIClass *hp = nullptr;

RF24 radio(16, 15, 16000000);  // HSPI
RF24 radio1(22, 21, 16000000); // VSPI

unsigned int flag = 0;
unsigned int flagv = 0;
int ch = 45;
int ch1 = 45;

#define BEHAVIOR_MODE 2
// ezButton toggleSwitch(33);

void two()
{
  if (flagv == 0)
    ch1 += 4;
  else
    ch1 -= 4;
  if (flag == 0)
    ch += 2;
  else
    ch -= 2;

  if ((ch1 > 79) && (flagv == 0))
    flagv = 1;
  else if ((ch1 < 2) && (flagv == 1))
    flagv = 0;

  if ((ch > 79) && (flag == 0))
    flag = 1;
  else if ((ch < 2) && (flag == 1))
    flag = 0;

  radio.setChannel(ch);
  radio1.setChannel(ch1);
  Serial.printf("SWEEP: ch=%d ch1=%d\n", ch, ch1);
}

void one()
{
  radio1.setChannel(random(80));
  radio.setChannel(random(80));
  delayMicroseconds(random(60));
  Serial.printf("HOP: ch=%d ch1=%d\n", radio.getChannel(), radio1.getChannel());
}

void initSP()
{
  sp = new SPIClass(VSPI);
  sp->begin();
  if (radio1.begin(sp))
  {
    Serial.println("SP Started !!!");
    radio1.setAutoAck(false);
    radio1.stopListening();
    radio1.setRetries(0, 0);
    radio1.setPALevel(RF24_PA_MAX, true);
    radio1.setDataRate(RF24_2MBPS);
    radio1.setCRCLength(RF24_CRC_DISABLED);
    radio1.printPrettyDetails();
    radio1.startConstCarrier(RF24_PA_MAX, ch1);
  }
  else
  {
    Serial.println("SP couldn't start !!!");
  }
}

void initHP()
{
  hp = new SPIClass(HSPI);
  hp->begin();
  if (radio.begin(hp))
  {
    Serial.println("HP Started !!!");
    radio.setAutoAck(false);
    radio.stopListening();
    radio.setRetries(0, 0);
    radio.setPALevel(RF24_PA_MAX, true);
    radio.setDataRate(RF24_2MBPS);
    radio.setCRCLength(RF24_CRC_DISABLED);
    radio.printPrettyDetails();
    radio.startConstCarrier(RF24_PA_MAX, ch);
  }
  else
  {
    Serial.println("HP couldn't start !!!");
  }
}

void setup()
{
  Serial.begin(115200);
  WiFi.mode(WIFI_OFF); // Safely frees RAM on HUZZAH32
  // toggleSwitch.setDebounceTime(50); // Removed

  initHP();
  initSP();

  randomSeed(esp_random()); // Hardware entropy
}

void loop()
{
#if BEHAVIOR_MODE == 2
  two();
#else
  one();
#endif
  delay(2); // Allow NRF24 SPI register update to settle
}