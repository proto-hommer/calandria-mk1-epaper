// Calandria MK2: Seeed XIAO ESP32S3 + Wio-SX1262 for XIAO (B2B connector).
// Based on variants/esp32s3/seeed_xiao_s3, with the L76K expansion-board bits removed.

// The root userPrefs.jsonc carries the MK1 boot logo (120x100, sized for its 200x200 e-paper). It does not
// fit a 128x64 OLED, so the MK2 drops it and shows the stock Meshtastic splash.
#undef USERPREFS_OEM_TEXT
#undef USERPREFS_OEM_IMAGE_WIDTH
#undef USERPREFS_OEM_IMAGE_HEIGHT
#undef USERPREFS_OEM_IMAGE_DATA
#undef USERPREFS_OEM_POWERED_BY
#undef USERPREFS_OEM_ALWAYS

// XIAO ESP32S3: user LED on GPIO21 (lit when LOW), BOOT button on GPIO0.
#define LED_POWER 21
#define LED_STATE_ON 0

#define BUTTON_PIN 0
#define BUTTON_NEED_PULLUP

// Battery: 18650 -> TP4056 -> switch -> BAT+, divider 200k/200k into D0 (GPIO1 = ADC1_CH0), ~10 uA.
// 4.2 V at the cell reads as 2.1 V at the pin, inside the default 12 dB attenuation range.
#define BATTERY_PIN 1
#define ADC_CHANNEL ADC_CHANNEL_0
#define ADC_MULTIPLIER 2.0
#define BATTERY_SENSE_RESOLUTION_BITS 12

// GPS: u-blox NEO-6M on D6/D7. No standby or reset line (GPIO1 is the battery divider).
#define HAS_GPS 1
#define GPS_RX_PIN 44 // D7, GPS TX -> ESP RX
#define GPS_TX_PIN 43 // D6, ESP TX -> GPS RX
#define GPS_THREAD_INTERVAL 50

// OLED (SSD1306 or SH1106, detected on the bus) on D4/D5.
#define I2C_SDA 5
#define I2C_SCL 6

// EC11 rotary encoder, internal pull-ups. Defaults applied by NodeDB on a fresh config.
#define ROTARY_A 2     // D1
#define ROTARY_B 3     // D2 (strapping pin, harmless with factory eFuses)
#define ROTARY_PRESS 4 // D3

// Wio-SX1262 for XIAO
#define USE_SX1262

#define LORA_MISO 8
#define LORA_SCK 7
#define LORA_MOSI 9
#define LORA_CS 41

#define LORA_RESET 42
#define LORA_DIO1 39

#define LORA_DIO2 38

#define SX126X_CS LORA_CS
#define SX126X_DIO1 LORA_DIO1
#define SX126X_BUSY 40
#define SX126X_RESET LORA_RESET

// DIO2 controls the antenna switch, the TCXO voltage comes from DIO3
#define SX126X_DIO2_AS_RF_SWITCH
#define SX126X_RXEN 38
#define SX126X_TXEN RADIOLIB_NC
#define SX126X_DIO3_TCXO_VOLTAGE 1.8
