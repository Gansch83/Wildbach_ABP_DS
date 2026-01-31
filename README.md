# Water Level Monitor - LoRaWAN with ABP & Deep Sleep

ESP32-based water level monitoring system with LoRaWAN connectivity using ABP (Activation By Personalization) and deep sleep for extended battery life.

## Hardware Requirements

- **TTGO LoRa32 V1** board (ESP32 + SX1276)
- **JSN-SR04T** ultrasonic water level sensor
- **SSD1306** OLED display (128x64)
- Battery with voltage divider (ADC reading)

## Pin Configuration

### LoRa Module
| Pin | GPIO | Function |
|-----|------|----------|
| SCK | 5 | SPI Clock |
| MISO | 19 | SPI MISO |
| MOSI | 27 | SPI MOSI |
| CS | 18 | Chip Select |
| RST | 23 | Reset |
| DIO0 | 26 | Interrupt 0 |
| DIO1 | 33 | Interrupt 1 |
| DIO2 | 32 | Interrupt 2 |

### Peripherals
| Component | Pin | GPIO | Notes |
|-----------|-----|------|-------|
| OLED SDA | SDA | 21 | I2C Data |
| OLED SCL | SCL | 22 | I2C Clock |
| LED Green | LED | 25 | Status indicator |
| Sensor TRIG | TRIG | 13 | Trigger (Yellow/RX) |
| Sensor ECHO | ECHO | 4 | Echo (Orange/TX) |
| Battery ADC | ADC | 35 | Voltage monitoring |

## Configuration

### Sensor Settings

```cpp
const bool TEST_MODE = true;             // true = test mode, false = production
const int DEEP_SLEEP_SECONDS = TEST_MODE ? 30 : 900;  // Auto: 30s (test) or 900s (production)
#define SENSOR_ID 1                      // Device identifier
#define BATTERY_VOLTAGE_DIVIDER 2.0      // ADC calibration
```

### LoRaWAN Credentials (ABP Mode)

Configure these values from your TTN (The Things Network) console:

```cpp
static const u4_t DEVADDR = 0x260BC04A;
static const u1_t PROGMEM NWKSKEY[16] = { 0x3E, 0x2C, ... };
static const u1_t PROGMEM APPSKEY[16] = { 0xA7, 0x78, ... };
```

### Test Mode

Toggle between test and production mode with a single variable:

```cpp
const bool TEST_MODE = true;  // Set to false for production
```

**Test mode features:**
- Uses hardcoded sensor values (Battery: 9.87V, Distance: 123.4 cm)
- Deep sleep: 30 seconds
- No actual sensor measurements
- Ideal for testing LoRaWAN connectivity

**Production mode:**
- Reads real sensor values
- Deep sleep: 900 seconds (15 minutes)
- Full sensor measurement with median filtering
- Optimized for battery life

## Code Structure

### Main Functions

#### `setup()`
Initialization sequence:
1. Detect and log wake reason (timer, reset, or power-on)
2. Configure hardware pins and peripherals
3. Initialize OLED display
4. Measure sensors (or use test data based on TEST_MODE)
5. Display LoRaWAN credentials for verification
6. Setup LoRaWAN session (ABP)
7. Restore frame counter from RTC memory
8. Send data packet

#### `loop()`
Runs LoRaWAN stack event processing (`os_runloop_once()`)

### Helper Functions

#### `getBatteryVoltage()`
```cpp
float getBatteryVoltage()
```
- Takes 10 ADC samples for stability
- Applies voltage divider calibration
- Returns voltage in volts

#### `getWaterLevel()`
```cpp
float getWaterLevel()
```
- Collects 5 valid ultrasonic measurements (max 20 attempts)
- Filters outliers (2-800 cm range)
- Sorts measurements using `std::sort`
- Calculates median (handles even/odd sample counts)
- **Returns raw distance in cm**

**Algorithm:**
1. Trigger ultrasonic pulse
2. Measure echo duration (50ms timeout)
3. Calculate distance: `duration * 0.0343 / 2.0`
4. Sort valid measurements
5. Extract median value
6. Return distance

