#include <algorithm> // Standard C++ sorting
#include <vector>    // Optional, but good for dynamic arrays
#include <Arduino.h>
#include <WiFi.h>  
#include <Wire.h>
#include <SSD1306Wire.h>
#include <lmic.h>
#include <hal/hal.h>
#include <SPI.h>
#include <CayenneLPP.h>

// ==========================================
// CONFIGURATION
// ==========================================

// --- Pins ---
// TTGO LoRa32 V1 specific
#define LED_GREEN 25  // Note: On some boards this is Pin 2
#define OLED_SDA 21
#define OLED_SCL 22
#define LORA_SCK 5
#define LORA_MISO 19
#define LORA_MOSI 27
#define LORA_CS 18
#define LORA_RST 23
#define LORA_DIO0 26
#define LORA_DIO1 33
#define LORA_DIO2 32

// JSN-SR04T Sensor
#define TRIG_PIN 13  // Trigger pin (RX, yellow)  
#define ECHO_PIN 4   // Echo pin (TX, orange) 

// Battery (ADC)
#define BATTERY_PIN 35 
#define BATTERY_VOLTAGE_DIVIDER 2.0 

// --- Settings ---
const bool TEST_MODE = true;    // Enable test mode with hardcoded values
const int DEEP_SLEEP_SECONDS = TEST_MODE ? 30 : 900;  // 30s for testing, 900s (15 min) for production
#define SENSOR_ID 1

// --- LoRaWAN ABP Credentials (MSB) ---
// COPY THESE FROM TTN CONSOLE -> DEVICE -> EXPANDED OVERVIEW
static const u4_t DEVADDR = 0x260BC04A; // <--- CHANGE THIS
static const u1_t PROGMEM NWKSKEY[16] = { 0x3E, 0x2C, 0x4A, 0x82, 0x9E, 0xFF, 0x71, 0x34, 0x5B, 0x76, 0x5B, 0xFD, 0x78, 0x2A, 0x6D, 0x63 }; // <--- CHANGE THIS
static const u1_t PROGMEM APPSKEY[16] = { 0xA7, 0x78, 0x7B, 0x2A, 0x2C, 0xDD, 0x67, 0x5A, 0x14, 0x1E, 0x5A, 0xBD, 0xF1, 0xEB, 0x8C, 0xEE }; // <--- CHANGE THIS

// ==========================================
// GLOBAL OBJECTS & VARIABLES
// ==========================================

SSD1306Wire display(0x3c, OLED_SDA, OLED_SCL);
CayenneLPP lpp(51);
static osjob_t sendjob;

// RTC Memory (Survives Deep Sleep)
RTC_DATA_ATTR int bootCount = 0;
RTC_DATA_ATTR uint32_t lastTxSeqno = 0;

// Variables
float waterLevel = 0.0;
float voltage = 0.0;

// LMIC Pin Mapping
const lmic_pinmap lmic_pins = { 
  .nss = LORA_CS, 
  .rxtx = LMIC_UNUSED_PIN, 
  .rst = LORA_RST, 
  .dio = { LORA_DIO0, LORA_DIO1, LORA_DIO2 } 
};

// Empty callbacks for ABP
void os_getArtEui (u1_t* buf) { }
void os_getDevEui (u1_t* buf) { }
void os_getDevKey (u1_t* buf) { }

// ==========================================
// HELPER FUNCTIONS
// ==========================================

void displayUpdate(String line1, String line2) {
  display.clear();
  display.setFont(ArialMT_Plain_10);
  display.drawString(0, 0, "Water Monitor #" + String(SENSOR_ID));
  display.drawString(0, 15, "Boot: " + String(bootCount));
  display.drawString(0, 30, line1);
  display.drawString(0, 45, line2);
  display.display();
}

