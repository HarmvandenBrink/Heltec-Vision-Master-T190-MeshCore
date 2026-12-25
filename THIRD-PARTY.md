# What is ours, and what is not

## In this repository

| Files | Made by | Licence |
|---|---|---|
| `t190_draw`, `t190_text`, `t190_model.h`, `t190_nav.h`, `T190Display`, the scripts in `t190/tools` | Harm van den Brink | [PolyForm Noncommercial 1.0.0](LICENSE.md) |
| `UITask`, `target.cpp`, `target.h`, `variants/heltec_t190_color/platformio.ini` | Harm van den Brink, with parts of [MeshCore](https://github.com/meshcore-dev/MeshCore) | our part: PolyForm Noncommercial 1.0.0, MeshCore's part: [MIT](t190/licenses/MeshCore.txt) |
| `t190_fonts.h` | made from [Inter 4.1](https://github.com/rsms/inter) | [SIL OFL 1.1](t190/licenses/Inter-OFL.txt) |
| `t190_emoji.h` | made from [Noto Color Emoji 2.057](https://github.com/googlefonts/noto-emoji) | [SIL OFL 1.1](t190/licenses/NotoColorEmoji-OFL.txt) |

The two font files are changed versions: small bitmaps of a selection of the characters. A few emoji were made lighter.
`t190/screens.png` shows characters of both fonts.

## In the firmware files of a release

The firmware is this code plus MeshCore and the libraries below. Their own licences keep applying to them.

| Part | Licence |
|---|---|
| [MeshCore](https://github.com/meshcore-dev/MeshCore) v1.19.0, commit `0ec9083` | [MIT](t190/licenses/MeshCore.txt) |
| ed25519 by Orson Peters (comes with MeshCore) | [zlib](t190/licenses/ed25519.txt) |
| [LovyanGFX](https://github.com/lovyan03/LovyanGFX) 1.2.7 | [BSD 2-Clause, MIT and BSD](t190/licenses/LovyanGFX.txt) |
| [RadioLib](https://github.com/jgromes/RadioLib) 7.8.1 | [MIT](t190/licenses/RadioLib.txt) |
| [Crypto](https://github.com/rweather/arduinolibs) by Southern Storm Software | [MIT](t190/licenses/Crypto.txt) |
| [RTClib](https://github.com/adafruit/RTClib) 2.1.4 | [MIT](t190/licenses/RTClib.txt) |
| [Adafruit BusIO](https://github.com/adafruit/Adafruit_BusIO) 1.17.4 | [MIT](t190/licenses/Adafruit-BusIO.txt) |
| [Melopero RV3028](https://github.com/melopero/Melopero_RV-3028) 1.2.0 | [MIT](t190/licenses/Melopero-RV3028.txt) |
| [CayenneLPP](https://github.com/ElectronicCats/CayenneLPP) 1.6.1 | [MIT](t190/licenses/CayenneLPP.txt) |
| [ArduinoJson](https://github.com/bblanchon/ArduinoJson) 7.4.3 | [MIT](t190/licenses/ArduinoJson.txt) |
| [base64](https://github.com/Densaugeo/base64_arduino) 1.4.0 | [MIT](t190/licenses/base64.txt) |
| [Arduino core for the ESP32](https://github.com/espressif/arduino-esp32/tree/2.0.17) 2.0.17 | [LGPL 2.1 or later](t190/licenses/LGPL-2.1.txt), its BLE library [Apache 2.0](t190/licenses/Apache-2.0.txt) |
| [ESP-IDF](https://github.com/espressif/esp-idf/tree/v4.4.7) 4.4.7, with Bluedroid and Mbed TLS | [Apache 2.0](t190/licenses/Apache-2.0.txt), [all copyrights](t190/licenses/ESP-IDF-copyrights.txt) |
| Parts of ESP-IDF: [FreeRTOS](t190/licenses/FreeRTOS.txt), [SPIFFS](t190/licenses/SPIFFS.txt), [TinyUSB](t190/licenses/TinyUSB.txt) | MIT |
| Parts of ESP-IDF: [newlib](t190/licenses/newlib.txt), [lwIP](t190/licenses/lwIP.txt) | BSD and similar |
| libgcc and libstdc++ | GPL 3 with the GCC Runtime Library Exception, which allows this use |
| Inter and Noto Color Emoji | SIL OFL 1.1, see above |

### The LGPL part

The Arduino core is used without changes, and its source is at the link above. You can change it and build the firmware
again with the source in this repository. As far as section 6 of the LGPL 2.1 asks for it, you may change the firmware
for your own use, and reverse engineer it to debug those changes, whatever our own licence says.
