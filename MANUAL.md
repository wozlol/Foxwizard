# FoxWizard Mini MIDI Multitool, User Manual

## Quick Start

1. Plug the FoxWizard's USB-C Device port into your computer, phone or tablet.
2. Open Patchling at [woz.lol/fox](https://woz.lol/fox) in Chrome or another Chromium-based browser (Edge, Brave, Opera). On iPhone and iPad no browser has Web MIDI, the feature Patchling uses to talk to the FoxWizard, so you need a Web MIDI browser app. See [Patchling on iPhone, iPad and Android](https://woz.lol/patchling-iphone-ipad-android/).
3. Allow MIDI access when the browser asks.
4. Patchling connects by itself and shows Connected with the firmware version.

## Overview

USB-C to TRS MIDI adapter and router. Onboard memory for 16 switchable presets, with up to 60 programmable routes each, live performance features (Arp, Scale, Auto Chord, Echo, Stutter, Looper, Launchpad, Per-Note Parameter Lock), all handled live over MIDI via a web app called Patchling.

NOTE: This manual covers the FoxWizard OG MkII and the Hella, listed under Editions. All the routing and performance features work on both. The Hella adds ports.

## Safety

To prevent overheating, do not cover the FoxWizard with blankets, pillows or clothing, or put it in any small enclosed space without ventilation while it is powered. Keep it out of direct sun, away from heat sources, and dry.

## V2 Highlights

- **16 onboard presets.** Each holds its own routes (up to 60), arps, Echo, Stutter, Looper settings, mappings, Launchpad buttons, Scale and clock settings. Switch from Patchling, the front button, or a Note, CC or Launchpad button. A switch silences everything, lets go of held keys, and flashes the slot number without holding anything up. See Presets.
- **Round Robin Priority and Velocity.** Priority gives each new note the first free output channel by rank, and the oldest note gives up its channel when all are down. Velocity sends each note to a channel by how hard it is played, the softest to rank 1. Set the rank by the order you select the channels.
- **Swing.** On each arp (54 to 75%, every second 16th or 8th), and on the Looper's Record Quantize grid. The MIDI clock stays straight.
- **Live Ch changes that keep your notes.** Held notes end on the old channel and start again on the new one. One extra stop between channel 16 and 1 brings back the route's own channels and its arp. The Launchpad buttons light by how far you have moved.
- **Auto clock.** Follows an external clock, takes over with its own when that stops, and locks back on. Loop Lock keeps a loop in the beat. Restart on Clock Start is a switch.
- **A looper that keeps your performance.** Layer Undo and Redo, Double and Half, Note Delete, held notes carried across layers and the loop top.
- **Aftertouch that cannot jam the DIN port.** Poly aftertouch and channel pressure thin out gracefully when a flood is more than DIN can carry, and USB stays steady under 1,600 aftertouch messages a second.
- **MIDI 2.0 ready.** The parts of a Hella already pass MIDI 2.0 packets between them. USB MIDI 2.0 is next.
- **Patchling keeps up with the unit.** It follows presets switched on the unit, asks before dropping unsaved changes, and has Autosave.

## Editions

Find your edition here. Everything in this manual applies to both editions unless a section says otherwise.

| Edition | What it is |
|---|---|
| FoxWizard OG MkII | USB-C, one MIDI in and one MIDI out. Each has three ways to plug in: a 3.5mm TRS-A jack, a 3.5mm TRS-B jack and a Half-DIN port for classic DIN. |
| Hella | The OG MkII plus a left USB port that switches between Host and Device, a right USB Host port, and Bluetooth MIDI. Hosts up to 9 USB MIDI devices, if compatible, using 3 compatible hubs and enough power. Hosts up to 2 Bluetooth MIDI devices, and appears as a Bluetooth device. |

**Hella Low Power Mode.** When Bluetooth is turned off and nothing is in use on the left USB port, that whole side of the Hella goes to sleep and uses about 80% less power. Plugging something into the left USB port wakes it, and it works a second or two later. Turning Bluetooth back on with the Bluetooth button or in Patchling wakes it too.

## Connections

- USB-C: a Device port. Connects to a computer or USB MIDI host.
- MIDI IN: one input with three ways to plug in. A 3.5mm TRS-A jack, a 3.5mm TRS-B jack, or the Half-DIN port for a classic DIN cable.
- MIDI OUT: one output with three ways to plug in. A 3.5mm TRS-A jack, a 3.5mm TRS-B jack, or the Half-DIN port for a classic DIN cable.
- Button: single multi-function button.
- Hella only, left USB port: switches between Host and Device. As a Host it takes up to 2 USB MIDI devices. See Bluetooth.
- Hella only, right USB port: a Host. It takes up to 7 USB MIDI devices over 2 chained hubs. See USB Host port.

## USB Host port (Hella)

The right USB port is a Host. It takes up to 7 USB MIDI devices over 2 chained hubs, all through the same routes.

Up to seven USB devices work at once, whichever hub jacks they are plugged into. An eighth waits and starts working when a port frees up. Patchling shows only the USB Host ports there is room for. Seven devices on bus power is a lot for one USB supply, so power the hub if they do not all come up.

## Bluetooth

The Hella has Bluetooth MIDI. It hosts up to 2 Bluetooth devices and can also show up as a device to a phone or computer. Each has its own input and output switch on every route.

- **BLE Host:** a Bluetooth MIDI device the FoxWizard connects to, such as a keyboard. It works like a USB Host port.
- **BLE Device:** the FoxWizard itself, showing up as a Bluetooth MIDI device to a phone or computer. It is one port, like the USB-C one. A computer plugged into the left USB port (set to Device, below) uses this same port.
- **The left USB port:** switches between Host and Device with the **USB Port** setting in Patchling's Bluetooth row. As a Host it plays up to 2 USB MIDI devices, on a hub too. A third waits until one is unplugged. Use a powered hub for devices that need power. As a Device the FoxWizard shows up on a computer as a MIDI port named FoxWizard Bluetooth. It shares one port with BLE Device, so the Bluetooth row shows them together as BLE Device or USB Device. Bluetooth restarts when you change it. The port never changes role by itself.

Patchling's Bluetooth row also has a **Bluetooth Radio** setting, On or Off. Off turns Bluetooth off completely: nothing connects and phones cannot see the FoxWizard. Bluetooth restarts when you change it. The Bluetooth button does the same, see below. See Hella Low Power Mode under Editions.

The Bluetooth button adds and forgets Bluetooth devices, and Patchling's Bluetooth row adds them with **Add Bluetooth Device**. There is nothing to choose between host and device, the other equipment decides which role the FoxWizard takes.

| What you do | What happens |
|---|---|
| Power on | Bluetooth devices you added before reconnect on their own. |
| Tap (let go within 1 second) | Pairs one device, and the light blinks blue for up to a minute. A phone or computer can connect to BLE Device, or the FoxWizard connects to a Bluetooth MIDI device that is on and in pairing mode. It stops when one connects, and the device is remembered. With 2 Bluetooth devices already connected, the new one takes the place of the one that connected longest ago, which is forgotten. Tap again to stop early. |
| Hold until the light turns white | Turns Bluetooth off if it is on, and on if it is off. It switches when the light turns white, and you can let go any time after that. Let go before the white and nothing changes. |
| Hold about 10 seconds | Forgets every Bluetooth device and leaves Bluetooth on. It happens when the red fade-out starts, and you can let go any time after that. Let go before it and nothing is forgotten. |

The light is off until something happens. It is for Bluetooth only. The left USB port shows on the other lights, see Status LEDs. It fades dark blue with Bluetooth MIDI, flashes green for a new connection and blinks blue while it is pairing. While you hold the button it shows how far along you are:

- **Green flashes:** Bluetooth is almost on.
- **Red flashes:** Bluetooth is almost off.
- **White:** Bluetooth switched.
- **Fast red blinking:** the Bluetooth devices are almost forgotten.
- **Red fade-out:** every Bluetooth device is forgotten.

Bluetooth restarts a moment after you let go. Right now the FoxWizard keeps up to 2 BLE Hosts connected, plus BLE Device, and the left USB port takes up to 2 USB devices.

The Hella also has a blue light behind the left USB port. It flashes whenever the Hella has power. It is not the Bluetooth light next to the Bluetooth symbol, and its flashing has nothing to do with adding Bluetooth devices.

## Device slots and names

USB Host devices, BLE Host devices and USB devices on the left USB port share the same 8 slots. The left USB port and Bluetooth devices take slot 8 first, then USB Host 5 to 7 when nothing is plugged into those.

- Each slot remembers its device. A device you plug in or connect again gets its own slot back, so your routes keep working.
- A new device takes a slot that has never been used, then the slot of the device that has been gone longest. Patchling tells you whose slot it took.
- A device that is connected never loses its slot. Patchling's Bluetooth row lists your Bluetooth devices, and **Forget** frees one's slot at once. USB devices are not listed there, unplugging one is enough.
- When every slot has a connected device, Patchling won't let you add another Bluetooth device and tells you to unplug a USB device first. A USB device plugged in while the slots are full waits until one frees up.
- Patchling shows each device's name on the input and output switches when it can tell. USB and Bluetooth devices send their names. You can type your own name for any port, which helps with devices that call themselves "USB MIDI Device". Two of the same device show as "Name (2)".

## Status LEDs

- IN LED: flashes on MIDI input activity on the TRS and DIN jacks.
- USB LED (green): flashes on USB MIDI activity on the FoxWizard's own USB port, and on a Hella's left USB port when USB Port is set to Device. Both are USB devices.
- Hella, USB Host light (light blue, on the right): fades on MIDI through either USB port that is a USB host, the right USB Host port and the left USB port when USB Port is set to Host. It fades white when a device is plugged into either one.
- Hella, Bluetooth light (dark blue, on the left, by the Bluetooth symbol): Bluetooth only, see Bluetooth.
- OUT LED: flashes on MIDI output activity on the TRS and DIN jacks.
- Brightness: 0-10 steps, set with the Lights knob in Patchling.

With Button Action set to Looper, the lights show the looper instead: OUT recording, IN armed, USB playing. After Double or Half, all three flash together once per bar of the new loop length.

## Modes

Set in Patchling with the Main Mode switch.

- **Adaptor** (default): USB in to TRS out. TRS in to USB out.
- **Router**: TRS in to TRS out and USB out. USB in to USB out and TRS out. Full merge, unless a route intercepts a data type.

A message no route matches falls through to the current mode.

## Button

One action, set in Patchling with Button Action:

| Action | Settings |
|---|---|
| Panic (default) | |
| Preset | each press switches to the next preset, see Presets |
| Looper | the looper's one-button control, see Looper |
| Pitch Up, Pitch Down, Mod | Length (Instant, or a division up to 1/1), Channel |
| CC Momentary, CC Toggle | CC Number, Channel |
| Octave Up, Octave Down | Momentary or Toggle, Channel |
| Note Momentary, Note Toggle | Note, Channel |
| Tap Tempo | |

## Routes

Each route filters and transforms MIDI by:

| Field | Options |
|---|---|
| Input | any input port |
| Input Channels | any of 1-16 |
| Data Types | Note Range, CC Range, Program Change, Pitch Bend, Clock, Ch Pressure AT, Poly AT, SysEx, Common, Realtime (Transport) |
| AT to CC | Ch Pressure AT or Poly AT remapped to a chosen CC |
| Output | any output port, or none to block |
| Output Channels | any of 1-16 |
| Transpose | -64 to +63 semitones |
| Velocity % | 10-200% |
| CC Map Start | shift the CC range to begin at this CC |
| Mono Retrig | poly to mono, last-note priority |
| Round Robin | each new note to the next selected output channel, a random one (Rand), the first free one (Priority), or one chosen by its velocity (Velocity) |
| Round Robin: Priority | each new note takes the first free selected output channel, lowest number first. If that one is already sounding, the next one up, and so on, and with every channel down the oldest note gives up its channel. To rank the channels differently, clear them and select them again in the order you want: each shows its rank in its corner. A route you leave in the default order costs nothing in a preset, and a handful of routes can each have their own order |
| Round Robin: Velocity | each new note goes to a selected output channel by its velocity. The velocity range is cut into equal parts, one per selected channel, and the softest part goes to the channel ranked 1 (ranked as in Priority). 2 channels split at 64, 4 channels by quarters. Route Velocity % is applied first, so above 100% pushes notes into the higher channels and below 100% into the lower ones. It does not rotate, notes of the same part share a channel. |
| Looper | whether this route's notes are recorded (shown once the looper is set up) |

Routes are evaluated top to bottom. Later routes override earlier ones targeting the same output. Drag to reorder in Patchling.

Below these, each route has a switch for each feature. Switches that are off stay on top, and features switched on open up below them.

## Global Clock

Shown while something uses the clock (Arp, Echo, Stutter, Looper, ramps, Tap Tempo).

| Setting | Options |
|---|---|
| BPM | 20-300, while the FoxWizard is master. The big red number is the tempo running now, with the clock's state under it. Set the saved BPM in the field beside it or with its down and up buttons, or tap or click anywhere else in the BPM box to tap a tempo into the field. A tempo changed on the unit with Tap Tempo shows in the red number and lasts until power off. Only a BPM set in Patchling is saved, so a power cycle brings back your saved tempo. |
| Clock | FoxWizard is master, Auto (the default), or Follow a port. Following a port ignores clock from every other port. |
| Send Clock to every port | master, and Auto while it uses its own clock |
| Time Signature | 1-16 beats over 2, 4, 8 or 16 |
| Tap Tempo Trigger | a Note or CC, with Learn |

A loop recorded at Free length sets the tempo from its length.

### Clock: Auto

In Auto, the FoxWizard uses a clock from outside when one comes in. When no clock comes in, it uses its own clock. This is the same Auto that other devices have. Auto is the default. A preset saved with an earlier setting keeps that setting.

| The FoxWizard is | When |
|---|---|
| following | a clock is coming in. It follows the first port that sends a clock. It ignores the clock bytes from other ports while that clock is coming in. |
| master | no clock is coming in. It runs its own clock. It starts at the BPM setting. If it was following before, it keeps the tempo of that clock. |

The FoxWizard decides that a clock is gone when it receives no clock byte for half a second. At a very slow tempo it waits a little longer. When a clock comes in again, the FoxWizard follows it again. It needs no setting change.

The FoxWizard adds these things to standard Auto:

- **The beat count does not stop.** The FoxWizard counts the beat all the time. When it changes between following and master, the count goes on from where it was. The arps and the looper keep their time.
- **Start restarts the count.** A Start message from the clock it follows sets the count to 0, so the beats line up with that device.
- **Stop does not stop the FoxWizard.** When the clock it follows sends Stop, the FoxWizard becomes master and goes on. The clock bytes that arrive after Stop are not counted. Start or Continue from that device makes the FoxWizard follow it again.
- **Send Clock works when it is master.** If Send Clock to every port is on, the FoxWizard sends its own clock whenever it is master in Auto.
- **A Free loop sets the tempo only when it is master.** Tap Tempo works only when it is master too.

### Arps on a followed clock

This section is about following a clock, in Follow a port and in Auto while the FoxWizard is following.

With Clock set to Follow a port, the FoxWizard counts that port's MIDI Clock bytes. Each byte is 4 pulses, 96 pulses to a quarter note. A division is a whole number of pulses (1/16 is 24, six clock bytes) and its grid lines are the multiples of that number, counted from 0.

- **The count** restarts at 0 on a Start from the followed port and when Clock is set to Follow. It carries on through Continue and holds at Stop. Song Position Pointer doesn't move it. An arp steps only while the clock is arriving.
- **A new arp phrase** doesn't restart the count. After a 6 ms window to catch the whole chord, its first step plays at the next grid line, at once if the count is exactly on one, otherwise up to one division later. Every step after that is on a grid line, on the first clock byte at or after it.
- **Beats:** the grid lines match the source's own beats when the source sent Start as it began playing. If the FoxWizard began following mid-song, the arp keeps the source's tempo, but its grid lines sit wherever the count began.

As master, a phrase that starts with no other arp running restarts the count, so its first step plays at once. This is also true in Auto while the FoxWizard is master.

## Divisions

Arp, Echo and Stutter each have a division table: a default division, plus up to 7 more squares. Each square is a division and a learned Note or CC trigger. Pressing a square's trigger switches to its division.

Divisions run 1/1 to 1/64T, with dotted (D) and triplet (T) values. Stutter also has 2 bars and 4 bars.

## Scale and Auto Chord

The Scale row sets one root and scale for the whole FoxWizard, and shows them on a piano and a guitar neck. Scales: Major, Minor, Harmonic Major, Harmonic Minor, Melodic Major, Melodic Minor, Major Blues, Minor Blues, Major Pentatonic, Minor Pentatonic, Dorian, Mixolydian.

- **Scale** (per route): keeps the route's notes in the scale. Layout: Next Note Up, White Keys, Drum Pad 5ths, Drum Pad 4ths, Drum Pad 3rds.
- **Auto Chord** (per route): each note plays a chord. Pick its notes as scale positions with Scale on, or as intervals without it.

## Arp

Up to 4 routes can arp at once, all on the Global Clock.

| Setting | Options |
|---|---|
| Mode | Up, Down, Up-Down 1, Up-Down 2, Drum Roll/Chord Pulse, Random, As Played, Converge, Diverge, Thumb, Pinky, Up 4-Step, Rhythm, Ostinato, Octave Walk, Fifth, Bass+Chord, Chord+Run |
| Octaves | 1-4 |
| Gate % | 5-100 |
| Swing | Off, or 54 to 75%. Delays the off-beat steps and nothing else, so the arp has a shuffle and the MIDI clock stays straight. 50% is straight, 66% is a triplet feel, 75% is the most. Each arp has its own |
| Swing Base | shown when Swing is on: every second 16th (default) or every second 8th is delayed |
| Velocity | Played, Fixed, Aftertouch or Aftertouch Lite. Aftertouch sets each hit from how hard you press the pad, and the pressure also goes out to your sound module. Aftertouch Lite sets the hits the same way and keeps the pressure from going any further, so the sound module only gets notes |
| Bypass ch | also sends the played notes, unarped, on this channel |
| Bass ch | also plays the lowest held note an octave down on this channel |
| Hold | a CC that holds the arp's notes, with Learn |
| Division | division table. The default square's trigger turns the arp off and on. |

### Swing

Swing delays the second note of each pair and leaves the first where it is, so every pair keeps its length and nothing drifts. The amount is the share of the pair the first note takes: 50% is straight, 66% is a triplet feel, 75% is the most. The MIDI clock out and a clock the FoxWizard follows are never touched. It follows tempo changes and Start, Stop and a following clock, since it is worked out in clock pulses. Echo and Stutter are not swung, they capture things as they are. Played notes passing through are not swung.

## Echo

Each note the route plays repeats at the echo division, fading out.

| Setting | What it does |
|---|---|
| Global Echo (All Ch) | echoes everything the FoxWizard sends, not just this route |
| Echo Latching | on (default): a trigger press turns Echo off and on, or latches a division. Off: Echo sounds only while a square is held. |
| Echo After Route | on (default): echoes what the route sends. Off: echoes the notes coming in, so the repeats go through the route too (arped, scaled). |
| Repeats | 1-32, each a step quieter than the last |
| Level % | how loud the repeats start |
| Bounce | each gap is a fraction of the last, heard from the first repeat. Bounce 1/2 halves it every time, like a ball settling fast, then 2/3, 3/4 out to 8/9. Slow 2/1 to 9/8 makes the gaps grow instead, up to 4 times the division. Off keeps them even. |
| Natural Fade | each repeat loses the same share of loudness, like a bouncing ball, instead of an even fade |
| Division | division table |

## Stutter

Pressing a division square repeats that length of what was just played, over and over. Live notes still play over the top. If a stutter is longer than what's been played so far, it waits until there's enough.

| Setting | What it does |
|---|---|
| Global Stutter (All Ch) | stutters everything the FoxWizard sends, not just this route |
| Stutter Latching | off (default): stutters while a square is held. On: a press starts it, the same press again stops it. |
| Stutter After Route | on (default): stutters what the route sends. Off: stutters the notes coming in, so the repeats go through the route too. |
| Runout Bars | Off (default), or stop by itself after 2, 4, 8 or 16 bars |
| Division | division table, up to 4 bars |

Pressing another Echo or Stutter square while one is on switches to it.

## Per-Note Parameter Lock (P-Lock)

Hold a key and move a CC: that CC value is locked to the key, and sent again each time the key plays. Up to 256 locks, kept through power off.

| Setting | What it does |
|---|---|
| Glide | off: the locked values jump. On: they slide from the last value sent. |
| Delay | None sends the locked values before the note. A division waits that long first, or with Glide on, slides over that long. |
| Clear Locks | forgets every lock |

## Note to Feature and CC to Feature

Up to 16 Notes and 16 CCs, each set to an action, with Learn. The same action list drives the Launchpad buttons.

| Action | |
|---|---|
| Note, Note Toggle | |
| CC Momentary, CC Toggle, CC Value, CC Level | |
| Pitch Ramp, Mod Ramp, CC Ramp | sweep over a division |
| Transport | Play, Stop, Continue, Pause, Record, Record Exit, Rewind, Fast Forward, Return to Start (MMC, and MIDI Start/Stop/Continue) |
| Program Change, Program Up/Down | |
| Live Ch, Live Ch Up/Down, Live Velocity | change a route's output channel or velocity while playing. Live Ch Up/Down steps through channels 1 to 16 and one more stop between 16 and 1: the route's own channels, with everything the live channel switched off back, like its arp. Keys held when the channel changes are released on the old channel and start again on the new one |
| Octave Up/Down | |
| Arp Div Up/Down | |
| Echo On/Off | |
| Stutter Length | 1/32 bar to 4 bars |
| LP Quad | turns Break Off a Quad off and on |
| Looper | any looper action, see Looper |
| Tap Tempo, Panic, Clear P-Locks | |
| Preset | Next, Previous, or Slot 1 to 16, see Presets |
| Ch Mute, Ch Solo | Toggle: press mutes or solos the channel, press again undoes it. Momentary: only while held. It always starts unmuted after a power cycle. With Global off it works on this route's outputs, with Global on on every output. A soloed channel is the only one that goes out where it is soloed, and several can be soloed at once. Every message on a muted channel is held back, and as it mutes, each note still sounding on it gets a Note Off, then sustain up and All Notes Off. The looper still records it. Clears when routes change or a preset switches |

## Launchpad

Turn Launchpad on for the route a Novation Launchpad (in Default/Programmer mode) plays into. The grid becomes four 4x4 note blocks from note 36. The pads light up with whatever notes play back to them, in each channel's color.

| Setting | What it does |
|---|---|
| Octave | 0, -1 or -2 |
| Break Off a Quad | one 4x4 block of pads plays as if it were a separate controller. Quadrant picks the block, Quadrant Channel is the channel it plays on, and Quadrant Start Note is its first note. Defaults: Upper Right, channel 10, note 36. |
| Top 1-8, Side 1-8 | each button runs an action, with an optional light color (a raw Launchpad velocity, 0 for the usual channel color). Reset to Defaults restores the factory set: Top 1 Live Ch Down, Top 2 Live Ch Up, Top 3-8 Stutter Length from 1 bar down to 1/32 bar, Side 1 Layer Undo, Side 2 Layer Redo, Side 3 Double, Side 4 Half, Side 5 LP Quad, Side 6 Note Delete, Side 7 Play/Arm/Rec, Side 8 Stop/Clear/Undo. |

Each button lights to show what its action is doing, in a color from a fixed set, or the button's own color if you set one:

| Action | Lit while |
|---|---|
| Echo On/Off | Echo is on |
| Stutter Length | that length is stuttering |
| Looper: 1-Button, Play/Arm/Rec, Rec/Arm | armed (amber), recording or overdubbing (red), playing (green), stopped with a loop (dim green) |
| Looper: Play | playing |
| Looper: Stop | stopped with a loop |
| Looper: Pause | paused |
| Looper: Overdub | overdubbing |
| Looper: Stop/Clear/Undo, Un-Clear | a cleared loop can be brought back |
| Looper: Layer Undo, Layer Redo | there's a layer to remove, or to bring back |
| Looper: Double, Half | blinks the loop's length in bars when pressed. Then the one it's moved toward is lit, green after one step from where the loop started, yellow after two, red after three or more, and neither at the start. A loop starts from its own take. Before there's a loop they start from the Length setting. Clearing the loop goes back to the start. |
| Note Delete, and any button | held |
| Live Ch, Octave Up/Down | that channel or octave is on |
| Ch Mute, Ch Solo | the channel is muted (red) or soloed (green). While a channel is soloed, the other Ch Solo buttons are yellow |
| Live Ch Up/Down | lit the way the channel has moved from the route's own: green after one step, yellow after two, orange after three, red after four or more. Up counts channels 1 to 8. From channel 9 the Down button counts the way back, 16 is one step, and neither is lit at the route's own channels |
| LP Quad, Note Toggle, CC Toggle | on |

All the buttons are painted when a Launchpad first sends something to the FoxWizard or is plugged in.

## Looper

One loop, shared by the whole FoxWizard. The Looper needs something to activate it. For a one-button looper, press Learn in the Looper row, then press a key or button on your MIDI controller. Or set Button Action to Looper. For advanced controls, use CC to Feature or Note to Feature in a Route, or a Launchpad button set to Looper.

| Setting | What it does |
|---|---|
| Length | Free (the first take sets it) or 1-16 bars |
| Quantize | Off, or snap recorded notes to a division. Each note's start moves to the grid and the note keeps the length it was played, so staccato notes and drum hits stay short and none is lost |
| Quantize Swing | Off, or 54 to 75%. Swings the Quantize grid: every second line is later, so notes snap to a swung grid as they are recorded and play back exactly as recorded. Grey while Quantize is Off. A loop recorded without Quantize stays exactly as played |
| Record After Routes | on: records what the routes send. Off: records the notes coming in, and plays them back through the routes. |
| Record Unrouted Notes | also records notes that no route matches. It only works when Record After Routes is off. When Record After Routes is on, the loop already records everything the FoxWizard sends, so this switch is grey. |
| Auto Overdub | goes straight into overdub after the first take |
| Hold Clears | on: hold clears, double press stops. Off: the other way round. |
| Record CCs, Bend and Pressure | on (default): the loop records CCs, pitch bend and pressure with the notes, so knob moves and an MPE controller's glides and swells play back as played, each channel with its own notes. Values too close together to hear are left out, so a loop holds more. Off: notes only. |
| Restart on Clock Start | when the FoxWizard follows a clock and that clock sends a Start message, the loop plays again from its top. Off: the loop keeps playing and stays in time with the clock. See Loop Lock. |

### Loop Lock

Loop Lock keeps the loop in time with a clock from outside. It works when Clock is set to Follow a port, and when Clock is set to Auto while a clock is coming in. It has no setting of its own.

- **The loop lasts a whole number of beats.** The FoxWizard makes the loop a little faster or slower, so that it fits the tempo of the clock. The loop stays at the same place in the beat, so it does not drift.
- **A loop recorded at another tempo** plays at the tempo of the clock. Its notes keep their places inside the loop. Set Length to a number of bars for the best result. A Free loop is held to the nearest whole beat.
- **In Auto, when the clock goes away,** the loop keeps its last speed and stays in time with the FoxWizard's own clock. When the clock comes back, it follows the clock again.
- **A Start from the clock** sets the beat count to 0. A Start message is what a device sends when you press play on it. The loop keeps playing and keeps its place, unless Restart on Clock Start is on. Then the loop plays again from its top, so the loop and the clock start together.
- **Loop Lock stops** when you clear or stop the loop, or when Clock is set to master.

While no clock is coming in, the FoxWizard and the other device each keep their own time. They can move apart by a few milliseconds each minute. Only a clock between them stops that.

The loop is saved to flash a few seconds after things go quiet, and comes back at power on.

### 1-Button

| Press | Does |
|---|---|
| Press | empty: arm, then the first note records. Recording: end the take and play it (Free), or restart the take (bars). Playing: overdub on or off. Stopped: play. |
| Hold (0.5 s) | clear. Pressed again after a clear: the loop comes back and plays (Un-Clear). |
| Double press (within 1 s) | stop |

Hold Clears off swaps hold and double press.

### Looper actions

| Action | Does |
|---|---|
| 1-Button | the gestures above |
| Play/Arm/Rec | a single press of 1-Button |
| Stop/Clear/Undo | stops, the next press clears, the next brings it back |
| Play, Stop, Pause, Overdub, Clear, Rec/Arm | as named |
| Un-Clear | brings back a cleared loop |
| Layer Undo | removes the newest overdub layer, ending an overdub in progress first |
| Layer Redo | brings back the overdub layer removed most recently |
| Double | the loop plays twice in a loop twice as long, ready to overdub something longer |
| Half | plays the first half. Half then Double brings the original back. |
| Note Delete | hold it and play notes to erase them from the loop, see below |

With no loop yet, Double and Half change the Length the next take gets, 1 to 16 bars, and Free counts as 1 bar. Armed or recording at a set length, the take changes length right away. The change lasts until you Save to Device again. Either way, the lights blink the new number of bars.

### Held notes and the arp

While a loop is recording, armed or playing, the arps keep one beat grid. A new phrase doesn't start a new grid the way it does with no loop, so an arp on playback lines up with the way you played it. A loop that starts from its top starts the grid there, and a take plants it at the first arp phrase.

A note held by you and by the loop stays held until both let go. If two layers hold the same note and overlap, it stays held until the last of them lets go. The loop letting go of a hat you're still holding doesn't stop your roll, and you letting go of one the loop still holds doesn't either. Each hold of a note in the loop counts, whichever layer or pass it came from. The loop plays the Note On when the first one starts and the Note Off when the last one ends, and drops a Note Off nothing is holding, as ARPnMIDI's output count does. A Note On a device repeats while the note is held isn't recorded twice.

An arp set to Aftertouch velocity keeps the pressure that sets its velocities with the loop, when the loop records inputs and the route's Looper switch is on, so playback has the velocities you played. The values are thinned the way ARPnMIDI thins recorded CCs.

A note you hold during an overdub is recorded as held everywhere you held it. That includes a note you were already holding when the overdub started, one held across the top of the loop, and one held for longer than the whole loop, which is held all the way round. A held note goes into the loop when you let go of it, so it plays back from the next time round, except one held for the whole loop or longer, which the loop takes over from you the moment you let go, so it doesn't drop out until it comes round again. A note held through the top of the loop, or from one layer into the next, plays straight through with no gap where it changes over.

### Note Delete

Hold Note Delete while the loop plays, and the notes you play don't sound. Instead, each one erases itself from the loop: whenever the loop reaches a note you're holding, that note is removed, along with its end. Notes the loop plays while you're not holding them stay. Arp division notes recorded in the loop erase the same way, so you can take out a division change. Letting go of Note Delete stops it. Erased notes are gone for good. With the loop stopped or empty, nothing happens and your notes play as normal.

With Record After Routes on, a note matches the pitches its routes would make from it (Scale, Auto Chord, transpose, arp octaves), on any channel. With it off, it matches the note and channel you played.

By default Note Delete is Launchpad Side 6, the third button up from the bottom.

Up to 16 overdub layers can be stepped back and forth. A layer removed with Layer Undo can still come back after newer overdubs. Removed layers aren't saved, so only the layers playing survive power off.

## Aftertouch thinning

The DIN output moves about 3 KB a second. When a flood of poly aftertouch or channel pressure fills its queue past a quarter, only every 2nd update goes out, then every 4th, 8th or 16th as it fills, for each note on each channel. Every note keeps getting some, with bigger gaps, instead of the whole input waiting behind them. A pressure of 0 always goes. Below a quarter full nothing is thinned.

## Presets

The unit keeps up to 16 presets and runs one at a time. A preset is everything Patchling edits: routes, arps, Echo, Stutter, Looper settings, mappings, Launchpad buttons, Scale, clock and button settings. Set **Preset Slots** (1 to 16) next to Button Action.

With 2 or more slots, Patchling shows a button per preset above Button Action. Clicking one switches the unit to that preset and loads it into Patchling. Slots with nothing saved yet start from the factory defaults and are dashed.

On the unit, a preset switch is a Button Action of **Preset** (each press goes to the next slot and wraps) or a Note, CC or Launchpad button set to the **Preset** action (Next, Previous, or one slot by number). With several slots, any Preset mapping sets the front button to Preset too, so a preset without the mapping can always be left.

A switch silences everything first, like Panic, and stops the loop (the loop itself stays). Then the preset is live and the lights flash the slot number, slower than the loop's bar count. Playing is not held up while they flash.

Save to Device and Autosave save the preset in use. Changes you have not saved are dropped when you switch. Patchling asks first. The Presets button's Download and Upload work on the preset in use.

The slot count, the slot in use, the lights brightness and the front button being Preset belong to the unit, not to a preset. The loop is the unit's, not a preset's. A Factory Reset deletes every preset.

## Configuring with Patchling

1. Open the Patchling web app and connect the device over USB-C.
2. Click **Load from Device** to pull its current settings, or start from the current in-app state.
3. Edit settings and routes.
4. Click **Save to Device** to write everything and commit it to flash, or turn on **Autosave**.

Nothing is sent to the device until it's saved.

With no FoxWizard connected, Patchling shows every port a FoxWizard could have, so you can build presets first. Once one is connected, Patchling hides the ports that FoxWizard does not have. The port settings stay in the preset.

## Presets With No FoxWizard Connected

With no FoxWizard connected, Patchling shows the same preset controls, Number of Preset Slots Total and the row of slot buttons, and keeps up to 16 presets in the browser you are using. Every change is kept as you make it, and the preset that was open comes back the next time you open Patchling in that browser. Presets, Download All saves all of them as one zip, which is also the backup, because clearing the browser's site data erases them.

When a FoxWizard connects and you made presets without one, Patchling asks before anything is replaced. **Send to Unit** writes those presets into the same slots on the FoxWizard, which needs firmware 2.7 for more than one preset, and **Load from Unit** shows what the FoxWizard holds and leaves yours in the browser. Plugging the cable out keeps the preset on screen as the same slot.

## Preset Files

The **Presets** button at the top of Patchling opens a window. On top are 16 spots, 8 to a row. Each preset number is always in the same place. Spots past your number of slots are faded and have no number. Click a number to switch to that preset. The window closes and the page stays scrolled where it was, so you can compare the same spot in two presets. Below the numbers are the preset's name and the number of Preset Slots. Then come two parts.

- **This Preset, Download**: saves the preset on screen to an XML file on your computer.
- **This Preset, Upload**: opens an XML file from your computer and puts it on screen. Click Save to Device afterward to send it to the FoxWizard.
- **This Preset, Copy To**: puts a copy of the preset on screen, with its name, into another slot. The same **Copy To** button sits at the end of the Preset row. Right click any slot number to copy that one instead. Dashed numbers are empty. Patchling asks before it replaces a preset, and a number past the last slot adds slots up to it. The FoxWizard stays on the preset it is on. Copying into the open preset puts the copy on screen and saves it. Needs firmware 2.7 with a FoxWizard connected.
- **Moving presets**: drag a preset number to a new place in the Preset row, the same way you drag a route. On a touch screen, hold the number first. The presets in between move over by one, and names move with them. The FoxWizard follows the preset you are on to its new number, so what plays does not change. Changes on screen are saved first. A slot a preset moved out of gets the factory defaults, the same as an empty slot, so its number shows filled.
- **Preset Name and Bundle Name**: Preset Name, at the top, names the preset in use and also shows next to the slot buttons. Bundle Name names the whole set of presets. Both are up to 24 characters and the FoxWizard keeps them (firmware 2.8). A name is only a label. Upload fills a name from the file, and it reaches the FoxWizard when you Save to Device. Factory Reset clears every name.
- **All Presets, Download All**: saves every saved preset on the FoxWizard to one zip file on your computer, one XML file per slot, named by slot number and preset name. The zip is named after the bundle and also holds `bundle.txt` with the bundle name. The FoxWizard does not switch presets while it reads them. The preset open now is taken from the screen. Needs firmware 2.7 and 2 or more preset slots.
- **All Presets, Upload All**: opens a zip like that from your computer and writes each file into its slot on the FoxWizard. Patchling lists the slots it will replace and asks first. Each preset takes the name in its file, and Bundle Name comes from `bundle.txt` when the zip has one. Other slots stay as they are. If the zip needs more slots than the FoxWizard has, Patchling raises Preset Slots in the same step. A file name that starts with a number is the slot, files without a number take the lowest free slots in order.

## Cable Tester

The **Cable Tester** button, left of the connection badge in Patchling, checks your MIDI cables. It needs firmware 2.13.

1. Connect a MIDI cable from the FoxWizard's MIDI out to its MIDI in, TRS to TRS or DIN to DIN.
2. Click **Cable Tester**. A box opens with three lights and two running graphs, TRS/DIN on top and USB below.
3. Wiggle the cables and plugs. A dip in a graph is signal that did not get through.

| Light | Meaning |
|---|---|
| Green | No problems |
| Yellow | A tiny bit of noise, such as a quick wiggle |
| Red | A significant dropout |

The FoxWizard's own lights show the same light. Yellow stays lit for 2 seconds. Red means a bad cable and stays lit until the test starts over. If no cable is found when the test starts, the box says so, and the test starts over by itself when the cable goes in. A cable that drops out after that is a red light. **Restart**, or the FoxWizard's button, clears the graphs and starts over. While the box is open the button does nothing else.

The test checks the MIDI signal. Ground integrity is not tested. While the box is open the TRS and DIN jacks are used only for the test. Closing the box, or unplugging the FoxWizard, ends the test. Unplug the test cable when you are done, or a route from TRS/DIN in to TRS/DIN out sends every message back around again.

## Factory Reset

Patchling's Factory Reset button, at the bottom of the page while connected, asks once and then resets Mode, button action, brightness, features, all routes and all presets to factory defaults, and writes that to flash. On a Hella it also forgets every Bluetooth device, turns Bluetooth on and sets the left USB port to Host, so it is back to how it came. Holding the button while plugging in does nothing.

## Diagnostics

The Diagnostics button, at the bottom of the page, opens a purple box under the routes. Close it the same way. It runs only while open and changes nothing on the FoxWizard.

| Part | What It Shows |
|---|---|
| Unit | Patchling, firmware and side versions, browser, connection, and how busy the FoxWizard has been since Patchling opened, with its memory and its last restart. |
| Log | Every message Patchling has shown since it opened, errors and warnings included, with the time. A message that repeats shows once with a count. |
| Copy All | Puts the versions, the Unit list and the log on the clipboard, with the time it was copied, to paste into an email for help. |
| Clear | Empties the log and starts the Unit counts over. |

Drag the bottom right corner of either box to make it taller.

## Firmware Update

When the FoxWizard connects, Patchling shows its firmware version in the badge at the top right.

- Green: firmware is up to date. Click it to see the release before it and go back to it.
- Yellow: an update is available. Patchling also asks when it connects.
- Red: not connected. Click it to try connecting again.

Updates keep saved settings and routes.

### Firmware 1.2 and later

1. Click the yellow badge, then **Update Now**.
2. Keep the board plugged in. It restarts by itself and reconnects.

### Updating a Hella

A Hella updates everything from the same yellow badge. One click on **Update Now** updates the whole Hella, with no buttons to press and nothing to short. Patchling lists what it will update, then does the FoxWizard first and the rest after it. The USB devices on the Host port come back by themselves after a few seconds. Bluetooth takes about a minute, and its devices reconnect when it is done. Keep the FoxWizard plugged in until the last message says the update is done.

### Going back to the earlier firmware

If the newest firmware gives you trouble, click the green badge, then **Go Back to** the earlier version. A Hella's Bluetooth and USB Host parts go back with it when the earlier release had its own for them. The earlier firmware may not read settings and presets saved by the newer one, so use Presets, Download All first to keep a copy. Patchling then offers the newest firmware again. The page [woz.lol/foxwizard-midi-multitool-firmware](https://woz.lol/foxwizard-midi-multitool-firmware/) keeps the earlier release too. See Updating by Hand.

### Updating by Hand

Patchling normally does every update. These steps recover a part that will not take one, for example after an update was interrupted, and update a FoxWizard on firmware 1.0. The files are on [woz.lol/foxwizard-midi-multitool-firmware](https://woz.lol/foxwizard-midi-multitool-firmware/), and the number in each file name is its version.

#### Opening the Case

1. Unplug every cable from the FoxWizard.
2. Slide a guitar pick between the case halves on one long side, then the other, until the case pops apart.
3. Lift the top half slowly. Wires run from the board to the DIN ports, so never pull the halves apart quickly or far.
4. To close it, line up the halves and press them together, with no wire caught between them.

#### FoxWizard, Every Edition

File: `foxwizard-firmware-X.Y.uf2`.

1. Open the case.
2. Short the two `FIRMWARE` pads together on the bottom left of the board, with tweezers or a paperclip.
3. While still shorted, plug the FoxWizard's USB-C Device port into your computer.
4. A drive named `RPI-RP2` appears. Remove the short.
5. Drag the `.uf2` file onto the `RPI-RP2` drive. The FoxWizard restarts by itself when the copy finishes.

#### USB Host Side, Hella Only

File: `foxwizard-host-N.uf2`.

1. Open the case.
2. Hold the `BOOT` button on the USB Host side, the small board behind the right USB port, and plug the right USB port into your computer. Let go of the button.
3. A drive named `RPI-RP2` appears. Drag the `.uf2` file onto it. The USB Host side restarts by itself when the copy finishes.

#### Bluetooth Side, Hella Only

File: `foxwizard-bluetooth-N-full.bin`. The case stays closed.

1. Unplug the FoxWizard.
2. Hold the Bluetooth button and plug the left USB port into your computer. Let go of the button. It shows up as a serial port, not a MIDI port.
3. In Chrome or Edge, open [espressif.github.io/esptool-js](https://espressif.github.io/esptool-js/) and click Connect. Pick the port that appears.
4. Set the flash address to `0x0`, choose the `.bin` file and click Program. It takes about a minute.
5. When it says it is done, unplug it and plug it in again.

The file is the whole flash, so it also repairs a Bluetooth side that does not start at all.

## Technical Documents

These documents are for people who want to build a FoxWizard, change its firmware or write their own software for it. Setting up and playing a FoxWizard needs none of them. Click a name to open it.

- **[README](https://github.com/wozlol/Foxwizard/blob/main/README.md)**: what the project is, the editions and the three firmwares.
- **[Hardware](https://github.com/wozlol/Foxwizard/blob/main/HARDWARE.md)**: wiring, pins, flashing and recovery.
- **[SysEx Protocol](https://github.com/wozlol/Foxwizard/blob/main/SYSEX_PROTOCOL.md)**: the messages Patchling and the FoxWizard send each other.
- **[Preset File Format](https://woz.lol/fox/PRESET_XML.md)**: everything in a preset XML file, for writing one by hand or with an AI assistant.
- **[Diagnostics](https://github.com/wozlol/Foxwizard/blob/main/DIAGNOSTICS.md)**: how to see what the FoxWizard is doing and how much room it has left, from a Mac.
- **[MIDI 2.0 Plan](https://github.com/wozlol/Foxwizard/blob/main/MIDI_2_PLAN.md)**: what is done and what comes next for MIDI 2.0.

## Troubleshooting

### Nothing connects over Bluetooth

Bluetooth may be switched off. In Patchling, set Bluetooth Radio to On. Without Patchling, hold the Bluetooth button until the light turns white, which switches Bluetooth between off and on.

### My Bluetooth keyboard or other Bluetooth instrument will not connect to the FoxWizard

A Bluetooth instrument usually stays connected to one phone or computer at a time, even one in another room. Look at every phone and computer you own, anywhere in the house, and tell each one to Forget the instrument in its Bluetooth settings. Then the FoxWizard should find it.

### My phone or computer will not connect to the FoxWizard

The FoxWizard stays connected to one phone or computer at a time. Another phone or computer, even one in another room, may already be connected to it. Look at every phone and computer you own and tell each one to Forget the FoxWizard in its Bluetooth settings. Then connect the one you want.

If it shows as connected in the phone's Bluetooth settings but the app does not see it, tap FoxWizard in those settings and select Forget This Device. Then close the app and connect again from inside the app.

### A Light Keeps Blinking Purple (Hella)

Purple blinking means one side, the USB Host side or the Bluetooth side, had an error or restarted. A short blink that stops by itself needs nothing. If it keeps blinking purple:

1. Connect Patchling and see whether it offers an update. Take it.
2. Update that side by hand, following the [firmware update page](https://woz.lol/foxwizard-midi-multitool-firmware/).
3. If it still blinks, open the case and check the internal data connection between that side's circuit board and the main FoxWizard board in the middle.
4. If nothing brings it back, [send it back to us](https://woz.lol/contact/) for a quick repair.

### Patchling Does Not Connect on iPhone or iPad

Safari and the other iPhone and iPad browsers cannot talk to MIDI devices. Open Patchling in a Web MIDI browser app, see [Patchling on iPhone, iPad and Android](https://woz.lol/patchling-iphone-ipad-android/).

### A USB device does not work on a USB Host port

The FoxWizard may not be getting enough power. A computer or a phone may not give it enough. Plug it into a USB power adapter for the wall, or a battery pack, that is rated for more mA (milliamps). The mA number is printed on the adapter or battery, and a bigger number can supply more power.

### DIN Port Not Working

The plug may be rotated wrong. Rotate it so its notch faces away from the FoxWizard.