#### `displayUpdate(line1, line2)`
```cpp
void displayUpdate(String line1, String line2)
```
Updates OLED display with:
- Device ID and boot count (header)
- Two custom text lines
- Persistent across function calls

#### `goToDeepSleep()`
```cpp
void goToDeepSleep()
```
- Saves LoRaWAN sequence number to RTC memory
- Logs sleep duration and saved frame counter
- Powers down display
- Enters deep sleep for configured duration
- Preserves `bootCount` and `lastTxSeqno` in RTC_DATA_ATTR

#### `do_send(osjob_t* j)`
```cpp
void do_send(osjob_t* j)
```
- Logs sensor values before transmission
- Prepares CayenneLPP payload:
  - Channel 1: Distance (analog input)
  - Channel 2: Battery voltage (analog input)
- Displays payload size for debugging
- Queues packet for transmission
- Updates display with status

#### `onEvent(ev_t ev)`
```cpp
void onEvent(ev_t ev)
```
LoRaWAN event handler with detailed logging:
- Logs all event types and numbers
- `EV_TXSTART`: Transmission started
- `EV_TXCOMPLETE`: Transmission successful → enter deep sleep
- `EV_JOIN_FAILED`: OTAA join failed (not used in ABP)
- `EV_REJOIN_FAILED`: Rejoin failed
- Displays acknowledgment and downlink data if received

## Data Flow

```
Boot → Wake Reason → Measure Sensors → Setup LoRaWAN → Send Data → Wait for TX → Deep Sleep
  ↑                                                                                    ↓
  └──────────────────── Wake after configured time ──────────────────────────────────┘
```

## RTC Memory Persistence

Variables that survive deep sleep:
- `bootCount`: Number of wake cycles
- `lastTxSeqno`: LoRaWAN frame counter (critical for ABP)

**Why frame counter persistence matters:**
ABP mode doesn't use join procedures. The network expects sequential frame counters. Without persistence, duplicate frame counters would cause packet rejection.

## Dependencies

```ini
lib_deps = 
    mcci-catena/MCCI LoRaWAN LMIC library@^4.1.1
    electroniccats/CayenneLPP@^1.5.0
    thingpulse/ESP8266 and ESP32 OLED driver for SSD1306 displays@^4.4.0
```

## LoRaWAN Configuration

- **Mode**: ABP (Activation By Personalization)
- **Region**: EU868
- **Data Rate**: SF7 (uplink), SF9 (downlink)
- **TX Power**: 14 dBm
- **Port**: 1
- **Confirmed Messages**: Disabled

## Payload Format (CayenneLPP)

| Channel | Type | Data | Unit |
|---------|------|------|------|
| 1 | Analog Input | Distance (raw sensor reading) | cm |
| 2 | Analog Input | Battery Voltage | V |

## Serial Monitor Output

Expected log sequence:
```
=== WAKE UP ===
[WAKE] Timer wakeup (Deep Sleep worked!)
[BOOT] Number: 2
[TEST MODE] Using test data

=== LoRaWAN SETUP ===
[LORA] DevAddr: 0x260BC04A
[LORA] NwkSKey: 3E2C4A829EFF71345B765BFD782A6D63
[LORA] AppSKey: A7787B2A2CDD675A141E5ABDF1EB8CEE
[LORA] Restored SeqNo: 1

=== SENDING DATA ===
Water Level: 123.40 cm
Battery Voltage: 9.87 V
Payload size: 8 bytes
[LORA] Packet queued
[LORA] Event: 17
[LORA] EV_TXSTART - Transmitting...
[LORA] Event: 10
[LORA] EV_TXCOMPLETE
[SLEEP] Saving state and sleeping...
[SLEEP] Going to sleep for 30 seconds...
[SLEEP] Saved SeqNo: 2
```

**Wake Reasons:**
- `[WAKE] Power on or reset` - First boot or manual reset
- `[WAKE] Timer wakeup (Deep Sleep worked!)` - Woke from deep sleep successfully
- `[WAKE] External RTC_IO wakeup` - External interrupt (not used)

