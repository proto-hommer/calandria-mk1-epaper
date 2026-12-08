#pragma once

// Waveshare ESP32-S3-ePaper-1.54, no touch. Wio-SX1262 is hand-wired.
// The microSD pads are the radio. Nothing here may start an SD card.

// GPS: u-blox NEO-6M on the touch connector (this board has no touch). No standby or reset line.
#define HAS_GPS 1
#define GPS_RX_PIN 21 // touch pin 2 (EPD_TP_INT), GPS TX -> ESP RX
#define GPS_TX_PIN 7  // touch pin 3 (EPD_TP_RST), ESP TX -> GPS RX
#define GPS_THREAD_INTERVAL 50
// With a fix the GPS position is ours; the phone's only fills in without one (PositionModule.cpp)
#define PHONE_POSITION_ONLY_WITHOUT_GPS_FIX

#define USE_SX1262

#define LORA_SCK 1
#define LORA_MISO 44
#define LORA_MOSI 43
#define LORA_CS 2
#define LORA_RESET 41
#define LORA_DIO1 39

#define SX126X_CS LORA_CS
#define SX126X_DIO1 LORA_DIO1
#define SX126X_BUSY 40
#define SX126X_RESET LORA_RESET
// DIO2 is the chip RF switch. RXEN is the RF_SW wire on GPIO3. DIO3 is the 1.8 V TCXO.
#define SX126X_DIO2_AS_RF_SWITCH
#define SX126X_RXEN 3
#define SX126X_TXEN RADIOLIB_NC
#define SX126X_DIO3_TCXO_VOLTAGE 1.8

#define PIN_EINK_CS 11
#define PIN_EINK_DC 10
#define PIN_EINK_RES 9
#define PIN_EINK_BUSY 8
#define PIN_EINK_SCLK 12
#define PIN_EINK_MOSI 13
#define PIN_EINK_EN 6
// PMOS on the panel rail, active low. The panel refreshes with GPIO6 held low.
#define EINK_EN_ACTIVE LOW

#define BUTTON_PIN 0
#define BUTTON_NEED_PULLUP

// EC11 rotary encoder, soldered to the pads of the removed ES8311 codec (unused I2S lines
// MCLK/LRCK/SCLK); audio is disabled so nothing else drives them. All active low,
// read with the internal pull-ups. Never move these to GPIO19/20 (USB D-/D+).
// A board wired the pre-1.0 way (A on pad 6, button on pad 2) builds with -D ENCODER_PIN_A=15 -D ENCODER_PIN_PRESS=14.
#ifndef ENCODER_PIN_A
#define ENCODER_PIN_A 14
#endif
#ifndef ENCODER_PIN_B
#define ENCODER_PIN_B 38
#endif
#ifndef ENCODER_PIN_PRESS
#define ENCODER_PIN_PRESS 15
#endif

// On-screen keyboard: accumulate encoder turns and redraw only this long after the last
// click, so the slow e-paper refreshes once per burst instead of once per key.
#define ENCODER_KEYBOARD_COALESCE_MS 200

#define I2C_SDA 47
#define I2C_SCL 48
#define PCF85063_RTC 0x51
#define HAS_RTC 1

// GPIO4 is ADC1 channel 3. Divider is 200K/200K.
#define BATTERY_PIN 4
#define ADC_CHANNEL ADC_CHANNEL_3
#define ADC_MULTIPLIER 2.0
// The stock curve calls 4.19 V full, a voltage a cell only shows while the charger holds it there.
// Once the ETA6098 ends the charge, a full cell rests near 4.15 V and reads a little lower under the
// board's own load: stuck at 97 %. Full here is 4.14 V; the rest of the curve is the stock one.
#define OCV_ARRAY 4140, 4050, 3990, 3890, 3800, 3720, 3630, 3530, 3420, 3300, 3100
// No VBUS sense pin (the ETA6098 STAT only drives the LED). Without this, "USB / charging" is
// guessed as battery > 4.20 V, which a full, calibrated cell (target 4.19 V) crosses on noise:
// "charging" forever, on battery too. Ask the native USB port instead (sees a USB host: a PC or
// phone; a dumb wall charger reads as unplugged).
#define USB_HOST_PWR_DETECT

// Battery power latch (CLAUDE.md section 4). HIGH keeps VBAT connected to VSYS after PWR is
// released; LOW is a real power-off. Driven + hold-latched in variant.cpp.
#define BAT_CONTROL_PIN 17
// PWR button, active LOW (10K pull-up to 3V3). Hold it to shut down (variant.cpp).
#define BAT_KEY_PIN 18
// Shut down on USB the board stays powered and only deep-sleeps (the latch release cuts nothing): PWR, not
// BOOT, wakes it, as on battery where PWR is what powers it up. GPIO18 is an RTC pad, so ext1 can arm it.
#define DEEP_SLEEP_WAKE_PIN BAT_KEY_PIN
