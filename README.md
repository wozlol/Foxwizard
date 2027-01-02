# FoxWizard Mini MIDI Multitool

The smallest complete USB MIDI adapter you can buy. USB-C + TRS A&B + DIN
adapter and router.

Remap MIDI with no computer. DAWless essential. Break off the sides and
hide it inside old gear for an easy USB upgrade.

![FoxWizard board](readme_images/foxwizard2.jpeg)

## Features

- 16 onboard presets, each with up to 60 routes and all its settings. Switch from the web app, the front button, or a Note, CC or Launchpad button.
- Round Robin Priority, swing on the arp and on the looper's quantize, and Live Ch changes that keep held notes.
- Auto clock that follows, takes over and locks back on, with Loop Lock.
- MIDI 2.0 ready, and steady under heavy aftertouch.
- So small the board fits in a GBA game case. Break off the sides to make
  it even smaller. Add USB to old gear.
- Super easy web interface to program it (FoxWizard Patchling). Route any
  channel to any other, pipe CCs, block messages, transpose, split, do
  mono/poly tricks, and more.
- Live performance features: Arp, Scale, Auto Chord, Echo, Stutter, a
  looper with overdub layers, Launchpad support, per-note parameter
  locks, and mappable Note/CC actions. See the manual.
- One-click firmware updates from Patchling (firmware 1.2 and later).
- Cable Tester in Patchling (firmware 2.13): plug a MIDI cable from out to in and watch live TRS/DIN and USB signal graphs. The unit's own lights show green, yellow for a glitch and red for a dropout. Protocol in `SYSEX_PROTOCOL.md`.
- Configurable front button for on-the-fly panic, pitch bend, mod,
  octave, CC, or trigger note.
- 3 adjustable-brightness indicator lights gently fade in and out, rather
  than blinking distractingly.
- Works as a passive DIN to TRS MIDI A to B adapter too, no power or USB
  needed when used this way.
- For all TRS & TS MIDI types, plus our own patent-pending Half-DIN port
  for universal classic DIN compatibility. MIDI only needs 2 of the 5
  pins.
- Metal-reinforced high-strength PETG enclosure survives squishes.
- Easy solder pads if you want to put it inside an old keyboard or
  something you want to add USB MIDI to. Perfect module for mods. 6
  RP2040 GPIO pads too, can be Arduino programmed by shorting the two
  Firmware pads.

What other adaptors can't do: route and remap MIDI without a computer.

## Editions

| Edition | What it is |
|---|---|
| FoxWizard Jr | The FoxWizard without TRS-B. |
| FoxWizard | The original. USB-C, one TRS/DIN in and one out. |
| Hella | The FoxWizard plus a USB Host port on the right for up to 7 USB MIDI devices through hubs, and Bluetooth MIDI with its own USB port on the left. Inside it adds two modules, a USB host module (RP2040-Zero) and a Bluetooth module (ESP32-S3 SuperMini). |
| Deluxe (planned) | Everything on one board, with the extra TRS ports, the Bluetooth module's USB port, an AMY Synth and an Audio Looper. |

## Firmware

Three firmwares make up the FoxWizard. Every edition runs the main firmware, and the Hella runs all three.

| Folder | Runs on |
|---|---|
| [`FoxWizard_Main`](FoxWizard_Main) | the FoxWizard board itself, in every edition |
| [`FoxWizard_USB_Host`](FoxWizard_USB_Host) | the Hella's USB host module |
| [`FoxWizard_Bluetooth`](FoxWizard_Bluetooth) | the Hella's Bluetooth module |

Patchling updates all three in one click. The current files, for installing by hand, are in [`Firmware`](Firmware). Modules, pins, the link between the boards and flashing are in [`HARDWARE.md`](HARDWARE.md).

## Gallery

![Board front](readme_images/foxwizard1.jpeg)
![Board back](readme_images/foxwizard3.jpeg)
![Enclosure](readme_images/foxwizard_enclosure1.jpeg)
![In hand](readme_images/IMG_3047.jpeg)
![Assembled unit](readme_images/IMG_2609.jpg)
![Prototype](readme_images/IMG_2266.jpeg)
![Prototype detail](readme_images/IMG_2267.jpeg)
![Enclosure detail](readme_images/IMG_3125.jpeg)
![Enclosure detail 2](readme_images/IMG_3123.jpeg)

## Links

- Product page: https://woz.lol/foxwizard
- FAQ: https://woz.lol/foxwizard-faq/
- Configurator (FoxWizard Patchling): [`mmm_web_interface/`](mmm_web_interface/)
- Full manual: [`MANUAL.md`](MANUAL.md)
- SysEx protocol: [`SYSEX_PROTOCOL.md`](SYSEX_PROTOCOL.md)
- Preset file format, for writing presets by hand or with an AI assistant: [`mmm_web_interface/PRESET_XML.md`](mmm_web_interface/PRESET_XML.md)