float getBatteryVoltage() {
  // Take multiple samples for stability
  float total = 0;
  for(int i=0; i<10; i++) {
    total += analogRead(BATTERY_PIN);
    delay(10);
  }
  float raw = total / 10.0;
  // Calibrate 3.3V reference and divider
  return (raw / 4095.0) * 3.3 * BATTERY_VOLTAGE_DIVIDER; 
}

float getWaterLevel() {
  Serial.println(F("[SENSOR] Measuring..."));
  
  const int targetValid = 5;
  const int maxAttempts = 20;
  float validMeasurements[targetValid]; // Raw array
  int validCount = 0;
  
  // 1. Collect Data
  for (int i = 0; i < maxAttempts && validCount < targetValid; i++) {
    digitalWrite(TRIG_PIN, LOW);
    delayMicroseconds(2);
    digitalWrite(TRIG_PIN, HIGH);
    delayMicroseconds(10);
    digitalWrite(TRIG_PIN, LOW);
    
    long duration = pulseIn(ECHO_PIN, HIGH, 50000); 
    
    if (duration > 0) {
      float dist = duration * 0.0343 / 2.0;
      if (dist > 2 && dist < 800) { 
         validMeasurements[validCount] = dist;
         validCount++;
         delay(50); 
      }
    }
  }

  if (validCount == 0) return 0.0; // Error

  // 2. SORTING - The Clean Way (std::sort)
  std::sort(validMeasurements, validMeasurements + validCount);

  // 3. Get Median
  float distance;
  if (validCount % 2 == 0) {
    // If even number of samples, average the two middle ones
    distance = (validMeasurements[validCount/2 - 1] + validMeasurements[validCount/2]) / 2.0;
  } else {
    // If odd, take the middle one
    distance = validMeasurements[validCount/2];
  }

  Serial.printf("[SENSOR] Median Distance: %.2f cm (Samples: %d)\n", distance, validCount);

  return distance;
}

void goToDeepSleep() {
  Serial.println(F("[SLEEP] Saving state and sleeping..."));
  
  // Save LoRaWAN Sequence Number
  lastTxSeqno = LMIC.seqnoUp;
  
  Serial.printf("[SLEEP] Going to sleep for %d seconds...\n", DEEP_SLEEP_SECONDS);
  Serial.printf("[SLEEP] Saved SeqNo: %d\n", lastTxSeqno);
  Serial.flush(); // Ensure message is sent before sleep
  
  display.displayOff();
  digitalWrite(LED_GREEN, LOW);
  
  esp_sleep_enable_timer_wakeup(DEEP_SLEEP_SECONDS * 1000000ULL);
  esp_deep_sleep_start();
}

void do_send(osjob_t* j) {
  // Check if there is not a current TX/RX job running
  if (LMIC.opmode & OP_TXRXPEND) {
    Serial.println(F("[LORA] OP_TXRXPEND, not sending"));
  } else {
    // Display values before sending
    Serial.println(F("=== SENDING DATA ==="));
    Serial.printf("Water Level: %.2f cm\n", waterLevel);
    Serial.printf("Battery Voltage: %.2f V\n", voltage);
    
    // Prepare Payload
    lpp.reset();
    lpp.addAnalogInput(1, waterLevel);
    lpp.addAnalogInput(2, voltage);
    
    Serial.printf("Payload size: %d bytes\n", lpp.getSize());
    
    // Send
    LMIC_setTxData2(1, lpp.getBuffer(), lpp.getSize(), 0);
    Serial.println(F("[LORA] Packet queued"));
    displayUpdate("Sending...", "Lvl: " + String(waterLevel) + "cm");
  }
}

