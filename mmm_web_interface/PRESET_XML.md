# FoxWizard Patchling Preset XML Format

This is the complete format of a FoxWizard preset file, the `.xml` file that Patchling (https://woz.lol/fox/) downloads and uploads. It is written for anyone, person or AI assistant, who wants to write a preset by hand. Everything here is taken from Patchling's own reader and writer (`mmm_web_interface/js/presetXml.js` in https://github.com/wozlol/Foxwizard). What each feature does musically is in the buyer manual: https://github.com/wozlol/Foxwizard/blob/main/MANUAL.md

## Loading A File

1. Open https://woz.lol/fox/ in Chrome or Edge. No FoxWizard is needed to load a file.
2. Click **Presets**, then **This Preset, Upload**, and pick the `.xml` file.
3. With a FoxWizard connected, click **Save to Device**. With none connected, Patchling keeps the preset in the browser and offers to send it when one connects.

Several presets go in one `.zip`: one `.xml` per preset, each file name starting with its slot number (`1 Bass Split.xml`, `2 Drums.xml`, up to 16), plus an optional `bundle.txt` holding the bundle name. Upload it with **All Presets, Upload All**.

## Rules For Writing A File

- The root element is `<foxwizardPatchlingPreset version="1" device="FoxWizard Mini MIDI Multitool">`. Patchling refuses any other root and any file that is not well-formed XML. Those are the only two errors it shows.
- Every other mistake is silent. A value that is not in the allowed list, or a number out of range, is replaced by the default or clamped. Copy names exactly as listed, they are case sensitive (`CC Level`, `Up-Down 1`, `Minor Pentatonic`, `1/16T`).
- Booleans are `"true"` or `"false"`.
- Channels in this file are 1 to 16 unless a row says 0 to 15.
- Notes are MIDI note numbers 0 to 127. 60 is middle C, which Patchling labels C3.
- Safest practice: write every element and every attribute, as in the example below. An omitted attribute takes the value in the If Omitted column, and some of those are off (an omitted `<noteRange>` passes no notes).
- Names are plain ASCII, up to 24 characters. Escape `&`, `<`, `>` and `"` as XML entities.

## Limits

| Item | Limit |
|---|---|
| Routes | 64 in the file. A connected FoxWizard may hold fewer and Patchling tells you |
| Note to Feature entries | 16 |
| CC to Feature entries | 16 |
| Arp slots | 4, shared by all routes |
| Division squares per arp, echo and stutter | 7, besides the default division |
| Launchpad buttons | 16, Top 1-8 and Side 1-8 |
| Preset slots in a zip | 16 |

## Complete Example

Two routes split one keyboard at middle C. Notes below it go one octave down, mono, to TRS/DIN channel 2. Notes from it up go through arp slot 1 and Echo, in A Minor, to TRS/DIN channel 3. CC 20 is the looper's one button and CC 21 is Play. The front button is the looper. The Launchpad buttons are the factory set.

```xml
<?xml version="1.0" encoding="UTF-8"?>
<foxwizardPatchlingPreset version="1" device="FoxWizard Mini MIDI Multitool">
  <name>Keys Split Bass And Lead</name>
  <mode>router</mode>
  <ledBrightness>100</ledBrightness>
  <clock source="auto" bpm="120" timeSignature="4/4" sendClock="true" tap="none" tapChannel="any" tapNumber="0"/>
  <button action="looper" channel="1" toggle="false"/>
  <routes>
    <route name="Bass">
      <input ports="usb,host1" channels="1"/>
      <passthrough programChange="true" pitchBend="true" aftertouch="true" aftertouchMapEnabled="false" aftertouchMapCC="0" pressure="true" pressureMapEnabled="false" pressureMapCC="0" sysex="true" common="true" realtime="true" clock="true"/>
      <noteRange enabled="true" start="0" end="59"/>
      <ccRange enabled="true" start="0" end="127"/>
      <output ports="trs" channels="2" transpose="-12" velocityScale="100" ccMapStart="0" monoRetrig="true" roundRobin="false" roundRobinRandom="false" roundRobinPriority="false" roundRobinVelocity="false" noteToCc="false" launchpad="false" launchpadOctave="0" quadEnabled="false" quadBlock="3" quadChannel="9" quadStartNote="36" scale="false" layout="Next Note Up" autoChord="false" chord="" arp="0" echo="false" stutter="false" ccToFeature="false" parameterLock="false" looperEnabled="true"/>
    </route>
    <route name="Lead Arp">
      <input ports="usb,host1" channels="1"/>
      <passthrough programChange="true" pitchBend="true" aftertouch="true" aftertouchMapEnabled="false" aftertouchMapCC="0" pressure="true" pressureMapEnabled="false" pressureMapCC="0" sysex="true" common="true" realtime="true" clock="true"/>
      <noteRange enabled="true" start="60" end="127"/>
      <ccRange enabled="true" start="0" end="127"/>
      <output ports="trs" channels="3" transpose="0" velocityScale="100" ccMapStart="0" monoRetrig="false" roundRobin="false" roundRobinRandom="false" roundRobinPriority="false" roundRobinVelocity="false" noteToCc="false" launchpad="false" launchpadOctave="0" quadEnabled="false" quadBlock="3" quadChannel="9" quadStartNote="36" scale="true" layout="Next Note Up" autoChord="false" chord="" arp="1" echo="true" stutter="false" ccToFeature="true" parameterLock="false" looperEnabled="true"/>
    </route>
  </routes>
  <noteToFeature>
  </noteToFeature>
  <ccToFeature>
    <map cc="20" action="Looper" a="0" b="0"/>
    <map cc="21" action="Transport" a="0" b="0"/>
  </ccToFeature>
  <scale root="9" scale="Minor"/>
  <arps>
    <arp slot="1" mode="Up" division="1/16" octaves="2" gate="60" velocity="played" hold="none" holdChannel="any" holdNumber="64" bypass="off" bass="off" followsLiveCh="false" swing="0" swingBase="1/16">
      <division value="1/8" trigger="note" channel="1" number="48"/>
    </arp>
    <arp slot="2" mode="Up" division="1/16" octaves="1" gate="50" velocity="played" hold="none" holdChannel="any" holdNumber="64" bypass="off" bass="off" followsLiveCh="false" swing="0" swingBase="1/16">
    </arp>
    <arp slot="3" mode="Up" division="1/16" octaves="1" gate="50" velocity="played" hold="none" holdChannel="any" holdNumber="64" bypass="off" bass="off" followsLiveCh="false" swing="0" swingBase="1/16">
    </arp>
    <arp slot="4" mode="Up" division="1/16" octaves="1" gate="50" velocity="played" hold="none" holdChannel="any" holdNumber="64" bypass="off" bass="off" followsLiveCh="false" swing="0" swingBase="1/16">
    </arp>
  </arps>
  <echo division="1/8" repeats="4" level="70" afterRoute="true" latching="true" global="false" bounce="0" naturalFade="false">
  </echo>
  <stutter division="1/8" runoutBars="off" afterRoute="true" latching="false" global="false">
  </stutter>
  <looper length="4" quantize="1/16" autoOverdub="false" records="outputs" holdClears="true" loopUnrouted="true" recordCcsBendPressure="true" restartOnStart="false" quantizeSwing="0">
  </looper>
  <parameterLock delay="none" glide="false"/>
  <launchpad>
    <button index="0" action="Live Ch Up/Down" a="0" b="0"/>
    <button index="1" action="Live Ch Up/Down" a="1" b="0"/>
    <button index="2" action="Stutter Length" a="5" b="0"/>
    <button index="3" action="Stutter Length" a="4" b="0"/>
    <button index="4" action="Stutter Length" a="3" b="0"/>
    <button index="5" action="Stutter Length" a="2" b="0"/>
    <button index="6" action="Stutter Length" a="1" b="0"/>
    <button index="7" action="Stutter Length" a="0" b="0"/>
    <button index="8" action="Looper" a="10" b="0"/>
    <button index="9" action="Looper" a="11" b="0"/>
    <button index="10" action="Looper" a="12" b="0"/>
    <button index="11" action="Looper" a="13" b="0"/>
    <button index="12" action="LP Quad" a="0" b="0"/>
    <button index="13" action="Looper" a="14" b="0"/>
    <button index="14" action="Looper" a="1" b="0"/>
    <button index="15" action="Looper" a="2" b="0"/>
  </launchpad>
</foxwizardPatchlingPreset>
```

## Element Order

`name`, `mode`, `ledBrightness`, `clock`, `button`, `routes`, `noteToFeature`, `ccToFeature`, `scale`, `arps`, `echo`, `stutter`, `looper`, `parameterLock`, `launchpad`. Patchling finds elements by name, so the order is for people.

## Ports

Route inputs and outputs are a comma list of port keys, for example `ports="usb,host1"`. An empty list sends nowhere.

| Key | Port | Input | Edition |
|---|---|---|---|
| `trs` | TRS/DIN: TRS-A, TRS-B and Half-DIN together | yes | Jr, FoxWizard, Hella |
| `usb` | USB Device, the USB-C port to a computer | yes | Jr, FoxWizard, Hella |
| `host1` to `host7` | USB Host slots 1 to 7, USB devices on the right USB port. A Bluetooth device can also take slots 5 to 7 when nothing is plugged into them | yes | Hella |
| `ble8` | Slot 8: the first Bluetooth MIDI device the FoxWizard connects to (BLE Host), or a USB device on the left USB port | yes | Hella |
| `bleDevice` | BLE Device: a phone or computer connected to the FoxWizard over Bluetooth, or a computer on the left USB port set to Device | yes | Hella |

Ports a connected unit lacks are hidden in Patchling and stay in the preset. A slot number belongs to whichever device took it, see Device Slots and Names in the manual.

## Top Level Elements

| Element | Value | If Omitted |
|---|---|---|
| `<name>` | preset name, up to 24 characters | no name |
| `<mode>` | `usbAdaptor` (USB in to TRS out, TRS in to USB out) or `router` (full merge). A message no route matches falls through to the mode | `usbAdaptor` |
| `<ledBrightness>` | 0 to 100 in steps of 10 | 100 |

## Clock

`<clock source bpm timeSignature sendClock tap tapChannel tapNumber/>`

| Attribute | Value | If Omitted |
|---|---|---|
| `source` | `auto`, `master` (the FoxWizard's own clock) or an input port key from Ports | `auto` with no element, `master` with the element |
| `bpm` | 20 to 300 | 120 |
| `timeSignature` | beats 1 to 16, a slash, then 2, 4, 8 or 16, such as `7/8` | `4/4` |
| `sendClock` | the FoxWizard sends its clock out | false |
| `tap` | `none`, `note` or `cc`, the tap tempo trigger | `none` |
| `tapChannel` | 1 to 16 or `any` | `any` |
| `tapNumber` | note or CC number, 0 to 127 | 0 |

## Button

`<button action channel toggle/>` plus one value attribute for some actions.

| `action` | Value Attribute | Notes |
|---|---|---|
| `panic` | none | default |
| `pitchUp`, `pitchDown`, `mod` | `speed`: 0 Instant, or a Division Index plus 1 | ramp length |
| `ccMomentary`, `ccToggle` | `cc`: 0 to 127 | |
| `octaveUp`, `octaveDown` | none | `toggle="true"` for Toggle, false for Momentary |
| `noteMomentary`, `noteToggle` | `note`: 0 to 127 | |
| `tapTempo` | none | |
| `looper` | none | the looper's one-button control |
| `preset` | none | next preset, wraps round |

`channel` is 1 to 16 or `all`, default 1. A Preset mapping in Note to Feature, CC to Feature or the Launchpad, with several preset slots, makes the button Preset whatever the file says.

## Routes

`<routes>` holds `<route name="">` elements, read top to bottom. Later routes win over earlier ones on the same output. Each route has these five children.

### Input

`<input ports channels/>`

| Attribute | Value | If Omitted |
|---|---|---|
| `ports` | port keys | `trs,usb` |
| `channels` | `all`, or a list with ranges such as `1,3,5-8` | `all` |

An older `device` attribute (`trs`, `usb`, `both`, `none`) is read only when `ports` is missing.

### Passthrough

`<passthrough .../>`. Which other message types the route passes.

| Attribute | Value | If Omitted |
|---|---|---|
| `programChange`, `pitchBend`, `sysex` | boolean | false |
| `aftertouch` | Poly AT | false |
| `aftertouchMapEnabled`, `aftertouchMapCC` | Poly AT sent as this CC, 0 to 127 | false, 0 |
| `pressure` | Ch Pressure AT | false |
| `pressureMapEnabled`, `pressureMapCC` | Ch Pressure AT sent as this CC | false, 0 |
| `common` | System Common | true |
| `realtime` | Realtime, transport Start, Stop, Continue | true |
| `clock` | MIDI clock | true |

### Note Range And CC Range

`<noteRange enabled start end/>` and `<ccRange enabled start end/>`. `enabled` passes notes or CCs at all, default false. `start` and `end` are 0 to 127, default 0 and 127.

### Output

`<output .../>`

| Attribute | Value | If Omitted |
|---|---|---|
| `ports` | port keys, empty blocks the route's messages | none |
| `channels` | `all` or a list like Input. Without Round Robin every note goes to each listed channel | `all` |
| `transpose` | -64 to 63 semitones | 0 |
| `velocityScale` | 10 to 200 percent | 100 |
| `ccMapStart` | the CC the CC range starts at on the way out. Set it equal to `ccRange start` for no remap | 0 |
| `monoRetrig` | poly to mono, last-note priority | false |
| `roundRobin` | each new note to the next listed output channel | false |
| `roundRobinRandom`, `roundRobinPriority`, `roundRobinVelocity` | Round Robin by random, first free channel, or velocity. Use one, with `roundRobin="true"` | false |
| `rrOrder` | channel rank for Priority and Velocity, such as `4,2,3`. Leave it out for lowest first | lowest first |
| `noteToCc` | Note to Feature on for this route | false |
| `ccToFeature` | CC to Feature on for this route | false |
| `launchpad` | a Novation Launchpad plays into this route | false |
| `launchpadOctave` | 0, 1 or 2, meaning 0, -1 or -2 octaves | 0 |
| `quadEnabled` | Break Off a Quad | false |
| `quadBlock` | 0 lower left, 1 upper left, 2 lower right, 3 upper right | 3 |
| `quadChannel` | 0 to 15, meaning channel 1 to 16 | 9 (channel 10) |
| `quadStartNote` | 0 to 127 | 36 |
| `scale` | keep notes in the Scale | false |
| `layout` | a Layout name | `Next Note Up` |
| `autoChord` | each note plays a chord | false |
| `chord` | chord positions, such as `1,3,5`. With `scale` on, scale degrees from the played note, 1 is the note. With it off, 1 to 12 is 0 to 11 semitones above the note, so a major triad is `1,5,8` | none |
| `arp` | 0 off, or arp slot 1 to 4 | 0 |
| `echo`, `stutter`, `parameterLock` | that feature on for this route | false |
| `looperEnabled` | the looper records this route | true |

## Note To Feature And CC To Feature

`<noteToFeature>` holds up to 16 `<map note="" action="" a="" b=""/>`. `<ccToFeature>` holds up to 16 `<map cc="" .../>`. They act only on routes with `noteToCc="true"` or `ccToFeature="true"`. `action`, `a` and `b` are in Actions.

## Launchpad

`<launchpad>` holds `<button index="" action="" a="" b=""/>`. Index 0 to 7 is Top 1 to 8, 8 to 15 is Side 1 to 8. A button not listed keeps its factory action, the set in the example. To turn one off write `action="Off"`.

## Actions

Used by Note to Feature, CC to Feature and Launchpad buttons. `a` and `b` are 0 to 127, and 0 where the row names none.

| `action` | `a` | `b` |
|---|---|---|
| `Off` | | |
| `Note`, `Note Toggle` | note | |
| `CC Momentary`, `CC Toggle`, `CC Value` | CC number | |
| `CC Level` | CC number | value |
| `Transport` | 0 Play, 1 Stop, 2 Continue, 3 Pause, 4 Record, 5 Record Exit, 6 Rewind, 7 Fast Forward, 8 Return to Start | |
| `Program Change` | program | |
| `Program Up/Down` | 1 up, 0 down | |
| `Live Ch` | 0 to 15, meaning channel 1 to 16 | |
| `Live Ch Up/Down` | 1 up, 0 down | |
| `Live Velocity` | 0 follows the incoming value, 1 to 20 is 10% to 200% | |
| `Octave Up/Down` | 1 up, 0 down | 0 momentary, 1 toggle |
| `Arp Div Up/Down` | 1 up, 0 down | |
| `Echo On/Off` | | |
| `Stutter Length` | 0 1/8 bar, 1 1/4 bar, 2 1/2 bar, 3 1 bar, 4 2 bars, 5 4 bars, 6 1/16 bar, 7 1/32 bar | |
| `LP Quad` | | |
| `Pitch Ramp` | 1 up, 0 down | 0 Instant, or a Division Index plus 1 |
| `Mod Ramp` | | 0 Instant, or a Division Index plus 1 |
| `CC Ramp` | CC number | 0 Instant, or a Division Index plus 1 |
| `Looper` | 0 1-Button, 1 Play/Arm/Rec, 2 Stop/Clear/Undo, 3 Play, 4 Stop, 5 Pause, 6 Overdub, 7 Clear, 8 Un-Clear, 9 Rec/Arm, 10 Layer Undo, 11 Layer Redo, 12 Double, 13 Half, 14 Note Delete | |
| `Tap Tempo` | | |
| `Panic` | | |
| `Clear P-Locks` | | |
| `Preset` | 0 Next, 1 Previous, 2 to 17 Slot 1 to 16 | |
| `Ch Mute` | 0 to 15, meaning channel 1 to 16 | add 1 for Global (every output, else this route's outputs), add 2 for Toggle (else Momentary) |
| `Ch Solo` | 0 to 15, meaning channel 1 to 16 | as Ch Mute |

## Scale

`<scale root="" scale=""/>`. `root` is 0 to 11, 0 C, 1 C#, 2 D, 3 D#, 4 E, 5 F, 6 F#, 7 G, 8 G#, 9 A, 10 A#, 11 B. One scale for the whole preset, default C Major.

## Arps

`<arps>` holds up to 4 `<arp slot="1">` to `slot="4"`, each with up to 7 `<division>` children. A route uses one with `arp="1"` to `"4"`.

| Attribute | Value | If Omitted |
|---|---|---|
| `mode` | an Arp Mode name | `Up` |
| `division` | a Division | `1/16` |
| `octaves` | 1 to 4 | 1 |
| `gate` | 5 to 100 percent | 50 |
| `velocity` | `played`, `aftertouch`, `aftertouchLite`, or a fixed 1 to 127. `aftertouch` hits follow pad pressure and the pressure also goes out. `aftertouchLite` hits follow pad pressure and the pressure goes no further than the arp | `played` |
| `hold`, `holdChannel`, `holdNumber` | `none` or `cc`, 1 to 16 or `any`, CC number. A held CC latches the arp | `none`, `any`, 64 |
| `bypass` | `off` or channel 1 to 16 that skips the arp | `off` |
| `bass` | `off` or channel 1 to 16 for the bass note | `off` |
| `followsLiveCh` | the arp follows Live Ch | false |
| `swing` | 0 off, or 51 to 75 percent. Patchling offers 54, 58, 62, 66, 70, 75 | 0 |
| `swingBase` | `1/16` or `1/8` | `1/16` |
| `trigger`, `triggerChannel`, `triggerNumber` | `note` or `cc`, 1 to 16 or `any`, number. Turns the arp off and on. Leave out for none | none |

A division square: `<division value="1/8" trigger="note" channel="1" number="48"/>`. `value` is a Division, `trigger` is `none`, `note` or `cc`, `channel` is 1 to 16 or `any`, `number` is 0 to 127. Pressing the trigger switches to that division.

## Echo

`<echo division repeats level afterRoute latching global bounce naturalFade>` with up to 7 `<division>` squares, as in Arps.

| Attribute | Value | If Omitted |
|---|---|---|
| `division` | a Division | `1/8` |
| `repeats` | 1 to 32 | 4 |
| `level` | 1 to 100 percent | 70 |
| `afterRoute` | true after the route's changes, false before | true |
| `latching` | squares latch, false is momentary | true |
| `global` | Global Echo (All Ch) | false |
| `bounce` | -8 to 8 | 0 |
| `naturalFade` | boolean | false |
| `trigger`, `triggerChannel`, `triggerNumber` | as in Arps, turns Echo off and on | none |

## Stutter

`<stutter division runoutBars afterRoute latching global>` with up to 7 `<division>` squares. Stutter divisions also take `2 bars` and `4 bars`.

| Attribute | Value | If Omitted |
|---|---|---|
| `division` | a Division, `2 bars` or `4 bars` | `1/8` |
| `runoutBars` | `off`, 2, 4, 8 or 16. Other numbers round up | `off` |
| `afterRoute` | as in Echo | true |
| `latching` | squares latch | false |
| `global` | Global Stutter (All Ch) | false |
| `trigger`, `triggerChannel`, `triggerNumber` | as in Arps | none |

## Looper

`<looper .../>`

| Attribute | Value | If Omitted |
|---|---|---|
| `length` | `free` or 1 to 16 bars | `free` |
| `quantize` | `off` or a Division. Quantize moves each note's start and keeps its length | `off` |
| `quantizeSwing` | 0 or 51 to 75 | 0 |
| `autoOverdub` | boolean | false |
| `records` | `outputs` or `inputs` | `outputs` |
| `holdClears` | true: holding the button clears and a double tap stops. False: the other way | true |
| `loopUnrouted` | boolean | true |
| `recordCcsBendPressure` | the loop records CCs, pitch bend and pressure with the notes | true |
| `restartOnStart` | the loop restarts on MIDI Start | false |
| `trigger`, `triggerChannel`, `triggerNumber` | as in Arps, the looper's one-button trigger | none |

## Parameter Lock

`<parameterLock delay glide/>`. `delay` is `none` or a Division, `glide` is boolean.

## Value Lists

| List | Values, exactly as written |
|---|---|
| Division | `1/1`, `1/2D`, `1/2`, `1/4D`, `1/2T`, `1/4`, `1/8D`, `1/4T`, `1/8`, `1/16D`, `1/8T`, `1/16`, `1/32D`, `1/16T`, `1/32`, `1/64D`, `1/32T`, `1/64`, `1/64T` |
| Division Index | the position in Division counting from 0, so `1/1` is 0, `1/4` is 5, `1/16` is 11 |
| Arp Mode | `Up`, `Down`, `Up-Down 1`, `Up-Down 2`, `Drum Roll/Chord Pulse`, `Random`, `Up 4-Step`, `Rhythm`, `Ostinato`, `Octave Walk`, `Fifth`, `Bass+Chord`, `Chord+Run`, `As Played`, `Converge`, `Diverge`, `Thumb`, `Pinky` |
| Scale | `Major`, `Minor`, `Harmonic Major`, `Harmonic Minor`, `Melodic Major`, `Melodic Minor`, `Major Blues`, `Minor Blues`, `Major Pentatonic`, `Minor Pentatonic`, `Dorian`, `Mixolydian` |
| Layout | `Next Note Up`, `White Keys`, `Drum Pad 5ths`, `Drum Pad 4ths`, `Drum Pad 3rds` |

## Not In The File

The number of preset slots, the slot in use, the Launchpad button light colors, Bluetooth and USB port settings, port names and the recorded loop belong to the unit and are not in a preset file.
