# MeshCore with a colour screen for the Heltec Vision Master T190

[MeshCore](https://github.com/meshcore-dev/MeshCore) companion radio firmware (Bluetooth, for the MeshCore phone app)
with a new screen for the Heltec Vision Master T190. It shows the latest messages by itself, also when your phone is
not there.

![All pages of the screen](t190/screens.png)

This is a hobby project. It is not an official product of MeshCore or Heltec.

**Status:** version 1.0.0 passed automated tests of the screen, the buttons and the messages on a computer. That is not
the same as long use on real boards, so try it on one board first and report problems under
[Issues](https://github.com/HarmvandenBrink/Heltec-Vision-Master-T190-MeshCore/issues).

## What it does

- A new message wakes the screen and is shown in full for 12 seconds. The first button press keeps it there.
- If you are using the buttons at that moment, you get a small banner instead.
- It keeps the last 100 messages and the last 20 nodes it heard.
- It works together with the phone app. Messages stay on the screen after the phone has fetched them.
- The number in the blue circle is how many messages nobody has looked at on this screen.
- Accents, Greek, Cyrillic and colour emoji are shown.

## 3D-printed case

![T190 in the printed case with an SMA antenna](t190/images/case-front.jpg)

There is a case to go with it, with a hole for an SMA antenna connector and room for the USB-C plug:

**[Heltec Vision Master T190 case (with SMA) on MakerWorld](https://makerworld.com/en/models/3911609-heltec-vision-master-t190-case-with-sma#profileId-4543027)**

| USB-C stays reachable | The parts |
|---|---|
| ![USB-C side of the case](t190/images/case-usb.jpg) | ![The parts of the case](t190/images/case-parts.jpg) |

These pictures are computer renders, not photos. The print files are on MakerWorld, not in this repository.

## Install

You need a T190 **with LoRa** (HT-VMT190-HF or -LF). Connect the LoRa antenna before you give it power.

1. Download `MeshCore-T190-color-merged.bin` from the
   [latest release](https://github.com/HarmvandenBrink/Heltec-Vision-Master-T190-MeshCore/releases/latest).
2. Connect the T190 with USB and open <https://espressif.github.io/esptool-js/> in Chrome or Edge.
3. Write the file to address `0x0`.
4. Press RST. The first start can take a few minutes, because MeshCore prepares its storage. Leave it on.
5. Connect with the MeshCore app. The PIN is on the screen, and is different after every start unless you set your own.
6. Check in the app that the radio settings are right for your region. The default is 869.618 MHz, for Europe.

Is the board not found? Hold BOOT, press RST shortly, let go of BOOT and try again.

`MeshCore-T190-color-app.bin` is only for updating a board that already has this firmware. It goes to `0x10000`.

## Buttons

You can do everything with BOOT. USER is a shortcut. "Hold" means one second.

| Button | On a page | While you read a message |
|---|---|---|
| BOOT, click | next page | next part, or an older message |
| BOOT, double click | previous page | one step back |
| BOOT, hold | the action of the page | back to the list |
| USER, click | open the newest message | next part, or an older message |
| USER, hold | go to Messages | back to the list |
| RST | restart | restart |

If the screen is off, the first press only wakes it.

**Rescue mode:** holding BOOT in the first 8 seconds after the start turns on MeshCore's text commands over USB. The
phone app does not work then. Press RST to leave.

## Pages

| Page | What you see | Hold BOOT |
|---|---|---|
| Messages | the newest messages | open the newest one |
| Nodes | which radios were heard, how far and how strong | next five |
| Radio | frequency, settings, noise, packet counters | nothing |
| Phone | Bluetooth name and PIN | Bluetooth on or off |
| Advert | when you last sent one | send an advert to nearby nodes |
| Screen | when the screen goes off | 30 s, 1 min, 5 min or always on |
| Power | battery voltage and version | switch off |

After switching off, only RST or new power starts the board again.

With a message, "direct" means that you heard the sender itself. "2 hops" means that two repeaters passed it on.
"Known route" means that it came over a fixed route. Then the number of repeaters is not known.

## Limits

- The messages on the screen are gone after a restart. The phone app keeps its own.
- After every start the clock shows `--:--` until the phone app has set the time.
- A board that already had MeshCore keeps its old screen timeout. Change it on the Screen page.
- The page of the standard firmware that searches for repeaters is not there.
- The battery percentage is an estimate and can differ from the app.
- Chinese, Japanese, Korean, Arabic and Hebrew letters are shown as boxes. Skin tones of emoji are not shown.
- If the screen stays dark while the app does find the board, look at `PIN_VEXT_EN_ACTIVE` in
  `variants/heltec_t190_color/platformio.ini` first.

## Build it yourself

This repository has only the code for the T190 screen. It is added to MeshCore v1.19.0, commit `0ec9083`. You need git
and [PlatformIO](https://platformio.org/install/cli).

```
git clone https://github.com/HarmvandenBrink/Heltec-Vision-Master-T190-MeshCore.git t190
git clone https://github.com/meshcore-dev/MeshCore.git
cd MeshCore
git checkout 0ec9083
cp -R ../t190/src ../t190/variants .
pio run -e Heltec_T190_color_ble              # build
pio run -e Heltec_T190_color_ble -t upload    # build and write to the board
```

On a Mac with Apple's `container` tool, `t190/tools/build.sh` does all of this without installing anything. The
firmware is then in `t190/bin`.

| To change | Look in |
|---|---|
| Colours | the top of `t190_draw.cpp` |
| Time zone (now Amsterdam, with summer time) | `UI_TZ` in `variants/heltec_t190_color/platformio.ini` |
| Screen timeout of a new board | `AUTO_OFF_MILLIS` in the same file |
| How long a new message or banner stays | `kAutoShowMs` and `kBannerMs` in `t190_nav.h` |
| Fonts and emoji | `t190/tools/make_assets.py`, then run `t190/tools/assets.sh` |

The other files are in `src/helpers/ui/companion-t190`.

## Licence

Our own code is under the [PolyForm Noncommercial License 1.0.0](LICENSE.md): you may use, change and share it for any
noncommercial purpose. The source is open to read, but because of that limit this is not "open source" in the strict
sense. For commercial use, ask first.

MeshCore, the libraries and the fonts are made by others and keep their own licences (MIT, BSD, Apache 2.0, LGPL 2.1,
SIL OFL). [THIRD-PARTY.md](THIRD-PARTY.md) lists all of them, and shows which files contain parts of MeshCore.
