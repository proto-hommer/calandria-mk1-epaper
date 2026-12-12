<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="img/calandriapp-logo-oscuro.svg">
    <source media="(prefers-color-scheme: light)" srcset="img/calandriapp-logo-claro.svg">
    <img alt="CalandriApp" src="img/calandriapp-logo-claro.svg" width="200">
  </picture>
</p>

# Calandria MK1 epaper: Meshtastic on Waveshare ESP32-S3-ePaper-1.54 + Wio-SX1262

*[Leer en español](README.es.md)*

[![Calandria](https://img.shields.io/github/v/release/proto-hommer/calandria-mk1-epaper?label=calandria&color=ff7a2f)](https://github.com/proto-hommer/calandria-mk1-epaper/releases/latest) (beta) | Meshtastic 2.8.3 | *powered by Meshtastic®*

**New to this?** Start with [If you're new here](#if-youre-new-here): what LoRa is, what a mesh network
is, what Meshtastic is, what the MK1 is and what you need to build it, and why it has its own version.

A custom Meshtastic variant for the **Waveshare ESP32-S3-ePaper-1.54** (V2, no touch) with a
**Seeed Wio-SX1262 for XIAO** LoRa module wired by hand. It uses InkHUD on the 1.54" e-paper and
adds an EC11 rotary encoder with its own UI: a home screen with four cards (messages, nodes,
heading and status), conversations, signal measurement, compasses, a radar of nearby nodes and WiFi.

> This is an unofficial community build, not supported by Meshtastic or Waveshare.
>
> **Beta.** Radio, display and encoder work and are used daily, and the basics no longer change.
> Some parts are still untested (mainly on battery). Next: an integrated **18650 battery with its
> TP4056 charger** and a **3D-printed enclosure**.
> Companion app: [CalandriApp](https://github.com/proto-hommer/calandriapp).

<p align="center"><img src="img/mk1-mk2.jpg" alt="The MK1 epaper and the MK2 together, with their antennas and the GPS" width="60%"/></p>
<p align="center"><i>The MK1 epaper (right) next to its sibling, the <a href="https://github.com/proto-hommer/calandria-mk2">MK2</a>.</i></p>

## If you're new here

If you have never heard of LoRa or Meshtastic, start here: in five minutes you will know what all this
is, what the MK1 is and what you need.

### The idea

Small radio devices called **nodes** that pass text messages and positions to each other **with no
internet, no cell signal and no subscription**. They are for trips to the countryside or the
mountains, for keeping a group in touch where there is no signal, or for when everything goes down.
The **Calandria MK1** is one of those nodes, pocket-sized and with a screen: you can use it on its own,
with the knob, or from your phone with [CalandriApp](https://github.com/proto-hommer/calandriapp).

### What LoRa is

**LoRa** (*Long Range*) is a way of transmitting by radio made to send **a little data very far, using
very little battery**. Think of a walkie-talkie that sends text messages instead of voice:

- **It reaches far:** 1 to 5 km in a city, 10 to 20 km with a clear view, and over 100 km between
  high hills. What matters most is how high the antenna is and what is in between.
- **It uses little power:** a node lasts days on a small battery.
- **It is slow:** it carries a short message (about 200 characters) or a position; no photos, audio or
  calls.
- **It is free to use:** it works on a radio band that needs no license or subscription. In Argentina
  that is 915 to 928 MHz, which Meshtastic calls the **ANZ** region (other countries use other bands).

On the MK1, the LoRa radio is the **Seeed Wio-SX1262** wired to the board (see [Wiring](#wiring)).

### What a mesh network is

*Mesh* means a net. A mesh network has no central tower and no company in the middle: **every node
repeats what it hears**, so a message hops from one node to the next until it arrives.

    You ───► node on a hill ───► a neighbour's node ───► your friend
                 1st hop               2nd hop

- Each repeat is a **hop**. A message makes at most 3 hops (it can be raised to 7).
- The more nodes around, the farther everything reaches. A fixed node on a roof or a hill (a
  **repeater**) helps everyone who can hear it.
- If a node goes off, the others keep repeating: there is no single point that brings it all down.

### What Meshtastic is

[Meshtastic](https://meshtastic.org) is a free, open project that turns cheap LoRa boards into nodes of
a mesh network. It has three parts: **the firmware** (the program that runs inside the node;
installing it is called **flashing**), **the network** (all Meshtastic nodes understand each other,
whoever owns them) and **the apps** that talk to the node (the official one and others, like
CalandriApp). Messages travel **encrypted**: there is a public channel (LongFast) and you can create
private channels with their own key.

**Meshtastic does not support the MK1's board out of the box**, and that is why this repository exists:
it is Meshtastic's firmware with a variant of its own for this board and an interface to drive it with
the knob.

### What you need

1. **The parts** in [Hardware](#hardware): the Waveshare ESP32-S3-ePaper-1.54 board, the Seeed
   Wio-SX1262 module with its antenna, the encoder and wires. A few wires have to be **soldered** (see
   [Wiring](#wiring)).
2. **Flash the firmware** from Chrome or Edge with the
   [Calandria Flasher](https://proto-hommer.github.io/calandria-flasher/): plug it in by USB and press a
   button. Nothing to install (more in [Flashing](#flashing-a-prebuilt-release)).
3. **The antenna always on** while it is powered: transmitting without an antenna can burn the radio.
4. **Optional, an Android phone** with [CalandriApp](https://github.com/proto-hommer/calandriapp): if the
   MK1 has no GPS (or no signal), the phone gives it its position; the app also sets up the group and edits the
   canned messages. It works with the official Meshtastic app too.
5. To talk to others, **they need a Meshtastic node too** (any node, not necessarily an MK1) on the same
   group.

### Words you will see

| Word | What it means |
|---|---|
| **Node** | Each radio device in the network. The MK1 is one. |
| **Hop** | Each time another node repeats your message. "Direct" = it heard you with nobody in between. |
| **Channel** | A chat "room" with its own key. The group is a private channel. |
| **Repeater** or **router** | A fixed node, placed high, that is there to repeat everyone else's messages. |
| **Role** | How a node behaves: handheld (client), repeater (router), base… |
| **RSSI** / **SNR** | How strong (dBm: −60 very strong, −120 at the limit) and how clean (dB: positive is good, below −15 at the limit) the signal arrived. |
| **Firmware** / **flashing** | The node's program / installing it. |
| **e-paper** | An "electronic ink" screen, like an e-reader's: readable in the sun, and it uses no power while it doesn't change. |
| **InkHUD** | Meshtastic's interface for e-paper screens, which the MK1's is built on. |
| **Encoder** | The knob: turn it to move, press it to choose. |
| **Beta** | Complete and used daily. It may still have bugs, but the basics no longer change. |

### The Calandria family and its versions

Calandria is a few projects used together, but each one works on its own and moves at its own pace:

| Project | What it is | Latest version |
|---|---|---|
| [**CalandriApp**](https://github.com/proto-hommer/calandriapp) | The Android app. Works with **any** Meshtastic node with Bluetooth. | [![app](https://img.shields.io/github/v/release/proto-hommer/calandriapp?label=&color=2ea44f)](https://github.com/proto-hommer/calandriapp/releases/latest) |
| **Calandria MK1 epaper** (this repository) | A handmade pocket node with an e-paper screen, and its firmware. | [![mk1](https://img.shields.io/github/v/release/proto-hommer/calandria-mk1-epaper?label=&color=ff7a2f)](https://github.com/proto-hommer/calandria-mk1-epaper/releases/latest) |
| [**Calandria MK2**](https://github.com/proto-hommer/calandria-mk2) | A handheld node with an OLED screen, GPS and a knob, on an 18650 battery. | [![mk2](https://img.shields.io/github/v/release/proto-hommer/calandria-mk2?include_prereleases&label=&color=ff7a2f)](https://github.com/proto-hommer/calandria-mk2/releases) |
| [**Calandria Flasher**](https://github.com/proto-hommer/calandria-flasher) | A web page that installs the MK1's firmware over USB, from Chrome or Edge. | [open](https://proto-hommer.github.io/calandria-flasher/) |
| [**calandria-datos**](https://github.com/proto-hommer/calandria-datos) | The terrain and city data the app uses to estimate range. | — |

**Why the MK1 has two numbers.** The firmware is **Meshtastic 2.8.3** with the Calandria changes on top.
So there are two versions: Meshtastic's (2.8.3), which is what the node reports to the apps, and the
**Calandria** one (the badge above), which counts our changes. CalandriApp reads both and tells you
whether the MK1 is up to date. The app and the MK1 don't depend on each other, so each one has its own
number.

Versions are **X.Y.Z**: **Z** goes up with fixes, **Y** with new features and **X** with a big change.
The MK1 reached **1.0** when it left **alpha** for **beta**, and GPS came in **1.1**; battery and
enclosure come in later versions. To update it, use the Calandria Flasher. The details of each version are in
[Versions](#versions).

## Hardware

| Part | Notes |
|---|---|
| Waveshare ESP32-S3-ePaper-1.54 **V2, no touch** | ESP32-S3-PICO-1-N8R8 (8 MB flash, 8 MB PSRAM), 200×200 e-paper |
| Seeed **Wio-SX1262 for XIAO** | 1.8 V TCXO on DIO3, DIO2 as RF switch |
| LoRa antenna for your region | **Always connect it before powering on.** Transmitting without an antenna can damage the SX1262 |
| Thin wire (enamelled wire works) | For the radio wiring |
| LiPo battery (optional) | Board's battery connector |
| EC11 rotary encoder with push button | 20 detents per turn |
| u-blox NEO-6M GPS, GY-GPS6MV2 board (optional) | On the touch connector. Without GPS, the phone gives the position |

The microSD slot is **not used**: its pads carry the radio signals. Leave it empty. The ES8311
audio codec is not used either. For the encoder, desolder the codec and wire the encoder to three
of the pads it leaves free.

Board schematic: [Waveshare wiki](https://www.waveshare.com/wiki/ESP32-S3-ePaper-1.54).

## Wiring

### LoRa module (required)

| SX1262 signal | ESP32-S3 GPIO | Where on the board |
|---|---|---|
| SCK | 1 | header J1 |
| NSS / CS | 2 | header J1 |
| MOSI | 43 | header J1 (TXD) |
| MISO | 44 | header J1 (RXD) |
| RF_SW (RXEN) | 3 | header J1 |
| DIO1 | 39 | microSD pad (CLK) |
| BUSY | 40 | microSD pad (D0) |
| RESET | 41 | microSD pad (CMD) |
| 3V3 / GND | — | header J1 |

Check the Wio-SX1262 pinout from Seeed to find each signal on the module.

### Rotary encoder

| Encoder pin | GPIO | ES8311 pad (codec removed) |
|---|---|---|
| A | 14 | 2 (I2S_MCLK) |
| B | 38 | 8 (I2S_LRCK) |
| Push button | 15 | 6 (I2S_SCLK) |
| Common + second button pin | GND | — |

It is needed to move around Inicio and its cards: BOOT alone only reaches the InkHUD menu.
Internal pull-ups are used, so no resistors are needed. If turning goes the wrong way, swap
`ENCODER_PIN_A` and `ENCODER_PIN_B` in `variant.h`.

### GPS (optional)

It goes on the 6-pin touch connector, free on this no-touch version. No standby or reset line.

| Connector pin | Board signal | To the GPS |
|---|---|---|
| 1 | GND | GND |
| 2 | EPD_TP_INT → **GPIO21** | GPS **TX** (→ ESP RX) |
| 3 | EPD_TP_RST → **GPIO7** | GPS **RX** (← ESP TX) |
| 4 | 3V3 | VCC |
| 5 | SCL | not connected |
| 6 | SDA | not connected |

With a fix, the node's own position is the GPS one and the phone's is ignored; without a fix, the
phone's is used. An MK1 without GPS works as before: the firmware finds no module and keeps using
the phone.

> ⛔ **Do not use GPIO19 or GPIO20**, even though the header and the board label show them as
> GPIOs. They are the USB D− / D+ lines, and USB is the only way to flash this board (UART0 is taken
> by the radio). Using them leaves the board with no practical way to reflash.

## Versions

The Calandria has its own version number, separate from Meshtastic's. The firmware is built on
**Meshtastic 2.8.3**, and that is what the node reports to the apps. The Calandria version
follows semantic versioning: a patch bump for fixes, a minor bump for new features and a major bump
for a big change. It was **0.x** while in alpha; **1.0.0** marks the move to beta. Releases are
tagged `calandria-X.Y.Z`.

The first releases used another scheme. Their tags stay as they are:

| Old tag | Calandria |
|---|---|
| `v2.8.3-ws154.1` | 0.1.0 |
| `v2.8.3-ws154.2` | 0.2.0 |
| `v2.8.3-ws154.3` | 0.3.0 |
| `v2.8.3-ws154.4` | 0.4.0 |
| `v2.8.3-ws154.5` | 0.5.0 |

The node shows its version in *ESTADO → Firmware*. With CalandriApp connected (1.8.5 or later) it
reads "al día" (up to date), "hay X.Y.Z" when a newer release is out (the app tells it) or "de
prueba" when the node runs something newer than the published release. The clock switches to the
phone's timezone right away, with no reboot.

### What's new in 1.1

- **GPS:** support for a NEO-6M on the touch connector (see [GPS](#gps-optional)). With a fix, the
  own position comes from the GPS; without one, from the phone, as before.
- *My position* and the *Heading* card say where the position comes from (GPS with its satellites,
  the phone or the saved one); the home card shows whether there is a fix.
- When updating from 1.0 or earlier, the GPS mode (saved as "not present") is switched to "enabled"
  once and the node reboots by itself. If you turn it off from the app afterwards, it stays off.

### What's new in 1.0

- **Beta:** the MK1 is no longer alpha. The basics no longer change from one version to the next.
- **The encoder works with the screen rotated.** Before, with the screen at 90° or 270°, turning the
  knob jumped from applet to applet (and chose nothing inside the menu). Now a turn always moves up
  and down in what is on screen, whatever the rotation.
- **Steadier turning:** a step counts only once the click completes, so encoder bounce no longer
  adds steps or reverses them.
- **PWR switches the MK1 on** after a shutdown from the menu with USB plugged in (before, it had to
  be unplugged).
- **New encoder wiring:** A goes to pad 2 (GPIO14) and the push button to pad 6 (GPIO15); see
  [Rotary encoder](#rotary-encoder). An MK1 wired the old way (A on pad 6, button on pad 2) needs
  its own build with `-D ENCODER_PIN_A=15 -D ENCODER_PIN_PRESS=14`.

### What's new in 0.10

- **0.10.0, Trazar ruta (trace route):** replaces *Medir señal* on the node card. Shows "Directo"
  or "N repetidores", the weakest hop, and the way there and back with the SNR of every hop and
  quality bars (good ≥ -5 dB, fair ≥ -12 dB, weak), the same cuts as CalandriApp. Waits up to
  90 s, and 30 s must pass between two of them (it shows how many are left).
- **0.10.0, fixes:** message times, coordinates in messages with *Ir a la ubicación* (go to the
  location), the battery reaches 100 %, and when it runs flat the MK1 switches fully off and
  starts again once charged.

### What's new in 0.9

- **0.9.3, Pedir datos (ask for its details):** a node "sin ficha" (no name or key) can be asked for its
  NodeInfo from its card, and the "sin su clave" pop-up offers it with one click.
- **0.9.2:** what you send from the MK1 also shows in the connected app.
- **0.9.1:** DMs you send from the app show on the MK1.
- **0.9.0, direct messages:** the ones you send from the MK1 (canned reply or keyboard) show in the
  conversation and go from "enviando" (sending) to "entregado" (delivered), or "no entregado", with
  the ACK. The history keeps 50 messages instead of 20, so a busy channel no longer pushes DMs out.
- **0.9.0, WiFi:** switched on and off from *ESTADO → WiFi*, with an emergency way out (see
  [WiFi](#wifi)).

0.7.0 brought the card navigation, and 0.8.0 fixes on top of it. Each one is detailed on the
[Releases](https://github.com/proto-hommer/calandria-mk1-epaper/releases) page.

## Flashing a prebuilt release

**Recommended: the [web flasher](https://proto-hommer.github.io/calandria-flasher/)** (Chrome or
Edge on a computer, USB cable). It always installs the latest release. *Actualizar* (update) keeps
your settings; *Instalación limpia* (clean install) erases everything.

To flash by hand instead, download
`firmware-calandria-mk1-epaper-*.factory.bin` from the
[Releases](https://github.com/proto-hommer/calandria-mk1-epaper/releases) page.

1. Put the board in download mode: **hold BOOT while you plug in the USB cable**.
2. Flash with [esptool](https://docs.espressif.com/projects/esptool/) (`pip install esptool`):

   ```sh
   esptool --chip esp32s3 --port COM5 write-flash 0x0 firmware-calandria-mk1-epaper-X.Y.Z.factory.bin
   ```

   Replace `COM5` with your port (`/dev/ttyACM0` on Linux). Or use the browser-based
   [ESP Tool](https://espressif.github.io/esptool-js/) with address `0x0`.
3. Unplug and plug the board back in, then pair it with the Meshtastic app and **set your LoRa
   region** before anything else.

To update later without erasing settings, flash the non-factory `.bin` at `0x10000`.

## Building from source

Requires [PlatformIO](https://platformio.org/). From the repository root:

```sh
pio run -e calandria-mk1-epaper
```

| Environment | What it is |
|---|---|
| `calandria-mk1-epaper` | Normal build, with InkHUD on the e-paper |
| `calandria-mk1-epaper-headless` | Radio only, no display. Useful to isolate problems |

Output goes to `.pio/build/<env>/`. The serial console is on native USB CDC.

## Usage

The MK1 starts on **Inicio** (home): four cards, each with a summary and a counter. The encoder is
needed to move around. BOOT alone only reaches the InkHUD menu.

| Gesture | Does |
|---|---|
| Turn the encoder | Move through the list or the content |
| Encoder click | Open / choose |
| BOOT | Back one level. On Inicio: the full InkHUD menu. In the keyboard: **send** |
| Hold BOOT | Back to Inicio from anywhere. In the keyboard: cancel |
| Hold the encoder | Same as BOOT, except where a screen has its own action |

- **MENSAJES (messages):** the conversations: *Grupo* (channel 0), *Público* (channel 1), any other
  channel in use, and one per direct message, with ● when unread. Click opens it (sender, time, hops;
  yours show "✓ entregado"). Click a message to reply with a canned message or the keyboard. A new
  message pops up on its own; BOOT takes you back to where you were.
- **NODOS (nodes):** every node, last heard first, with distance, direction and hops. Lost nodes
  are struck through (1 h unheard; 13 h for ROUTERs). At the end, the **Radar** with the 10
  nearest. Each node's card has *message*, *Trazar ruta* (traceroute: there and back with the SNR and
  quality of every hop, and the weakest one), *track it* (compass), *Pedir datos* (ask for its details),
  *favorite* and *forget*. A node "sin ficha" (no name or key, so a DM to it fails with "sin su clave")
  shows its ID; *Pedir datos* sends it our NodeInfo and asks for its own, at most once a minute.
- **RUMBO (heading):** track a node, waypoints (nearest first), the group map and your own
  position. The compass is **north-up**: the board has no magnetometer, so it cannot know which way
  you are facing. Your position comes from the GPS when it has a fix, otherwise from the phone over Bluetooth.
- **ESTADO (status):** battery, channel use, temperature/humidity (SHTC3) and version. Below:
  *Ajustes* (power saving, rotate screen, local time, clean up ghosts, reboot, full menu), *WiFi*,
  *Bluetooth · PIN* and *Apagar* (power off).
- **Ghost nodes:** after a reflash or a board swap a node can get a new number, and the old one
  stays in the list under the same name. *ESTADO → Ajustes → Limpiar fantasmas* forgets the older
  duplicates (same long name, heard earlier) and nodes not heard for over 7 days, without a reboot.
  Favorites and ignored nodes are kept. Same rule as CalandriApp's *Clean up ghosts*.

### WiFi

For leaving the MK1 at home or at a fixed base with internet. **While WiFi is on, Bluetooth is off**
(on the ESP32 they don't run together), so the app cannot connect over Bluetooth.

- The network and password are loaded from the app; they are not typed with the knob.
- *ESTADO → WiFi* shows the network, whether it is connected (with its IP) and internet time.
  *Prender WiFi* (turn on) asks first. Turning WiFi on or off reboots the node. Without a network
  loaded it cannot be turned on.
- **Emergency way out**, so the node is never left with neither WiFi nor Bluetooth:
  - If WiFi has not connected 3 minutes after boot, Inicio shows "WiFi sin conexión". One click
    turns it off and Bluetooth comes back.
  - Without looking at the screen: **hold the encoder button while you power it on or plug it in**.
    It boots with WiFi off and Bluetooth on. (Not BOOT: held while plugging in, it puts the board in
    download mode.)
- Updating with the web flasher works the same with WiFi on: it goes over USB.

### Battery power

The board has a hardware power latch. To power on from battery, **hold PWR for 1–2 seconds**
until the firmware takes over. To power off, hold PWR for 3 seconds or use *ESTADO → Apagar*. On USB power the board runs regardless.

## Status

Working and in daily use: radio, e-paper, InkHUD, the BOOT button, the rotary encoder, Inicio with
its cards, and channel and direct messages (on the MK1 and in the connected app).

Not yet tested on the board: WiFi, *Pedir datos* and the settings pages.

Not yet fully verified:

- Battery power-on/off and deep sleep with the latch.
- Battery voltage reading is not calibrated.
- GPS: the fix outdoors and node distances from the GPS position.

Issues and pull requests are welcome.

## License

Based on [Meshtastic firmware](https://github.com/meshtastic/firmware), licensed under GPL-3.0.
This variant is distributed under the same license.