void onEvent(ev_t ev) {
  Serial.print(F("[LORA] Event: "));
  Serial.println(ev);
  switch(ev) {
    case EV_TXCOMPLETE:
      Serial.println(F("[LORA] EV_TXCOMPLETE"));
      if (LMIC.txrxFlags & TXRX_ACK)
        Serial.println(F("[LORA] Received ack"));
      if (LMIC.dataLen) {
        Serial.print(F("[LORA] Received "));
        Serial.print(LMIC.dataLen);
        Serial.println(F(" bytes"));
      }
      displayUpdate("Sent!", "Going to Sleep...");
      delay(500); // Allow display to render
      goToDeepSleep();
      break;
    case EV_TXSTART:
      Serial.println(F("[LORA] EV_TXSTART - Transmitting..."));
      break;
    case EV_JOIN_FAILED:
      Serial.println(F("[LORA] EV_JOIN_FAILED"));
      break;
    case EV_REJOIN_FAILED:
      Serial.println(F("[LORA] EV_REJOIN_FAILED"));
      break;
    default:
      Serial.println(F("[LORA] Unknown event"));
      break;
  }
}

// ==========================================
// SETUP & LOOP
// ==========================================

void setup() {
  Serial.begin(115200);
  delay(100); // Allow serial to initialize
  
  // Check wake reason
  esp_sleep_wakeup_cause_t wakeup_reason = esp_sleep_get_wakeup_cause();
  Serial.println(F("\n=== WAKE UP ==="));
  switch(wakeup_reason) {
    case ESP_SLEEP_WAKEUP_TIMER:
      Serial.println(F("[WAKE] Timer wakeup (Deep Sleep worked!)"));
      break;
    case ESP_SLEEP_WAKEUP_EXT0:
      Serial.println(F("[WAKE] External RTC_IO wakeup"));
      break;
    default:
      Serial.println(F("[WAKE] Power on or reset"));
      break;
  }
  
  // Hardware Init
  pinMode(LED_GREEN, OUTPUT);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  
  // Battery
  analogReadResolution(12);
  
  // Display
  display.init();
  display.flipScreenVertically();
  display.setFont(ArialMT_Plain_10);
  
  // Increment Boot Count
  bootCount++;
  Serial.printf("[BOOT] Number: %d\n", bootCount);

  // 1. Measure Sensors
  if (TEST_MODE) {
    voltage = 9.87;
    waterLevel = 123.4;
    Serial.println(F("[TEST MODE] Using test data"));
  } else {
    voltage = getBatteryVoltage();
    waterLevel = getWaterLevel();
  }
  
  displayUpdate("Lvl: " + String(waterLevel) + " cm", "Bat: " + String(voltage) + " V");

  // 2. Setup LoRaWAN
  Serial.println(F("\n=== LoRaWAN SETUP ==="));
  os_init();
  LMIC_reset();

  uint8_t appskey[sizeof(APPSKEY)];
  uint8_t nwkskey[sizeof(NWKSKEY)];
  memcpy_P(appskey, APPSKEY, sizeof(APPSKEY));
  memcpy_P(nwkskey, NWKSKEY, sizeof(NWKSKEY));
  
  Serial.printf("[LORA] DevAddr: 0x%08X\n", DEVADDR);
  Serial.print(F("[LORA] NwkSKey: "));
  for (int i = 0; i < 16; i++) {
    Serial.printf("%02X", nwkskey[i]);
  }
  Serial.println();
  Serial.print(F("[LORA] AppSKey: "));
  for (int i = 0; i < 16; i++) {
    Serial.printf("%02X", appskey[i]);
  }
  Serial.println();
  
  LMIC_setSession(0x13, DEVADDR, nwkskey, appskey);
  
  // Restore Sequence Number (Crucial for ABP Deep Sleep)
  LMIC.seqnoUp = lastTxSeqno;
  Serial.printf("[LORA] Restored SeqNo: %d\n", lastTxSeqno);

  // EU868 Configuration
  LMIC_setClockError(MAX_CLOCK_ERROR * 1 / 100);
  LMIC_setLinkCheckMode(0);
  LMIC.dn2Dr = DR_SF9;
  LMIC_setDrTxpow(DR_SF7, 14);

  // 3. Send Data
  do_send(&sendjob);
}

void loop() {
  os_runloop_once();
}