## Troubleshooting

### Device Transmits but TTN Shows No Data

**Check Serial Monitor for:**
- `EV_TXSTART` and `EV_TXCOMPLETE` confirm transmission is working
- Verify DevAddr and Keys match TTN Console exactly

**Common fixes:**

1. **No Gateway Coverage** (most common)
   - Check https://ttnmapper.org for nearby gateways
   - Gateways should be within 2-5 km for reliable connection
   - Indoor/outdoor placement significantly affects range

2. **Frame Counter Mismatch** (ABP mode issue)
   - TTN Console → Device → General Settings
   - Disable "Frame counter checks" or enable "Skip payload crypto check"
   - **This is the most common issue with ABP + deep sleep**
   - Production deployments should handle frame counters properly

3. **Verify TTN Configuration**
   - Device address: `260BC04A`
   - Keys in **MSB format** (not LSB)
   - Activation: **ABP** (not OTAA)
   - Region: Europe 863-870 MHz
   - LoRaWAN version: MAC V1.0.2 or V1.0.3

### No LoRaWAN Transmission
- Verify DEVADDR, NWKSKEY, APPSKEY are correct
- Check antenna connection
- Ensure gateway coverage

### Sensor Reading Errors
- Check JSN-SR04T power (5V required)
- Verify TRIG/ECHO pin connections
- Ensure sensor has clear line of sight
- Check serial monitor for distance values
- Valid range: 2-800 cm

### Deep Sleep Issues
- Frame counter reset indicates ABP session loss
- RTC memory corruption (rare hardware issue)
- Monitor `lastTxSeqno` restoration in logs
- Check wake reason: should show "Timer wakeup" after first boot

**Test Deep Sleep:**
1. Set `TEST_MODE = true` (enables 30-second sleep cycles)
2. Watch boot count increment: 1, 2, 3...
3. Verify wake reason changes to "Timer wakeup"
4. Time between boots should be ~30 seconds
5. Set `TEST_MODE = false` for production (15-minute cycles)

### Display Not Working
- Check I2C address (0x3C default)
- Verify SDA/SCL connections
- Test with I2C scanner
- Some TTGO boards use different pins

## Build & Upload

Using PlatformIO:
```bash
pio run --target upload
pio device monitor
```

Or use VS Code PlatformIO extension:
- Click Upload button
- Click Monitor button
- Or use Ctrl+Alt+U (upload) and Ctrl+Alt+S (monitor)

## Power Consumption

Typical current draw:
- **Deep sleep**: ~15-20 µA
- **Active (measuring)**: ~80-120 mA
- **Transmitting**: ~120-140 mA

With 15-minute intervals:
- Active time: ~5-10 seconds per cycle
- Sleep time: ~890 seconds per cycle
- Average current: ~500-800 µA (estimated)
- Battery life depends on capacity and environmental factors

## Best Practices

1. **Always test with TEST_MODE first** to verify connectivity without waiting 15 minutes between transmissions
2. **Disable frame counter validation in TTN** during initial testing
3. **Monitor serial output** for at least 2-3 wake cycles to verify stability
4. **Check gateway coverage** before deployment
5. **Use proper antenna** - improper antenna can damage the LoRa module
6. **Waterproof enclosure** for outdoor deployments
7. **Solar panel** recommended for long-term battery-powered installations

## License

Project developed for wildbach/water monitoring applications.

## Version History

- **Current**: Comprehensive diagnostic logging, auto sleep duration based on TEST_MODE
- Added: Wake reason detection and detailed LoRaWAN event logging
- Added: Sensor value output before transmission for debugging
- Added: TEST_MODE boolean with automatic sleep time adjustment
- Added: Raw distance measurement (no water level calculation)
- Added: ABP deep sleep with frame counter persistence
- Added: Battery voltage monitoring
- Initial: Basic LoRaWAN water level sensor

## Support

For issues and questions:
- Check serial monitor output first
- Verify TTN Console configuration
- Test with TEST_MODE enabled
- Ensure gateway coverage exists
