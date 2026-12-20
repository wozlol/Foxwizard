/*
  ARDUINO TOOLS SETTINGS, set these right before uploading. The build stops with the one to change if it can see a wrong one.
  Board package: Raspberry Pi Pico/RP2040 (arduino-pico) 5.x. Library: Adafruit TinyUSB Library.
    Board          Waveshare RP2040 Zero
    Flash Size     2MB (Sketch: 1MB, FS: 1MB)
    USB Stack      Adafruit TinyUSB
    CPU Speed      200 MHz (the default)
  Putting the board in upload mode: short the two FIRMWARE pads, plug in USB, let go of the short, and upload (or drag the .uf2 onto the
  RPI-RP2 drive).
*/
/*
  FoxWizard_Main.ino by woz.lol
  FoxWizard Mini MIDI Multitool firmware, for every FoxWizard. On the Hella it also runs a serial
  link to the host brain (../FoxWizard_USB_Host), which adds a USB
  hub host, one more DIN/TRS MIDI IN, and five more DIN/TRS MIDI OUTs. Without one it runs the same.
  See ../HARDWARE.md.

  Ports: TRS/DIN and USB Device on this board. With a sidecar attached, also USB Host 1-4 (one per
  hub port) and TRS 2-6 (TRS 2 is an input and an output, TRS 3-6 are outputs only).
  USB Adaptor Mode: every input goes to every other port, never back to itself. Router Mode: every
  input goes to every output. Routes take over either default.

  Note: Activity Lights fade in over 1 sec and fade out over 1/2 sec so that the blinking is not
  distracting while playing. LED brightness is scaled by an 11-step knob (see ledBrightnessStep,
  0..10, where 0 is fully off)
  on top of the "balanced max" per-LED ceilings below, which keep the red/green/yellow LEDs looking
  even to the eye at full brightness rather than all blasting 255.

  Purpose:
  - USB-C MIDI device <-> DIN/TRS MIDI adaptor, factory default ("USB Adaptor Mode")
  - Full custom router ("Router Mode" + up to 256 user-defined routes), configured entirely over
    a SysEx protocol from the FOXWIZARD PATCHLING web app (Web MIDI, Chrome). See
    ../SYSEX_PROTOCOL.md for the wire format this file implements — keep both in sync.
  - Activity Lights for DIN/TRS OUT, USB, and DIN/TRS IN
  - Front button, configurable action (panic/pitch/mod/cc/octave) via SysEx

  Wiring:
  - GP1 / board pin 1 = DIN MIDI IN to this RP2040 RX
  - GP0 / board pin 0 = DIN MIDI OUT from this RP2040 TX
  - GP2 = OUT activity light
  - GP3 = USB activity light
  - GP4 = IN activity light
  - GP5 = front button, active LOW with INPUT_PULLUP
  - GP27 = host link TX to host brain GP29 (PIO serial, 2.5, in 2.2 to 2.4 it was GP29 and GP28)
  - GP26 = host link RX from host brain GP28 (PIO serial)

  Arduino setup:
  - Board: Waveshare RP2040-Zero
  - Tools -> USB Stack = Adafruit TinyUSB
  - Tools -> Flash Size = 2MB (Sketch: 1MB, FS: 1MB). Firmware updates over MIDI are staged in
    that FS. Saved settings live in the EEPROM area, which sits at the same address in every layout.

  Factory reset: Patchling's Factory Reset button, a SysEx command. Holding the button while plugging in does nothing (2.1).

  Note on file layout: every struct/enum used as a function parameter type is declared up front,
  before any function definitions. The Arduino IDE auto-generates forward prototypes for every
  function and inserts them right after the #include block — if a custom struct were defined
  further down the file, that auto-generated prototype would reference a type the compiler hasn't
  seen yet and fail to build. Keeping all types at the top sidesteps that.
*/

#include <Arduino.h>
#include "board_check.h" // stops the build with the Tools setting to change if one is wrong
#include <Adafruit_TinyUSB.h>
#include <EEPROM.h>
#include <Updater.h>
#include <LittleFS.h>
#include "foxwizard_link.h"
#include "src/clock_engine.h"
#include "src/echo_engine.h"
#include "src/rolling_history.h"
#include "src/looper.h"
#include "src/loop_lock.h"
#include "src/rr_priority.h"
#include "src/swing.h"
#include "src/usb_coalesce.h"
#include "src/ble_slots.h"
#include "src/fw_relay.h"
#include "hardware/watchdog.h"

// ============================================================================================
// Constants
// ============================================================================================
constexpr uint8_t LED_OUT_MAX = 128; // Red — balanced max, NOT literal 255 (keeps colors even)
constexpr uint8_t LED_USB_MAX = 96;  // Green
constexpr uint8_t LED_IN_MAX = 223;  // Yellow

constexpr uint8_t PIN_DIN_MIDI_TX = 0;
constexpr uint8_t PIN_DIN_MIDI_RX = 1;
constexpr uint8_t PIN_LED_OUT = 2;
constexpr uint8_t PIN_LED_USB = 3;
constexpr uint8_t PIN_LED_IN = 4;
constexpr uint8_t PIN_BUTTON = 5;
constexpr uint32_t DIN_BAUD = 31250;
constexpr uint8_t PIN_LINK_TX = 27; // GP27 to host module GP29, and host module GP28 to GP26 (2.5, in 2.2 to 2.4 it was 29 to 29 and 28 to 28)
constexpr uint8_t PIN_LINK_RX = 26;
constexpr uint8_t PIN_S3_TX = 14;               // to the Bluetooth module (ESP32-S3) RX, GPIO44. Also the USB host module's SWCLK pad
constexpr uint8_t PIN_S3_RX = 15;               // from its TX, GPIO43. Also the USB host module's SWDIO pad
constexpr size_t S3_RX_BUFFER = 1024;
constexpr uint32_t S3_PRESENT_MS = 1500;        // the Bluetooth module counts as present this long after its last port map frame
constexpr uint8_t CLOCK_SOURCE_AUTO = 15;       // Clock: Auto (1.92), the factory setting from 1.98
constexpr size_t LINK_RX_BUFFER = 8192;        // filled by the PIO receive interrupt
constexpr uint16_t LINK_RX_PAUSE_AT = 2048;     // ask the host brain to pause above this many waiting bytes
constexpr uint16_t LINK_RX_RESUME_AT = 1024;    // and to resume below this
constexpr uint16_t LINK_RX_BUDGET = 256;        // bytes parsed per loop, so a flood never starves the rest
constexpr uint8_t INPUT_BUDGET = 64;            // USB Device packets or TRS/DIN bytes handled per loop
constexpr uint32_t WATCHDOG_MS = 4000;          // reboots if the loop ever stops running this long
constexpr uint32_t HOST_PRESENT_MS = 1500;      // host brain counts as present this long after its last port map frame
constexpr uint32_t LED_FADE_IN_MS = 1000;
constexpr uint32_t LED_FADE_OUT_MS = 500;
constexpr uint32_t ACTIVITY_HOLD_MS = 12;
constexpr uint32_t BUTTON_DEBOUNCE_MS = 25;
constexpr uint32_t STARTUP_BEAT_MS = 125;
constexpr uint32_t STARTUP_FADE_MS = 250;
constexpr uint32_t PANIC_FLASH_MS = 35;
constexpr uint32_t BRIGHTNESS_PREVIEW_HOLD_MS = 400;

constexpr uint8_t SYSEX_MFR_ID = 0x7D;   // reserved for non-commercial/educational use
constexpr uint8_t SYSEX_DEVICE_ID = 0x4D; // 'M'
constexpr uint8_t PROTOCOL_VERSION = 14; // 2: 45-byte routes with port masks, GET_STATUS. 3: clock settings, LEARN. 4: 53-byte routes with feature fields, feature blocks. 5: presets. 6: Round Robin Priority order block. 7: Round Robin Velocity. 8: Bluetooth slots and device names. 9: module updates, FW_BEGIN takes a target byte. 10: Bluetooth radio switch. 11: read and write another slot's saved image. 12: preset names and the bundle name. 13: cable tester. 14: Aftertouch Lite
// Both go out as single bytes in the identity reply, a SysEx data byte, so neither may pass 127. 1.128 did: the byte went out as 0x80, a Note Off
// status that cut the reply in two, and Patchling called the unit old firmware. The major number moved to 2 for that reason.
constexpr uint8_t FW_VERSION_MAJOR = 2;
constexpr uint8_t FW_VERSION_MINOR = 38;
static_assert(FW_VERSION_MAJOR <= 127 && FW_VERSION_MINOR <= 127, "a firmware version number goes out as a 7-bit SysEx data byte, 127 at most");
constexpr uint8_t FW_CHUNK_BYTES = 128;          // firmware bytes per FW_DATA message, 147 once packed
constexpr uint32_t FW_REBOOT_DELAY_MS = 300;     // lets the FW_END ACK reach the host before rebooting
const char DEVICE_NAME[] = "FoxWizard Mini MIDI Multitool"; // long name sent in the SysEx IDENTITY_REPLY
const char USB_DESCRIPTOR_NAME[] = "FoxWizard"; // short name shown by the OS/DAW in the USB MIDI port list

constexpr uint16_t MAX_ROUTES = 60; // lowered from 64 in 1.48 when RouteData grew for Break Off a Quad, see the EEPROM layout below
constexpr uint8_t ROUTE_NAME_MAX_LEN = 24; // ASCII characters, enforced web-side too
constexpr uint8_t ROUTE_RAW_BYTES = 17 + ROUTE_NAME_MAX_LEN + 4 + 10; // protocol 1: 41 bytes, protocol 2-3: 45, protocol 4: 53, 55 from 1.48
constexpr uint8_t MAX_PENDING = 64;

// ============================================================================================
// Types
// ============================================================================================
enum SysexCmd : uint8_t {
  CMD_IDENTITY_REQUEST = 0x01,
  CMD_IDENTITY_REPLY = 0x02,
  CMD_GET_GLOBAL = 0x10,
  CMD_GET_STATUS = 0x13,
  CMD_STATUS_DATA = 0x14,
  CMD_LEARN = 0x15,
  CMD_LEARN_DATA = 0x16,
  CMD_GET_FEATURE = 0x17,
  CMD_FEATURE_DATA = 0x18,
  CMD_SET_FEATURE = 0x19,
  CMD_GLOBAL_DATA = 0x11,
  CMD_SET_GLOBAL = 0x12,
  CMD_GET_ROUTE_COUNT = 0x20,
  CMD_ROUTE_COUNT = 0x21,
  CMD_GET_ROUTE = 0x22,
  CMD_ROUTE_DATA = 0x23,
  CMD_ADD_ROUTE = 0x24,
  CMD_SET_ROUTE = 0x25,
  CMD_DELETE_ROUTE = 0x26,
  CMD_MOVE_ROUTE = 0x27,
  CMD_CLEAR_ALL_ROUTES = 0x28,
  CMD_PREVIEW_BRIGHTNESS = 0x30,
  CMD_PLAY_NOTE = 0x33, // Patchling's piano: on, note, velocity to every port on every channel, no reply
  CMD_CLEAR_PLOCKS = 0x34, // 1.59: forget every Per-Note Parameter Lock, no payload, no reply
  CMD_GET_HOST_REPORT = 0x35, // 1.63: payload page 0 to 2 (0 or 1 before 1.74)
  CMD_HOST_REPORT_DATA = 0x36, // page, 1 when the whole report has arrived, then pack7 of that page's 120 bytes
  CMD_GET_PRESETS = 0x37, // 1.102
  CMD_PRESET_DATA = 0x38, // slot count, active slot (0-15), slots in use as a 16-bit mask in 7-bit bytes, low first
  CMD_SET_PRESET_SLOTS = 0x39, // payload: the slot count, 1-16
  CMD_SELECT_PRESET = 0x3A, // payload: the slot, 0-15. Silences everything, loads it, acknowledged once it is live
  CMD_GET_SLOTS = 0x3B, // 2.2: payload 0 for the summary, 1-8 for a host slot, 9 for BLE Device
  CMD_SLOT_DATA = 0x3C, // the index, then that record
  CMD_GET_PRESET_IMAGE = 0x3E, // 2.7: payload slot, offset (2 bytes). Another slot's saved image, 64 bytes at a time, without switching to it
  CMD_PRESET_IMAGE = 0x3F, // slot, offset (2), the image's size (2), then pack7 of up to 64 bytes from that offset
  CMD_BLE_ACTION = 0x3D, // 2.2: payload action, value. 1 learning on or off, 2 forget a slot, 3 the module's USB port (0 USB MIDI host, 1 USB MIDI device), 4 the module's Bluetooth radio (0 on, 1 off)
  CMD_COMMIT = 0x31,
  CMD_FACTORY_RESET = 0x32,
  CMD_FW_BEGIN = 0x40,
  CMD_FW_DATA = 0x41,
  CMD_FW_END = 0x42,
  CMD_PUT_PRESET_IMAGE = 0x43, // 2.7: payload slot, step. Step 0 begins with the image's size (2 bytes), step 1 sends offset (2 bytes) then pack7 of up to 64 bytes, step 2 ends
  CMD_GET_PRESET_NAMES = 0x44, // 2.8: payload page 0-4. Four names to a page, answered with CMD_PRESET_NAMES
  CMD_PRESET_NAMES = 0x45, // page, then four names of 24 ASCII characters each, zero-padded. Names 0-15 are the presets, 16 is the bundle
  CMD_SET_PRESET_NAMES = 0x46, // 2.8: payload page, then the page's four names. Acknowledged once the names file is written
  CMD_TESTER = 0x47, // 2.9: payload action (0 stop, 1 start, 2 ping, 3 start if off), for a ping its number and Patchling's USB level. A ping answers TESTER_DATA
  CMD_TESTER_DATA = 0x48, // ping number, light (0 off, 1 green, 2 yellow, 3 red), flags (bit 0 a cable was found, bit 1 no cable at the start), sample count, samples 0-100
  CMD_TESTER_FRAME = 0x49, // the test signal on TRS/DIN: F0 7D 4D 49 number F7, never answered
#ifdef FW_DIAG
  CMD_DIAG_STACK_DIVE = 0x7C, // test builds only: really uses the stack, payload the number of frames (64 bytes each)
#endif
  CMD_ACK = 0x7E
};
#ifdef FW_DIAG
uint8_t diagStackDive(uint8_t frames); // defined with the stack readout below
#endif

enum AckStatus : uint8_t {
  ACK_OK = 0,
  ACK_ERR_BAD_INDEX = 1,
  ACK_ERR_BAD_DATA = 2,
  ACK_ERR_FULL = 3,
  ACK_ERR_UPDATE = 4
};

// Input sources. DEV_BOTH is only a legacy route input value, meaning TRS/DIN and USB Device.
enum : uint8_t { DEV_TRS = 0, DEV_USB = 1, DEV_BOTH = 2, DEV_HOST = 3, DEV_TRS2 = 4 };
constexpr uint8_t SOURCE_COUNT = 5;
// Ports, one bit each, for route inPorts/outPorts and every output mask. TRS 3-6 are outputs only.
// Bits 0-1 match the legacy outDevice values (1 TRS/DIN, 2 USB Device, 3 both).
constexpr uint16_t PORT_TRS = 1u << 0;
constexpr uint16_t PORT_USB = 1u << 1;
constexpr uint16_t PORT_HOST1 = 1u << 2;     // USB Host 1-4 are bits 2-5, USB Host 5-7 are bits 11-13 (1.74)
constexpr uint16_t PORT_TRS2 = 1u << 6;      // TRS 2-6 are bits 6-10
constexpr uint16_t PORT_HOST_ALL = 0x383C;
constexpr uint16_t PORT_TRS2_6 = 0x07C0;
constexpr uint16_t PORT_BLE_DEVICE = 1u << 14; // 2.2: BLE Device, the FoxWizard's own Bluetooth MIDI port. Host slot 9
constexpr uint16_t PORT_BLE_SHARED = 1u << 15; // 2.2: host slot 8, only ever a BLE Host. USB Host slots 5-7 also go to BLE Hosts when no USB device has them
constexpr uint8_t BLE_SHARED_SLOT = 8;
constexpr uint8_t BLE_DEVICE_SLOT = 9;
constexpr uint8_t BLE_MAIN_HANDLES = 4; // BLE Hosts the main brain keeps track of, the module has fewer (BLE_HOSTS_MAX), RAM is tight
constexpr uint8_t PORT_COUNT = 16;
constexpr uint8_t LINK_PORTS_MAX = HOST_SLOTS + 5 + 6; // the link ports an output mask can name: the USB Host slots, TRS 2-6 and the Bluetooth ports
constexpr uint8_t S3_VPORT = 0x20; // link port numbers from here are on the Bluetooth module's link: S3_VPORT + its port
enum : uint8_t { MODE_USB_ADAPTOR = 0, MODE_ROUTER = 1 };
enum : uint8_t {
  BTN_PANIC = 0,
  BTN_PITCH_UP = 1,
  BTN_PITCH_DOWN = 2,
  BTN_MOD = 3,
  BTN_CC_MOMENTARY = 4,
  BTN_CC_TOGGLE = 5,
  BTN_OCTAVE_UP = 6,
  BTN_OCTAVE_DOWN = 7,
  BTN_NOTE_MOMENTARY = 8,
  BTN_NOTE_TOGGLE = 9,
  BTN_TAP_TEMPO = 10,
  BTN_LOOPER = 11,
  BTN_PRESET = 12 // 1.102: the next preset
};
enum MsgKind : uint8_t {
  MK_NOTE = 0,
  MK_CC = 1,
  MK_PC = 2,
  MK_PITCH = 3,
  MK_POLY_AT = 4,
  MK_CHAN_PRESSURE = 5,
  MK_SYSEX = 6,
  MK_COMMON = 7,    // System Common: MTC Quarter Frame 0xF1, Song Position 0xF2, Song Select 0xF3, Tune Request 0xF6
  MK_CLOCK = 8,     // System Realtime: Clock 0xF8 only — split from the rest since it's continuous chatter (24/quarter note during playback) rather than a rare one-off event
  MK_REALTIME = 9   // System Realtime, everything else: Start 0xFA, Continue 0xFB, Stop 0xFC, Active Sensing 0xFE, Reset 0xFF
};

#pragma pack(push, 1)
struct RouteData {
  uint8_t flags;      // bit7 enabled, bit6 inPorts/outPorts in use, bits1-0 legacy inputDevice
  uint8_t inChLow;
  uint8_t inChHigh;
  uint8_t typeFlags;  // bit0 note,1 cc,2 pc,3 pitch,4 polyAT,5 chanPressure,6 sysex,7 polyAT mapped to CC
  uint8_t noteStart;
  uint8_t noteEnd;
  uint8_t ccStart;
  uint8_t ccEnd;
  uint8_t outDevice;  // legacy outputs (bit0 TRS/DIN, bit1 USB Device), used when flags bit6 is clear
  uint8_t outChLow;
  uint8_t outChHigh;
  uint8_t transpose;  // semitone + 64
  uint8_t velocityScale; // percent, 10-200, applied to outgoing Note On velocity (100 = unchanged)
  uint8_t ccMapStart;
  uint8_t atMapCC;    // destination CC number when typeFlags bit7 is set (poly aftertouch remapped to CC)
  uint8_t cpMapCC;    // bit7=channel pressure remapped to CC, bits6-0=destination CC number
  uint8_t flags2;     // bit0=Mono Retrig, bit1=Round Robin, bit2=System Common, bit3=System Realtime (Transport, everything but Clock), bit4=MIDI Clock, bit5=Round Robin Random (true random channel pick instead of cycling; only meaningful with bit1 set), bit6=Round Robin Priority (1.108, the first free channel in rank order; with bit1 set, wins over bit5)
  char name[ROUTE_NAME_MAX_LEN]; // ASCII, zero-padded, not necessarily NUL-terminated if it fills the buffer
  uint16_t inPorts;   // PORT_* inputs, used when flags bit6 is set
  uint16_t outPorts;  // PORT_* outputs, used when flags bit6 is set
  // Protocol 4. Zero means off in every field.
  uint16_t features;  // FEATURE_* switches, see the feature blocks
  uint8_t arpSlot;    // 0 none, 1-4 arp slot
  uint8_t scaleLayout; // LAYOUT_* for a Scale route. Key and scale are global, the Layout is per route
  uint16_t chordMask; // Auto Chord positions: bit k = scale position k+1 on a Scale route, else k semitones
  uint8_t launchpadOctave; // 0-2 octaves down, a Launchpad route's whole output shifted (1.48, was a bit0 flag)
  // Break Off a Quad (1.48): one 4x4 grid block reports as if it arrived fresh on its own channel,
  // starting from its own note, so a route listening on that channel picks it up untouched by
  // anything else this route does. bit0 on, bits1-2 quadrant (0 lower-left, 1 upper-left, 2
  // lower-right, 3 upper-right, matching launchpadGridNote's block numbering), bits3-6 channel 0-15.
  uint8_t launchpadQuad;
  uint8_t launchpadQuadStart; // the quad's first note, default 36
  uint8_t flags3; // bit0=Looper off (1.48): this route's notes are skipped by the looper's input capture
};

struct GlobalSettings {
  uint8_t mode;
  uint8_t buttonAction;
  uint8_t buttonParamA;
  uint8_t buttonParamB;
  uint8_t buttonToggleMomentary;
  uint8_t ledBrightnessStep;
  // Global clock (protocol 3). Zero means the default in every field, see effectiveBpm() and friends,
  // so saves from before these fields existed load as defaults.
  uint8_t clockSource;  // 0 = the FoxWizard is master, 1-14 = follow port bit 0-13 (TRS/DIN ... USB Host 7), 15 = Auto (1.92)
  uint16_t bpm;         // 20-300, 0 = 120
  uint8_t beatsPerBar;  // time signature top, 0 = 4
  uint8_t beatUnit;     // time signature bottom (2, 4, 8, 16), 0 = 4
  uint8_t clockOut;     // 1 = send MIDI clock to every port while master
  uint8_t tapType;      // tap tempo trigger: 0 none, 1 note, 2 CC
  uint8_t tapChannel;   // 0-15, 16 = any channel
  uint8_t tapNumber;    // note or CC number
};
#pragma pack(pop)

static_assert(sizeof(RouteData) == ROUTE_RAW_BYTES, "RouteData must stay wire-compatible");
static_assert(sizeof(GlobalSettings) == 15, "GlobalSettings layout is saved to flash, append only");
constexpr uint8_t GLOBAL_WIRE_BYTES = 15; // GLOBAL_DATA/SET_GLOBAL payload, bpm sent as two 7-bit bytes

enum LedPhase { LED_OFF, LED_RISING, LED_ON, LED_FALLING };

struct ActivityLed {
  uint8_t pin;
  uint8_t baseMax;
  uint8_t maxLevel;
  LedPhase phase = LED_OFF;
  uint32_t phaseStartMs = 0;
  uint32_t lastActivityMs = 0;
  uint8_t currentLevel = 0;
  uint8_t fadeStartLevel = 0;
  bool activitySeen = false;
};

struct PendingMsg {
  bool used;
  uint8_t channel;
  uint8_t kind;
  uint8_t number;
  uint8_t statusHi;
  uint8_t data1;
  uint8_t data2;
  uint8_t len; // bytes to actually transmit (1-3)
};

struct SysexState {
  enum Phase { IDLE, PEEK1, PEEK2, OURS, FORWARDING } phase = IDLE;
  uint8_t cmdBuf[160]; // largest is FW_DATA: cmd(1) + index(2) + pack7(FW_CHUNK_BYTES=128) which packs to 147 bytes = 150 needed
  uint8_t cmdLen = 0;
  uint16_t fwdPorts = 0;
};

// Small per-source accumulators so a USB-bound sysex forward can be chunked into 3-byte USB-MIDI
// packets without the DIN-origin and USB-origin (echo, Router Mode) streams corrupting each other.
struct UsbOutSysexAccum {
  uint8_t buf[3];
  uint8_t len = 0;
};
// Forward declared with its default here: Arduino's auto-prototype generation doesn't pick up a
// default argument reliably, and it can only be specified once between declaration and definition.
void usbSysexByte(UsbOutSysexAccum &accum, uint8_t b, bool activity = true);

struct DinParser {
  uint8_t runningStatus = 0;
  uint8_t data[2] = {0, 0};
  uint8_t needed = 0;
  uint8_t have = 0;
};

// ============================================================================================
// Globals
// ============================================================================================
Adafruit_USBD_MIDI usb_midi;
SerialPIO linkSerial(PIN_LINK_TX, PIN_LINK_RX, LINK_RX_BUFFER);
SerialPIO s3Serial(PIN_S3_TX, PIN_S3_RX, S3_RX_BUFFER); // the Bluetooth module, 2.2

RouteData routes[MAX_ROUTES];
uint16_t routeCount = 0;
GlobalSettings globalSettings;

ActivityLed ledOut = {PIN_LED_OUT, LED_OUT_MAX, LED_OUT_MAX};
ActivityLed ledUsb = {PIN_LED_USB, LED_USB_MAX, LED_USB_MAX};
ActivityLed ledIn = {PIN_LED_IN, LED_IN_MAX, LED_IN_MAX};

PendingMsg pending[PORT_COUNT][MAX_PENDING]; // one dedup table per output port
void flushPending();
uint8_t pendingCount[PORT_COUNT] = {0};

SysexState dinSysex;
SysexState usbSysex;
bool testerOn = false; // the cable tester owns the TRS/DIN jacks, see Cable tester. RAM only, a power cycle ends it
uint32_t testerDrainUntilMs = 0; // after the tester stops, TRS/DIN input still in flight is dropped until then
void serviceTester();
void serviceTesterLeds();
UsbOutSysexAccum usbOutFrom[SOURCE_COUNT];  // per source, so two SysEx streams never mix
UsbOutSysexAccum linkOutFrom[SOURCE_COUNT];

MidiQueue<LinkFrame, 64, 0> linkRtQueue;         // realtime and control frames, always sent first
MidiQueue<LinkFrame, 1024, 64> linkNormalQueue;  // everything else, waits here while the host brain pauses us
LinkFrame linkTxFrame;
uint8_t linkTxPos = LINK_FRAME_BYTES; // LINK_FRAME_BYTES = no frame in progress
LinkFrameReader linkReader;
// The link carries UMP. Each host port's MIDI 1.0 packets are turned into UMP on the way out and back on the way in (1.99).
LinkMessageReader linkMessage;
fw::ump::UsbMidiToUmp linkUp[LINK_PORT_COUNT];
fw::ump::UmpToUsbMidi linkDown[LINK_PORT_COUNT];
bool hostAskedPause = false;
uint32_t hostFlowMs = 0;
bool pausingHost = false;
uint32_t lastFlowSentMs = 0;
SysexState hostSysex[LINK_PORT_COUNT]; // per host port, so two devices' SysEx never mix on input
uint8_t currentHostPort = 1;             // USB Host slot (1-7) of the USB Host message being handled
uint8_t hostPortMask = 0;                // the host brain's mounted-slots byte: slot s is bit hostMaskBit(s), see foxwizard_link.h
bool hostHasTrs = true;                  // bit 4 of the port map byte: the sidecar has TRS 2-6 wired
                                          // (a board added on top of it), not just a bare module
uint8_t hostFwVersion = 0;
uint8_t hostDropCount = 0;               // host brain's dropped-message count, saturates at 127
uint8_t hostRestartReason = 0;           // RESTART_* from the host brain's last start
uint8_t hostRestartPort = 0;             // hub port, for RESTART_WEDGE
uint8_t hostRestartCount = 0;            // recovery restarts since the host brain powered up, saturates at 127
bool hostRestartSeen = false;            // hostRestartCount holds a real value
bool hostRestarted = false;              // set when the host brain restarts, handled in the loop
bool hostHubSeen = false;                // 1.71: the host brain has said what hubs it has (host firmware 4)
uint8_t hostHubJacks = 0;                // downstream jacks of the hubs attached, 0 with no hub
uint8_t hostHubCount = 0;                // hubs attached
uint8_t hostWaiting = 0;                 // devices plugged in with no free USB Host slot
uint8_t hostReport[HOST_REPORT_BYTES];   // 1.63: the host brain's report from its last restart
uint8_t hostReportGot[(HOST_REPORT_BYTES / 2 + 7) / 8]; // which 2-byte pieces have arrived
constexpr uint8_t HOST_REPORT_PAGE = 120; // bytes of the report in each reply

// The Bluetooth module (2.2), see the section on it below.
MidiQueue<LinkFrame, 32, 0> s3RtQueue;
MidiQueue<LinkFrame, 128, 16> s3NormalQueue;
LinkFrame s3TxFrame;
uint8_t s3TxPos = LINK_FRAME_BYTES;
LinkFrameReader s3Reader;
LinkMessageReader s3Message;
fw::ump::UsbMidiToUmp s3Up[BLE_MAIN_HANDLES + 1];   // index 0 is BLE Device, 1 and up the BLE Host handles, see s3Index()
fw::ump::UmpToUsbMidi s3Down[BLE_MAIN_HANDLES + 1];
SysexState bleSysex[2]; // BLE Device, and the BLE Hosts together: a SysEx from a Bluetooth device is rare
bool s3AskedPause = false;
uint32_t s3FlowMs = 0;
bool pausingS3 = false;
uint32_t lastS3FlowSentMs = 0;
uint32_t s3LastStatusMs = 0;
uint8_t s3FwVersion = 0;
uint8_t s3Mask = 0;      // BLE Host handles connected, handle h is bit h-1
uint8_t s3Flags = 0;     // bit 0 BLE Device connected (Bluetooth or its USB device port), 1 learning, 2 scanning, 3 peripheral window, 4 USB host, 5 unused, 6 radio off, 7 asleep (module 14)
uint32_t s3ListenUntilMs = 0; // asleep, the module listens for a moment after each frame it sends
uint8_t s3Hosts = 0;
uint8_t s3BoardCheck = 0;
bool s3WasPresent = false;
fw::slots::Table slotTable;
uint8_t bleHandleSlot[BLE_MAIN_HANDLES + 1];    // handle -> host slot it holds, 0 none
uint8_t bleSlotHandle[BLE_DEVICE_SLOT + 1]; // host slot -> handle, 0 none
uint8_t bleWaitSlot[BLE_MAIN_HANDLES + 1];      // a USB Host slot asked for, waiting for the host brain's yes
uint32_t bleWaitSinceMs[BLE_MAIN_HANDLES + 1];
uint8_t bleRefused = 0;                    // handles sent away, until they leave
uint8_t bleHandleAddr[BLE_MAIN_HANDLES + 1][6];
uint8_t bleAddrGot[BLE_MAIN_HANDLES + 1];       // bit n = part n of the address has arrived, part 3 is what kind of device it is
uint8_t bleHandleKind[BLE_MAIN_HANDLES + 1];    // MODULE_KIND_USB or MODULE_KIND_BLE
char bleHandleName[BLE_MAIN_HANDLES + 1][NAME_CHARS + 1];
char bleNameStage[BLE_MAIN_HANDLES + 1][NAME_CHARS + 1];
char usbSlotStage[HOST_SLOTS + 1][NAME_CHARS + 1];
uint8_t usbSlotNew = 0;                    // USB Host slots that mounted since their name last came, slot n is bit n-1
uint8_t bleReserveWanted = 0;              // USB Host slots held for Bluetooth, sent to the host brain
uint8_t bleReserveHonored = 0;             // what it says it is holding
uint8_t slotsGeneration = 0;               // changes whenever Patchling would show something different
bool bleKnownDirty = true;
uint8_t bleAllowedSent = 0xFF;
uint32_t bleAllowMs = 0;
uint32_t bleKnownMs = 0;
uint32_t bleReserveMs = 0;
bool slotsSaveWait = false;
uint32_t slotsChangedMs = 0;

// Stuck-note guard. Every key held on an input, by the channel and note it arrived with, before any Launchpad translation:
// 0 = not held, 1-7 = the USB Host port, 0x80 = TRS 2, 0x81 = USB Device, 0x82 = TRS/DIN. If the host brain restarts or
// disappears, the Note Offs of its inputs never arrive, so the main brain releases them itself, through the same routes. A
// preset change (1.105) releases them all, so every route, arp and feature sends the Note Offs it owes, as for a real release.
uint8_t inputHeld[16][128];
// 1.77: which notes the user is holding right now (bit 0), so the loop letting go of a note you're
// still holding doesn't drop it. The loop's own holds are what loopSounding says it's playing (1.78),
// so a flag can't be left set with nothing to clear it.
uint8_t noteOwners[16][128];

// 1.83, how hard the main loop is working since Patchling last asked, for its clock row: the longest
// pass round the loop, passes the link input limit stopped reading with more waiting, passes input was
// held back because an output queue was filling, and how full the output queues and the link got.
uint16_t perfLoopMaxUs = 0;
uint16_t perfLinkLimitHits = 0;
uint16_t perfInputHeldBack = 0;
uint16_t perfLinkHigh = 0;   // bytes waiting from the host brain
uint16_t perfTrsHigh = 0;    // bytes queued for TRS/DIN
uint16_t perfUsbHigh = 0;    // packets queued for USB
uint16_t perfRepeatOn = 0;   // 1.87: a Note On for a key already down
uint16_t perfStrayOff = 0;   // a Note Off for a key not down
uint16_t perfLoopOrphanOff = 0; // the loop played a Note Off nothing of the loop's was holding
uint16_t perfLoopRepeatOn = 0;  // the loop played a Note On for a note it was already sounding
bool noteOffSwallowed = false; // this Note Off is for a note the other still holds
bool hostWasPresent = false;
bool hostEverPresent = false; // the first time the host brain appears isn't a return
uint32_t hostLastStatusMs = 0;

DinParser dinParser;

uint8_t replyBuf[160];

// ============================================================================================
// Feature blocks: settings shared by the route(s) that switch a feature on, saved after the routes.
// Each block has a type and a fixed size. A route switches a feature on with a FEATURE_* bit.
// ============================================================================================
constexpr uint16_t FEATURE_NOTE_TO_CC = 1u << 0; // only the first route with it on uses it
constexpr uint16_t FEATURE_LAUNCHPAD = 1u << 1;  // same
constexpr uint16_t FEATURE_SCALE = 1u << 2;      // any number of routes, each with its own Layout
constexpr uint16_t FEATURE_AUTO_CHORD = 1u << 3; // any number of routes, each with its own chord
constexpr uint16_t FEATURE_ECHO = 1u << 4;       // only the first route with it on uses it
constexpr uint16_t FEATURE_STUTTER = 1u << 5;    // same
constexpr uint16_t FEATURE_CC_MAP = 1u << 6;     // CC to Feature, same
constexpr uint16_t FEATURE_PLOCK = 1u << 7;      // Per-Note Parameter Lock (1.59), same

constexpr uint8_t FEATURE_TYPE_SCALE = 3;
constexpr uint8_t FEATURE_TYPE_ARP_1 = 4; // arp slots 1-4 are types 4-7
constexpr uint8_t ARP_SLOTS = 4;
constexpr uint8_t FEATURE_TYPE_ECHO = FEATURE_TYPE_ARP_1 + ARP_SLOTS; // 8
constexpr uint8_t FEATURE_TYPE_STUTTER = FEATURE_TYPE_ECHO + 1; // 9
constexpr uint8_t FEATURE_TYPE_LOOPER = FEATURE_TYPE_STUTTER + 1; // 10
constexpr uint8_t FEATURE_TYPE_NOTE_MAP = FEATURE_TYPE_LOOPER + 1; // 11, Note to Feature
constexpr uint8_t FEATURE_TYPE_CC_MAP = FEATURE_TYPE_NOTE_MAP + 1;  // 12, CC to Feature
constexpr uint8_t FEATURE_TYPE_LP_ACTIONS = FEATURE_TYPE_CC_MAP + 1; // 13, Launchpad buttons
constexpr uint8_t FEATURE_TYPE_PLOCK = FEATURE_TYPE_LP_ACTIONS + 1; // 14, Per-Note Parameter Lock
constexpr uint8_t FEATURE_TYPE_RR_ORDER = FEATURE_TYPE_PLOCK + 1; // 15, Round Robin Priority channel orders, shared by all routes, see rr_priority.h
constexpr uint8_t FEATURE_TYPE_LAST = FEATURE_TYPE_RR_ORDER;

// Launchpad: the 16 round buttons, top row left to right (CC 104-111) then the side column top to
// bottom (X-Y notes 8, 24 ... 120). Each runs a mapper action.
constexpr uint8_t LAUNCHPAD_BUTTONS = 16;

// The mapper's actions (1.40), shared by Note to Feature, CC to Feature and the Launchpad buttons. Each
// is type plus up to three values:
//   NOTE a note | CC_MOMENTARY a cc | CC_TOGGLE a cc | CC_VALUE a cc, the velocity or CC value through
//   CC_LEVEL a cc, b level, stays | TRANSPORT a TRANSPORT_* | PROGRAM a program | PROGRAM_STEP a 0 down 1 up
//   LIVE_CHANNEL a channel, toggles the route's output to just that channel for the session
//   LIVE_VELOCITY a 0 follows the value (10-200%), 1-20 toggles 10-200% | LOOPER a LOOP_ACT_* | TAP_TEMPO
enum : uint8_t {
  ACT_NONE = 0, ACT_NOTE, ACT_CC_MOMENTARY, ACT_CC_TOGGLE, ACT_CC_VALUE, ACT_CC_LEVEL, ACT_TRANSPORT,
  ACT_PROGRAM, ACT_PROGRAM_STEP, ACT_LIVE_CHANNEL, ACT_LIVE_VELOCITY, ACT_LOOPER, ACT_TAP_TEMPO,
  ACT_LIVE_CHANNEL_STEP, ACT_ARP_DIV_STEP, ACT_STUTTER_LENGTH, ACT_QUAD_TOGGLE, ACT_ECHO_TOGGLE,
  ACT_NOTE_TOGGLE, ACT_PITCH_RAMP, ACT_MOD_RAMP, ACT_CC_RAMP, // 1.48
  ACT_PANIC, ACT_OCTAVE, // 1.49
  ACT_PLOCK_CLEAR, // 1.59
  ACT_PRESET, // 1.102: a 0 next, 1 previous, 2-17 slot 1-16
  ACT_CH_MUTE, ACT_CH_SOLO, // 2.28: a channel 0-15, b bit0 Global, bit1 Toggle (else Momentary)
  ACT_COUNT
};
enum : uint8_t {
  TRANSPORT_PLAY = 0, TRANSPORT_STOP, TRANSPORT_CONTINUE, TRANSPORT_PAUSE, TRANSPORT_RECORD,
  TRANSPORT_RECORD_EXIT, TRANSPORT_REWIND, TRANSPORT_FAST_FORWARD, TRANSPORT_TO_START, TRANSPORT_COUNT
};
enum : uint8_t {
  LOOP_ACT_BUTTON = 0, LOOP_ACT_PLAY_ARM_REC, LOOP_ACT_STOP_CLEAR_UNDO, LOOP_ACT_PLAY, LOOP_ACT_STOP,
  LOOP_ACT_PAUSE, LOOP_ACT_OVERDUB, LOOP_ACT_CLEAR, LOOP_ACT_UNDO, LOOP_ACT_REC_ARM,
  LOOP_ACT_UN_OVERDUB, LOOP_ACT_RE_OVERDUB, LOOP_ACT_DOUBLE, LOOP_ACT_HALF, // 1.60
  LOOP_ACT_NOTE_DELETE, // 1.66
  LOOP_ACT_COUNT
};
constexpr uint8_t MAP_ENTRIES = 16;
enum : uint8_t { PHASE_RELEASE = 0, PHASE_PRESS = 1, PHASE_VALUE = 2 };
#pragma pack(push, 1)
struct MapAction { uint8_t type, a, b, c; };
struct MapEntry { uint8_t sourcePlusOne; MapAction action; }; // source note or CC + 1, 0 unused
#pragma pack(pop)
MapEntry noteMap[MAP_ENTRIES];      // Note to Feature
MapEntry ccMap[MAP_ENTRIES];        // CC to Feature
MapAction lpActions[LAUNCHPAD_BUTTONS];
bool noteMapToggle[MAP_ENTRIES], ccMapToggle[MAP_ENTRIES], lpToggle[LAUNCHPAD_BUTTONS];

// Note Delete (1.66), see the Note Delete section. Types here so the auto prototypes can see them.
constexpr uint8_t DELETE_KEYS = 16;
constexpr uint8_t DELETE_NOTES = 24;
struct DeleteKey {
  uint8_t device, channel, note, count;
  uint8_t notes[DELETE_NOTES]; // what the key stands for in a loop recorded after routes
};
bool ccMapHeld[MAP_ENTRIES];        // a CC source at 64 and up, so it presses once
constexpr uint8_t LP_NOT_GRID = 0xFF; // not a grid pad: a side button, or outside the grid

// Scale: the global key (the yellow Scale row) and the Scale route's Layout. Zero is C Major, Next
// Note Up, no chord.
enum : uint8_t { LAYOUT_NEXT_UP = 0, LAYOUT_WHITE_KEYS = 1, LAYOUT_PAD_5THS = 2, LAYOUT_PAD_4THS = 3, LAYOUT_PAD_3RDS = 4 };
#pragma pack(push, 1)
struct ScaleSettings {
  uint8_t root;      // 0-11, C to B
  uint8_t scaleType; // index into SCALES
  uint8_t spare[6];  // Layout and chord are per route
};
#pragma pack(pop)
struct ScaleDef { uint8_t size; uint8_t steps[7]; }; // semitones above the root
ScaleSettings scaleSettings;

// Arp: up to 4 slots, each used by the one route whose arpSlot points at it. Zero means the default
// in every field: Up, 1/16, 1 octave, 50% gate, played velocity, no hold.
// Modes 0-5 are ARPnMIDI's classic modes (its TRIGGER is Drum Roll/Chord Pulse here), 6-12 its
// 16-step patterns.
enum : uint8_t {
  ARP_UP = 0, ARP_DOWN, ARP_UPDOWN1, ARP_UPDOWN2, ARP_DRUM, ARP_RANDOM,
  ARP_PAT_UP_4STEP, ARP_PAT_RHYTHM, ARP_PAT_OSTINATO, ARP_PAT_OCTAVE_WALK, ARP_PAT_FIFTH, ARP_PAT_BASS_CHORD, ARP_PAT_CHORD_RUN,
  // 1.20. As Played: the order the notes were pressed. Converge: outside in. Diverge: inside out.
  // Thumb: the lowest note between each of the others. Pinky: the highest between each of the others.
  ARP_AS_PLAYED, ARP_CONVERGE, ARP_DIVERGE, ARP_THUMB, ARP_PINKY,
  ARP_MODE_COUNT
};
constexpr uint8_t ARP_SQUARES = 7; // division table squares besides the default one, arp and echo
#pragma pack(push, 1)
struct DivisionSquare {
  uint8_t divisionPlus1; // fw::MusicalDivision + 1, 0 = square not used
  uint8_t triggerType;   // 0 none, 1 note, 2 CC (64 and up). Held, it plays this division
  uint8_t triggerChannel; // 0-15, 16 = any
  uint8_t triggerNumber;
};
struct ArpSettings {
  uint8_t mode;          // ARP_*
  uint8_t divisionPlus1; // fw::MusicalDivision + 1, 0 = 1/16
  uint8_t octaves;       // 1-4, 0 = 1
  uint8_t gatePercent;   // 5-100, 0 = 50
  uint8_t velocity;      // 1-127 fixed, 0 = each note's own velocity
  uint8_t holdType;      // 0 none, 2 CC (64 and up holds, like a sustain pedal)
  uint8_t holdChannel;   // 0-15, 16 = any
  uint8_t holdNumber;    // CC number
  uint8_t aftertouchVelocity; // 1 = velocity follows channel pressure, ARPnMIDI's drum roll option. 2.17: 2 = Aftertouch Lite, the same, and the pressure goes no further than the arp
  uint8_t bypassChannel; // 0 off, 1-16: the held notes also play unarped on this channel
  uint8_t bassChannel;   // 0 off, 1-16: the lowest held note plays an octave down here, retriggering
  uint8_t defaultTriggerType;    // the default square's trigger, 0 none, 1 note, 2 CC: turns the arp
  uint8_t defaultTriggerChannel; // off and on until power off. 0-15, 16 = any
  uint8_t defaultTriggerNumber;
  uint8_t followsLiveChannel; // 1.40: with a live output channel on, 1 keeps arpeggiating onto it, 0 plays straight
  uint8_t swingPercent; // 1.116: 0 or 50 straight, 51-75 swung (66 is a triplet feel), see src/swing.h
  DivisionSquare squares[ARP_SQUARES];
  uint8_t swingBase; // 1.116: 0 swings every second 16th, 1 every second 8th
  uint8_t spare2[3];
};
#pragma pack(pop)
ArpSettings arpSettings[ARP_SLOTS];

// Echo: one route. Each note it sends repeats at the echo division, fading out over its repeats.
// Ported from ARPnMIDI's echo engine. A division square's trigger latches its division, pressed
// again it goes back to the default.
#pragma pack(push, 1)
struct EchoSettings {
  uint8_t divisionPlus1; // fw::MusicalDivision + 1, 0 = 1/8
  uint8_t repeats;       // 1-32 echoes before it has faded out, 0 = 4
  uint8_t level;         // 1-100 % of the note's velocity for the first echo, 0 = 70
  uint8_t defaultTriggerType;    // the default square's trigger: turns Echo off and on until power off
  uint8_t defaultTriggerChannel;
  uint8_t defaultTriggerNumber;
  uint8_t beforeRoute;   // 1.49: 1 echoes the route's incoming notes and plays the echoes back in through it, 0 echoes what it sends
  uint8_t momentary;     // 1.58: 0 (default) squares latch, 1 Echo only sounds while a square is held, at its division
  uint8_t global;        // 1.58: 1 echoes everything the FoxWizard sends, every route and unrouted pass-through
  int8_t bounce;         // 1.59: -8..8, positive repeats come closer each time (a dropping ball), negative spread out, 0 even
  uint8_t naturalFade;   // 1.59: 1 each repeat loses the same share of loudness, like a ball's bounces, 0 an even fade
  uint8_t spare[5];
  DivisionSquare squares[ARP_SQUARES];
  uint8_t spare2[4];
};
#pragma pack(pop)
EchoSettings echoSettings;
fw::EchoEngine echoEngine;
uint16_t echoRouteIdx = 0xFFFF; // the route with Echo on, 0xFFFF none
int8_t echoLatched = -1;        // the division square latched, -1 the default
bool echoCcHeld[ARP_SQUARES + 1]; // a CC trigger held at 64 and up, so a stream of values acts once
bool echoOff = false;           // turned off by the default square's trigger

// Stutter: one route. Holding a division square's note or CC loops that length of what the route just
// played, muting it live, until released or the runout. Every square is momentary, the default too.
// Ported from ARPnMIDI's rolling history and repeater.
#pragma pack(push, 1)
struct StutterSettings {
  uint8_t divisionPlus1; // the default square, fw::MusicalDivision + 1, 0 = 1/8
  uint8_t maxBars;       // runout: 1-16 bars, then it lets go by itself. 0 (the default) or 127 (Patchling's Off) = never
  uint8_t defaultTriggerType;
  uint8_t defaultTriggerChannel;
  uint8_t defaultTriggerNumber;
  uint8_t beforeRoute;   // 1.49: 1 loops the route's incoming notes and plays the loop back in through it, 0 loops what it sends
  uint8_t latching;      // 1.50: 1 a press latches a square until it's pressed again (or the runout), 0 holds it only while held
  uint8_t global;        // 1.56: 1 loops everything the FoxWizard sends, every route and unrouted pass-through
  uint8_t spare[8];
  DivisionSquare squares[ARP_SQUARES];
  uint8_t spare2[4];
};
#pragma pack(pop)
StutterSettings stutterSettings;

// Per-Note Parameter Lock (1.59), ARPnMIDI's: while a key is held on the lock route, the CCs that
// route receives are kept for that key (the latest value of each), and played back when the key
// plays again. Keyed to the key you press, before Scale, Chord and the arp.
#pragma pack(push, 1)
struct PlockSettings {
  uint8_t delayPlus1; // 0 None: the locks go out just ahead of the note. Else fw::MusicalDivision + 1
  uint8_t glide;      // 1 each CC moves from its last value to the locked one over the Delay
  uint8_t spare[6];
};
#pragma pack(pop)
PlockSettings plockSettings;
constexpr uint16_t PLOCK_MAX = 256;
struct PlockEntry { uint8_t note, cc, value; };
PlockEntry plocks[PLOCK_MAX];       // kept in their own flash file, saved when it's quiet
uint16_t plockCount = 0;
uint16_t plockRouteIdx = 0xFFFF;    // the route with it on, 0xFFFF none
bool plockHeld[128];                // the lock route's keys held now
uint8_t plockLast[128];             // the last value sent or passed for each CC, 0xFF unknown: where a Glide starts
uint32_t plockChanges = 0, plockSavedChanges = 0, plockChangedMs = 0, plockRetryAtMs = 0;
struct PlockGlide { uint64_t startUs; uint32_t durUs; uint8_t cc, from, to, sent, device, channel; bool used; };
constexpr uint8_t PLOCK_GLIDES = 16;
PlockGlide plockGlides[PLOCK_GLIDES]; // locks waiting out the Delay, or gliding over it

// Looper: the button's Looper mode, one loop. Ported from ARPnMIDI's looper engine.
#pragma pack(push, 1)
struct LooperSettings {
  uint8_t bars;           // 0 Free (the take sets the BPM, as one bar), 1-16 bars
  uint8_t quantizePlus1;  // 0 off, else fw::MusicalDivision + 1 that recorded notes snap to
  uint8_t autoOverdub;    // 1: overdub turns on by itself as a new take starts playing
  uint8_t recordInputs;   // 0 records what the routes send out, 1 what comes in, replayed through the routes
  uint8_t doubleTapClears; // 0: holding the button clears (or undoes), a double tap stops. 1: the other way
  uint8_t loopUnroutedOff; // 1.48: 0 (a fresh preset's default) records a note no route matches at all, 1 skips it
  // 1.49: one note or CC that works exactly like the front button in Looper mode, Hold Clears
  // included, without setting Button Action or a mapping. Type 0 none, 1 note, 2 CC. Channel 16 any.
  uint8_t triggerType;
  uint8_t triggerChannel;
  uint8_t triggerNumber;
  uint8_t unusedRecordCcs; // 1.55 to 2.27 Record CCs, 1 on. Replaced by recordCcsOff, so every preset starts with it on
  uint8_t restartOnStart; // 1.93: 1 plays the loop again from its top when the clock it follows sends Start
  uint8_t quantizeSwing; // 1.116: swing of the Record Quantize grid, 0 or 50 straight, 51-75, only while Quantize is on
  uint8_t recordCcsOff; // 2.28: 0 (the default) records CCs, pitch bend and pressure with the notes, 1 records notes only
  uint8_t spare[35];
};
#pragma pack(pop)
LooperSettings looperSettings;
// The looper's thinning of moving controls, see looperCaptureAnalog.
struct LoopAnalogRule {
  uint16_t jitter;  // a turn smaller than this is jitter, not a turn
  uint16_t smooth;  // how far the smoothed value moves before a timed point is stored
  uint16_t far;     // a value this far from the last one stored goes in as it is
  uint8_t turnMs, smoothMs, farMs, settleMs;
};
struct LoopAnalogPrune {
  bool used, pending;
  uint8_t status, key; // status with its channel. key: the CC number or the poly aftertouch note, 0 otherwise
  int8_t direction;
  uint16_t tag, lastStored, lastSeen, filtered;
  uint32_t lastStoredMs, lastSeenMs;
};
// The ports a Launchpad has been heard on, learned from a Launchpad route's grid and button presses,
// and which route each belongs to. No note goes to such a port as it is: every note headed there, from
// any route and channel, lights the pads that play it on that Launchpad route instead, on channel 1.
uint16_t launchpadPorts = 0;
bool lpRepaint = true; // a Launchpad showed up: every button light is sent again
uint8_t launchpadOwner[PORT_COUNT]; // route index per port
// The mapper's live, session-only route changes: an output channel (-1 none) and a velocity percent
// (0 none, else 10-200 in place of the route's Velocity %), and the last program change sent.
int8_t liveChannel[MAX_ROUTES];
uint16_t chMuted[PORT_COUNT];  // Ch Mute (2.28): for each output port, the channels muted there, see chBlockedPorts
uint16_t chSoloed[PORT_COUNT]; // Ch Solo: the channels soloed there
bool chMuteAny = false;
// 2.30: the notes sounding on each channel, one bit each, across every output (256 bytes). Set by a Note On going out, cleared by its
// Note Off, so a channel that mutes can be sent a Note Off for each one. A note held on another output may get a spare Note Off too,
// which a synth ignores.
uint8_t notesOut[16][16];
bool chSendingOffs = false; // the Note Offs a mute sends don't clear the marks, the note may still sound on other outputs
int8_t liveOctave[MAX_ROUTES]; // a mapped Octave Up/Down's shift on that route, -1 to 1, session only
bool quadToggleOff[MAX_ROUTES]; // a mapped ACT_QUAD_TOGGLE's live override, session only
uint8_t liveVelocity[MAX_ROUTES];
uint8_t liveProgram[MAX_ROUTES];
bool looperEmitting = false;   // a loop event is going out: not captured again
bool loopTagsAreInputs = false; // how the loop in memory was recorded, whatever the switch says now
uint32_t lastMusicMs = 0;       // last note in or out, a loop save waits for quiet
// Presets (1.102), see the Presets section. Not part of any preset: the slot count and the active slot.
constexpr uint8_t PRESET_SLOTS_MAX = 16;
uint8_t presetSlots = 1;        // 1-16
uint8_t presetActive = 0;       // 0-15, the slot the live settings came from
uint16_t presetFileMask = 0;    // bit n set when slot n has a file
uint8_t presetRequest = 0xFF;   // a slot waiting for the top of the main loop, 0xFF none
uint8_t presetAckPort = 0xFF;   // the port to tell once a requested slot is live, 0xFF none
bool presetDeviceDirty = false; // the slot count or active slot changed, written once it is quiet
uint32_t presetDeviceDirtyMs = 0;
size_t eepromImageLen = 0;      // the settings image in the EEPROM buffer is this long
uint8_t rrOrderPool[fw::kRrOrderPoolBytes]; // 1.108: Round Robin Priority channel orders, one block for every route

// 1.108: how much room is left. The lowest the free heap has been since power on, and how deep the main stack has gone: the stack is
// painted with a pattern at power on and the deepest write is what is left of it. Reported in GET_STATUS.
// The linker script reserves 2 KB for the main stack (__StackBottom to __StackTop), but with only core 0 running, as here, arduino-pico
// gives core 0 the whole 8 KB scratch block, down to __StackLimit (its docs: "in single core mode, core 0 has the full 8KB of stack space").
// The readout follows the real floor. A sketch that adds setup1/loop1 splits that 8 KB in two, redo the stack numbers then.
extern "C" char __StackBottom, __StackTop, __StackLimit;
uint32_t heapLowestFree = 0xFFFFFFFF;

// 1.110: where the main loop was when the watchdog restarted the unit. Each stage writes its number to a register that survives a
// watchdog restart, and the next start reads it and reports it in GET_STATUS. A stage number stays until another writes over it.
#define CRUMB(n) (watchdog_hw->scratch[2] = (uint32_t)(n))
uint16_t lastRestartCrumb = 0; // 0: power on or a restart the unit asked for, else the stage it was in
uint32_t lastFaultPc = 0;      // 1.112: the address a hard fault stopped at, 0 if the last restart was not one
bool lastFaultSeen = false;

fw::RollingHistory stutterHistory;
fw::HistoryRepeater stutterRepeater;
uint16_t stutterRouteIdx = 0xFFFF;
// Squares held, last pressed on top. ARP_SQUARES = the default square. ARP_SQUARES+1 and up = the
// mapper's Stutter Length action (1/8, 1/4, 1/2, 1, 2 bars), bypassing the route's own squares.
constexpr uint8_t STUTTER_LENGTH_PRESETS = 8; // 1/8, 1/4, 1/2, 1, 2, 4 bars, then 1/16 and 1/32 (2.32)
// Stutter's own division codes past the 19 musical divisions (divisionPlus1 20 and 21), 1.58.
constexpr uint8_t STUTTER_DIV_2_BARS = 20;
constexpr uint8_t STUTTER_DIV_4_BARS = 21;
uint64_t stutterHistoryStartUs = 0; // when the history began filling, 0 empty: how much it can loop
uint8_t stutterHeld[ARP_SQUARES + 1 + STUTTER_LENGTH_PRESETS];
uint8_t stutterHeldCount = 0;
uint8_t stutterPlaying = 0xFF;        // the square looping now, 0xFF none
uint64_t stutterStopUs = 0;
uint8_t stutterLiveOn[16][16];        // live notes sounding per channel, a bit each, released on start
uint8_t stutterLiveVel[16][128];      // each live note's velocity, to carry it into the loop
// Notes already sounding when the looped slice began (a held Bypass or Bass note, a held key) have
// no Note On inside the slice, so the slice alone would drop them. They're carried instead: played
// again at the start of every repeat.
struct StutterCarry { uint8_t channel, note, velocity; };
constexpr uint8_t STUTTER_CARRY_MAX = 32;
StutterCarry stutterCarry[STUTTER_CARRY_MAX];
uint8_t stutterCarryCount = 0;
uint32_t stutterCycleSeen = 0;
bool stutterReplaying = false; // a Before Route loop note is going back into the route
bool stutterEmitting = false;  // a Global Stutter loop note is going out, not heard again
uint16_t stutterPortsFor[16][128]; // Global Stutter: the ports each note last went to, where its loop copy goes
bool echoReplaying = false;    // a Before Route echo is going back into the route
bool stutterCcHeld[ARP_SQUARES + 1];

constexpr uint8_t ARP_MAX_OUT = 48;        // drum mode: notes x octaves at once

struct ArpRuntime {
  bool physical[128];    // keys held right now
  bool latched[128];     // notes kept by hold
  uint8_t velocity[128];
  uint16_t pressOrder[128]; // when each note was pressed, for As Played
  uint16_t pressCount;
  uint8_t physicalCount;
  bool hold;
  bool running;
  uint16_t routeIndex;
  uint64_t pendingStartUs; // 0 = no fresh start waiting
  uint32_t nextStepPulse;
  uint32_t sequenceStep;
  uint8_t patternStep;   // 0-15 through a pattern
  uint8_t active[ARP_MAX_OUT];
  uint8_t activeCount;
  uint64_t gateOffUs;    // 0 = nothing to release
  uint8_t moment[ARP_SQUARES]; // division squares held, last pressed on top
  uint8_t momentCount;
  uint8_t pressure;      // last channel pressure, for aftertouch velocity
  uint8_t sideOn[128];   // bypass channel + 1 each note is sounding on, 0 none
  bool straightOn[128];  // held notes played straight on the route while the arp is off
  uint8_t bassNote;      // bass note + 1 sounding, 0 none
  uint8_t bassCh;        // the channel it's on
};
ArpRuntime arps[ARP_SLOTS];
int8_t liveArpDivision[ARP_SLOTS]; // -1 none, else a fw::MusicalDivision index: a mapped Arp Division Up/Down override
bool arpOff[ARP_SLOTS];                     // turned off by the default square's trigger
bool arpCcHeld[ARP_SLOTS][ARP_SQUARES + 1]; // a CC trigger held at 64 and up, so a stream of values acts once
// Scale and Auto Chord: the notes each held input note plays, so its Note Off releases exactly
// those, and how many held notes share each output note, so releasing one doesn't cut another.
constexpr uint8_t CHORD_MAX = 12;
// One shared pool of held keys for every Scale and Auto Chord route, sized by keys held at once, not
// by routes. Whether an output note still sounds is counted from the pool.
constexpr uint8_t HELD_POOL = 128;
struct HeldKey {
  bool used;
  uint8_t route;
  uint8_t in;
  uint8_t count;
  uint8_t out[CHORD_MAX];
};
HeldKey heldPool[HELD_POOL];

fw::ClockEngine clockEngine; // ported from ARPnMIDI, see src/clock_engine.h

// TRS/DIN output queue. Bytes wait here instead of the loop waiting on the 31,250-baud UART, so
// timing work never stalls. Realtime bytes have their own lane and go first, MIDI allows them
// between any two bytes. Inputs pause while the queue is nearly full, so nothing is dropped.
constexpr uint16_t TRS_QUEUE_BYTES = 2048;
constexpr uint16_t TRS_INPUT_HEADROOM = 512;
constexpr uint8_t TRS_REALTIME_BYTES = 64;
uint8_t trsQueue[TRS_QUEUE_BYTES];
uint16_t trsHead = 0;
uint16_t trsTail = 0;
uint8_t trsRealtime[TRS_REALTIME_BYTES];
uint8_t trsRtHead = 0;
uint8_t trsRtTail = 0;
uint32_t trsDropped = 0;

// USB Device output queue. TinyUSB's own USB MIDI buffer holds only 16 packets and drops what doesn't
// fit, which cut long SysEx replies (a 53-byte route is 23 packets) and bursts like a note cloned to
// 16 channels. Packets wait here instead. Realtime has its own lane and goes first.
constexpr uint16_t USB_QUEUE_PACKETS = 512;
constexpr uint16_t USB_INPUT_HEADROOM = 128;
constexpr uint8_t USB_REALTIME_PACKETS = 32;
uint8_t usbQueue[USB_QUEUE_PACKETS][4];
uint16_t usbHead = 0;
uint16_t usbTail = 0;
uint8_t usbRealtime[USB_REALTIME_PACKETS][4];
uint8_t usbRtHead = 0;
uint8_t usbRtTail = 0;
uint32_t usbDropped = 0;

// Learn (CMD_LEARN): the next Note On or CC from any input is sent back to whoever asked.
constexpr uint32_t LEARN_TIMEOUT_MS = 10000;
bool learnActive = false;
uint8_t learnReplyPort = DEV_USB;
uint32_t learnUntilMs = 0;

// Tap tempo, the usual way: a tap sooner than TAP_MIN_MS after the last is a pad double-firing and is
// ignored (300 BPM is the fastest), the tempo is the median of the last few intervals so one stray tap
// can't pull it, an interval far off the others starts a new tempo, and a gap longer than TAP_RESET_MS
// starts over.
constexpr uint32_t TAP_RESET_MS = 2000;
constexpr uint32_t TAP_MIN_MS = 200;
constexpr uint8_t TAP_HISTORY = 8;
uint32_t tapTimesMs[TAP_HISTORY];
uint8_t tapCount = 0;

// Firmware update over SysEx, see ../SYSEX_PROTOCOL.md. fwNextChunk is the FW_DATA index expected
// next. fwLastChecksum lets a repeated chunk (its ACK was lost and the host retried) be confirmed
// again without writing it twice.
uint16_t fwNextChunk = 0;
uint8_t fwLastChecksum = 0;
bool fwRebootPending = false;
uint32_t fwRebootAtMs = 0;
// A relayed module update (2.3): FW_BEGIN with a target byte sends the image to a module instead of this unit. The main brain
// passes each piece over the module's link and answers Patchling when the module has answered it, see src/fw_relay.h.
constexpr uint8_t UPDATE_HOST_MIN = 10; // the first firmware of each module that takes a relayed update
constexpr uint8_t UPDATE_BLE_MIN = 2;
constexpr uint32_t FW_RELAY_QUIET_MS = 20000; // MIDI to the module being updated stays off this long after the last piece
fw::relay::Relay fwRelay;
uint8_t fwTarget = fw::relay::TARGET_MAIN; // where the update in progress is going
uint32_t fwRelayLastMs = 0;
uint8_t replyLen;

bool lastButtonReading = HIGH;
bool stableButtonState = HIGH;
uint32_t lastButtonChangeMs = 0;

bool buttonHeld = false;
bool ccToggleState = false;
bool noteToggleState = false;
bool octaveToggleState = false;
int8_t currentOctaveShift = 0; // 0 or +12/-12 semitones, applied to routed+default note output

bool rampActive = false;
bool rampRising = false;
int16_t rampValue = 0;
int16_t rampStartValue = 0;
uint32_t rampStartMs = 0;
uint32_t rampDurationMs = 0;


// Per (channel, original note): while Octave Up/Down is the active button action and this channel
// is affected (see octaveShiftMatchesChannel), tracks what a currently-held note is ACTUALLY
// sounding as right now — which port it arrived on, its shifted output note, and its velocity —
// so that (a) the eventual real Note Off releases the exact pitch that's sounding even if the
// shift changed since the press, and (b) a shift change can kill + immediately retrigger every
// currently-held note at the new pitch instead of just cutting it off and leaving it silent until
// the key is released and pressed again. 0xFF in octaveHeldShiftedNote means "not currently held".
uint8_t octaveHeldShiftedNote[16][128];
uint8_t octaveHeldVelocity[16][128];
uint8_t octaveHeldInputDevice[16][128];

// Poly aftertouch -> CC mapping needs to know which currently-held note should "own" the mapped CC
// when more than one note is held, otherwise independently-varying finger pressure on different
// notes would fight over one destination value. Small per-channel note-priority stack: most recent
// Note On goes on top, Note Off removes wherever it is, and the mapped CC always follows whatever's
// on top now — falling back to the next-held note's own last-reported pressure, or to 0 once
// nothing is held. Depth is 128, not a "should be enough" guess — a MIDI channel only has 128
// possible distinct note numbers (0-127), so this is the actual hard ceiling on how many notes
// could ever be simultaneously held, and the overflow-guard in noteStackOn() below can never
// actually trigger. (~8KB of RAM for all 32 channel/device stacks combined, cheap relative to the
// 256KB available.)
constexpr uint8_t NOTE_STACK_DEPTH = 128;
struct NoteHoldStack {
  uint8_t notes[NOTE_STACK_DEPTH];
  uint8_t pressures[NOTE_STACK_DEPTH];
  uint8_t count = 0;
};
NoteHoldStack noteStacks[4][16]; // [TRS/DIN, USB Device, USB Host, TRS 2][channel]

// Mono Retrig / Round Robin — per-route note tracking.
// One shared small table per route serves both features, keyed by the input note number:
//   - Mono Retrig (flags2 bit0): poly->mono conversion. Every held note is tracked with its own
//     velocity and a "how recently was this pressed" order counter; only the most-recently-pressed
//     held note is ever actually sounding, and releasing it recalls whichever remaining held note
//     has the highest order value (falls back through the "next oldest" held note, goes silent once
//     none are left) — same idea as the poly-aftertouch note-priority stack above, applied to notes
//     themselves instead of a mapped CC value.
//   - Round Robin (flags2 bit1): each new Note On cycles to the next of the route's selected output
//     channels rather than fanning out to all of them; the channel actually used is remembered per
//     note so that note's own Note Off is sent back to that same channel, not wherever the cursor
//     has since rotated to.
// Depth 16 (not one slot per possible note number) is a deliberate size/cost tradeoff — both
// features are fundamentally about melodic, mostly-monophonic playing, not dense chords, so this is
// generous headroom rather than a tight cap. If it's ever exceeded, the overflow note simply isn't
// tracked (never silently stuck: it never got an on sent for tracking purposes, so it never needs an
// off either) — same graceful-degradation approach as the poly aftertouch note stack.
constexpr uint8_t ROUTE_NOTE_TRACK_DEPTH = 16;
struct RouteNoteSlot {
  uint8_t note = 0xFF;  // input note number this slot is tracking; 0xFF = empty/free
  uint8_t velocity = 0; // last velocity this note was pressed with (Mono Retrig recall)
  uint16_t order = 0;   // Mono Retrig priority — higher means more recently pressed
  uint8_t channel = 0xFF; // 0-15, output channel this note's Note On actually went to (Round Robin); 0xFF = none yet
};
struct RouteNoteTrack {
  RouteNoteSlot slots[ROUTE_NOTE_TRACK_DEPTH];
  uint16_t orderCounter = 0;
  uint8_t rrCursor = 0;        // Round Robin rotating cursor, this route's own
  bool monoRetrigActive = false;   // is a note currently sounding through Mono Retrig for this route
  uint8_t monoRetrigActiveNote = 0xFF;
};
RouteNoteTrack routeNoteTracks[MAX_ROUTES];

NoteHoldStack &noteStackFor(uint8_t inputDevice, uint8_t channel) {
  return noteStacks[inputDevice == DEV_USB ? 1 : inputDevice == DEV_HOST ? 2 : inputDevice == DEV_TRS2 ? 3 : 0][channel];
}

// The port bit of a USB Host slot, 1-7 (below the types: a function up with the constants would put
// the auto prototypes of everything after it above the types they use).
uint16_t hostPortBit(uint8_t slot) {
  if (slot <= 4) return (uint16_t)(PORT_HOST1 << (slot - 1));
  if (slot <= HOST_SLOTS) return (uint16_t)(1u << (slot + 6));
  return slot == BLE_SHARED_SLOT ? PORT_BLE_SHARED : PORT_BLE_DEVICE; // 2.2: the Bluetooth module's slots
}

// The port a message being handled came in on. USB Host uses currentHostPort.
uint16_t sourcePort(uint8_t inputDevice) {
  switch (inputDevice) {
    case DEV_USB: return PORT_USB;
    case DEV_HOST: return hostPortBit(currentHostPort);
    case DEV_TRS2: return PORT_TRS2;
    default: return PORT_TRS;
  }
}

// Routes saved before the sidecar existed have flags bit6 clear and keep their old meaning.
uint16_t routeInputPorts(const RouteData &r) {
  if (r.flags & 0x40) return r.inPorts;
  switch (r.flags & 0x03) {
    case DEV_TRS: return PORT_TRS;
    case DEV_USB: return PORT_USB;
    default: return PORT_TRS | PORT_USB;
  }
}

uint16_t routeOutputPorts(const RouteData &r) {
  return (r.flags & 0x40) ? r.outPorts : (uint16_t)(r.outDevice & (PORT_TRS | PORT_USB));
}

// This whole note-hold-stack machinery only matters to routes with poly aftertouch mapped to CC —
// a rare, minor feature. Rather than paying its (small but nonzero) per-Note-On/Off/aftertouch-
// message bookkeeping cost on every single MIDI event regardless of whether anything actually uses
// it, this cached flag gates that work entirely. It's only recomputed when the route list actually
// changes (add/set/delete/clear/load-from-flash) — never per MIDI event, since a per-event scan of
// every route would cost more than the bookkeeping it's meant to save.
HeldKey *findHeldKey(uint8_t route, uint8_t in) {
  for (uint8_t k = 0; k < HELD_POOL; ++k) {
    if (heldPool[k].used && heldPool[k].route == route && heldPool[k].in == in) return &heldPool[k];
  }
  return nullptr;
}

// Whether another held key on this route still plays this output note.
// Remembers what a key played. With the pool full the key still plays, its Note Off then finds
// nothing, and the stuck-note guard is the backstop. 128 keys held at once makes that unlikely.
void holdKey(uint8_t route, uint8_t in, const uint8_t *outs, uint8_t count) {
  for (uint8_t k = 0; k < HELD_POOL; ++k) {
    if (heldPool[k].used) continue;
    heldPool[k].used = true;
    heldPool[k].route = route;
    heldPool[k].in = in;
    heldPool[k].count = count;
    memcpy(heldPool[k].out, outs, count);
    return;
  }
}

bool heldOutSounding(uint8_t route, uint8_t note) {
  for (uint8_t k = 0; k < HELD_POOL; ++k) {
    const HeldKey &h = heldPool[k];
    if (!h.used || h.route != route) continue;
    for (uint8_t j = 0; j < h.count; ++j) if (h.out[j] == note) return true;
  }
  return false;
}

bool anyAftertouchMapRoutes = false;
void recomputeAnyAftertouchMapRoutes() {
  anyAftertouchMapRoutes = false;
  for (uint16_t i = 0; i < routeCount; ++i) {
    if (routes[i].typeFlags & 0x80) { anyAftertouchMapRoutes = true; return; }
  }
}

// routeNoteTracks is indexed by route position, but ADD/DELETE/MOVE_ROUTE shift routes around in
// the array — without this, Mono Retrig/Round Robin state left over at an index could end up
// misattributed to a completely different route after a reorder. Route mutations only ever happen
// in an infrequent bulk Save-to-Device/Load-from-Device operation (never live per-keystroke editing,
// see the local-only architecture elsewhere in this file), and that operation already rebuilds the
// whole route table from scratch, so resetting every route's tracking state on any structural change
// is both correct and cheap relative to how rarely it actually runs.
// Routes rewritten while notes sound (a save, Patchling's Autosave) forget which keys hold which
// notes, so those keys' Note Offs couldn't find them. All Notes Off goes out once the rewriting
// settles. Not at power on, nothing is sounding then.
bool routeNotesOffArmed = false; // set once settings have loaded at power on
uint32_t routeNotesOffAtMs = 0;  // 0 = none due

// 1.69: only the channels a port has been sent a Note On on since its last All Notes Off. A save
// used to send all 16 to every port, and a run of autosaves while editing a route's ports made a
// storm that wedged a USB device (a JamJum took 6 of 16 and then stopped taking data).
uint16_t notedChannels[PORT_COUNT];

void serviceRouteNotesOff() {
  if (!routeNotesOffAtMs || (int32_t)(millis() - routeNotesOffAtMs) < 0) return;
  routeNotesOffAtMs = 0;
  const uint16_t available = availablePorts();
  for (uint8_t ch = 0; ch < 16; ++ch) {
    uint16_t mask = 0;
    for (uint8_t b = 0; b < PORT_COUNT; ++b) if (notedChannels[b] & (1u << ch)) mask |= 1u << b;
    mask &= available;
    if (mask) sendToOutputs(mask, 0xB0, ch, 123, 0, 3);
  }
  memset(notedChannels, 0, sizeof(notedChannels));
  memset(notesOut, 0, sizeof(notesOut)); // every note was just sent off
}

void resetAllRouteNoteTracks() {
  if (routeNotesOffArmed) routeNotesOffAtMs = millis() + 50; // after the last route of a save
  for (uint16_t i = 0; i < MAX_ROUTES; ++i) routeNoteTracks[i] = RouteNoteTrack();
  memset(noteOwners, 0, sizeof(noteOwners)); // route state is fresh, so nothing is held
  launchpadPorts = 0; // routes may have moved, the next press learns each Launchpad again
  memset(liveChannel, 0xFF, sizeof(liveChannel)); // live changes end with the routes they were on
  memset(chMuted, 0, sizeof(chMuted));
  memset(chSoloed, 0, sizeof(chSoloed));
  chMuteAny = false;
  memset(liveVelocity, 0, sizeof(liveVelocity));
  memset(liveProgram, 0, sizeof(liveProgram));
  memset(quadToggleOff, 0, sizeof(quadToggleOff));
  memset(liveOctave, 0, sizeof(liveOctave));
  for (uint8_t s = 0; s < ARP_SLOTS; ++s) liveArpDivision[s] = -1;
  memset(heldPool, 0, sizeof(heldPool));
  arpForgetAll(); // the arps point at routes by index, which a route change can move
  echoRouteChanged();
  stutterRouteChanged();
  plockRouteChanged();
  applyClockConfig();
}

RouteNoteSlot *routeNoteFindSlot(RouteNoteTrack &t, uint8_t note) {
  for (uint8_t i = 0; i < ROUTE_NOTE_TRACK_DEPTH; ++i) if (t.slots[i].note == note) return &t.slots[i];
  return nullptr;
}
RouteNoteSlot *routeNoteFindOrAllocSlot(RouteNoteTrack &t, uint8_t note) {
  RouteNoteSlot *existing = routeNoteFindSlot(t, note);
  if (existing) return existing;
  for (uint8_t i = 0; i < ROUTE_NOTE_TRACK_DEPTH; ++i) {
    if (t.slots[i].note == 0xFF) { t.slots[i].note = note; return &t.slots[i]; }
  }
  return nullptr; // table full for this route — note goes untracked, see comment above
}
void routeNoteFreeSlot(RouteNoteTrack &t, uint8_t note) {
  RouteNoteSlot *s = routeNoteFindSlot(t, note);
  if (s) *s = RouteNoteSlot();
}

// Advances the route's Round Robin cursor and returns the next 0-15 output channel with its bit set
// in outMask, wrapping around. Returns 0xFF if outMask is empty (nothing selected).
uint8_t nextRoundRobinChannel(uint8_t &cursor, uint16_t outMask) {
  if (outMask == 0) return 0xFF;
  for (uint8_t attempts = 0; attempts < 16; ++attempts) {
    uint8_t idx = cursor++ & 0x0F;
    if (outMask & (1u << idx)) return idx;
  }
  return 0xFF;
}

// Round Robin's "Random" mode: true uniform pick (rp2040's actual hardware RNG, not a seeded
// random() — no anti-repeat logic, the same channel can legitimately come up twice in a row).
// Returns 0xFF if outMask is empty.
uint8_t randomChannelInMask(uint16_t outMask) {
  if (outMask == 0) return 0xFF;
  uint8_t candidates[16];
  uint8_t count = 0;
  for (uint8_t c = 0; c < 16; ++c) {
    if (outMask & (1u << c)) candidates[count++] = c;
  }
  return candidates[rp2040.hwrand32() % count];
}

// The single place that actually transmits a Note On/Off for a route (transpose applied), used by
// both plain passthrough and Mono Retrig's recall logic. Round Robin (flags2 bit1) is handled
// here so it applies uniformly regardless of which caller is sending the note. Deliberately never
// frees a route's note-tracking slot itself — this function has no way to know whether an "off" is
// a real key release or Mono Retrig silencing a superseded-but-still-held note (which needs its
// slot's velocity/order to survive for a possible later recall) — freeing is the caller's job, once
// the caller knows which case it actually is. See call sites for where that happens.
// Launchpad echo: a Launchpad route sends each message from the Launchpad straight back to its port,
// unchanged, so the pressed pad or button lights. Then that port is left out of everything the route
// sends for that message, in every mode, so the remapped note never reaches it too.
uint16_t launchpadExcludePorts = 0;
// Set around the one dispatchNoteEvent() call for a note that was translated from a Launchpad at
// the input edge: the Launchpad's port (Launchpad routes don't send back to it, same as before)
// and, for a Break Off a Quad note, the route that broke it off, which that note skips.
uint16_t edgeLaunchpadPort = 0;
int16_t edgeSkipRoute = -1;
int16_t edgeOnlyRoute = -1;   // 1.106: a held note being played again through this one route only, see routeReplayHeld
bool replayingHeld = false;
// The keys held right now, as the routes see them (after any Launchpad translation and octave shift), for a live channel
// or octave change to release and play again. dev is the inputHeld code. extra: bit 7 a Launchpad pad, the rest the route
// a Break Off a Quad pad skips, plus 1, 0 for none.
constexpr uint8_t HELD_DISP_MAX = 64;
struct HeldRec { uint8_t ch, note, dev, vel, extra; };
HeldRec heldDisp[HELD_DISP_MAX];
uint8_t heldDispCount = 0;


uint16_t routeChannelMask(uint16_t routeIndex) {
  if (routeIndex < MAX_ROUTES && liveChannel[routeIndex] >= 0) return 1u << liveChannel[routeIndex];
  return routes[routeIndex].outChLow | ((uint16_t)routes[routeIndex].outChHigh << 8);
}

uint8_t routeVelocityScale(const RouteData &r) {
  const uint16_t i = &r - routes;
  return (i < MAX_ROUTES && liveVelocity[i]) ? liveVelocity[i] : r.velocityScale;
}

// A route's transpose in semitones, with a Launchpad route's octave-down setting.
int16_t routeTranspose(const RouteData &r) {
  int16_t t = (int16_t)r.transpose - 64;
  if (r.features & FEATURE_LAUNCHPAD) t -= 12 * min<uint8_t>(r.launchpadOctave, 2);
  const uint16_t i = &r - routes;
  if (i < MAX_ROUTES) t += 12 * liveOctave[i];
  return t;
}


// Break Off a Quad accessors. Quadrant 0-3 matches launchpadGridNote's own block numbering.
bool quadEnabled(const RouteData &r) {
  if (!(r.launchpadQuad & 0x01)) return false;
  const uint16_t i = &r - routes;
  return i >= MAX_ROUTES || !quadToggleOff[i];
}
uint8_t quadBlock(const RouteData &r) { return (r.launchpadQuad >> 1) & 0x03; }
uint8_t quadChannel(const RouteData &r) { return (r.launchpadQuad >> 3) & 0x0F; }
uint8_t quadBaseNote(const RouteData &r) { return 36 + quadBlock(r) * 16; }
// -1 if the grid note isn't in this route's broken-off quad.
int16_t quadRemap(const RouteData &r, uint8_t gridNote) {
  if (!quadEnabled(r)) return -1;
  const uint8_t base = quadBaseNote(r);
  if (gridNote < base || gridNote >= base + 16) return -1;
  const int16_t out = (int16_t)r.launchpadQuadStart + (gridNote - base);
  return (out < 0 || out > 127) ? -1 : out;
}

uint16_t routeOutputsNow(const RouteData &r) {
  return routeOutputPorts(r) & ~launchpadExcludePorts;
}

void launchpadLearnPort(uint16_t port, uint16_t routeIndex) {
  if (port & ~launchpadPorts) lpRepaint = true; // a Launchpad not known before
  launchpadPorts |= port;
  for (uint8_t b = 0; b < PORT_COUNT; ++b) if (port & (1u << b)) launchpadOwner[b] = (uint8_t)routeIndex;
}

void sendRouteNote(uint16_t routeIndex, const RouteData &r, bool on, uint8_t note, uint8_t velocity) {
  CRUMB(60);
  if (routeOutputPorts(r) == 0) return;
  int16_t transpose = routeTranspose(r);
  int16_t outNote = (int16_t)note + transpose;
  if (outNote < 0 || outNote > 127) return; // out-of-range after transpose: does not pass

  uint16_t outMask = routeChannelMask(routeIndex);
  uint8_t data2;
  if (on) {
    // velocityScale is a percent (10-200, 100 = unchanged) applied before the existing "never send
    // velocity 0 as a Note On" floor — scaling down a soft hit could otherwise round to 0, which
    // would be read as a Note Off by running-status-aware receivers.
    uint16_t scaled = ((uint16_t)velocity * routeVelocityScale(r)) / 100;
    if (scaled > 127) scaled = 127;
    data2 = max<uint8_t>(1, (uint8_t)scaled);
  } else {
    data2 = 0;
  }

  if (!(r.flags2 & 0x02) || liveChannel[routeIndex] >= 0) {
    // Normal fan-out to every selected output channel (existing behavior), or the live channel.
    for (uint8_t c = 0; c < 16; ++c) {
      if (!(outMask & (1u << c))) continue;
      PendingMsg msg;
      msg.used = true;
      msg.channel = c;
      msg.kind = MK_NOTE;
      msg.statusHi = on ? 0x90 : 0x80;
      msg.number = (uint8_t)outNote;
      msg.data1 = (uint8_t)outNote;
      msg.data2 = data2;
      msg.len = 3;
      routeNoteOut(r, msg);
    }
    return;
  }

  // Round Robin: exactly one channel, remembered per note so its own Note Off lands on the same
  // channel its Note On went to, regardless of where the cursor has rotated to (or what the random
  // pick lands on next) since. flags2 bit5 ("Random") swaps the cycling cursor for a true uniform
  // pick — only meaningful while Round Robin itself is on, same as the web UI only showing it then.
  RouteNoteTrack &t = routeNoteTracks[routeIndex];
  RouteNoteSlot *slot = on ? routeNoteFindOrAllocSlot(t, note) : routeNoteFindSlot(t, note);

  // Priority (1.108): the first free channel in rank order, and when every one is down the oldest note gives its up. The slot
  // remembers where each note sounds, so its Note Off lands there. Without a slot (more keys held than the route can track)
  // a note is not played, since its Note Off could not be placed.
  // Velocity (1.119, flags2 bit7) picks the channel by the note's velocity instead, from the same ranked channels and with the same
  // slots, so the route's velocity control, applied above, moves the split.
  if (r.flags2 & 0xC0) {
    auto emit = [&](uint8_t channel, bool noteOn, int16_t pitch) {
      if (pitch < 0 || pitch > 127) return;
      PendingMsg msg;
      msg.used = true;
      msg.channel = channel;
      msg.kind = MK_NOTE;
      msg.statusHi = noteOn ? 0x90 : 0x80;
      msg.number = (uint8_t)pitch;
      msg.data1 = (uint8_t)pitch;
      msg.data2 = noteOn ? data2 : 0;
      msg.len = 3;
      routeNoteOut(r, msg);
    };
    if (on) {
      uint8_t ranked[16];
      const uint8_t n = fw::rrRanked(outMask, rrOrderPool, routeIndex, ranked);
      if (r.flags2 & 0x80) fw::rrVelocityNoteOn(slot, ranked, n, data2, transpose, emit);
      else fw::rrNoteOn(t.slots, ROUTE_NOTE_TRACK_DEPTH, t.orderCounter, slot, !(r.flags2 & 0x01), ranked, n, transpose, emit);
    } else {
      fw::rrNoteOff(slot, transpose, emit);
    }
    return;
  }

  bool randomMode = r.flags2 & 0x20;
  uint8_t channel;
  if (on) {
    channel = randomMode ? randomChannelInMask(outMask) : nextRoundRobinChannel(t.rrCursor, outMask);
    if (slot) slot->channel = channel;
  } else if (slot && slot->channel != 0xFF) {
    channel = slot->channel;
  } else {
    channel = randomMode ? randomChannelInMask(outMask) : nextRoundRobinChannel(t.rrCursor, outMask);
  }
  if (channel == 0xFF) return; // nothing selected

  PendingMsg msg;
  msg.used = true;
  msg.channel = channel;
  msg.kind = MK_NOTE;
  msg.statusHi = on ? 0x90 : 0x80;
  msg.number = (uint8_t)outNote;
  msg.data1 = (uint8_t)outNote;
  msg.data2 = data2;
  msg.len = 3;
  routeNoteOut(r, msg);
}

// Mono Retrig (flags2 bit0): converts this route's note stream to mono with last-note priority.
// Mirrors the proven design from the ARPnMIDI project — track every held note's own velocity and
// press order, only the newest is ever actually sounding, and releasing it sends that note's own
// Note Off followed by a fresh Note On "recalling" whichever held note is now newest (or nothing, if
// none remain). Off-then-on (not overlapped) matches ARPnMIDI's own working implementation.
void handleMonoRetrigNote(uint16_t routeIndex, const RouteData &r, uint8_t note, uint8_t velocity, bool on) {
  RouteNoteTrack &t = routeNoteTracks[routeIndex];

  if (on) {
    RouteNoteSlot *slot = routeNoteFindOrAllocSlot(t, note);
    if (slot) { slot->velocity = velocity; slot->order = ++t.orderCounter; }

    if (t.monoRetrigActive && t.monoRetrigActiveNote == note) {
      // Re-trigger of the already-sounding note (no other note intervened) — nothing to change.
      return;
    }
    if (t.monoRetrigActive) sendRouteNote(routeIndex, r, false, t.monoRetrigActiveNote, 0);
    sendRouteNote(routeIndex, r, true, note, velocity);
    t.monoRetrigActive = true;
    t.monoRetrigActiveNote = note;
    return;
  }

  // Note Off. Freeing this note's slot is deferred until after sendRouteNote(false, ...) below —
  // if Round Robin is also on for this route, that call needs the slot's remembered `channel` still
  // present to target this note's own Note Off correctly (see sendRouteNote's Round Robin branch).
  if (!t.monoRetrigActive || t.monoRetrigActiveNote != note) {
    routeNoteFreeSlot(t, note); // background note (already silent on the wire) — sounding note unaffected
    return;
  }

  uint8_t winnerNote = 0xFF, winnerVelocity = 0;
  uint16_t newestOrder = 0;
  for (uint8_t i = 0; i < ROUTE_NOTE_TRACK_DEPTH; ++i) {
    RouteNoteSlot &s = t.slots[i];
    if (s.note == 0xFF || s.note == note) continue; // skip empty slots and the note being released itself
    if (winnerNote == 0xFF || s.order >= newestOrder) { winnerNote = s.note; winnerVelocity = s.velocity; newestOrder = s.order; }
  }

  sendRouteNote(routeIndex, r, false, note, 0);
  routeNoteFreeSlot(t, note); // now safe — Round Robin's channel lookup above already happened
  if (winnerNote == 0xFF) {
    t.monoRetrigActive = false;
    t.monoRetrigActiveNote = 0xFF;
  } else {
    sendRouteNote(routeIndex, r, true, winnerNote, winnerVelocity);
    t.monoRetrigActiveNote = winnerNote;
  }
}

// ============================================================================================
// Defaults / EEPROM persistence
// ============================================================================================
void setFactoryDefaults() {
  globalSettings.mode = MODE_USB_ADAPTOR;
  globalSettings.buttonAction = BTN_PANIC;
  globalSettings.buttonParamA = 0;
  globalSettings.buttonParamB = 0;
  globalSettings.buttonToggleMomentary = 0;
  globalSettings.ledBrightnessStep = 10; // 100% (scale is 0..10, step 0 = fully off)
  globalSettings.clockSource = CLOCK_SOURCE_AUTO; // 1.98: Auto. A save from before keeps its own setting, 0 is master
  globalSettings.bpm = 120;
  globalSettings.beatsPerBar = 4;
  globalSettings.beatUnit = 4;
  globalSettings.clockOut = 0;
  globalSettings.tapType = 0;
  globalSettings.tapChannel = 16;
  globalSettings.tapNumber = 0;
  routeCount = 0;
  resetFeatureBlocks();
  anyAftertouchMapRoutes = false; // no routes left, so trivially true without needing a scan
  resetAllRouteNoteTracks();
}

// Saved settings layout "FOX2": magic(4), globalBytes(1), routeBytes(1), global, routeCount(2),
// routes. The stored sizes let a later firmware with bigger structs read an older save: it copies
// the bytes that were saved and leaves the rest zero. So new fields go at the end of their struct,
// and zero must mean off. "FOX1" (firmware 1.0) is the same layout without the two size bytes,
// with a 6-byte global and 41-byte routes.
constexpr uint32_t EEPROM_MAGIC_V1 = 0x464F5831; // "FOX1"
constexpr uint32_t EEPROM_MAGIC_V2 = 0x464F5832; // "FOX2"
constexpr size_t EEPROM_SIZE = 4096;             // the core's EEPROM maximum
// Feature blocks after the routes: marker (2), each block's type and size (2) and data, end byte (1).
constexpr size_t FEATURE_BLOCKS_BYTES = 2 + (2 + sizeof(MapEntry) * MAP_ENTRIES) * 2 + (2 + sizeof(MapAction) * LAUNCHPAD_BUTTONS) + (2 + sizeof(ScaleSettings)) + ARP_SLOTS * (2 + sizeof(ArpSettings)) + (2 + sizeof(EchoSettings)) + (2 + sizeof(StutterSettings)) + (2 + sizeof(LooperSettings)) + (2 + sizeof(PlockSettings)) + (2 + fw::kRrOrderPoolBytes) + 1;
static_assert(4 + 2 + sizeof(GlobalSettings) + 2 + MAX_ROUTES * sizeof(RouteData) + FEATURE_BLOCKS_BYTES <= EEPROM_SIZE,
              "saved settings must fit the EEPROM area, lower MAX_ROUTES if routes or feature blocks grow");

void eepromReadBytes(size_t addr, void *dst, size_t len) {
  uint8_t *d = (uint8_t *)dst;
  for (size_t i = 0; i < len; ++i) d[i] = EEPROM.read(addr + i);
}

void eepromWriteBytes(size_t addr, const void *src, size_t len) {
  const uint8_t *s = (const uint8_t *)src;
  for (size_t i = 0; i < len; ++i) EEPROM.write(addr + i, s[i]);
}

// Where a settings image is read from: the EEPROM, or a preset file while one is open (1.102).
File *cfgFile = nullptr;
size_t cfgLimit = EEPROM_SIZE; // the bytes in the image being read
size_t cfgEnd = 0;             // where the image just read ended

void cfgReadBytes(size_t addr, void *dst, size_t len) {
  if (!cfgFile) { eepromReadBytes(addr, dst, len); return; }
  memset(dst, 0, len); // a short read leaves zeros, like a save from an older firmware
  if (cfgFile->seek(addr)) cfgFile->read((uint8_t *)dst, len);
}

uint8_t cfgByte(size_t addr) {
  uint8_t b = 0;
  cfgReadBytes(addr, &b, 1);
  return b;
}

// Reads the image at the current source into the live settings. One that can't be read gives the factory defaults.
void parseSettings() {
  uint32_t magic = 0;
  cfgReadBytes(0, &magic, sizeof(magic));
  size_t addr = 4;
  uint8_t globalBytes = 6;
  uint8_t routeBytes = 41;
  if (magic == EEPROM_MAGIC_V2) {
    globalBytes = cfgByte(4);
    routeBytes = cfgByte(5);
    addr = 6;
  } else if (magic != EEPROM_MAGIC_V1) {
    setFactoryDefaults();
    return;
  }
  if (globalBytes == 0 || routeBytes == 0) {
    setFactoryDefaults();
    return;
  }

  memset(&globalSettings, 0, sizeof(globalSettings));
  cfgReadBytes(addr, &globalSettings, min((size_t)globalBytes, sizeof(GlobalSettings)));
  addr += globalBytes;

  uint16_t storedCount = 0;
  cfgReadBytes(addr, &storedCount, sizeof(storedCount));
  addr += sizeof(storedCount);
  uint16_t fits = (addr < cfgLimit) ? (uint16_t)((cfgLimit - addr) / routeBytes) : 0;
  routeCount = min(storedCount, min(MAX_ROUTES, fits));
  for (uint16_t i = 0; i < routeCount; ++i) {
    memset(&routes[i], 0, sizeof(RouteData));
    cfgReadBytes(addr, &routes[i], min((size_t)routeBytes, sizeof(RouteData)));
    addr += routeBytes;
  }
  loadFeatureBlocks(addr);
  recomputeAnyAftertouchMapRoutes();
  resetAllRouteNoteTracks();
}

void loadFromFlash() {
  EEPROM.begin(EEPROM_SIZE);
  cfgFile = nullptr;
  cfgLimit = EEPROM_SIZE;
  parseSettings();
  eepromImageLen = cfgEnd;
}

// Feature blocks follow the routes: "FX" then (type, size, data) records, ending with type 0. A save
// without the marker (older firmware) leaves every feature at its default. A block saved by a
// newer firmware with more bytes is cut to what this one knows, a shorter one is zero-filled.
constexpr uint8_t FEATURE_MARKER[2] = {'F', 'X'};

uint8_t *featureBlockData(uint8_t type, uint8_t &size) {
  if (type == FEATURE_TYPE_ECHO) { size = sizeof(EchoSettings); return (uint8_t *)&echoSettings; }
  if (type == FEATURE_TYPE_STUTTER) { size = sizeof(StutterSettings); return (uint8_t *)&stutterSettings; }
  if (type == FEATURE_TYPE_LOOPER) { size = sizeof(LooperSettings); return (uint8_t *)&looperSettings; }
  if (type >= FEATURE_TYPE_ARP_1 && type < FEATURE_TYPE_ARP_1 + ARP_SLOTS) { size = sizeof(ArpSettings); return (uint8_t *)&arpSettings[type - FEATURE_TYPE_ARP_1]; }
  if (type == FEATURE_TYPE_SCALE) { size = sizeof(scaleSettings); return (uint8_t *)&scaleSettings; }
  if (type == FEATURE_TYPE_NOTE_MAP) { size = sizeof(noteMap); return (uint8_t *)noteMap; }
  if (type == FEATURE_TYPE_CC_MAP) { size = sizeof(ccMap); return (uint8_t *)ccMap; }
  if (type == FEATURE_TYPE_LP_ACTIONS) { size = sizeof(lpActions); return (uint8_t *)lpActions; }
  if (type == FEATURE_TYPE_PLOCK) { size = sizeof(plockSettings); return (uint8_t *)&plockSettings; }
  if (type == FEATURE_TYPE_RR_ORDER) { size = sizeof(rrOrderPool); return rrOrderPool; }
  size = 0;
  return nullptr;
}

// The Launchpad's 16 round buttons out of the box, Top 1-8 then Side 1-8. Patchling's
// defaultLpActions() is the same list, so Reset to Defaults there matches a factory reset here.
const MapAction LP_DEFAULT_ACTIONS[LAUNCHPAD_BUTTONS] = {
  {ACT_LIVE_CHANNEL_STEP, 0, 0, 0}, {ACT_LIVE_CHANNEL_STEP, 1, 0, 0}, // Live Ch Down, Up
  {ACT_STUTTER_LENGTH, 3, 0, 0}, {ACT_STUTTER_LENGTH, 2, 0, 0},         // Stutter 1 bar, 1/2 bar
  {ACT_STUTTER_LENGTH, 1, 0, 0}, {ACT_STUTTER_LENGTH, 0, 0, 0},         // Stutter 1/4 bar, 1/8 bar
  {ACT_STUTTER_LENGTH, 6, 0, 0}, {ACT_STUTTER_LENGTH, 7, 0, 0},         // Stutter 1/16 bar, 1/32 bar (2.38)
  {ACT_LOOPER, LOOP_ACT_UN_OVERDUB, 0, 0}, {ACT_LOOPER, LOOP_ACT_RE_OVERDUB, 0, 0}, // Layer Undo, Layer Redo
  {ACT_LOOPER, LOOP_ACT_DOUBLE, 0, 0}, {ACT_LOOPER, LOOP_ACT_HALF, 0, 0},           // Double, Half
  {ACT_QUAD_TOGGLE, 0, 0, 0}, {ACT_LOOPER, LOOP_ACT_NOTE_DELETE, 0, 0},             // LP Quad, Looper Note Delete
  {ACT_LOOPER, 1, 0, 0}, {ACT_LOOPER, 2, 0, 0},                                     // Looper Play/Arm/Rec, Stop/Clear/Undo
};

void resetFeatureBlocks() {
  memset(noteMap, 0, sizeof(noteMap));
  memset(ccMap, 0, sizeof(ccMap));
  memcpy(lpActions, LP_DEFAULT_ACTIONS, sizeof(lpActions));
  memset(noteMapToggle, 0, sizeof(noteMapToggle));
  memset(ccMapToggle, 0, sizeof(ccMapToggle));
  memset(lpToggle, 0, sizeof(lpToggle));
  memset(ccMapHeld, 0, sizeof(ccMapHeld));
  memset(&scaleSettings, 0, sizeof(scaleSettings));
  memset(arpSettings, 0, sizeof(arpSettings));
  memset(&echoSettings, 0, sizeof(echoSettings));
  memset(&stutterSettings, 0, sizeof(stutterSettings));
  memset(&looperSettings, 0, sizeof(looperSettings));
  memset(&plockSettings, 0, sizeof(plockSettings));
  memset(rrOrderPool, 0, sizeof(rrOrderPool));
}

void loadFeatureBlocks(size_t addr) {
  resetFeatureBlocks();
  cfgEnd = addr;
  if (addr + 3 > cfgLimit || cfgByte(addr) != FEATURE_MARKER[0] || cfgByte(addr + 1) != FEATURE_MARKER[1]) return;
  addr += 2;
  while (addr + 2 <= cfgLimit) {
    const uint8_t type = cfgByte(addr);
    const uint8_t stored = cfgByte(addr + 1);
    if (type == 0) { cfgEnd = addr + 1; return; }
    if (addr + 2 + stored > cfgLimit) { cfgEnd = cfgLimit; return; }
    uint8_t size;
    uint8_t *data = featureBlockData(type, size);
    if (data) cfgReadBytes(addr + 2, data, min(size, stored));
    addr += 2 + stored;
  }
  cfgEnd = cfgLimit;
}

size_t saveFeatureBlocks(size_t addr) {
  EEPROM.write(addr++, FEATURE_MARKER[0]);
  EEPROM.write(addr++, FEATURE_MARKER[1]);
  for (uint8_t type = 1; type <= FEATURE_TYPE_LAST; ++type) {
    uint8_t size;
    const uint8_t *data = featureBlockData(type, size);
    if (!data) continue;
    if (type == FEATURE_TYPE_RR_ORDER) { // only what is in use, and nothing at all when no route has a custom order
      size = fw::rrOrderUsed(rrOrderPool);
      if (size == 0) continue;
    }
    EEPROM.write(addr++, type);
    EEPROM.write(addr++, size);
    eepromWriteBytes(addr, data, size);
    addr += size;
  }
  EEPROM.write(addr++, 0);
  return addr;
}

// Builds the settings image in the EEPROM buffer, nothing reaches flash yet. Returns how long it is.
size_t serializeSettings() {
  size_t addr = 0;
  const uint32_t magic = EEPROM_MAGIC_V2;
  eepromWriteBytes(addr, &magic, sizeof(magic));
  addr += sizeof(magic);
  EEPROM.write(addr++, (uint8_t)sizeof(GlobalSettings));
  EEPROM.write(addr++, (uint8_t)sizeof(RouteData));
  eepromWriteBytes(addr, &globalSettings, sizeof(GlobalSettings));
  addr += sizeof(GlobalSettings);
  eepromWriteBytes(addr, &routeCount, sizeof(routeCount));
  addr += sizeof(routeCount);
  for (uint16_t i = 0; i < routeCount; ++i) {
    eepromWriteBytes(addr, &routes[i], sizeof(RouteData));
    addr += sizeof(RouteData);
  }
  eepromImageLen = saveFeatureBlocks(addr);
  return eepromImageLen;
}

// Save to Device asks for the write and the top of the main loop does it (1.121). The write goes through LittleFS and the flash, the
// deepest chain of calls the firmware has, and done inside the sysex handler it sat under the USB reader and the handler as well.
bool commitPending = false;
uint8_t commitPort = 0;

void saveToFlash() {
  const size_t len = serializeSettings();
  rp2040.wdt_reset();
  pauseHostForFlash(); // the host brain holds its MIDI while flash is written, like a loop save
  presetSaveActive(len); // with several presets, the slot in use is saved to its file as well
  EEPROM.commit();
  resumeHostAfterFlash();
}

// ============================================================================================
// Activity Lights (unchanged fade engine from the original adaptor sketch, plus a brightness knob)
// ============================================================================================
// step 0..10 -> 0%..100%. Step 0 is fully off (no activity glow at all), not just dim.
uint8_t scaledMax(uint8_t baseMax, uint8_t step) {
  if (step == 0) return 0;
  uint16_t pct = (uint16_t)step * 10;
  uint16_t v = ((uint16_t)baseMax * pct + 50) / 100;
  if (v > baseMax) v = baseMax;
  return (uint8_t)v;
}

void applyBrightnessToLeds() {
  ledOut.maxLevel = scaledMax(ledOut.baseMax, globalSettings.ledBrightnessStep);
  ledUsb.maxLevel = scaledMax(ledUsb.baseMax, globalSettings.ledBrightnessStep);
  ledIn.maxLevel = scaledMax(ledIn.baseMax, globalSettings.ledBrightnessStep);
  // The sidecar's status LED follows the same knob. Goes out whether or not it's there right now,
  // same as every other control frame; a sidecar that isn't listening just never hears it.
  uint8_t pkt[4] = {CONTROL_BRIGHTNESS, globalSettings.ledBrightnessStep, 0, 0};
  linkSend(LINK_PORT_CONTROL, pkt);
  s3Send(LINK_PORT_CONTROL, pkt); // and the Bluetooth module's
}

uint8_t scaleByte(uint32_t elapsed, uint32_t duration) {
  if (elapsed >= duration) return 255;
  return static_cast<uint8_t>((elapsed * 255UL) / duration);
}

void writeActivityLed(ActivityLed &led, uint8_t value) {
  led.currentLevel = (value > led.maxLevel) ? led.maxLevel : value;
  analogWrite(led.pin, led.currentLevel);
}

void serviceActivityLed(ActivityLed &led) {
  const uint32_t now = millis();

  if (led.activitySeen) {
    led.activitySeen = false;
    led.lastActivityMs = now;
    if (led.phase != LED_RISING && led.phase != LED_ON) {
      led.phase = LED_RISING;
      led.phaseStartMs = now;
      led.fadeStartLevel = led.currentLevel;
    }
  }

  switch (led.phase) {
    case LED_OFF:
      writeActivityLed(led, 0);
      break;

    case LED_RISING: {
      const uint32_t elapsed = now - led.phaseStartMs;
      const uint8_t progress = scaleByte(elapsed, LED_FADE_IN_MS);
      const uint8_t level = led.fadeStartLevel + (((led.maxLevel - led.fadeStartLevel) * progress) / 255);
      writeActivityLed(led, level);
      if (elapsed >= LED_FADE_IN_MS) {
        led.phase = LED_ON;
        writeActivityLed(led, led.maxLevel);
      }
      break;
    }

    case LED_ON:
      writeActivityLed(led, led.maxLevel);
      if (now - led.lastActivityMs > ACTIVITY_HOLD_MS) {
        led.phase = LED_FALLING;
        led.phaseStartMs = now;
        led.fadeStartLevel = led.currentLevel;
      }
      break;

    case LED_FALLING: {
      if (now - led.lastActivityMs <= ACTIVITY_HOLD_MS) {
        led.phase = LED_RISING;
        led.phaseStartMs = now;
        led.fadeStartLevel = led.currentLevel;
        break;
      }

      const uint32_t elapsed = now - led.phaseStartMs;
      if (elapsed >= LED_FADE_OUT_MS) {
        led.phase = LED_OFF;
        writeActivityLed(led, 0);
      } else {
        const uint8_t progress = scaleByte(elapsed, LED_FADE_OUT_MS);
        const uint8_t level = led.fadeStartLevel - ((led.fadeStartLevel * progress) / 255);
        writeActivityLed(led, level);
      }
      break;
    }
  }
}

void noteActivity(ActivityLed &led) {
  led.activitySeen = true;
}

// All three lights flash together, a count the eye can follow: the loop's length in bars after
// Double or Half (1.60). Runs over the top of whatever the lights were showing.
uint8_t ledFlashLeft = 0;
bool ledFlashLit = false;
uint32_t ledFlashAtMs = 0;
constexpr uint32_t LED_COUNT_ON_MS = 70;
constexpr uint32_t LED_COUNT_OFF_MS = 110;
uint32_t ledFlashOnMs = LED_COUNT_ON_MS;
uint32_t ledFlashOffMs = LED_COUNT_OFF_MS;

// The same count at a speed of its own: the preset number (1.102) is slower than the loop's bars.
void flashAllLedsCountTimed(uint8_t count, uint32_t onMs, uint32_t offMs) {
  ledFlashLeft = count;
  ledFlashLit = false;
  ledFlashOnMs = onMs;
  ledFlashOffMs = offMs;
  ledFlashAtMs = millis() + 150; // a short gap first, so the count reads as its own thing
  setAllLedLevels(0, 0, 0);
}

void flashAllLedsCount(uint8_t count) {
  flashAllLedsCountTimed(count, LED_COUNT_ON_MS, LED_COUNT_OFF_MS);
}

void serviceLeds() {
  if (testerOn) { serviceTesterLeds(); return; }
  if (ledFlashLeft) {
    if ((int32_t)(millis() - ledFlashAtMs) < 0) return;
    ledFlashLit = !ledFlashLit;
    if (!ledFlashLit) --ledFlashLeft;
    ledFlashAtMs = millis() + (ledFlashLit ? ledFlashOnMs : ledFlashOffMs);
    setAllLedLevels(ledFlashLit ? ledOut.maxLevel : 0, ledFlashLit ? ledUsb.maxLevel : 0, ledFlashLit ? ledIn.maxLevel : 0);
    if (!ledFlashLeft) {
      ledOut.currentLevel = ledUsb.currentLevel = ledIn.currentLevel = 0;
      ledOut.phase = ledUsb.phase = ledIn.phase = LED_OFF;
    }
    return;
  }
  if (globalSettings.buttonAction == BTN_LOOPER) { serviceLooperLeds(); return; }
  serviceActivityLed(ledOut);
  serviceActivityLed(ledUsb);
  serviceActivityLed(ledIn);
}

void setAllLedLevels(uint8_t outLevel, uint8_t usbLevel, uint8_t inLevel) {
  analogWrite(PIN_LED_OUT, outLevel);
  analogWrite(PIN_LED_USB, usbLevel);
  analogWrite(PIN_LED_IN, inLevel);
}

void fadeAllLeds(uint8_t fromLevel, uint8_t toLevel, uint32_t durationMs) {
  const uint32_t startMs = millis();
  while (true) {
#ifdef TINYUSB_NEED_POLLING_TASK
    TinyUSBDevice.task();
#endif
    const uint32_t elapsed = millis() - startMs;
    if (elapsed >= durationMs) break;
    const int16_t delta = static_cast<int16_t>(toLevel) - static_cast<int16_t>(fromLevel);
    const uint8_t level = static_cast<uint8_t>(fromLevel + ((delta * static_cast<int32_t>(elapsed)) / static_cast<int32_t>(durationMs)));
    setAllLedLevels(level, level, level);
    delay(2);
  }
  setAllLedLevels(toLevel, toLevel, toLevel);
}

void allLedConfirmationFlashes() {
  for (uint8_t i = 0; i < 3; ++i) {
    setAllLedLevels(255, 255, 255);
    delay(PANIC_FLASH_MS);
    setAllLedLevels(0, 0, 0);
    delay(PANIC_FLASH_MS);
  }
  ledOut.currentLevel = ledUsb.currentLevel = ledIn.currentLevel = 0;
  ledOut.phase = ledUsb.phase = ledIn.phase = LED_OFF;
}

void startupSequence() {
  setAllLedLevels(ledOut.maxLevel, 0, 0);
  delay(STARTUP_BEAT_MS);
  setAllLedLevels(0, ledUsb.maxLevel, 0);
  delay(STARTUP_BEAT_MS);
  setAllLedLevels(0, 0, ledIn.maxLevel);
  delay(STARTUP_BEAT_MS);
  setAllLedLevels(0, ledUsb.maxLevel, 0);
  delay(STARTUP_BEAT_MS);
  setAllLedLevels(ledOut.maxLevel, 0, 0);
  delay(STARTUP_BEAT_MS);
  setAllLedLevels(0, 0, 0);
  delay(STARTUP_BEAT_MS);
  fadeAllLeds(0, 255, STARTUP_FADE_MS);
  fadeAllLeds(255, 0, STARTUP_FADE_MS);
}

// Brightness "knob" preview: flash all three LEDs proportionally at the new level, then let them
// fade back to idle through the normal engine — gives instant visual confirmation on real hardware.
void previewBrightness() {
  applyBrightnessToLeds();
  setAllLedLevels(ledOut.maxLevel, ledUsb.maxLevel, ledIn.maxLevel);
  delay(BRIGHTNESS_PREVIEW_HOLD_MS);
  ledOut.currentLevel = ledOut.maxLevel;
  ledUsb.currentLevel = ledUsb.maxLevel;
  ledIn.currentLevel = ledIn.maxLevel;
  ledOut.phase = ledUsb.phase = ledIn.phase = LED_FALLING;
  ledOut.phaseStartMs = ledUsb.phaseStartMs = ledIn.phaseStartMs = millis();
  ledOut.fadeStartLevel = ledOut.maxLevel;
  ledUsb.fadeStartLevel = ledUsb.maxLevel;
  ledIn.fadeStartLevel = ledIn.maxLevel;
  ledOut.lastActivityMs = ledUsb.lastActivityMs = ledIn.lastActivityMs = millis() - ACTIVITY_HOLD_MS - 1;
}

// ============================================================================================
// pack7 / unpack7 — see SYSEX_PROTOCOL.md
// ============================================================================================
uint8_t pack7(const uint8_t *raw, uint8_t rawLen, uint8_t *out) {
  uint8_t outLen = 0;
  uint8_t i = 0;
  while (i < rawLen) {
    uint8_t groupLen = min((uint8_t)7, (uint8_t)(rawLen - i));
    uint8_t msbs = 0;
    for (uint8_t j = 0; j < groupLen; ++j) msbs |= ((raw[i + j] >> 7) & 1) << j;
    out[outLen++] = msbs;
    for (uint8_t j = 0; j < groupLen; ++j) out[outLen++] = raw[i + j] & 0x7F;
    i += groupLen;
  }
  return outLen;
}

uint8_t unpack7(const uint8_t *packed, uint8_t packedLen, uint8_t *out) {
  uint8_t outLen = 0;
  uint8_t i = 0;
  while (i < packedLen) {
    uint8_t msbs = packed[i++];
    uint8_t groupLen = min((uint8_t)7, (uint8_t)(packedLen - i));
    for (uint8_t j = 0; j < groupLen; ++j) {
      out[outLen++] = packed[i + j] | (((msbs >> j) & 1) << 7);
    }
    i += groupLen;
  }
  return outLen;
}

uint8_t checksum7(const uint8_t *raw, uint8_t len) {
  uint16_t sum = 0;
  for (uint8_t i = 0; i < len; ++i) sum += raw[i];
  return (uint8_t)(sum % 128);
}

// ============================================================================================
// Routing engine
// ============================================================================================
uint8_t usbCinFor(uint8_t statusHi, uint8_t len) {
  switch (statusHi) {
    case 0x80: return 0x08;
    case 0x90: return 0x09;
    case 0xA0: return 0x0A;
    case 0xB0: return 0x0B;
    case 0xC0: return 0x0C;
    case 0xD0: return 0x0D;
    case 0xE0: return 0x0E;
    // Falls through for System Common/Realtime (statusHi >= 0xF0, no channel nibble to speak of).
    // 0x05 = Single Byte (realtime, or a 1-byte common message like Tune Request). 0x02/0x03 = 2/3-
    // byte System Common (MTC Quarter Frame, Song Select, Song Position Pointer) per the USB-MIDI
    // spec — NOT 0x06/0x04, which are Sysex-continuation CINs and would missort these into whatever
    // sysex stream happens to be in flight on the receiving end.
    default: return (len == 1) ? 0x05 : ((len == 2) ? 0x02 : 0x03);
  }
}

// ============================================================================================
// Host link: 5-byte frames carrying one USB-MIDI packet plus a port number, see ../HARDWARE.md.
// Realtime has its own queue so clock never waits behind SysEx. Nothing here ever waits on the
// host brain: full queues drop, and the PIO FIFO is only written while it has room.
// ============================================================================================
// Ordinary frames keep the last 64 slots for Note Offs and the other critical messages in
// foxwizard_link.h, same rule as ARPnMIDI's secondary link. Main brain output to the link is paced
// by its own DIN OUT, so the queue only fills if the host brain holds a pause for a long time.
// The host brain sends a port map frame every 500 ms. Without one recently, there is no host
// brain (units sold without it), and the link is ignored in both directions.
bool hostPresent() {
  return hostLastStatusMs != 0 && millis() - hostLastStatusMs < HOST_PRESENT_MS;
}

// A message in progress on either side of the link is dropped when the host brain goes or comes.
void resetLinkConversion() {
  linkMessage = LinkMessageReader();
  for (uint8_t i = 0; i < LINK_PORT_COUNT; ++i) { linkUp[i].reset(); linkDown[i].reset(); }
}

// True while the module is being updated: no MIDI goes to it, so nothing arrives during its flash writes.
bool fwRelayQuiet(uint8_t target) { return fwTarget == target && millis() - fwRelayLastMs < FW_RELAY_QUIET_MS; }

// pkt is a USB MIDI 1.0 packet for a host port, or a control frame's 4 bytes.
void linkSend(uint8_t port, const uint8_t pkt[4]) {
  if (port >= S3_VPORT) { s3Send((uint8_t)(port - S3_VPORT), pkt); return; } // the Bluetooth module's link
  if (port != LINK_PORT_CONTROL && (!hostPresent() || fwRelayQuiet(fw::relay::TARGET_HOST))) return;
  if (port == LINK_PORT_CONTROL) {
    LinkFrame f;
    encodeLinkFrame(port, pkt, f);
    linkRtQueue.push(f, true);
    return;
  }
  uint32_t words[4];
  const uint8_t n = linkUp[port & 0x0F].push(pkt, words);
  for (uint8_t i = 0; i < n;) {
    const uint8_t len = fw::ump::wordCount(words[i]);
    const bool realtime = isRealtimeWord(words[i]);
    if (realtime) pushLinkMessage(linkRtQueue, port, &words[i], len, true);
    else pushLinkMessage(linkNormalQueue, port, &words[i], len, isCriticalWord(words[i]));
    i += len;
  }
}

bool hostPaused() {
  return hostAskedPause && millis() - hostFlowMs < FLOW_EXPIRY_MS;
}

void pumpLinkOut() {
  while (true) {
    if (linkTxPos >= LINK_FRAME_BYTES) {
      LinkFrame *next = linkRtQueue.peek();
      if (next) {
        linkTxFrame = *next;
        linkRtQueue.pop();
      } else if (!hostPaused() && (next = linkNormalQueue.peek()) != nullptr) {
        linkTxFrame = *next;
        linkNormalQueue.pop();
      } else {
        return;
      }
      linkTxPos = 0;
    }
    while (linkTxPos < LINK_FRAME_BYTES && linkSerial.availableForWrite() > 0) linkSerial.write(linkTxFrame.b[linkTxPos++]);
    if (linkTxPos < LINK_FRAME_BYTES) return; // PIO FIFO full, carry on next loop
  }
}

// Asks the host brain to pause while received bytes pile up faster than the loop parses them.
void serviceLinkFlow() {
  const int waiting = linkSerial.available();
  bool wantPause = pausingHost ? waiting > LINK_RX_RESUME_AT : waiting > LINK_RX_PAUSE_AT;
  if (wantPause == pausingHost && millis() - lastFlowSentMs < FLOW_REPEAT_MS) return;
  pausingHost = wantPause;
  uint8_t pkt[4] = {CONTROL_FLOW, (uint8_t)(wantPause ? 1 : 0), 0, 0};
  linkSend(LINK_PORT_CONTROL, pkt);
  lastFlowSentMs = millis();
}

// ============================================================================================
// TRS/DIN output queue
// ============================================================================================
uint16_t trsFree() {
  return (uint16_t)((trsTail + TRS_QUEUE_BYTES - trsHead - 1) % TRS_QUEUE_BYTES);
}

void trsSend(const uint8_t *bytes, uint8_t len) {
  if (len == 1 && bytes[0] >= 0xF8) {
    const uint8_t next = (trsRtHead + 1) % TRS_REALTIME_BYTES;
    if (next == trsRtTail) { ++trsDropped; return; }
    trsRealtime[trsRtHead] = bytes[0];
    trsRtHead = next;
    return;
  }
  if (trsFree() < len) { ++trsDropped; return; } // only if inputs ignored the headroom, whole message dropped
  for (uint8_t i = 0; i < len; ++i) {
    trsQueue[trsHead] = bytes[i];
    trsHead = (trsHead + 1) % TRS_QUEUE_BYTES;
  }
}

void pumpTrsOut() {
  if (testerOn) { trsRtTail = trsRtHead; trsTail = trsHead; return; } // the tester owns TRS/DIN out
  while (Serial1.availableForWrite() > 0) {
    if (trsRtTail != trsRtHead) {
      Serial1.write(trsRealtime[trsRtTail]);
      trsRtTail = (trsRtTail + 1) % TRS_REALTIME_BYTES;
    } else if (trsTail != trsHead) {
      Serial1.write(trsQueue[trsTail]);
      trsTail = (trsTail + 1) % TRS_QUEUE_BYTES;
    } else {
      break;
    }
  }
}

uint16_t usbQueueFree() {
  return (uint16_t)((usbTail + USB_QUEUE_PACKETS - usbHead - 1) % USB_QUEUE_PACKETS);
}

// Up to 16 packets, one full-speed bulk packet, go to TinyUSB in one call, which starts one USB transfer for them. Writing them one by
// one started a transfer for every 4 bytes, thousands a second under a flood of aftertouch, and a unit doing that restarted itself
// (1.111). Real time packets go first, as before.
constexpr uint8_t USB_BATCH_PACKETS = 16;
uint8_t usbBatch[USB_BATCH_PACKETS][4];

fw::UsbCoalescer usbCoalescer; // 1.125: controller data waits up to 2 ms so it goes out in fewer transfers, see src/usb_coalesce.h

void pumpUsbOut() {
  CRUMB(63);
  if (!usbCoalescer.mayWrite(micros(), usbRtHead != usbRtTail)) return;
  for (;;) {
    uint8_t n = 0;
    uint8_t rt = usbRtTail;
    while (n < USB_BATCH_PACKETS && rt != usbRtHead) { memcpy(usbBatch[n++], usbRealtime[rt], 4); rt = (rt + 1) % USB_REALTIME_PACKETS; }
    const uint8_t rtCount = n;
    uint16_t nt = usbTail;
    while (n < USB_BATCH_PACKETS && nt != usbHead) { memcpy(usbBatch[n++], usbQueue[nt], 4); nt = (nt + 1) % USB_QUEUE_PACKETS; }
    if (n == 0) { usbCoalescer.queueEmptied(); return; }
    CRUMB(65);
    const uint8_t written = (uint8_t)tud_midi_n_packet_write_n(0, &usbBatch[0][0], n); // how many it took
    CRUMB(66);
    const uint8_t rtDone = written < rtCount ? written : rtCount;
    usbRtTail = (usbRtTail + rtDone) % USB_REALTIME_PACKETS;
    usbTail = (usbTail + (written - rtDone)) % USB_QUEUE_PACKETS;
    if (written < n) return; // TinyUSB's buffer is full, the rest goes on the next pass
  }
}

void usbSend(const uint8_t packet[4]) {
  const bool realtime = ((packet[0] & 0x0F) == 0x05 || (packet[0] & 0x0F) == 0x0F) && packet[1] >= 0xF8;
  if (realtime) {
    const uint8_t next = (usbRtHead + 1) % USB_REALTIME_PACKETS;
    if (next == usbRtTail) { ++usbDropped; return; }
    memcpy(usbRealtime[usbRtHead], packet, 4);
    usbRtHead = next;
  } else {
    const uint16_t next = (usbHead + 1) % USB_QUEUE_PACKETS;
    if (next == usbTail) { ++usbDropped; return; } // only if inputs ignored the headroom
    memcpy(usbQueue[usbHead], packet, 4);
    usbHead = next;
    usbCoalescer.packetQueued(fw::usbPacketIsContinuous(packet), micros());
  }
  pumpUsbOut(); // straight out when TinyUSB has room, so nothing waits for the next loop, except controller data, which waits up to 2 ms
  CRUMB(83);
}

// Inputs are read only while both output queues have room, so a slow output holds the inputs back
// instead of losing anything.
bool outputsHaveRoom() {
  return trsFree() >= TRS_INPUT_HEADROOM && usbQueueFree() >= USB_INPUT_HEADROOM;
}

void drainTrsOut() {
  while (trsTail != trsHead || trsRtTail != trsRtHead) pumpTrsOut();
}

// ============================================================================================
// Global clock, tap tempo, learn
// The BPM row's settings only apply while something uses the clock. Until then clock routes
// exactly as before.
// ============================================================================================
bool anyArpRoute() {
  for (uint16_t i = 0; i < routeCount; ++i) if (routes[i].arpSlot) return true;
  return false;
}

// A Pitch/Mod/CC Ramp with a musical length on a mapping whose feature some route has on.
bool anyMappedRamp() {
  auto isRamp = [](const MapAction &a) {
    return (a.type == ACT_PITCH_RAMP || a.type == ACT_MOD_RAMP || a.type == ACT_CC_RAMP) && a.b;
  };
  uint16_t features = 0;
  for (uint16_t i = 0; i < routeCount; ++i) features |= routes[i].features;
  if (features & FEATURE_LAUNCHPAD) for (uint8_t k = 0; k < LAUNCHPAD_BUTTONS; ++k) if (isRamp(lpActions[k])) return true;
  if (features & FEATURE_NOTE_TO_CC) for (uint8_t k = 0; k < MAP_ENTRIES; ++k) if (noteMap[k].sourcePlusOne && isRamp(noteMap[k].action)) return true;
  if (features & FEATURE_CC_MAP) for (uint8_t k = 0; k < MAP_ENTRIES; ++k) if (ccMap[k].sourcePlusOne && isRamp(ccMap[k].action)) return true;
  return false;
}

bool globalClockActive() {
  const uint8_t b = globalSettings.buttonAction;
  return b == BTN_TAP_TEMPO || b == BTN_LOOPER ||
         ((b == BTN_PITCH_UP || b == BTN_PITCH_DOWN || b == BTN_MOD) && globalSettings.buttonParamA) ||
         anyArpRoute() || echoRouteIdx != 0xFFFF || stutterRouteIdx != 0xFFFF || anyMappedRamp();
}

uint16_t effectiveBpm() {
  const uint16_t bpm = globalSettings.bpm;
  if (bpm == 0) return 120;
  return bpm < 20 ? 20 : (bpm > 300 ? 300 : bpm);
}

uint16_t clockFollowPort() {
  const uint8_t src = globalSettings.clockSource;
  return (src >= 1 && src <= 14) ? (uint16_t)(1u << (src - 1)) : 0; // 1.74: up to USB Host 7, bit 13
}

// Auto (1.92): follows the clock of whichever port sends one, and leads with its own while none does.
bool clockAuto() { return globalSettings.clockSource == CLOCK_SOURCE_AUTO; }
uint16_t clockAutoSource = 0; // the port Auto is following, the first to send a clock, kept until it goes quiet

// Whether the FoxWizard's own clock is the one in charge: a master, or Auto while no external clock drives it.
bool clockLeads() { return !clockEngine.followingLive(time_us_64()); }

fw::ClockConfig clockConfig() {
  fw::ClockConfig c;
  c.followExternal = globalClockActive() && (clockFollowPort() != 0 || clockAuto());
  c.autoLead = clockAuto();
  // As master the engine always counts pulses while the clock is in use, the arps step on them.
  // MIDI clock only goes out with Send Clock on, see serviceClock().
  c.sendClock = globalClockActive();
  c.beatsPerBar = globalSettings.beatsPerBar ? globalSettings.beatsPerBar : 4;
  c.beatUnit = globalSettings.beatUnit ? globalSettings.beatUnit : 4;
  c.manualBpm = effectiveBpm();
  return c;
}

void applyClockConfig() {
  clockEngine.setConfig(clockConfig(), time_us_64());
}

// For GET_STATUS: 0 clock not in use, 1 master, 2 following with clock arriving, 3 following, no clock,
// 4 Auto leading with its own clock (1.92).
uint8_t clockStatus() {
  if (!globalClockActive()) return 0;
  if (clockAuto()) return clockEngine.followingLive(time_us_64()) ? 2 : 4;
  if (!clockFollowPort()) return 1;
  return clockEngine.externalClockPresent(time_us_64()) ? 2 : 3;
}

// Clock, Start, Continue, Stop. While the clock is in use, only the followed port's clock gets
// through (and drives the engine). Every other port's clock is discarded. Transport still routes.
bool acceptClockMessage(uint8_t inputDevice, uint8_t status) {
  if (status != 0xF8 && status != 0xFA && status != 0xFB && status != 0xFC) return true;
  if (!globalClockActive()) return true;
  if (clockAuto()) {
    // Any port can be the source. The first to send holds it until its clock has gone quiet, then the next to
    // send takes over. The others' clock bytes are dropped, their transport still routes.
    const uint64_t now = time_us_64();
    const uint16_t port = sourcePort(inputDevice);
    if (!clockAutoSource || !clockEngine.externalClockPresent(now)) clockAutoSource = port;
    const bool fromAutoSource = port == clockAutoSource;
    if (fromAutoSource) clockEngine.receiveRealtime(status, now);
    return status != 0xF8 || fromAutoSource;
  }
  const uint16_t follow = clockFollowPort();
  const bool fromSource = follow && sourcePort(inputDevice) == follow;
  if (fromSource) clockEngine.receiveRealtime(status, time_us_64());
  return status != 0xF8 || fromSource;
}

// Master with Send Clock on: the FoxWizard's own MIDI clock goes to every port.
void serviceClock() {
  const uint64_t now = time_us_64();
  for (uint8_t guard = 0; guard < 4 && clockEngine.takeInternalClock(now); ++guard) {
    if (globalSettings.clockOut) sendToOutputs(availablePorts(), 0xF8, 0, 0, 0, 1);
  }
}

// The median interval between the taps so far.
uint32_t tapMedianMs() {
  uint32_t iv[TAP_HISTORY];
  const uint8_t n = tapCount - 1;
  for (uint8_t i = 0; i < n; ++i) iv[i] = tapTimesMs[i + 1] - tapTimesMs[i];
  for (uint8_t i = 1; i < n; ++i) { // insertion sort, at most 7
    const uint32_t v = iv[i];
    uint8_t j = i;
    while (j > 0 && iv[j - 1] > v) { iv[j] = iv[j - 1]; --j; }
    iv[j] = v;
  }
  return n % 2 ? iv[n / 2] : (iv[n / 2 - 1] + iv[n / 2]) / 2;
}

void tapTempo() {
  if (!clockLeads()) return; // following another clock, its tempo wins
  const uint32_t now = millis();
  if (tapCount && now - tapTimesMs[tapCount - 1] < TAP_MIN_MS) return; // a double-fire
  if (tapCount && now - tapTimesMs[tapCount - 1] > TAP_RESET_MS) tapCount = 0;
  if (tapCount >= 3) { // an interval far off the median so far is a new tempo
    const uint32_t interval = now - tapTimesMs[tapCount - 1];
    const uint32_t med = tapMedianMs();
    if (interval * 10 < med * 6 || interval * 10 > med * 14) {
      tapTimesMs[0] = tapTimesMs[tapCount - 1];
      tapCount = 1;
    }
  }
  if (tapCount == TAP_HISTORY) {
    for (uint8_t i = 1; i < TAP_HISTORY; ++i) tapTimesMs[i - 1] = tapTimesMs[i];
    --tapCount;
  }
  tapTimesMs[tapCount++] = now;
  noteActivity(ledOut);
  if (tapCount < 2) return;
  const uint32_t avgMs = tapMedianMs();
  if (avgMs == 0) return;
  uint32_t bpm = (60000 + avgMs / 2) / avgMs;
  globalSettings.bpm = (uint16_t)(bpm < 20 ? 20 : (bpm > 300 ? 300 : bpm)); // kept until Save to Device
  applyClockConfig();
}

// Learn and the tap tempo trigger see notes and CCs before routing, and consume them.
bool captureLearnOrTap(uint8_t inputDevice, MsgKind kind, bool isNoteOn, uint8_t channel, uint8_t data1, uint8_t data2) {
  if (kind != MK_NOTE && kind != MK_CC) return false;
  if (learnActive && (isNoteOn || kind == MK_CC)) {
    learnActive = false;
    beginReply(CMD_LEARN_DATA);
    appendReply(kind == MK_NOTE ? 1 : 2);
    appendReply(channel);
    appendReply(data1 & 0x7F);
    appendReply((uint8_t)__builtin_ctz(sourcePort(inputDevice))); // port bit, 0 TRS/DIN ... 6 TRS 2
    sendReply(learnReplyPort);
    return true;
  }
  if (globalClockActive() && globalSettings.tapType) {
    const bool typeMatch = (globalSettings.tapType == 1 && kind == MK_NOTE) || (globalSettings.tapType == 2 && kind == MK_CC);
    const bool channelMatch = globalSettings.tapChannel > 15 || globalSettings.tapChannel == channel;
    if (typeMatch && channelMatch && data1 == globalSettings.tapNumber) {
      // A CC taps once per press, when it crosses 64, so pads that send more values while held or on
      // release don't count twice.
      static bool tapCcHeld = false;
      if (kind == MK_NOTE && isNoteOn) tapTempo();
      if (kind == MK_CC) {
        if (data2 >= 64 && !tapCcHeld) tapTempo();
        tapCcHeld = data2 >= 64;
      }
      return true; // the trigger doesn't pass through, its Note Off and zero CCs included
    }
  }
  if (looperSettings.triggerType) {
    const bool typeMatch = (looperSettings.triggerType == 1 && kind == MK_NOTE) || (looperSettings.triggerType == 2 && kind == MK_CC);
    const bool channelMatch = looperSettings.triggerChannel > 15 || looperSettings.triggerChannel == channel;
    if (typeMatch && channelMatch && data1 == looperSettings.triggerNumber) {
      // Held and released like the front button, so Hold Clears works from it too. A CC is held
      // while it's 64 or more.
      static bool loopTriggerHeld = false;
      const bool down = kind == MK_NOTE ? isNoteOn : data2 >= 64;
      if (down != loopTriggerHeld) {
        loopTriggerHeld = down;
        looperAction(LOOP_ACT_BUTTON, down);
      }
      return true;
    }
  }
  return false;
}

void serviceLearnTimeout() {
  if (learnActive && (int32_t)(millis() - learnUntilMs) >= 0) learnActive = false;
}

// ============================================================================================
// Outputs
// ============================================================================================
// Every port that exists right now. The sidecar's ports only while it's present.
uint16_t availablePorts() {
  return PORT_TRS | PORT_USB | (hostPresent() ? (PORT_HOST_ALL | (hostHasTrs ? PORT_TRS2_6 : 0)) : 0) | bleAvailablePorts();
}

// Link ports for an output mask: USB Host 1-4 are link ports 1-4 (only hub ports with a device
// mounted), TRS 2-6 are link ports 5-9.
uint8_t linkPortsFor(uint16_t mask, uint8_t ports[LINK_PORTS_MAX]) {
  uint8_t n = 0;
  if (hostPresent()) {
    for (uint8_t p = 1; p <= HOST_SLOTS; ++p) {
      if ((mask & hostPortBit(p)) && (hostPortMask & (1 << hostMaskBit(p)))) ports[n++] = hostLinkPort(p);
    }
    for (uint8_t i = 0; i < 5; ++i) {
      if (mask & (PORT_TRS2 << i)) ports[n++] = LINK_PORT_DIN + i;
    }
  }
  // 2.2: the Bluetooth module's ports, BLE Device and the slots a BLE Host holds, as link ports on its own link
  if (s3Present()) {
    if ((mask & PORT_BLE_DEVICE) && (s3Flags & 1)) ports[n++] = S3_VPORT + LINK_PORT_BLE_DEVICE;
    for (uint8_t slot = 5; slot <= BLE_SHARED_SLOT; ++slot) {
      if ((mask & hostPortBit(slot)) && bleSlotHandle[slot]) ports[n++] = S3_VPORT + bleSlotHandle[slot];
    }
  }
  return n;
}

// Ch Mute and Ch Solo (2.28), from Note to Feature, CC to Feature or a Launchpad button. Session only, like Live Ch. For each
// output port, the channels muted there and the channels soloed there. A channel goes out of a port when it isn't muted there, and
// either nothing is soloed there or it is one of the soloed ones. Every channel message is held back (notes, CCs, bend, pressure,
// program changes), clock and system messages never are. A channel that stops going out gets a Note Off for each note sounding on
// it, sustain up and All Notes Off first, so nothing hangs, on synths that ignore All Notes Off too.
// The loop still records what's held back, so a channel unmuted later plays its part of the loop. Launchpad lights are never held.
// chMuted, chSoloed and chMuteAny are with liveChannel.

uint16_t chBlockedPorts(uint8_t channel) {
  const uint16_t bit = 1u << (channel & 15);
  uint16_t blocked = 0;
  for (uint8_t p = 0; p < PORT_COUNT; ++p) {
    if ((chMuted[p] & bit) || (chSoloed[p] && !(chSoloed[p] & bit))) blocked |= 1u << p;
  }
  return blocked & ~launchpadPorts;
}

// The ports an action works on: Global, every port, otherwise the route's own outputs.
uint16_t chScope(uint16_t routePorts, uint8_t global) {
  const uint16_t all = (uint16_t)((1u << PORT_COUNT) - 1);
  return (global ? all : routePorts) & all;
}

// Whether the channel is muted (or soloed) on every port of the scope, which is what a press would undo.
bool chModeOn(bool solo, uint16_t scope, uint8_t channel) {
  if (!scope) return false;
  const uint16_t *table = solo ? chSoloed : chMuted;
  for (uint8_t p = 0; p < PORT_COUNT; ++p) if ((scope & (1u << p)) && !(table[p] & (1u << channel))) return false;
  return true;
}

// Mutes (or solos) the channel on every port of the scope, or lets it go there. Kept in memory only, so a power cycle starts clear.
void chModeSet(bool solo, uint16_t scope, uint8_t channel, bool on) {
  if (!scope) return;
  flushPending(); // what's already on its way goes out under the old setting
  uint16_t before[16];
  for (uint8_t c = 0; c < 16; ++c) before[c] = chBlockedPorts(c);
  uint16_t *table = solo ? chSoloed : chMuted;
  for (uint8_t p = 0; p < PORT_COUNT; ++p) {
    if (!(scope & (1u << p))) continue;
    if (on) table[p] |= 1u << channel; else table[p] &= ~(1u << channel);
  }
  chMuteAny = false;
  for (uint8_t p = 0; p < PORT_COUNT; ++p) if (chMuted[p] || chSoloed[p]) chMuteAny = true;
  for (uint8_t c = 0; c < 16; ++c) {
    const uint16_t newlyBlocked = chBlockedPorts(c) & ~before[c] & availablePorts();
    if (!newlyBlocked) continue;
    const bool was = chMuteAny;
    chMuteAny = false; // the Note Offs and All Notes Off themselves go out
    chSendingOffs = true;
    for (uint8_t n = 0; n < 128; ++n) if (notesOut[c][n >> 3] & (1u << (n & 7))) sendToOutputs(newlyBlocked, 0x80, c, n, 0, 3);
    chSendingOffs = false;
    sendToOutputs(newlyBlocked, 0xB0, c, 64, 0, 3);  // sustain up
    sendToOutputs(newlyBlocked, 0xB0, c, 123, 0, 3); // All Notes Off
    chMuteAny = was;
  }
}

// 1.114: poly aftertouch and channel pressure are thinned for the DIN port as its queue fills, so a flood of them no longer makes the
// whole input wait behind it. The DIN port moves about 3 KB a second. With the queue under a quarter full everything goes. Past that
// every 2nd update goes through, then every 4th, 8th and 16th as it fills, reaching 16 at 70% full, before the input is held back at
// 75%. Counted for each note on each channel (and channel pressure on its own), so every one keeps coming, with bigger gaps. A pressure
// of 0 always goes, so a release is never lost.
uint8_t pressureThinCount[16][17];
uint32_t perfPressureThinned = 0; // since the last GET_STATUS
uint32_t perfPressureKept = 0;    // pressure updates that went out to the DIN port since the last GET_STATUS, thinned or not

bool pressureThinnedForTrs(uint8_t statusHi, uint8_t channel, uint8_t data1, uint8_t data2) {
  if (statusHi != 0xA0 && statusHi != 0xD0) return false;
  const uint16_t room = trsFree();
  const uint8_t every = room >= 1536 ? 1 : room >= 1024 ? 2 : room >= 768 ? 4 : room >= 640 ? 8 : 16;
  if (every == 1 || (statusHi == 0xA0 ? data2 : data1) == 0) { ++perfPressureKept; return false; }
  uint8_t &count = pressureThinCount[channel & 15][statusHi == 0xA0 ? (data1 & 15) : 16];
  if (++count >= every) { count = 0; ++perfPressureKept; return false; }
  ++perfPressureThinned;
  return true;
}

void sendToOutputs(uint16_t mask, uint8_t statusHi, uint8_t channel, uint8_t data1, uint8_t data2, uint8_t len) {
  CRUMB(62);
  if (!chSendingOffs && (statusHi == 0x90 || statusHi == 0x80) && (mask & ~launchpadPorts)) {
    uint8_t &bits = notesOut[channel & 15][(data1 & 127) >> 3];
    const uint8_t bit = 1u << (data1 & 7);
    if (statusHi == 0x90 && data2) bits |= bit; else bits &= ~bit;
  }
  if (chMuteAny && statusHi >= 0x80 && statusHi < 0xF0) mask &= ~chBlockedPorts(channel);
  if (!mask) return;
  if (statusHi == 0x90 && data2) { // remembered for the next All Notes Off, see serviceRouteNotesOff
    for (uint8_t b = 0; b < PORT_COUNT; ++b) if ((mask & ~launchpadPorts) & (1u << b)) notedChannels[b] |= 1u << (channel & 0x0F); // lights aren't notes
  }
  if ((mask & PORT_TRS) && !pressureThinnedForTrs(statusHi, channel, data1, data2)) {
    const uint8_t bytes[3] = {(uint8_t)(statusHi | channel), data1, data2};
    trsSend(bytes, len);
    noteActivity(ledOut);
  }
  uint8_t packet[4] = {usbCinFor(statusHi, len), (uint8_t)(statusHi | channel), len > 1 ? data1 : (uint8_t)0, len > 2 ? data2 : (uint8_t)0};
  if (mask & PORT_USB) {
    usbSend(packet);
    noteActivity(ledUsb);
  }
  uint8_t ports[LINK_PORTS_MAX];
  uint8_t n = linkPortsFor(mask, ports);
  for (uint8_t i = 0; i < n; ++i) linkSend(ports[i], packet);
  if (n) noteActivity(ledOut);
}

void upsertPendingMask(uint16_t mask, const PendingMsg &msg) {
  if (msg.kind == MK_NOTE) globalEchoTap(mask, msg.channel, msg.statusHi == 0x90 && msg.data2, msg.data1, msg.data2);
  if (msg.kind == MK_NOTE && globalStutterTap(mask, msg.channel, msg.statusHi == 0x90 && msg.data2, msg.data1, msg.data2)) return;
  if (msg.kind == MK_NOTE && (mask & launchpadPorts)) { // Launchpad ports get lights, not notes
    const bool on = msg.statusHi == 0x90 && msg.data2;
    for (uint8_t b = 0; b < PORT_COUNT; ++b) {
      const uint16_t port = 1u << b;
      if (!(mask & launchpadPorts & port) || launchpadOwner[b] >= routeCount) continue;
      launchpadReverseLight(routes[launchpadOwner[b]], on, msg.data1, port, msg.channel);
    }
    mask &= ~launchpadPorts;
    if (!mask) return;
  }
  // A Note On would replace its own waiting Note Off, and the synth would never hear the off between
  // (arp at full gate, stutter, echo). Send what's waiting first.
  if (msg.kind == MK_NOTE && msg.statusHi == 0x90 && msg.data2) {
    for (uint8_t i = 0; i < PORT_COUNT; ++i) {
      if (!(mask & (1u << i))) continue;
      for (uint8_t k = 0; k < pendingCount[i]; ++k) {
        const PendingMsg &w = pending[i][k];
        if (w.kind == MK_NOTE && w.channel == msg.channel && w.number == msg.number && (w.statusHi == 0x80 || w.data2 == 0)) {
          flushPending();
          goto queued;
        }
      }
    }
  }
queued:
  if (msg.kind == MK_NOTE) lastMusicMs = millis();
  if (msg.kind == MK_NOTE && !looperEmitting && looperRecordsOutputs()) looperCapture(mask, msg.statusHi | msg.channel, msg.data1, msg.data2);
  if (msg.kind == MK_CC && !looperEmitting && looperRecordsOutputs()) looperCaptureCc(mask, msg.channel, msg.data1, msg.data2);
  if ((msg.kind == MK_PITCH || msg.kind == MK_CHAN_PRESSURE || msg.kind == MK_POLY_AT) && !looperEmitting && looperRecordsOutputs()) {
    looperCaptureBendPressure(mask, msg.statusHi, msg.channel, msg.data1, msg.data2);
  }
  for (uint8_t i = 0; i < PORT_COUNT; ++i) {
    if (mask & (1u << i)) upsertPending(pending[i], pendingCount[i], msg);
  }
}

void upsertPending(PendingMsg *table, uint8_t &count, const PendingMsg &msg) {
  for (uint8_t i = 0; i < count; ++i) {
    if (table[i].channel == msg.channel && table[i].kind == msg.kind && table[i].number == msg.number) {
      table[i] = msg;
      return;
    }
  }
  if (count >= MAX_PENDING) flushPending(); // full: what's waiting goes out now, so nothing is dropped. A loop's top with pressure from many pads filled it and lost Note Offs (2.36)
  table[count++] = msg;
}

bool routeMatches(const RouteData &r, uint8_t inputDevice, uint8_t channel, MsgKind kind, uint8_t number) {
  if (!(r.flags & 0x80)) return false;
  if (!(routeInputPorts(r) & sourcePort(inputDevice))) return false;

  // Sysex and System Common/Realtime carry no channel nibble at all, so the input channel bitmask
  // simply doesn't apply to them (unlike every other kind, which is always addressed to one of the
  // 16 channels).
  if (kind != MK_SYSEX && kind != MK_COMMON && kind != MK_REALTIME && kind != MK_CLOCK) {
    uint16_t mask = r.inChLow | ((uint16_t)r.inChHigh << 8);
    if (!(mask & (1u << channel))) return false;
  }

  switch (kind) {
    case MK_NOTE:
      if (!(r.typeFlags & 0x01)) return false;
      if (number < r.noteStart || number > r.noteEnd) return false;
      break;
    case MK_CC:
      if (!(r.typeFlags & 0x02)) return false;
      if (number < r.ccStart || number > r.ccEnd) return false;
      break;
    case MK_PC: if (!(r.typeFlags & 0x04)) return false; break;
    case MK_PITCH: if (!(r.typeFlags & 0x08)) return false; break;
    case MK_POLY_AT: if (!(r.typeFlags & 0x10)) return false; break;
    case MK_CHAN_PRESSURE: if (!(r.typeFlags & 0x20)) return false; break;
    case MK_SYSEX: if (!(r.typeFlags & 0x40)) return false; break;
    case MK_COMMON: if (!(r.flags2 & 0x04)) return false; break;
    case MK_REALTIME: if (!(r.flags2 & 0x08)) return false; break;
    case MK_CLOCK: if (!(r.flags2 & 0x10)) return false; break;
  }
  return true;
}

// Push a Note On (note becomes top) or remove a Note Off, wherever it sits in the stack. Retriggering
// an already-held note keeps its tracked pressure and just moves it back to the top.
void noteStackOn(NoteHoldStack &s, uint8_t note) {
  for (uint8_t i = 0; i < s.count; ++i) {
    if (s.notes[i] == note) {
      uint8_t pressure = s.pressures[i];
      for (uint8_t j = i; j < s.count - 1; ++j) { s.notes[j] = s.notes[j + 1]; s.pressures[j] = s.pressures[j + 1]; }
      s.count--;
      s.notes[s.count] = note; s.pressures[s.count] = pressure; s.count++;
      return;
    }
  }
  if (s.count >= NOTE_STACK_DEPTH) return; // beyond depth: not tracked, can't become priority note
  s.notes[s.count] = note; s.pressures[s.count] = 0; s.count++;
}
void noteStackOff(NoteHoldStack &s, uint8_t note) {
  for (uint8_t i = 0; i < s.count; ++i) {
    if (s.notes[i] == note) {
      for (uint8_t j = i; j < s.count - 1; ++j) { s.notes[j] = s.notes[j + 1]; s.pressures[j] = s.pressures[j + 1]; }
      s.count--;
      return;
    }
  }
}
void noteStackSetPressure(NoteHoldStack &s, uint8_t note, uint8_t pressure) {
  for (uint8_t i = 0; i < s.count; ++i) if (s.notes[i] == note) { s.pressures[i] = pressure; return; }
}

void applyRouteOutput(const RouteData &r, uint8_t inputDevice, uint8_t channel, MsgKind kind, uint8_t number,
                       uint8_t statusHi, uint8_t data1, uint8_t data2) {
  if (routeOutputPorts(r) == 0) return; // enabled + matched, but deliberately silenced

  if (kind == MK_POLY_AT && (r.typeFlags & 0x80)) {
    // Only the top-of-stack ("priority") note may drive the mapped CC — see noteStacks above.
    // emitAftertouchMapUpdate() re-triggers this with the new top's own value whenever priority
    // shifts, so off-priority notes can just be dropped here without the mapped CC going stale.
    NoteHoldStack &s = noteStackFor(inputDevice, channel);
    uint8_t top = s.count ? s.notes[s.count - 1] : 0xFF; // 0xFF: no held note, never a real note number
    if (number != top) return;
  }

  uint16_t outMask = r.outChLow | ((uint16_t)r.outChHigh << 8);
  for (uint8_t c = 0; c < 16; ++c) {
    if (!(outMask & (1u << c))) continue;

    PendingMsg msg;
    msg.used = true;
    msg.channel = c;
    msg.kind = kind;
    msg.statusHi = statusHi;
    msg.len = 3;

    if (kind == MK_CC) {
      int16_t shift = (int16_t)r.ccMapStart - (int16_t)r.ccStart;
      int16_t outCc = (int16_t)number + shift;
      if (outCc < 0 || outCc > 127) continue;
      msg.number = (uint8_t)outCc;
      msg.data1 = (uint8_t)outCc;
      msg.data2 = data2;
    } else if (kind == MK_POLY_AT) {
      if (r.typeFlags & 0x80) {
        // Remapped: aftertouch pressure becomes a CC value on atMapCC instead of passing through
        // as aftertouch. Changes msg.kind/statusHi too so dedup and USB CIN treat it as a real CC.
        msg.kind = MK_CC;
        msg.statusHi = 0xB0;
        msg.number = r.atMapCC;
        msg.data1 = r.atMapCC;
        msg.data2 = data2;
      } else {
        msg.number = number;
        msg.data1 = number;
        msg.data2 = data2;
      }
    } else if (kind == MK_PC) {
      msg.number = 0;
      msg.data1 = data1;
      msg.data2 = 0;
      msg.len = 2;
    } else if (kind == MK_CHAN_PRESSURE) {
      if (r.cpMapCC & 0x80) {
        // Same remap trick as poly aftertouch above, bit7 of cpMapCC is the enable flag since the
        // CC number itself only needs 7 bits.
        uint8_t destCc = r.cpMapCC & 0x7F;
        msg.kind = MK_CC;
        msg.statusHi = 0xB0;
        msg.number = destCc;
        msg.data1 = destCc;
        msg.data2 = data1; // channel pressure's single value becomes the CC value
      } else {
        msg.number = 0;
        msg.data1 = data1;
        msg.data2 = 0;
        msg.len = 2;
      }
    } else if (kind == MK_PITCH) {
      msg.number = 0;
      msg.data1 = data1;
      msg.data2 = data2;
      msg.len = 3;
    } else {
      continue; // sysex handled separately
    }

    upsertPendingMask(routeOutputPorts(r), msg);
  }
}

void flushPending() {
  CRUMB(61);
  for (uint8_t out = 0; out < PORT_COUNT; ++out) {
    for (uint8_t i = 0; i < pendingCount[out]; ++i) {
      PendingMsg &m = pending[out][i];
      sendToOutputs(1u << out, m.statusHi, m.channel, m.data1, m.data2, m.len);
    }
    pendingCount[out] = 0;
  }
}

// Called whenever a Note On/Off changes which note is on top of a channel's hold stack — pushes a
// fresh CC value (the new top note's own last-reported pressure, or 0 if nothing's held anymore) to
// any routes mapping poly aftertouch to CC on that channel/device, so the mapped CC doesn't just
// sit stale waiting for that note's next real aftertouch message (which may never come).
void emitAftertouchMapUpdate(uint8_t inputDevice, uint8_t channel, NoteHoldStack &stack) {
  uint8_t topNote = stack.count ? stack.notes[stack.count - 1] : 0xFF;
  uint8_t topPressure = stack.count ? stack.pressures[stack.count - 1] : 0;
  bool any = false;
  for (uint16_t i = 0; i < routeCount; ++i) {
    if (!(routes[i].typeFlags & 0x80)) continue;
    if (routeMatches(routes[i], inputDevice, channel, MK_POLY_AT, topNote)) {
      any = true;
      applyRouteOutput(routes[i], inputDevice, channel, MK_POLY_AT, topNote, 0xA0, topNote, topPressure);
    }
  }
  if (any) flushPending();
}

// Where a message goes when no route takes it. USB Adaptor Mode: every port except the one it came
// in on, so nothing echoes back to where it came from. Router Mode: every port.
uint16_t modeDefaultPorts(uint8_t inputDevice) {
  uint16_t ports = availablePorts();
  if (globalSettings.mode == MODE_USB_ADAPTOR) ports &= ~sourcePort(inputDevice);
  return ports;
}

void applyModeDefault(uint8_t inputDevice, uint8_t statusHi, uint8_t channel, uint8_t data1, uint8_t data2, uint8_t len) {
  if (statusHi == 0x90 || statusHi == 0x80) globalEchoTap(modeDefaultPorts(inputDevice), channel, statusHi == 0x90 && data2, data1, data2);
  if ((statusHi == 0x90 || statusHi == 0x80) &&
      globalStutterTap(modeDefaultPorts(inputDevice), channel, statusHi == 0x90 && data2, data1, data2)) return;
  sendToOutputs(modeDefaultPorts(inputDevice), statusHi, channel, data1, data2, len);
}

// The single place that actually matches routes and transmits a Note On/Off (Mono Retrig/Round
// Robin included), used both for real incoming note events and for the synthetic kill+retrigger
// pair a mid-note octave shift change sends (see retriggerHeldNotesForShiftChange) — those need to
// go through exactly the same route matching/transpose/velocity-scale/fan-out as a real note would,
// not a simplified copy of it.
// Note to CC: a mapped note on a route with FEATURE_NOTE_TO_CC becomes a CC on that route's output
// channels and ports instead of a note. Returns true if it was mapped.
// ============================================================================================
// Launchpad. Older Launchpads (original, S, Mini mk1/mk2) send X-Y notes in their default mode:
// note = 16 x row + column, top-left 0, column 8 the round side buttons, the top round buttons
// CC 104-111. A route with FEATURE_LAUNCHPAD turns the grid into the Launchpad's own drum rack
// layout, four 4x4 blocks from note 36 (bottom-left 36-51, top-left 52-67, bottom-right 68-83,
// top-right 84-99), without sending it a mode change. Scale Layouts later see a normal drum pad.
// ============================================================================================
constexpr uint8_t LP_TOP_BUTTON_CC = 104;

// Grid note for an X-Y note, LP_NOT_GRID for a side button or anything outside the grid.
uint8_t launchpadGridNote(uint8_t xy) {
  const uint8_t row = xy >> 4, col = xy & 0x0F;
  if (row > 7 || col > 7) return LP_NOT_GRID;
  const uint8_t rowFromBottom = 7 - row;
  const uint8_t block = (col >= 4 ? 2 : 0) + (rowFromBottom >= 4 ? 1 : 0);
  return 36 + block * 16 + (rowFromBottom % 4) * 4 + (col % 4);
}

// Side button index 8-15 for an X-Y note, or 0xFF.
uint8_t launchpadSideButton(uint8_t xy) {
  const uint8_t row = xy >> 4, col = xy & 0x0F;
  return (row <= 7 && col == 8) ? 8 + row : 0xFF;
}

// Port and channel only: a Launchpad button works whatever data types the route lets through.
bool routeAcceptsSource(const RouteData &r, uint8_t inputDevice, uint8_t channel) {
  if (!(r.flags & 0x80)) return false;
  if (!(routeInputPorts(r) & sourcePort(inputDevice))) return false;
  const uint16_t mask = r.inChLow | ((uint16_t)r.inChHigh << 8);
  return mask & (1u << channel);
}

void handleLaunchpadButton(uint16_t routeIndex, uint8_t button, bool pressed) {
  if (button >= LAUNCHPAD_BUTTONS) return;
  runAction(routeIndex, lpActions[button], pressed ? PHASE_PRESS : PHASE_RELEASE, 127, lpToggle[button], false);
}

// ============================================================================================
// Scale. Every Layout works in scale positions: scale index si counts scale notes from root in
// octave 0, so si = n is the root an octave up for an n-note scale.
// ============================================================================================
const ScaleDef SCALES[] = {
  {7, {0, 2, 4, 5, 7, 9, 11}},  // Major
  {7, {0, 2, 3, 5, 7, 8, 10}},  // Minor
  {7, {0, 2, 4, 5, 7, 8, 11}},  // Harmonic Major
  {7, {0, 2, 3, 5, 7, 8, 11}},  // Harmonic Minor
  {7, {0, 2, 4, 5, 7, 8, 10}},  // Melodic Major
  {7, {0, 2, 3, 5, 7, 9, 11}},  // Melodic Minor
  {6, {0, 2, 3, 4, 7, 9}},      // Major Blues
  {6, {0, 3, 5, 6, 7, 10}},     // Minor Blues
  {5, {0, 2, 4, 7, 9}},         // Major Pentatonic
  {5, {0, 3, 5, 7, 10}},        // Minor Pentatonic
  {7, {0, 2, 3, 5, 7, 9, 10}},  // Dorian
  {7, {0, 2, 4, 5, 7, 9, 10}},  // Mixolydian
};
constexpr uint8_t SCALE_COUNT = sizeof(SCALES) / sizeof(SCALES[0]);
constexpr uint8_t DRUM_PAD_ROOT = 36; // pad 0 of a drum pad plays the root at this octave
constexpr uint8_t NO_NOTE = 0xFF;

int16_t floorDiv(int16_t a, int16_t b) { return (a >= 0) ? a / b : -((-a + b - 1) / b); }

const ScaleDef &currentScale() {
  return SCALES[scaleSettings.scaleType < SCALE_COUNT ? scaleSettings.scaleType : 0];
}

int16_t scaleIndexToNote(int16_t si) {
  const ScaleDef &sc = currentScale();
  const int16_t oct = floorDiv(si, sc.size);
  return (scaleSettings.root % 12) + oct * 12 + sc.steps[si - oct * sc.size];
}

// The scale index of the first scale note at or above note.
int16_t scaleIndexAtOrAbove(int16_t note) {
  const ScaleDef &sc = currentScale();
  const int16_t rel = note - (scaleSettings.root % 12);
  const int16_t oct = floorDiv(rel, 12);
  const int16_t pc = rel - oct * 12;
  for (uint8_t d = 0; d < sc.size; ++d) {
    if (sc.steps[d] >= pc) return oct * sc.size + d;
  }
  return (oct + 1) * sc.size;
}

// The note a Scale route plays for an input note, NO_NOTE if it lands outside 0-127.
uint8_t scaleTransform(uint8_t note, uint8_t layout) {
  const ScaleDef &sc = currentScale();
  int16_t out;
  switch (layout) {
    case LAYOUT_WHITE_KEYS: {
      // Each white key plays the next scale degree, keeping the keyboard's octaves. A black key plays
      // the degree of the white key below it. Same as ARPnMIDI.
      static const uint8_t pcToWhite[12] = {0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6};
      const int16_t white = pcToWhite[note % 12];
      const int16_t oct = floorDiv(white, sc.size);
      out = (note / 12) * 12 + (scaleSettings.root % 12) + oct * 12 + sc.steps[white - oct * sc.size];
      break;
    }
    case LAYOUT_PAD_5THS:
    case LAYOUT_PAD_4THS:
    case LAYOUT_PAD_3RDS: {
      // A 4-wide pad grid from note 36: right is the next scale note, up a row is rowOffset more.
      const int16_t rowOffset = layout == LAYOUT_PAD_5THS ? 4 : (layout == LAYOUT_PAD_4THS ? 3 : 2);
      const int16_t pad = (int16_t)note - DRUM_PAD_ROOT;
      const int16_t row = floorDiv(pad, 4);
      const int16_t col = pad - row * 4;
      out = scaleIndexToNote(scaleIndexAtOrAbove(DRUM_PAD_ROOT + (scaleSettings.root % 12)) + col + row * rowOffset);
      break;
    }
    default: // LAYOUT_NEXT_UP
      out = scaleIndexToNote(scaleIndexAtOrAbove(note));
      break;
  }
  return (out < 0 || out > 127) ? NO_NOTE : (uint8_t)out;
}

// The notes a Scale or Auto Chord route plays for an input note. Returns how many.
uint8_t notesForInput(const RouteData &r, uint8_t in, uint8_t out[CHORD_MAX]) {
  const uint8_t base = (r.features & FEATURE_SCALE) ? scaleTransform(in, r.scaleLayout) : in;
  if (base == NO_NOTE) return 0;
  if (!(r.features & FEATURE_AUTO_CHORD) || (r.flags2 & 0x01)) { // Mono Retrig plays single notes
    out[0] = base;
    return 1;
  }
  uint8_t n = 0;
  if (r.features & FEATURE_SCALE) {
    // Scale positions above the played note's own position, so the chord stays in key.
    const int16_t si = scaleIndexAtOrAbove(base);
    for (uint8_t k = 0; k < currentScale().size; ++k) {
      if (!(r.chordMask & (1u << k))) continue;
      const int16_t note = scaleIndexToNote(si + k);
      if (note >= 0 && note <= 127) out[n++] = (uint8_t)note;
    }
  } else {
    for (uint8_t k = 0; k < 12; ++k) {
      if (!(r.chordMask & (1u << k))) continue;
      if (base + k <= 127) out[n++] = base + k;
    }
  }
  return n;
}

// ============================================================================================
// Echo.
// ============================================================================================
fw::MusicalDivision echoCurrentDivision() {
  if (echoLatched >= 0 && echoSettings.squares[echoLatched].divisionPlus1) {
    return arpDivisionFrom(echoSettings.squares[echoLatched].divisionPlus1);
  }
  if (echoSettings.divisionPlus1 == 0) return fw::MusicalDivision::Eighth;
  return arpDivisionFrom(echoSettings.divisionPlus1);
}

// Each note the Echo route sends, after its channels are picked.
bool stutterBefore() { return stutterSettings.beforeRoute != 0 && stutterSettings.global == 0; }
bool stutterGlobal() { return stutterSettings.global != 0; }
bool echoBefore() { return echoSettings.beforeRoute != 0 && echoSettings.global == 0; }
bool echoGlobal() { return echoSettings.global != 0; }
int8_t echoHeld = -1;           // momentary Echo: the square held now, -1 none (ARP_SQUARES the default)
bool echoEmitting = false;      // a Global Echo repeat is going out, not echoed again
uint16_t echoPortsFor[16][128]; // Global Echo: the ports each note last went to, where its echoes go

bool echoSilent() { return echoSettings.momentary ? echoHeld < 0 : echoOff; }

// One note into the echo engine: a Note Off ends its echo, a Note On starts one unless Echo is off.
void echoEngineTap(uint8_t channel, bool on, uint8_t note, uint8_t velocity) {
  const uint64_t now = time_us_64();
  if (!on || velocity == 0) {
    echoEngine.noteOff(now, 0, 0x80 | channel, note);
    return;
  }
  if (echoSilent()) return; // echoes already sounding still fade out
  const uint8_t repeats = echoSettings.repeats >= 1 && echoSettings.repeats <= 32 ? echoSettings.repeats : 4;
  fw::EchoConfig config;
  config.delayUs = (uint32_t)fw::divisionDurationUs(echoCurrentDivision(), clockEngine.bpm());
  config.wetPercent = echoSettings.level >= 1 && echoSettings.level <= 100 ? echoSettings.level : 70;
  // Bounce (1.64): each gap is a harmonic fraction of the last, heard from the first repeat.
  // Bounce 8 halves it every time, a ball settling fast, then 2/3, 3/4 ... Bounce 1 is 8/9. Slow is
  // the same fractions upside down, so the gaps grow: Slow 8 doubles them.
  const int8_t b = echoSettings.bounce;
  float ratio = 1.0f;
  if (b >= -8 && b <= 8 && b != 0) {
    const float n = 9 - (b > 0 ? b : -b); // 1 for 8, 8 for 1
    ratio = b > 0 ? n / (n + 1.0f) : (n + 1.0f) / n;
    config.spacingFactorQ16 = (uint32_t)(ratio * 65536.0f + 0.5f);
  }
  // 1.65: exactly Repeats repeats, fading evenly by repeat, and a Slow gap never grows past 4 times
  // the division, so nothing lands long after the echo seemed done.
  config.repeats = repeats;
  config.maxSpacingUs = config.delayUs * 4;
  config.lengthUs = 0xFFFFFFFFu; // the repeat count ends it
  if (echoSettings.naturalFade) {
    // Louder repeats lose the same share each time: with Bounce, the square root of the gap's share,
    // so the repeats stay audible as they speed up; without it, down to an eighth by the last.
    const float decay = b ? sqrtf(ratio < 1.0f ? ratio : 1.0f / ratio) : powf(0.125f, 1.0f / repeats);
    config.velocityDecayQ16 = (uint32_t)(decay * 65536.0f + 0.5f);
  }
  echoEngine.noteOn(now, 0, 0x90 | channel, note, velocity, config);
}

// Global Echo hears every note going out, routed or not, except its own repeats.
void globalEchoTap(uint16_t mask, uint8_t channel, bool on, uint8_t note, uint8_t velocity) {
  if (!echoGlobal() || echoRouteIdx >= routeCount || echoEmitting || !mask) return;
  if (on) echoPortsFor[channel & 0x0F][note & 0x7F] = mask;
  echoEngineTap(channel, on, note, velocity);
}

void echoTap(const RouteData &r, bool incoming, uint8_t channel, bool on, uint8_t note, uint8_t velocity) {
  if (!(r.features & FEATURE_ECHO) || echoRouteIdx >= routeCount || &routes[echoRouteIdx] != &r) return;
  if (echoGlobal()) return; // Global Echo hears everything at the outputs instead
  if (incoming != echoBefore() || echoReplaying) return; // an echo played back in isn't echoed again
  echoEngineTap(channel, on, note, velocity);
}

void emitEcho(void *, uint8_t, const fw::EchoEvent &e) {
  if (echoRouteIdx >= routeCount) return;
  if (echoGlobal()) {
    PendingMsg g;
    g.used = true;
    g.channel = e.status & 0x0F;
    g.kind = MK_NOTE;
    g.statusHi = e.status & 0xF0;
    g.number = e.data1;
    g.data1 = e.data1;
    g.data2 = e.data2;
    g.len = 3;
    const uint16_t ports = echoPortsFor[g.channel][g.data1 & 0x7F];
    echoEmitting = true;
    upsertPendingMask(ports ? ports : routeOutputsNow(routes[echoRouteIdx]), g);
    echoEmitting = false;
    return;
  }
  if (echoBefore()) { // back in through the route, so the arp, Bypass and Bass all play the echoes
    echoReplaying = true;
    routeNoteIn(echoRouteIdx, (e.status & 0xF0) == 0x90 && e.data2, e.data1, e.data2);
    echoReplaying = false;
    return;
  }
  PendingMsg msg;
  msg.used = true;
  msg.channel = e.status & 0x0F;
  msg.kind = MK_NOTE;
  msg.statusHi = e.status & 0xF0;
  msg.number = e.data1;
  msg.data1 = e.data1;
  msg.data2 = e.data2;
  msg.len = 3;
  const RouteData &r = routes[echoRouteIdx];
  upsertPendingMask(routeOutputsNow(r), msg);
}

void serviceEcho() {
  if (echoRouteIdx == 0xFFFF) return;
  echoEngine.tick(time_us_64(), emitEcho, nullptr);
  flushPending();
}

void echoStop() {
  echoEngine.stopTarget(0, emitEcho, nullptr);
  flushPending();
}

// After routes change: the echo lets go through the route as it was, then finds its route again.
void echoRouteChanged() {
  echoStop();
  echoLatched = -1;
  echoHeld = -1;
  echoRouteIdx = 0xFFFF;
  echoOff = false;
  for (uint16_t i = 0; i < routeCount; ++i) {
    if (routes[i].features & FEATURE_ECHO) { echoRouteIdx = i; break; }
  }
}

// The division square of a table a note (type 1) or CC (type 2) triggers: 0-6, ARP_SQUARES for the
// default square, -1 none.
int8_t squareFor(const DivisionSquare *squares, uint8_t defType, uint8_t defChannel, uint8_t defNumber,
                 uint8_t type, uint8_t channel, uint8_t number) {
  if (defType == type && defNumber == number && (defChannel > 15 || defChannel == channel)) return ARP_SQUARES;
  for (uint8_t k = 0; k < ARP_SQUARES; ++k) {
    const DivisionSquare &sq = squares[k];
    if (!sq.divisionPlus1 || sq.triggerType != type || sq.triggerNumber != number) continue;
    if (sq.triggerChannel <= 15 && sq.triggerChannel != channel) continue;
    return (int8_t)k;
  }
  return -1;
}

int8_t echoSquareFor(uint16_t routeIndex, uint8_t inputDevice, uint8_t type, uint8_t channel, uint8_t number) {
  if (routeIndex != echoRouteIdx) return -1;
  const EchoSettings &e = echoSettings;
  const int8_t k = squareFor(e.squares, e.defaultTriggerType, e.defaultTriggerChannel, e.defaultTriggerNumber, type, channel, number);
  if (k < 0 || !routeAcceptsSource(routes[routeIndex], inputDevice, channel)) return -1;
  return k;
}

// A press: the default square turns Echo off and on, the others latch their division.
// A square pressed or let go. Latching: a press toggles (the default square Echo off and on, the
// others latch their division). Momentary: Echo sounds only while a square is held, at its division.
void echoPress(int8_t square, bool down) {
  if (!echoSettings.momentary) { if (down) echoLatch(square); return; }
  if (down) {
    echoHeld = square;
    echoLatched = square == ARP_SQUARES ? -1 : square;
  } else if (echoHeld == square) {
    echoHeld = -1;
  }
}

void echoLatch(int8_t square) {
  if (square == ARP_SQUARES) { echoOff = !echoOff; return; }
  echoLatched = echoLatched == square ? -1 : square;
}

// ============================================================================================
// Stutter.
// ============================================================================================
bool stutterActive() { return stutterPlaying != 0xFF; }

fw::MusicalDivision stutterDivision(uint8_t square) {
  if (square < ARP_SQUARES && stutterSettings.squares[square].divisionPlus1) {
    return arpDivisionFrom(stutterSettings.squares[square].divisionPlus1);
  }
  if (stutterSettings.divisionPlus1 == 0) return fw::MusicalDivision::Eighth;
  return arpDivisionFrom(stutterSettings.divisionPlus1);
}

// The mapper's Stutter Length action (1.48): 0=1/8 bar, 1=1/4, 2=1/2, 3=1 bar, 4=2 bars, 5=4 bars, 6=1/16, 7=1/32 (2.32), measured
// against the actual time signature rather than a fixed musical division.
uint32_t stutterPresetLengthUs(uint8_t preset) {
  const uint32_t barUs = (uint32_t)fw::barDurationUs(clockEngine.bpm(), globalSettings.beatsPerBar ? globalSettings.beatsPerBar : 4,
                                                     globalSettings.beatUnit ? globalSettings.beatUnit : 4);
  switch (preset) {
    case 0: return barUs / 8;
    case 1: return barUs / 4;
    case 2: return barUs / 2;
    case 4: return barUs * 2;
    case 5: return barUs * 4;
    case 6: return barUs / 16;
    case 7: return barUs / 32;
    default: return barUs; // 1 bar
  }
}

uint32_t stutterLengthUsFor(uint8_t square) {
  if (square >= ARP_SQUARES + 1) return stutterPresetLengthUs(square - (ARP_SQUARES + 1));
  const uint8_t d = (square < ARP_SQUARES && stutterSettings.squares[square].divisionPlus1)
    ? stutterSettings.squares[square].divisionPlus1 : stutterSettings.divisionPlus1;
  if (d == STUTTER_DIV_2_BARS) return stutterPresetLengthUs(4);
  if (d == STUTTER_DIV_4_BARS) return stutterPresetLengthUs(5);
  return (uint32_t)fw::divisionDurationUs(stutterDivision(square), clockEngine.bpm());
}

void stutterEmitMsg(const fw::EchoEvent &e) {
  if (stutterRouteIdx >= routeCount) return;
  PendingMsg msg;
  msg.used = true;
  msg.channel = e.status & 0x0F;
  msg.kind = MK_NOTE;
  msg.statusHi = e.status & 0xF0;
  msg.number = e.data1;
  msg.data1 = e.data1;
  msg.data2 = e.data2;
  msg.len = 3;
  const RouteData &r = routes[stutterRouteIdx];
  if (stutterGlobal()) {
    const uint16_t ports = stutterPortsFor[msg.channel][msg.data1 & 0x7F];
    stutterEmitting = true;
    upsertPendingMask(ports ? ports : routeOutputsNow(r), msg);
    stutterEmitting = false;
    return;
  }
  upsertPendingMask(routeOutputsNow(r), msg);
  echoTap(r, false, msg.channel, msg.statusHi == 0x90 && msg.data2, msg.data1, msg.data2); // the loop feeds Echo
}

// Global Stutter hears every note going out, routed or not. Never mutes it: the loop plays alongside.
bool globalStutterTap(uint16_t mask, uint8_t channel, bool on, uint8_t note, uint8_t velocity) {
  if (!stutterGlobal() || stutterRouteIdx >= routeCount || stutterEmitting || !mask) return false;
  if (on) stutterPortsFor[channel & 0x0F][note & 0x7F] = mask;
  stutterRemember(channel, on, note, velocity);
  return false; // never muted: the loop plays alongside
}

void stutterOut(const fw::EchoEvent &e) {
  if (stutterRouteIdx >= routeCount) return;
  if (!stutterBefore()) { stutterEmitMsg(e); return; }
  stutterReplaying = true;
  routeNoteIn(stutterRouteIdx, (e.status & 0xF0) == 0x90 && e.data2, e.data1, e.data2);
  stutterReplaying = false;
}

void emitStutter(void *, uint8_t, const fw::EchoEvent &e) {
  if ((e.status & 0xF0) == 0x90 || (e.status & 0xF0) == 0x80) stutterOut(e);
}

void stutterCarryPlay(bool on) {
  for (uint8_t k = 0; k < stutterCarryCount; ++k) {
    const StutterCarry &c = stutterCarry[k];
    stutterOut(fw::EchoEvent{0, (uint8_t)((on ? 0x90 : 0x80) | c.channel), c.note, on ? c.velocity : (uint8_t)0});
  }
}

void stutterStop() {
  if (stutterActive()) stutterRepeater.deactivate(emitStutter, nullptr);
  stutterCarryPlay(false);
  stutterCarryCount = 0;
  stutterPlaying = 0xFF;
  flushPending();
}

// A note heard by Stutter, on whichever side of the route it's set to: remembered for looping, and
// tracked while sounding so it can be released when the loop takes over, or carried into it.
void stutterRemember(uint8_t channel, bool on, uint8_t note, uint8_t velocity) {
  const uint64_t now = time_us_64();
  if (!stutterHistoryStartUs) stutterHistoryStartUs = now;
  stutterHistory.push(now, 0, fw::EchoEvent{0, (uint8_t)((on ? 0x90 : 0x80) | channel), note, on ? velocity : (uint8_t)0});
  uint8_t &bits = stutterLiveOn[channel & 0x0F][note >> 3];
  if (on) { bits |= 1 << (note & 7); stutterLiveVel[channel & 0x0F][note & 0x7F] = velocity; }
  else bits &= ~(1 << (note & 7));
}

// Loops the square on top of the held ones, or stops when none is held.
void stutterUpdate(uint64_t now) {
  const uint8_t want = stutterHeldCount ? stutterHeld[stutterHeldCount - 1] : 0xFF;
  if (want == stutterPlaying) return;
  stutterStop();
  if (want == 0xFF || stutterRouteIdx >= routeCount) return;
  const uint32_t lengthUs = stutterLengthUsFor(want);
  // Not that much heard yet: wait while it's held (or latched) and start once there is. Let go
  // first and nothing happens.
  if (!stutterHistoryStartUs || now - stutterHistoryStartUs < lengthUs) return;
  if (!stutterRepeater.activate(stutterHistory, now, lengthUs, 0)) return; // nothing played yet, retried while held
  // Notes sounding now with nothing at all inside the slice started before it: carried.
  static uint8_t touched[16][16]; // static since 1.120, 256 bytes off the stack. stutterUpdate does not call itself.
  memset(touched, 0, sizeof(touched));
  fw::HistorySnapshot snap = stutterHistory.snapshot(now, lengthUs, 0);
  fw::EchoEvent ev;
  while (stutterHistory.readNext(snap, ev)) touched[ev.status & 0x0F][ev.data1 >> 3] |= 1 << (ev.data1 & 7);
  stutterCarryCount = 0;
  // Nothing live is cut or muted: the loop plays alongside, like playing over the looper. A note
  // already sounding is carried, retriggered at the top of every repeat.
  for (uint8_t ch = 0; ch < 16; ++ch) {
    for (uint8_t n = 0; n < 128; ++n) {
      if (!(stutterLiveOn[ch][n >> 3] & (1 << (n & 7)))) continue;
      if (!(touched[ch][n >> 3] & (1 << (n & 7))) && stutterCarryCount < STUTTER_CARRY_MAX) {
        stutterCarry[stutterCarryCount++] = StutterCarry{ch, n, stutterLiveVel[ch][n]};
      }
    }
  }
  stutterCarryPlay(false);
  stutterCarryPlay(true);
  stutterCycleSeen = stutterRepeater.completedCycles();
  stutterPlaying = want;
  if (stutterSettings.maxBars == 0 || stutterSettings.maxBars > 16) {
    stutterStopUs = UINT64_MAX; // no runout: it plays until let go
  } else if (stutterHeldCount == 1) { // the runout counts from the first press
    const uint8_t bars = stutterSettings.maxBars;
    stutterStopUs = now + fw::barDurationUs(clockEngine.bpm(), globalSettings.beatsPerBar ? globalSettings.beatsPerBar : 4,
                                           globalSettings.beatUnit ? globalSettings.beatUnit : 4) * bars;
  }
  flushPending();
}

void stutterPress(int8_t square, bool down) {
  if (stutterSettings.latching) { // a press latches that square, the same one again lets go
    if (!down) return;
    const bool same = stutterHeldCount && stutterHeld[stutterHeldCount - 1] == (uint8_t)square;
    stutterHeldCount = 0;
    if (!same) stutterHeld[stutterHeldCount++] = square;
    stutterUpdate(time_us_64());
    return;
  }
  uint8_t n = 0;
  for (uint8_t k = 0; k < stutterHeldCount; ++k) if (stutterHeld[k] != square) stutterHeld[n++] = stutterHeld[k];
  stutterHeldCount = n;
  if (down && stutterHeldCount < sizeof(stutterHeld)) stutterHeld[stutterHeldCount++] = square;
  stutterUpdate(time_us_64());
}

int8_t stutterSquareFor(uint16_t routeIndex, uint8_t inputDevice, uint8_t type, uint8_t channel, uint8_t number) {
  if (routeIndex != stutterRouteIdx) return -1;
  const StutterSettings &st = stutterSettings;
  const int8_t k = squareFor(st.squares, st.defaultTriggerType, st.defaultTriggerChannel, st.defaultTriggerNumber, type, channel, number);
  if (k < 0 || !routeAcceptsSource(routes[routeIndex], inputDevice, channel)) return -1;
  return k;
}

void serviceStutter() {
  if (stutterRouteIdx == 0xFFFF) return;
  const uint64_t now = time_us_64();
  if (stutterHeldCount && !stutterActive()) stutterUpdate(now); // waiting for something to loop
  if (!stutterActive()) return;
  if (now >= stutterStopUs) { // runout: lets go until a trigger is pressed again
    stutterHeldCount = 0;
    stutterStop();
    return;
  }
  stutterRepeater.tick(now, stutterHistory, emitStutter, nullptr);
  if (stutterRepeater.completedCycles() != stutterCycleSeen) { // a new repeat: carried notes again
    stutterCycleSeen = stutterRepeater.completedCycles();
    stutterCarryPlay(false);
    stutterCarryPlay(true);
  }
  flushPending();
}

void stutterRouteChanged() {
  stutterStop();
  stutterHeldCount = 0;
  memset(stutterCcHeld, 0, sizeof(stutterCcHeld));
  memset(stutterLiveOn, 0, sizeof(stutterLiveOn));
  stutterCarryCount = 0;
  stutterHistory.reset();
  stutterHistoryStartUs = 0;
  stutterRouteIdx = 0xFFFF;
  for (uint16_t i = 0; i < routeCount; ++i) {
    if (routes[i].features & FEATURE_STUTTER) { stutterRouteIdx = i; break; }
  }
}

// Launchpad reverse lights: a note headed to a Launchpad's port lights every pad that plays it on that
// port's Launchpad route, through the grid, Scale and Auto Chord and transpose.
// A Launchpad light's color for the channel its note is on. Velocity = 16 x green + red + 12, from
// Novation's programmer's reference. Yellow-green, red-orange, green, yellow, red, round again
// (1.48): channel 10 lands on red on its own, (10-1) % 5 == 4, no special case needed.
uint8_t launchpadChannelColor(uint8_t channel) {
  static const uint8_t COLORS[5] = {61, 31, 60, 62, 15}; // yellow-green, red-orange, green, yellow, red
  return COLORS[(channel) % 5];
}

void launchpadReverseLight(const RouteData &r, bool on, uint8_t outNote, uint16_t ports, uint8_t channel) {
  const int16_t transpose = routeTranspose(r);
  const bool quadOn = quadEnabled(r);
  const uint8_t quadBase = quadBaseNote(r);
  const uint8_t quadCh = quadChannel(r);
  for (uint8_t row = 0; row < 8; ++row) {
    for (uint8_t col = 0; col < 8; ++col) {
      const uint8_t xy = row * 16 + col;
      const uint8_t grid = launchpadGridNote(xy);
      // A pad broken off to its own channel lights from whatever plays there now, on that channel,
      // in that channel's color, instead of this route's own transpose/Scale/Chord mapping.
      if (quadOn && grid >= quadBase && grid < quadBase + 16 && channel == quadCh) {
        if ((int16_t)r.launchpadQuadStart + (grid - quadBase) == outNote) {
          sendToOutputs(ports, on ? 0x90 : 0x80, 0, xy, on ? launchpadChannelColor(channel) : 0, 3);
        }
        continue;
      }
      uint8_t outs[CHORD_MAX];
      uint8_t n = 1;
      outs[0] = grid;
      if (r.features & (FEATURE_SCALE | FEATURE_AUTO_CHORD)) n = notesForInput(r, grid, outs);
      for (uint8_t k = 0; k < n; ++k) {
        if ((int16_t)outs[k] + transpose != outNote) continue;
        sendToOutputs(ports, on ? 0x90 : 0x80, 0, xy, on ? launchpadChannelColor(channel) : 0, 3);
        break;
      }
    }
  }
}

// Every note a route sends goes out here. The Stutter route remembers it for looping.
void routeNoteOut(const RouteData &r, const PendingMsg &msg) {
  const bool on = msg.statusHi == 0x90 && msg.data2;
  if (!stutterBefore() && !stutterGlobal() && stutterRouteIdx < routeCount && &routes[stutterRouteIdx] == &r) {
    stutterRemember(msg.channel, on, msg.data1, msg.data2);
  }
  upsertPendingMask(routeOutputsNow(r), msg);
  echoTap(r, false, msg.channel, on, msg.data1, msg.data2);
}

// Stutter and Echo set to Before Route hear a route's notes here, on the way in. Returns true when
// the live note shouldn't reach the route; nothing uses that now, live input always gets through.
bool beforeRouteTap(uint16_t i, bool on, uint8_t note, uint8_t velocity) {
  echoTap(routes[i], true, 0, on, note, velocity);
  if (i != stutterRouteIdx || !stutterBefore() || stutterReplaying) return false;
  stutterRemember(0, on, note, velocity);
  return false; // live input still reaches the route, so it's arped along with the loop
}

// ============================================================================================
// Looper. One loop on the button's Looper mode, from ARPnMIDI's looper engine. A tag on each event
// says where it plays back to: the port mask it went out on, or (recording inputs) the input device
// in the high byte and its hub port in the low byte, replayed as if it came in again.
// ============================================================================================
constexpr uint32_t LOOP_DOUBLE_TAP_MS = 1000; // ARPnMIDI's window
constexpr uint32_t LOOP_HOLD_MS = 500;
fw::Looper looper;
fw::LoopLockDriver loopLockDriver;
// 1.77: while a loop is recording, armed or playing the arps keep one beat grid. A new phrase doesn't
// plant a new one, which is what put a loop and an arp out of step after any gap between notes (ARPnMIDI's
// loopLocksArpClock). The grid is planted by the first arp to start in a take, and again at the top of
// a loop that starts playing.
bool loopGridPlanted = false;
uint32_t looperLastTapMs = 0;
uint8_t looperStateBeforeTap = 0;
bool looperSafeClearArmed = false;
uint32_t looperButtonDownMs = 0;
bool looperHoldDone = false;
bool looperMapHeld = false; // a mapped Looper Button action held down, holds like the button
// A note the loop is sounding, and how many holds of it are going (1.89). Each hold is one Note On with its Note Off,
// whichever layer or pass it came from, so overlapping holds keep it sounding until the last lets go, the way
// ARPnMIDI counts a note held by more than one source: the Note On goes out when the count goes from 0 to 1, the
// Note Off when it goes back to 0.
// carry: holds that ended at the loop's last moment and go on across the top, left sounding through it (1.90).
struct LoopSounding { uint16_t tag; uint8_t channel; uint8_t note; uint8_t count; uint8_t carry; };
LoopSounding loopSounding[96];
uint8_t loopSoundingCount = 0;
// Where the loop's playback left pitch bend off center or channel pressure above 0: it goes back when the loop lets go of its notes (2.34).
struct LoopBent { uint16_t tag; uint8_t channel; uint8_t statusHi; };
LoopBent loopBent[32];
uint8_t loopBentCount = 0;

enum : uint8_t { LS_CLEARED = 0, LS_ARMED, LS_RECORDING, LS_PLAYING, LS_STOPPED };

// The looper is reachable via the mapper regardless of what the front button does now (1.48), so
// it's no longer gated by Button Action; serviceLooperLeds() still only runs for the front button's
// own LED when Button Action is actually Looper.
bool looperMode() { return true; }

bool routeLooperOff(const RouteData &r) { return (r.flags3 & 0x01) != 0; }
// Which side the looper hears: an overdub keeps to the side its loop was recorded on, so flipping
// Record After Routes with a loop in memory doesn't silently drop the overdub. The switch picks the
// side for a fresh take.
// Arming while a loop plays turns into an overdub on the first note (Looper::beginArmedRecording).
bool looperAddsToLoop() {
  const fw::LoopTrackState &t = looper.track(0);
  return looper.overdubbing() || (looper.recordingArmed() && looper.playing() && t.lengthUs > 0 && t.count > 0 && !t.hidden);
}
bool looperCaptureInputs() { return looperAddsToLoop() ? loopTagsAreInputs : (bool)looperSettings.recordInputs; }
bool looperRecordsOutputs() { return looperMode() && !looperCaptureInputs(); }
bool looperRecordsInputs() { return looperMode() && looperCaptureInputs(); }
void loopHeldUpdate(uint16_t tag, bool on, uint8_t channel, uint8_t note, uint8_t velocity);

uint8_t looperState() {
  if (looper.recording() && !looper.overdubbing()) return LS_RECORDING;
  if (looper.recordingArmed()) return LS_ARMED;
  if (looper.playing()) return LS_PLAYING; // overdubbing included
  const fw::LoopTrackState &t = looper.track(0);
  return (t.count && !t.hidden && t.lengthUs) ? LS_STOPPED : LS_CLEARED;
}

// The notes sounding right now on the side being recorded, so a take that starts while they're held
// begins with them: a bass note held from before, a chord already down.
struct LoopHeld { uint16_t tag; uint8_t channel, note, velocity; };
LoopHeld loopHeld[64];
uint8_t loopHeldCount = 0;
// The notes this take or overdub pass recorded the start of. A pass only records a note's end if it
// recorded its start, so letting go of a note held from before (into an overdub) leaves the loop alone.
LoopHeld loopPass[64];
uint8_t loopPassCount = 0;
uint32_t loopPassGeneration = 0;

// Whether this pass already holds the note, a Note On for it again is the device repeating itself (1.89).
bool loopPassHas(uint16_t tag, uint8_t channel, uint8_t note) {
  for (uint8_t k = 0; k < loopPassCount; ++k) if (loopPass[k].tag == tag && loopPass[k].channel == channel && loopPass[k].note == note) return true;
  return false;
}

bool loopPassTake(uint16_t tag, bool on, uint8_t channel, uint8_t note) {
  uint8_t k = 0;
  while (k < loopPassCount && !(loopPass[k].tag == tag && loopPass[k].channel == channel && loopPass[k].note == note)) ++k;
  if (on) {
    if (k == loopPassCount && loopPassCount < 64) loopPass[loopPassCount++] = LoopHeld{tag, channel, note, 0};
    return true;
  }
  if (k == loopPassCount) return false; // its start isn't in this pass
  loopPass[k] = loopPass[--loopPassCount];
  return true;
}

void loopHeldUpdate(uint16_t tag, bool on, uint8_t channel, uint8_t note, uint8_t velocity) {
  uint8_t k = 0;
  while (k < loopHeldCount && !(loopHeld[k].tag == tag && loopHeld[k].channel == channel && loopHeld[k].note == note)) ++k;
  if (on) {
    if (k < loopHeldCount) loopHeld[k].velocity = velocity;
    else if (loopHeldCount < 64) loopHeld[loopHeldCount++] = LoopHeld{tag, channel, note, velocity};
  } else if (k < loopHeldCount) {
    loopHeld[k] = loopHeld[--loopHeldCount];
  }
}

// A CC only goes into a take already recording (a Note On starts a take, a CC never does).
// A note let go of anywhere is no longer held, whichever input it came from.
void loopHeldForget(uint8_t channel, uint8_t note) {
  for (uint8_t k = 0; k < loopHeldCount;) {
    if (loopHeld[k].channel == channel && loopHeld[k].note == note) loopHeld[k] = loopHeld[--loopHeldCount];
    else ++k;
  }
}

// Moving controls kept with a take: CCs, pitch bend, channel pressure and poly aftertouch (Record CCs, Bend and Pressure, on by
// default, 2.28), and the pressure an arp set to Aftertouch velocity plays its hits from (1.87). Thinned the way ARPnMIDI thins the
// CC values it records (LoopCcPruneState): a value is stored when the direction turns, on a fast move, or at a smoothed point every
// 25 ms, and the exact last one once it settles. A sweep keeps its shape, and the in-between steps you wouldn't hear are not stored.
// The steps are in each kind's own units, pitch bend has 16,384. As the loop memory fills, the points spread further apart, so a long
// take keeps going with fewer of them (the time between points grows, the step size doesn't), and the last LOOP_NOTE_RESERVE
// places are kept for notes.
// What goes is what you wouldn't hear: a value that moved less than the step below, values closer together than the time below,
// and jitter. Anything that moves further than the step goes in as it is, so a fast pitch or filter move never plays back in
// coarse steps. CC: 2 steps. Pressure: 3 steps, aftertouch is noisy, and 1.88's turn rule. Pitch bend: 8 steps, under 5 cents even
// with 48 semitones of bend range, and the exact value goes in 30 ms after it stops, so a held pitch is right.
constexpr LoopAnalogRule LOOP_RULE_CC = {0, 1, 2, 0, 25, 8, 80};
constexpr LoopAnalogRule LOOP_RULE_PRESSURE = {3, 1, 3, 20, 25, 8, 80};
constexpr LoopAnalogRule LOOP_RULE_BEND = {8, 4, 8, 4, 25, 4, 30};
constexpr uint16_t LOOP_NOTE_RESERVE = 512;
constexpr uint8_t LOOP_ANALOG_SLOTS = 64; // MPE on 16 channels is 48: bend, pressure and CC74 on each

LoopAnalogPrune loopAnalogPrune[LOOP_ANALOG_SLOTS];
uint32_t loopAnalogGeneration = 0xFFFFFFFF;
uint32_t perfLoopAnalogDropped = 0; // values not stored: the loop memory near full, or more moving controls than slots

const LoopAnalogRule &loopAnalogRule(uint8_t status) {
  const uint8_t type = status & 0xF0;
  return type == 0xE0 ? LOOP_RULE_BEND : type == 0xB0 ? LOOP_RULE_CC : LOOP_RULE_PRESSURE;
}

bool loopAnalogStore(const LoopAnalogPrune &s, uint16_t value) {
  if (looper.freeEvents() <= LOOP_NOTE_RESERVE) { ++perfLoopAnalogDropped; return false; }
  fw::LoopMidiEvent e;
  e.status = s.status;
  e.tag = s.tag;
  switch (s.status & 0xF0) {
    case 0xE0: e.data1 = value & 0x7F; e.data2 = (value >> 7) & 0x7F; break;
    case 0xD0: e.data1 = (uint8_t)value; e.data2 = 0; break;
    default: e.data1 = s.key; e.data2 = (uint8_t)value; break; // CC and poly aftertouch
  }
  return looper.capture(time_us_64(), e);
}

void looperCaptureAnalog(uint16_t tag, uint8_t status, uint8_t key, uint16_t value) {
  if (!looper.recording()) return;
  if (looper.track(0).generation != loopAnalogGeneration) { // a new take or overdub pass starts clean
    loopAnalogGeneration = looper.track(0).generation;
    for (LoopAnalogPrune &c : loopAnalogPrune) c = LoopAnalogPrune{};
  }
  LoopAnalogPrune *state = nullptr;
  for (LoopAnalogPrune &c : loopAnalogPrune) {
    if (c.used && c.status == status && c.key == key && c.tag == tag) { state = &c; break; }
    if (!state && !c.used) state = &c;
  }
  if (!state) { ++perfLoopAnalogDropped; return; }
  const uint32_t now = millis();
  if (!state->used) {
    *state = LoopAnalogPrune{};
    state->used = true;
    state->status = status;
    state->key = key;
    state->tag = tag;
    state->lastStored = state->lastSeen = state->filtered = value;
    state->lastStoredMs = state->lastSeenMs = now;
    loopAnalogStore(*state, value);
    return;
  }
  const LoopAnalogRule &rule = loopAnalogRule(status);
  const uint16_t room = looper.freeEvents();
  const uint8_t spread = room < 1536 ? 4 : room < 3072 ? 2 : 1; // the memory three quarters, or half, full
  const int delta = (int)value - state->lastSeen;
  const int8_t direction = delta > 0 ? 1 : (delta < 0 ? -1 : 0);
  const uint32_t sinceStored = now - state->lastStoredMs;
  const bool directionChanged = direction != 0 && state->direction != 0 && direction != state->direction &&
                                abs((int)value - state->lastStored) >= rule.jitter && sinceStored >= rule.turnMs;
  state->filtered = (uint16_t)(((uint32_t)state->filtered * 2U + value + 1U) / 3U);
  state->lastSeen = value;
  state->lastSeenMs = now;
  state->pending = value != state->lastStored;
  const uint16_t distance = (uint16_t)abs((int)state->filtered - state->lastStored);
  const bool timedSmoothPoint = distance >= rule.smooth && sinceStored >= (uint32_t)rule.smoothMs * spread;
  const bool farMove = (uint16_t)abs((int)value - state->lastStored) >= rule.far && sinceStored >= (uint32_t)rule.farMs * spread;
  const bool released = (status & 0xF0) != 0xB0 && (status & 0xF0) != 0xE0 && value == 0; // a pressure let go of goes in at once
  if (directionChanged || timedSmoothPoint || farMove || released) {
    // Pitch bend keeps the value as played, the smoothing would put a slide a few cents behind.
    const uint16_t storedValue = (directionChanged || farMove || released || (status & 0xF0) == 0xE0) ? value : state->filtered;
    if (loopAnalogStore(*state, storedValue)) {
      state->lastStored = storedValue;
      state->lastStoredMs = now;
      state->pending = value != storedValue;
    }
  }
  if (direction != 0) state->direction = direction;
}

void loopAnalogSettle(LoopAnalogPrune &s, uint32_t now) {
  if (loopAnalogStore(s, s.lastSeen)) {
    s.lastStored = s.lastSeen;
    s.lastStoredMs = now;
    s.pending = false;
  }
}

// A value that settled without being stored is stored once it's been still for its settle time, or now.
void looperFlushAnalog(bool forceAll) {
  const uint32_t now = millis();
  for (LoopAnalogPrune &s : loopAnalogPrune) {
    if (!s.used || !s.pending) continue;
    if (!forceAll && now - s.lastSeenMs < loopAnalogRule(s.status).settleMs) continue;
    loopAnalogSettle(s, now);
  }
}

// Before a note goes in, its channel's moving controls go in at their latest value, so the note starts and ends at the pitch and
// pressure it had. MPE moves a channel's bend right before each new note on it.
void looperFlushAnalogChannel(uint16_t tag, uint8_t channel) {
  if (!looper.recording() || looper.track(0).generation != loopAnalogGeneration) return;
  const uint32_t now = millis();
  for (LoopAnalogPrune &s : loopAnalogPrune) {
    if (s.used && s.pending && s.tag == tag && (s.status & 0x0F) == channel) loopAnalogSettle(s, now);
  }
}

void looperCapturePressure(uint16_t tag, uint8_t status, uint8_t key, uint8_t value) {
  looperCaptureAnalog(tag, status, (status & 0xF0) == 0xA0 ? key : 0, value);
}

void looperCaptureCc(uint16_t tag, uint8_t channel, uint8_t number, uint8_t value) {
  if (looperSettings.recordCcsOff) return;
  looperCaptureAnalog(tag, 0xB0 | (channel & 0x0F), number, value);
}

// Pitch bend, channel pressure or poly aftertouch (2.28).
void looperCaptureBendPressure(uint16_t tag, uint8_t statusHi, uint8_t channel, uint8_t data1, uint8_t data2) {
  if (looperSettings.recordCcsOff) return;
  const uint8_t status = statusHi | (channel & 0x0F);
  if (statusHi == 0xE0) looperCaptureAnalog(tag, status, 0, (uint16_t)((data2 & 0x7F) << 7) | (data1 & 0x7F));
  else if (statusHi == 0xD0) looperCaptureAnalog(tag, status, 0, data1 & 0x7F);
  else if (statusHi == 0xA0) looperCaptureAnalog(tag, status, data1 & 0x7F, data2 & 0x7F);
}

void looperCapture(uint16_t tag, uint8_t status, uint8_t note, uint8_t velocity) {
  const bool on = (status & 0xF0) == 0x90 && velocity;
  const uint8_t channel = status & 0x0F;
  static uint8_t heldMode = 0xFF; // the held list belongs to one side, outputs or inputs
  if (heldMode != looperCaptureInputs()) { loopHeldCount = 0; heldMode = looperCaptureInputs(); }
  // A fresh take follows the switch. An overdub keeps to its loop's side (see looperCaptureInputs).
  if (looper.recordingArmed() && !looperAddsToLoop()) loopTagsAreInputs = looperSettings.recordInputs;
  const bool starting = looper.recordingArmed() && on;
  if (looper.recording() && looper.track(0).generation != loopPassGeneration) { // a new overdub pass
    loopPassGeneration = looper.track(0).generation;
    loopPassCount = 0;
  }
  if (!starting && !looper.recording()) { loopHeldUpdate(tag, on, channel, note, velocity); return; }
  if (on && !starting && loopPassHas(tag, channel, note)) { loopHeldUpdate(tag, on, channel, note, velocity); return; } // a repeated Note On
  if (!starting && !loopPassTake(tag, on, channel, note)) { loopHeldUpdate(tag, on, channel, note, velocity); return; }
  looperFlushAnalogChannel(tag, channel);
  fw::LoopMidiEvent e;
  e.status = status;
  e.data1 = note;
  e.data2 = velocity;
  e.tag = tag;
  const uint64_t now = time_us_64();
  looper.capture(now, e);
  if (starting && looper.recording()) { // a fresh take began with this note
    loopPassGeneration = looper.track(0).generation;
    loopPassCount = 0;
    loopPassTake(tag, true, channel, note);
    for (uint8_t k = 0; k < loopHeldCount; ++k) {
      const LoopHeld &h = loopHeld[k];
      if (h.tag == tag && h.channel == channel && h.note == note) continue;
      fw::LoopMidiEvent held;
      held.status = 0x90 | h.channel;
      held.data1 = h.note;
      held.data2 = h.velocity;
      held.tag = h.tag;
      looper.capture(now, held);
      loopPassTake(h.tag, true, h.channel, h.note);
    }
  }
  loopHeldUpdate(tag, on, channel, note, velocity);
}

// Whether the loop is sounding a note right now.
bool loopSoundingHas(uint8_t channel, uint8_t note) {
  for (uint8_t k = 0; k < loopSoundingCount; ++k) if (loopSounding[k].channel == channel && loopSounding[k].note == note) return true;
  return false;
}

// Sends one loop note to where it was recorded from.
void looperSend(uint16_t tag, bool on, uint8_t channel, uint8_t note, uint8_t velocity) {
  looperEmitting = true;
  if (loopTagsAreInputs) {
    const uint8_t device = tag >> 8;
    if (device == DEV_HOST) currentHostPort = tag & 0xFF;
    processIncomingEvent(device, on ? 0x90 : 0x80, channel, note, on ? velocity : 0, 3);
  } else {
    PendingMsg msg;
    msg.used = true;
    msg.channel = channel;
    msg.kind = MK_NOTE;
    msg.statusHi = on ? 0x90 : 0x80;
    msg.number = note;
    msg.data1 = note;
    msg.data2 = on ? velocity : 0;
    msg.len = 3;
    upsertPendingMask(tag, msg);
  }
  looperEmitting = false;
}

void looperSendCc(uint16_t tag, uint8_t channel, uint8_t number, uint8_t value) {
  looperEmitting = true;
  if (loopTagsAreInputs) {
    const uint8_t device = tag >> 8;
    if (device == DEV_HOST) currentHostPort = tag & 0xFF;
    processIncomingEvent(device, 0xB0, channel, number, value, 3);
  } else {
    PendingMsg msg;
    msg.used = true;
    msg.channel = channel;
    msg.kind = MK_CC;
    msg.statusHi = 0xB0;
    msg.number = number;
    msg.data1 = number;
    msg.data2 = value;
    msg.len = 3;
    upsertPendingMask(tag, msg);
  }
  looperEmitting = false;
}

// Pitch bend and pressure, replayed where they were recorded: in through the routes (the arp that takes its velocity from the
// pressure included, 1.87), or out of the ports they went to (2.25).
void looperSendAnalog(uint16_t tag, uint8_t statusHi, uint8_t channel, uint8_t data1, uint8_t data2) {
  if (statusHi == 0xE0 || statusHi == 0xD0) {
    uint8_t k = 0;
    while (k < loopBentCount && !(loopBent[k].tag == tag && loopBent[k].channel == channel && loopBent[k].statusHi == statusHi)) ++k;
    const bool atRest = statusHi == 0xE0 ? (data1 == 0 && data2 == 0x40) : data1 == 0;
    if (atRest && k < loopBentCount) loopBent[k] = loopBent[--loopBentCount];
    else if (!atRest && k == loopBentCount && loopBentCount < 32) loopBent[loopBentCount++] = {tag, channel, statusHi};
  }
  looperEmitting = true;
  const uint8_t len = statusHi == 0xD0 ? 2 : 3;
  if (loopTagsAreInputs) {
    const uint8_t device = tag >> 8;
    if (device == DEV_HOST) currentHostPort = tag & 0xFF;
    processIncomingEvent(device, statusHi, channel, data1, data2, len);
  } else {
    PendingMsg msg;
    msg.used = true;
    msg.channel = channel;
    msg.kind = statusHi == 0xE0 ? MK_PITCH : statusHi == 0xD0 ? MK_CHAN_PRESSURE : MK_POLY_AT;
    msg.statusHi = statusHi;
    msg.number = statusHi == 0xA0 ? data1 : 0;
    msg.data1 = data1;
    msg.data2 = statusHi == 0xD0 ? 0 : data2;
    msg.len = len;
    upsertPendingMask(tag, msg);
  }
  looperEmitting = false;
}

void looperEmit(void *, uint8_t, const fw::LoopMidiEvent &e) {
  const uint8_t type = e.status & 0xF0;
  if (type == 0xB0) { looperSendCc(e.tag, e.status & 0x0F, e.data1, e.data2); return; }
  if (type == 0xA0 || type == 0xD0 || type == 0xE0) { looperSendAnalog(e.tag, type, e.status & 0x0F, e.data1, e.data2); return; }
  if (type != 0x90 && type != 0x80) return;
  const bool on = type == 0x90 && e.data2;
  const uint8_t channel = e.status & 0x0F;
  uint8_t k = 0;
  while (k < loopSoundingCount && !(loopSounding[k].tag == e.tag && loopSounding[k].channel == channel && loopSounding[k].note == e.data1)) ++k;
  if (on) {
    if (k < loopSoundingCount) {
      if (loopSounding[k].carry) { // the other half of a hold carried across the top, still sounding
        --loopSounding[k].carry;
        if (loopSounding[k].count < 255) ++loopSounding[k].count;
        return;
      }
      ++perfLoopRepeatOn; // already sounding: one more hold of it, no second Note On
      if (loopSounding[k].count < 255) ++loopSounding[k].count;
      return;
    }
    if (loopSoundingCount < 96) loopSounding[loopSoundingCount++] = LoopSounding{e.tag, channel, e.data1, 1, 0};
  } else {
    if (k >= loopSoundingCount) { ++perfLoopOrphanOff; return; } // nothing of the loop's is holding it, ARPnMIDI drops it
    const uint32_t lengthUs = looper.track(0).lengthUs;
    if (lengthUs && e.atUs + 1 >= lengthUs && loopSounding[k].count && looper.hasOnAtTop(0, e.tag, channel, e.data1)) {
      // The hold ends at the last moment of the loop and starts again at the top: it carries on, no Note Off and no new Note On.
      --loopSounding[k].count;
      if (loopSounding[k].carry < 255) ++loopSounding[k].carry;
      return;
    }
    if (loopSounding[k].count > 1) { --loopSounding[k].count; return; } // another hold of it goes on
    if (loopSounding[k].count == 1 && loopSounding[k].carry) { loopSounding[k].count = 0; return; } // a carried hold goes on
    if (loopSounding[k].count == 1 && looper.onFollows(0, e.tag, channel, e.data1, e.atUs)) {
      // A hold handed from one layer to the next: the Note On is right behind this Note Off, so the note goes on through.
      loopSounding[k].count = 0;
      if (loopSounding[k].carry < 255) ++loopSounding[k].carry;
      return;
    }
    loopSounding[k] = loopSounding[--loopSoundingCount];
  }
  looperSend(e.tag, on, channel, e.data1, e.data2);
}

void looperRelease(void *, uint8_t) {
  const bool atTop = looper.releasingAtWrap();
  uint8_t kept = 0;
  for (uint8_t k = 0; k < loopSoundingCount; ++k) {
    LoopSounding &s = loopSounding[k];
    // At the top, the holds of a note that are still going keep sounding as far as the loop starts that many again, and
    // the Note Ons at the top pick them up. The engine wraps before an Off at the very last moment gets a turn, so this
    // is where a hold across the top is told from one that ended.
    if (atTop) {
      const uint16_t going = (uint16_t)s.count + s.carry;
      const uint8_t starting = looper.countOnAtTop(0, s.tag, s.channel, s.note);
      const uint8_t keep = (uint8_t)(going < starting ? going : starting);
      if (keep) { s.carry = keep; s.count = 0; loopSounding[kept++] = s; continue; }
    }
    looperSend(s.tag, false, s.channel, s.note, 0);
  }
  loopSoundingCount = kept;
  if (!atTop) { // stopped, undone, redone or cleared: the bend the loop left goes back to center and its pressure to 0, like its notes. Across the top they carry on
    while (loopBentCount) {
      const LoopBent b = loopBent[--loopBentCount];
      if (b.statusHi == 0xE0) looperSendAnalog(b.tag, 0xE0, b.channel, 0x00, 0x40);
      else looperSendAnalog(b.tag, 0xD0, b.channel, 0, 0);
    }
  }
  flushPending();
}

// ============================================================================================
// Note Delete (1.66). While the action is held and the loop plays, every note the user plays is
// kept from the routes (nothing sounds, nothing is recorded) and becomes an eraser: a loop note of
// the same pitch that plays while that key is down is erased from the loop, its Note Off too. A
// loop that records inputs matches the key's own channel and note. One that records after routes
// matches the notes the routes would have made from the key (Scale, Auto Chord, transpose, arp
// octaves), on any channel.
// ============================================================================================
DeleteKey deleteKeys[DELETE_KEYS];
uint8_t deleteKeyCount = 0;
bool noteDeleteHeld = false;

bool noteDeleteActive() {
  const fw::LoopTrackState &t = looper.track(0);
  return noteDeleteHeld && looper.playing() && !looper.paused() && t.count > 0 && !t.hidden;
}

void noteDeleteSet(bool down) {
  noteDeleteHeld = down;
  if (down) deleteKeyCount = 0; // keys from an earlier hold don't carry over
}

void noteDeleteAdd(DeleteKey &key, int16_t note) {
  if (note < 0 || note > 127 || key.count >= DELETE_NOTES) return;
  for (uint8_t k = 0; k < key.count; ++k) if (key.notes[k] == note) return;
  key.notes[key.count++] = (uint8_t)note;
}

// Whether a note is a division trigger on a route that takes it. The loop records these (arp divisions)
// like any note, so Note Delete can erase them too.
bool noteIsDivisionTrigger(uint8_t inputDevice, uint8_t channel, uint8_t note, int16_t skipRoute) {
  for (uint16_t i = 0; i < routeCount; ++i) {
    if ((int16_t)i == skipRoute) continue;
    if (arpSquareFor(routes[i], inputDevice, 1, channel, note) >= 0 || stutterSquareFor(i, inputDevice, 1, channel, note) >= 0 ||
        echoSquareFor(i, inputDevice, 1, channel, note) >= 0) return true;
  }
  return false;
}

// A user note, as a normal controller would send it, with Note Delete active. Returns true if it's
// the eraser's, so it goes no further. A Note to Feature note is a control, not music, so it's left
// alone, unless it's also a division trigger: those are recorded in the loop, and erase like any note.
bool noteDeleteKeyPress(uint8_t inputDevice, uint8_t channel, uint8_t note, int16_t skipRoute) {
  if (deleteKeyCount >= DELETE_KEYS) return false;
  if (!noteIsDivisionTrigger(inputDevice, channel, note, skipRoute)) {
    for (uint16_t i = 0; i < routeCount; ++i) {
      if (!(routes[i].features & FEATURE_NOTE_TO_CC)) continue;
      for (uint8_t e = 0; e < MAP_ENTRIES; ++e) if (noteMap[e].sourcePlusOne == note + 1) return false;
    }
  }
  DeleteKey &key = deleteKeys[deleteKeyCount++];
  key = DeleteKey{inputDevice, channel, note, 0, {}};
  for (uint16_t i = 0; i < routeCount && !loopTagsAreInputs; ++i) {
    if ((int16_t)i == skipRoute || !routeMatches(routes[i], inputDevice, channel, MK_NOTE, note)) continue;
    uint8_t outs[CHORD_MAX];
    uint8_t n = 1;
    outs[0] = note;
    if (routes[i].features & (FEATURE_SCALE | FEATURE_AUTO_CHORD)) n = notesForInput(routes[i], note, outs);
    const uint8_t octaves = (routes[i].arpSlot && routes[i].arpSlot <= ARP_SLOTS) ? arpOctavesOf(arpSettings[routes[i].arpSlot - 1]) : 1;
    for (uint8_t k = 0; k < n; ++k) {
      for (uint8_t o = 0; o < octaves; ++o) noteDeleteAdd(key, (int16_t)outs[k] + routeTranspose(routes[i]) + 12 * o);
    }
  }
  return true;
}

// A Note Off for a key the eraser took, true if it was one.
bool noteDeleteKeyRelease(uint8_t inputDevice, uint8_t channel, uint8_t note) {
  for (uint8_t k = 0; k < deleteKeyCount; ++k) {
    if (deleteKeys[k].device != inputDevice || deleteKeys[k].channel != channel || deleteKeys[k].note != note) continue;
    deleteKeys[k] = deleteKeys[--deleteKeyCount];
    return true;
  }
  return false;
}

// Asked as playback reaches each Note On.
bool looperEraseHook(void *, const fw::LoopMidiEvent &e) {
  if (!noteDeleteHeld) return false;
  for (uint8_t k = 0; k < deleteKeyCount; ++k) {
    const DeleteKey &key = deleteKeys[k];
    if (loopTagsAreInputs) {
      if ((e.tag >> 8) == key.device && (e.status & 0x0F) == key.channel && e.data1 == key.note) return true;
    } else {
      for (uint8_t n = 0; n < key.count; ++n) if (key.notes[n] == e.data1) return true;
    }
  }
  return false;
}

// ============================================================================================
// Launchpad button lights (1.73). Each of the 16 round buttons shows what its action is doing: held,
// Stutter or Echo on, the looper's state (armed, recording, playing, a clear that can be undone, a
// layer that can be undone or redone), a live channel, octave or Break Off a Quad that's on, a toggle
// that's on. The button's own color, if it has one, takes the place of the usual one. A count, the
// bars after Double or Half, blinks on the button. Lights go to every Launchpad the FoxWizard knows,
// and everything is painted again when one shows up.
// ============================================================================================
constexpr uint8_t LP_RED = 15, LP_GREEN = 60, LP_AMBER = 63, LP_ORANGE = 31, LP_DIM_GREEN = 28; // 16 x green + red + 12
bool lpHeld[LAUNCHPAD_BUTTONS];
uint8_t lpHeldColor[LAUNCHPAD_BUTTONS];
uint8_t lpShown[LAUNCHPAD_BUTTONS];   // the color last sent, 0xFF when it needs sending
uint8_t lpChannel = 0;                // the channel the Launchpad's own messages arrive on
struct LpBlink { uint8_t left; bool lit; uint32_t atMs; };
LpBlink lpBlink[LAUNCHPAD_BUTTONS];
constexpr uint32_t LP_BLINK_ON_MS = 70;
constexpr uint32_t LP_BLINK_OFF_MS = 110;

uint16_t lpOwnerRoute() {
  for (uint16_t i = 0; i < routeCount; ++i) if (routes[i].features & FEATURE_LAUNCHPAD) return i;
  return 0xFFFF;
}

bool stutterSquareOn(uint8_t square) {
  return stutterRouteIdx < routeCount && stutterHeldCount && stutterHeld[stutterHeldCount - 1] == square;
}

bool echoSquareOn(int8_t square) {
  if (echoRouteIdx >= routeCount || echoSilent()) return false;
  return square == ARP_SQUARES || echoLatched == square;
}

// The color a button shows for what its action is doing, 0 for nothing.
// How far the loop's length is from where it started, in doublings (1.89): a loop is measured from its own take, a
// Double or Half before there's a loop from the Length it was set to. Positive is longer.
uint32_t looperHomeLengthUs = 0;  // the take's own length, 0 when there's no loop
int8_t looperBarsShift = 0;       // Doubles minus Halves pressed before a loop, from the Length setting
uint8_t looperBarsExpected = 0xFF; // the Length those left it at, anything else means it was set by hand

int8_t looperSizeLevel() {
  const fw::LoopTrackState &t = looper.track(0);
  if (t.count && !t.hidden && t.lengthUs) {
    if (!looperHomeLengthUs) looperHomeLengthUs = t.lengthUs; // a loop brought back from a save starts from where it is
    const long level = lroundf(log2f((float)t.lengthUs / (float)looperHomeLengthUs));
    return (int8_t)(level < -6 ? -6 : (level > 6 ? 6 : level));
  }
  if (looperSettings.bars != looperBarsExpected) looperBarsShift = 0;
  return looperBarsShift;
}

uint8_t lpStatus(uint8_t b) {
  const MapAction &act = lpActions[b];
  const uint16_t route = lpOwnerRoute();
  const fw::LoopTrackState &t = looper.track(0);
  uint8_t color = LP_GREEN;
  bool on = false;
  switch (act.type) {
    case ACT_ECHO_TOGGLE: on = echoSquareOn(ARP_SQUARES); break;
    case ACT_STUTTER_LENGTH:
      on = act.a < STUTTER_LENGTH_PRESETS && stutterSquareOn(ARP_SQUARES + 1 + act.a);
      color = LP_RED;
      break;
    case ACT_LIVE_CHANNEL: on = route != 0xFFFF && liveChannel[route] == (int8_t)act.a; break;
    case ACT_LIVE_CHANNEL_STEP: { // how far the live channel is from the route's own, the shorter way round (1.107): green, yellow, orange, then red
      const int8_t stop = route != 0xFFFF ? liveChannel[route] + 1 : 0; // 0 is the route's own channels, 1-16 are channels 1-16
      const int8_t n = act.a ? (stop <= 8 ? stop : 0) : (stop > 8 ? 17 - stop : 0); // Up counts channels 1-8, Down counts 16 back to 9
      if (n > 0) { on = true; color = n == 1 ? LP_GREEN : (n == 2 ? LP_AMBER : (n == 3 ? LP_ORANGE : LP_RED)); }
      break;
    }
    case ACT_OCTAVE: on = route != 0xFFFF && liveOctave[route] == (act.a ? 1 : -1); color = LP_ORANGE; break;
    case ACT_QUAD_TOGGLE: on = route != 0xFFFF && (routes[route].launchpadQuad & 0x01) && !quadToggleOff[route]; break;
    case ACT_NOTE_TOGGLE: case ACT_CC_TOGGLE: on = lpToggle[b]; break;
    case ACT_PRESET: on = act.a >= 2 && act.a - 2 == presetActive; break; // a slot's button lights while it is the live one
    case ACT_CH_MUTE: { // a muted channel's pad is red
      on = chModeOn(false, chScope(route != 0xFFFF ? routeOutputsNow(routes[route]) : 0, act.b & 1), act.a & 15);
      color = LP_RED;
      break;
    }
    case ACT_CH_SOLO: { // the soloed channel's pad is green, and while anything is soloed there, every other Solo pad is yellow
      const uint16_t scope = chScope(route != 0xFFFF ? routeOutputsNow(routes[route]) : 0, act.b & 1);
      if (chModeOn(true, scope, act.a & 15)) { on = true; color = LP_GREEN; break; }
      for (uint8_t p = 0; p < PORT_COUNT; ++p) if ((scope & (1u << p)) && chSoloed[p]) return LP_AMBER;
      break;
    }
    case ACT_LOOPER: {
      const uint8_t state = looperState();
      switch (act.a) {
        case LOOP_ACT_BUTTON: case LOOP_ACT_PLAY_ARM_REC: case LOOP_ACT_REC_ARM:
          if (looper.overdubbing() || state == LS_RECORDING) { on = true; color = LP_RED; }
          else if (state == LS_ARMED) { on = true; color = LP_AMBER; }
          else if (state == LS_PLAYING) on = true;
          else if (state == LS_STOPPED) { on = true; color = LP_DIM_GREEN; }
          break;
        case LOOP_ACT_PLAY: on = state == LS_PLAYING && !looper.paused(); break;
        case LOOP_ACT_STOP: on = state == LS_STOPPED; color = LP_ORANGE; break;
        case LOOP_ACT_PAUSE: on = looper.paused(); color = LP_AMBER; break;
        case LOOP_ACT_OVERDUB: on = looper.overdubbing(); color = LP_RED; break;
        case LOOP_ACT_STOP_CLEAR_UNDO: on = t.hidden || looperSafeClearArmed; color = LP_AMBER; break; // the next press clears or brings it back
        case LOOP_ACT_UNDO: on = t.hidden; color = LP_AMBER; break;
        case LOOP_ACT_DOUBLE: case LOOP_ACT_HALF: { // lit toward the way it's moved from the start: green, then yellow, then red
          const int8_t level = looperSizeLevel();
          const int8_t n = act.a == LOOP_ACT_DOUBLE ? level : -level;
          if (n > 0) { on = true; color = n == 1 ? LP_GREEN : (n == 2 ? LP_AMBER : LP_RED); }
          break;
        }
        case LOOP_ACT_UN_OVERDUB: on = looper.canUnOverdub(); color = LP_ORANGE; break;
        case LOOP_ACT_RE_OVERDUB: on = looper.canReOverdub(); color = LP_ORANGE; break;
        default: break;
      }
      break;
    }
    case ACT_NONE: {
      if (b >= 8) break;
      // A top button with no action can be a Stutter or Echo square's trigger.
      const uint8_t cc = LP_TOP_BUTTON_CC + b;
      const StutterSettings &st = stutterSettings;
      const int8_t sk = squareFor(st.squares, st.defaultTriggerType, st.defaultTriggerChannel, st.defaultTriggerNumber, 2, lpChannel, cc);
      if (sk >= 0 && stutterSquareOn((uint8_t)sk)) return LP_RED;
      const EchoSettings &e = echoSettings;
      const int8_t ek = squareFor(e.squares, e.defaultTriggerType, e.defaultTriggerChannel, e.defaultTriggerNumber, 2, lpChannel, cc);
      if (ek >= 0 && echoSquareOn(ek)) return LP_GREEN;
      break;
    }
    default: break;
  }
  if (!on) return 0;
  return act.c ? act.c : color;
}

uint8_t lpColorNow(uint8_t b) {
  if (lpBlink[b].left) return lpBlink[b].lit ? LP_AMBER : 0;
  if (lpHeld[b]) return lpHeldColor[b];
  return lpStatus(b);
}

void lpSend(uint8_t b, uint8_t color) {
  if (b < 8) sendToOutputs(launchpadPorts, 0xB0, lpChannel, LP_TOP_BUTTON_CC + b, color, 3);
  else sendToOutputs(launchpadPorts, color ? 0x90 : 0x80, lpChannel, (b - 8) * 16 + 8, color, 3);
}

void lpButtonRefresh(uint8_t b) {
  if (!launchpadPorts) return;
  const uint8_t color = lpColorNow(b);
  if (color == lpShown[b]) return;
  lpShown[b] = color;
  lpSend(b, color);
}

// A Launchpad button pressed or let go: its light follows, then its action runs.
void lpButtonInput(uint16_t routeIndex, uint8_t b, bool down, uint8_t channel, uint8_t color) {
  lpChannel = channel;
  lpHeld[b] = down;
  if (down) lpHeldColor[b] = color;
  lpButtonRefresh(b);
  if (routeIndex < routeCount) handleLaunchpadButton(routeIndex, b, down);
}

// The bars a loop is now, blinked on the Launchpad buttons mapped to Double and Half.
void lpBlinkBars(uint8_t bars) {
  for (uint8_t b = 0; b < LAUNCHPAD_BUTTONS; ++b) {
    if (lpActions[b].type != ACT_LOOPER || (lpActions[b].a != LOOP_ACT_DOUBLE && lpActions[b].a != LOOP_ACT_HALF)) continue;
    lpBlink[b] = LpBlink{bars, false, millis() + 150};
    lpShown[b] = 0xFF;
  }
}

void serviceLaunchpadLights() {
  static uint32_t lastMs = 0;
  const uint32_t now = millis();
  if (now - lastMs < 20) return;
  lastMs = now;
  if (!launchpadPorts) return;
  if (lpRepaint) {
    lpRepaint = false;
    for (uint8_t b = 0; b < LAUNCHPAD_BUTTONS; ++b) lpShown[b] = 0xFF;
  }
  for (uint8_t b = 0; b < LAUNCHPAD_BUTTONS; ++b) {
    LpBlink &k = lpBlink[b];
    if (k.left && (int32_t)(now - k.atMs) >= 0) {
      k.lit = !k.lit;
      if (!k.lit) --k.left;
      k.atMs = now + (k.lit ? LP_BLINK_ON_MS : LP_BLINK_OFF_MS);
    }
    lpButtonRefresh(b);
  }
}

uint32_t looperBarUs() {
  return (uint32_t)fw::barDurationUs(clockEngine.bpm(), globalSettings.beatsPerBar ? globalSettings.beatsPerBar : 4,
                                     globalSettings.beatUnit ? globalSettings.beatUnit : 4);
}

void looperSetQuantize() {
  const uint8_t q = looperSettings.quantizePlus1;
  looper.setRecordQuantizeUs(q && q <= fw::kMusicalDivisionCount ? (uint32_t)fw::divisionDurationUs(arpDivisionFrom(q), clockEngine.bpm()) : 0);
  looper.setRecordSwing(fw::swingClamp(looperSettings.quantizeSwing)); // only used while a quantize is set
}

// An overdub that starts with notes already held begins with them, at the start of the pass, so a hat
// held for a roll gets its start note and ends when it's let go (1.75). Each is counted as part of the
// pass, so its Note Off is kept.
void looperStartOverdub() {
  looperSetQuantize();
  looper.armRecord(0, 0, true);
  if (!looper.recording()) return;
  loopPassGeneration = looper.track(0).generation;
  loopPassCount = 0;
  const uint64_t now = time_us_64();
  for (uint8_t k = 0; k < loopHeldCount; ++k) {
    const LoopHeld &h = loopHeld[k];
    if (looperCaptureInputs() && !noteOwners[h.channel][h.note]) continue; // let go of since, whatever the list says
    fw::LoopMidiEvent e;
    e.status = 0x90 | h.channel;
    e.data1 = h.note;
    e.data2 = h.velocity ? h.velocity : 100;
    e.tag = h.tag;
    looper.capture(now, e);
    loopPassTake(h.tag, true, h.channel, h.note);
  }
}

void looperArm() {
  looperSetQuantize();
  const uint8_t bars = looperSettings.bars <= 16 ? looperSettings.bars : 0;
  looper.armRecord(0, bars ? looperBarUs() * bars : 0, false);
}

// A Free take sets the tempo, taking the loop as one bar. Following another clock, that clock wins.
void looperAdoptTempo() {
  if (looperSettings.bars || !clockLeads()) return;
  const uint32_t len = looper.track(0).lengthUs;
  if (!len) return;
  const uint8_t beats = globalSettings.beatsPerBar ? globalSettings.beatsPerBar : 4;
  const uint8_t unit = globalSettings.beatUnit ? globalSettings.beatUnit : 4;
  const uint64_t quarterUsTimesBeats = (uint64_t)len * unit / 4; // one bar's length as quarters x beats
  uint32_t bpm = (uint32_t)((60000000ULL * beats + quarterUsTimesBeats / 2) / quarterUsTimesBeats);
  globalSettings.bpm = (uint16_t)(bpm < 20 ? 20 : (bpm > 300 ? 300 : bpm)); // kept until Save to Device
  applyClockConfig();
}

// Ends a take or an overdub, keeping it. A fresh Free take sets the tempo.
bool looperFinish(uint64_t now, bool startIfStopped) {
  const bool fresh = looper.recording() && !looper.overdubbing();
  if (looper.recording()) looperFlushAnalog(true);
  const bool captured = looper.finishRecording(now);
  if (captured && fresh) looperHomeLengthUs = looper.track(0).lengthUs;
  if (captured && fresh) looperAdoptTempo();
  if (captured && startIfStopped && !looper.playing()) looper.start(now);
  if (captured && fresh && looper.playing()) looperAutoOverdub();
  return captured;
}

// Auto Overdub: a new take that starts playing goes straight into overdub.
void looperAutoOverdub() {
  if (!looperSettings.autoOverdub || looper.recording() || looper.recordingArmed()) return;
  looperStartOverdub();
}

// Drops a take in progress, nothing of it kept.
void looperCancel() {
  const bool fresh = looper.recording() && !looper.overdubbing();
  looper.cancelRecording();
  if (fresh) looper.permanentlyClear(0);
}

void looperStop() {
  looper.stop(looperRelease, nullptr);
}

void looperClear() {
  looperStop();
  looper.safeClear(0, looperRelease, nullptr);
}

void looperUndoAndPlay(uint64_t now) {
  looper.undoClear(0);
  if (looperState() == LS_STOPPED) looper.start(now);
}

// Play/arm: a single tap acts at once, from the state it finds. A double tap (a second tap within
// the window) and a hold each first put back what the first tap did, then one clears or undoes and
// the other stops, as the switch says.
//
// Clear or undo, from the state before the first tap: a cleared or armed looper brings its loop back
// and plays it, a take in progress is cancelled, a playing or stopped loop stops and clears.
void looperClearAction(uint8_t before, uint64_t now) {
  switch (before) {
    case LS_CLEARED:
    case LS_ARMED:
      if (looper.recordingArmed() || looper.recording()) looperCancel();
      looperUndoAndPlay(now);
      break;
    case LS_RECORDING: // Free drops the take the first tap closed, Measures unarms
      if (looperSettings.bars) {
        looperCancel();
      } else {
        if (looper.overdubbing()) looper.cancelRecording(); // Auto Overdub had started
        looperStop();
        looper.permanentlyClear(0);
      }
      break;
    case LS_PLAYING:
    case LS_STOPPED:
      if (looper.overdubbing()) looper.cancelRecording();
      looperClear();
      break;
  }
}

// Stop: whatever the first tap started is put back, and the loop stops, kept, so a tap plays it.
void looperStopAction(uint8_t before) {
  switch (before) {
    case LS_CLEARED: // the first tap armed
      looperCancel();
      break;
    case LS_RECORDING: // Free: the first tap closed the take and played it. Measures: it re-armed
      if (looperSettings.bars) looperCancel();
      else if (looper.overdubbing()) looper.cancelRecording(); // Auto Overdub had started
      break;
    case LS_PLAYING: // the first tap toggled overdub
      if (looper.overdubbing()) looper.cancelRecording();
      break;
    default:
      break;
  }
  looperStop();
}

void looperSecondGesture(bool isHold) {
  const bool clears = isHold != (bool)looperSettings.doubleTapClears;
  if (clears) looperClearAction(looperStateBeforeTap, time_us_64());
  else looperStopAction(looperStateBeforeTap);
  looperLastTapMs = 0;
  flushPending();
}

void looperTap() {
  const uint32_t nowMs = millis();
  const uint64_t now = time_us_64();
  const bool isDouble = looperLastTapMs && nowMs - looperLastTapMs <= LOOP_DOUBLE_TAP_MS;
  looperLastTapMs = isDouble ? 0 : nowMs;
  looperSafeClearArmed = false;
  if (isDouble) {
    looperSecondGesture(false);
    return;
  }
  looperStateBeforeTap = looperState();
  switch (looperStateBeforeTap) {
    case LS_CLEARED: looperArm(); break;
    case LS_ARMED: looper.cancelRecording(); break;
    case LS_RECORDING:
      if (looperSettings.bars) { looperCancel(); looperArm(); } // Measures: cancel and re-arm
      else looperFinish(now, true);                              // Free: ends the take and plays it
      break;
    case LS_PLAYING:
      if (looper.overdubbing()) {
        looperFinish(now, false);
      } else {
        looperStartOverdub(); // overdub on
      }
      break;
    case LS_STOPPED: looper.start(now); break;
  }
  flushPending();
}

// Stop/clear, as ARPnMIDI's: ends a take, stops, then the next press clears (or brings a cleared loop
// back).
void looperStopPress() {
  const uint64_t now = time_us_64();
  looperLastTapMs = 0;
  if (looper.recording() || looper.recordingArmed()) looperFinish(now, false);
  if (looper.playing()) {
    looperStop();
    looperSafeClearArmed = true;
  } else if (looperSafeClearArmed && looper.track(0).count) {
    if (looper.track(0).hidden) looper.undoClear(0);
    else looperClear();
    looperSafeClearArmed = false;
  } else {
    looperSafeClearArmed = looper.track(0).count > 0;
  }
  flushPending();
}

void looperButtonPress() {
  looperButtonDownMs = millis();
  looperHoldDone = false;
  looperTap();
}

// Loop Lock (1.93): while the clock is followed, the loop is kept at one place in its beat, and carried on by the
// FoxWizard's own count when the clock goes quiet in Auto. Beats are the time signature's bottom number.
void serviceLoopLock() {
  const bool follows = globalClockActive() && (clockFollowPort() != 0 || clockAuto());
  const uint8_t unit = globalSettings.beatUnit ? globalSettings.beatUnit : 4;
  loopLockDriver.service(time_us_64(), clockEngine, looper, follows, looperSettings.restartOnStart != 0, 384.0 / unit,
                         looperRelease, nullptr);
}

void serviceLooper() {
  serviceLoopStorage();
  if (!looperMode()) {
    if (looper.playing() || looper.recording() || looper.recordingArmed()) {
      looper.cancelRecording();
      looperStop();
    }
    return;
  }
  if ((buttonHeld || looperMapHeld) && !looperHoldDone && millis() - looperButtonDownMs >= LOOP_HOLD_MS) {
    looperHoldDone = true; // holding the button: clears or stops, as the switch says
    looperSecondGesture(true);
  }
  const bool wasRecording = looper.recording() && !looper.overdubbing();
  if (looper.recording()) looperFlushAnalog(false);
  looper.tick(time_us_64(), looperEmit, looperRelease, nullptr);
  serviceLoopLock();
  if (wasRecording && !looper.recording()) { // a Measures take finished by itself and plays
    looperHomeLengthUs = looper.track(0).lengthUs;
    looperAdoptTempo();
    looperAutoOverdub();
  }
  // A loop that can't play can't let go of what it was sounding, its cursor never reaches the top that
  // would release it (ARPnMIDI's releaseSilencedMultitrackOutputs). 1.78.
  if (loopSoundingCount) {
    const fw::LoopTrackState &t = looper.track(0);
    if (!looper.playing() || t.count == 0 || t.lengthUs == 0 || !looper.audible(0)) looperRelease(nullptr, 0);
  }
  flushPending();
}

// Looper mode's lights: red recording, yellow armed, green playing, off when stopped or cleared.
void serviceLooperLeds() {
  const uint8_t state = looperState();
  const bool recording = state == LS_RECORDING || looper.overdubbing();
  analogWrite(PIN_LED_OUT, recording ? ledOut.maxLevel : 0);
  analogWrite(PIN_LED_IN, state == LS_ARMED ? ledIn.maxLevel : 0);
  analogWrite(PIN_LED_USB, looper.playing() ? ledUsb.maxLevel : 0);
}

// ============================================================================================
// Loop storage. The loop is saved to flash once things are quiet, the way ARPnMIDI does: never while
// recording or playing, and only after 5 seconds with no note in or out. It goes to a temporary file
// first, then replaces the old one. At power on a checksum is verified, and anything that doesn't
// add up leaves the looper empty instead. A flash write stops everything for tens of milliseconds,
// so the host brain is paused first.
// ============================================================================================
constexpr uint32_t LOOP_FILE_MAGIC = 0x4C57464Fu; // "OFWL"
constexpr uint32_t LOOP_SAVE_QUIET_MS = 5000;
const char *const LOOP_FILE = "/loop.fw";
const char *const LOOP_FILE_TMP = "/loop.tmp";
bool loopFsReady = false;
uint32_t loopSavedSig = 0;     // what the saved file holds, compared against the loop now
uint32_t loopSigChangedMs = 0;
uint32_t loopLastSig = 0;
uint32_t loopRetryAtMs = 0;

#pragma pack(push, 1)
struct LoopFileHeader {
  uint32_t magic;
  uint16_t eventCount;
  uint32_t lengthUs;
  uint32_t storedLengthUs;
  uint32_t generation;
  uint32_t startOffsetUs;
  uint8_t hidden;
  uint8_t tagsAreInputs;
  uint32_t checksum;
};
struct LoopFileEvent {
  uint32_t atUs;
  uint16_t tag;
  uint8_t status, data1, data2;
};
#pragma pack(pop)

uint32_t loopChecksum(uint32_t sum, const uint8_t *data, size_t n) {
  for (size_t i = 0; i < n; ++i) { sum ^= data[i]; sum *= 16777619u; }
  return sum;
}

// Changes whenever the loop's content or clear state does.
uint32_t loopSignature() {
  const fw::LoopTrackState &t = looper.track(0);
  uint32_t sig = 2166136261u;
  const uint32_t parts[6] = {t.count, t.lengthUs, t.generation, (uint32_t)t.hidden, (uint32_t)loopTagsAreInputs, looper.layerStamp()};
  return loopChecksum(sig, (const uint8_t *)parts, sizeof(parts));
}

struct LoopSaveCtx { File *file; uint32_t sum; bool ok; };

bool loopWriteEvent(void *raw, uint8_t, const fw::LoopMidiEvent &e) {
  LoopSaveCtx &c = *static_cast<LoopSaveCtx *>(raw);
  const LoopFileEvent stored{e.atUs, e.tag, e.status, e.data1, e.data2};
  c.sum = loopChecksum(c.sum, (const uint8_t *)&stored, sizeof(stored));
  c.ok = c.ok && c.file->write((const uint8_t *)&stored, sizeof(stored)) == sizeof(stored);
  return c.ok;
}

// The host brain holds its MIDI while flash is written, then carries on.
void pauseHostForFlash() {
  uint8_t pkt[4] = {CONTROL_FLOW, 1, 0, 0};
  linkSend(LINK_PORT_CONTROL, pkt);
  linkSerial.flush();
  delay(2);
}

void resumeHostAfterFlash() {
  pausingHost = true; // serviceLinkFlow sends the resume
  lastFlowSentMs = 0;
}

bool saveLoop() {
  const fw::LoopTrackState &t = looper.track(0);
  rp2040.wdt_reset();
  pauseHostForFlash();
  bool ok;
  if (t.count == 0) {
    ok = !LittleFS.exists(LOOP_FILE) || LittleFS.remove(LOOP_FILE);
  } else {
    File file = LittleFS.open(LOOP_FILE_TMP, "w");
    ok = (bool)file;
    LoopFileHeader h{};
    h.magic = LOOP_FILE_MAGIC;
    h.eventCount = looper.visibleCount(); // undone layers aren't saved
    h.lengthUs = t.lengthUs;
    h.storedLengthUs = t.storedLengthUs;
    h.generation = t.generation;
    h.startOffsetUs = t.startOffsetUs;
    h.hidden = t.hidden;
    h.tagsAreInputs = loopTagsAreInputs;
    if (ok) ok = file.write((const uint8_t *)&h, sizeof(h)) == sizeof(h);
    LoopSaveCtx ctx{&file, 2166136261u, ok};
    if (ok) ok = looper.visitEvents(loopWriteEvent, &ctx) && ctx.ok;
    h.checksum = ctx.sum;
    if (ok) ok = file.seek(0, SeekSet) && file.write((const uint8_t *)&h, sizeof(h)) == sizeof(h);
    if (file) file.close();
    if (ok) {
      LittleFS.remove(LOOP_FILE);
      ok = LittleFS.rename(LOOP_FILE_TMP, LOOP_FILE);
    } else {
      LittleFS.remove(LOOP_FILE_TMP);
    }
  }
  resumeHostAfterFlash();
  return ok;
}

void loadLoop() {
  looper.reset();
  File file = LittleFS.open(LOOP_FILE, "r");
  if (!file) return;
  LoopFileHeader h{};
  bool ok = file.read((uint8_t *)&h, sizeof(h)) == sizeof(h) && h.magic == LOOP_FILE_MAGIC &&
            h.eventCount <= fw::kLoopEventPoolSize;
  uint32_t sum = 2166136261u;
  for (uint16_t i = 0; ok && i < h.eventCount; ++i) {
    LoopFileEvent stored{};
    ok = file.read((uint8_t *)&stored, sizeof(stored)) == sizeof(stored);
    if (!ok) break;
    sum = loopChecksum(sum, (const uint8_t *)&stored, sizeof(stored));
    fw::LoopMidiEvent e;
    e.atUs = stored.atUs;
    e.status = stored.status;
    e.data1 = stored.data1;
    e.data2 = stored.data2;
    e.tag = stored.tag;
    ok = looper.restoreEvent(0, e);
  }
  file.close();
  if (!ok || sum != h.checksum) { looper.reset(); return; } // anything off: start empty
  looper.setRestoredTrackState(0, h.lengthUs, h.storedLengthUs, h.generation, false, false, h.hidden, h.startOffsetUs);
  loopTagsAreInputs = h.tagsAreInputs;
}

// At power on: the flash area, then the saved loop. A firmware update's staged file is already
// installed by the time this runs, so it's removed to give the loop room.
void looperStorageBegin() {
  loopFsReady = LittleFS.begin();
  if (!loopFsReady) return;
  if (LittleFS.exists("firmware.bin")) LittleFS.remove("firmware.bin");
  loadLoop();
  loopSavedSig = loopLastSig = loopSignature();
  loadPlocks();
}

// Before a firmware update stages itself: if the flash area can't fit both, the saved loop goes.
void looperStorageMakeRoom(uint32_t firmwareBytes) {
  if (!loopFsReady) return;
  FSInfo info;
  if (!LittleFS.info(info)) return;
  if (info.totalBytes - info.usedBytes >= firmwareBytes + 16384) return;
  pauseHostForFlash();
  LittleFS.remove(LOOP_FILE);
  resumeHostAfterFlash();
}

void serviceLoopStorage() {
  if (!loopFsReady) return;
  const uint32_t now = millis();
  const uint32_t sig = loopSignature();
  if (sig != loopLastSig) { loopLastSig = sig; loopSigChangedMs = now; }
  if (sig == loopSavedSig) return;
  if (looper.recording() || looper.playing() || (int32_t)(now - loopRetryAtMs) < 0) return;
  if (now - lastMusicMs < LOOP_SAVE_QUIET_MS || now - loopSigChangedMs < 750) return;
  if (saveLoop()) loopSavedSig = sig;
  else loopRetryAtMs = now + 30000; // flash trouble: the loop stays in memory, tried again later
}

// ============================================================================================
// Presets (1.102). Up to 16 setups on the unit, one live at a time. A slot is the settings image that saveToFlash()
// builds, kept as a file. The EEPROM keeps the last saved one as before, so a unit that never uses presets, or whose
// filesystem was formatted, behaves as it always did. The slot count and the active slot are not part of any preset,
// they live in their own small file. The LED brightness and the front button being Preset stay with the unit too.
// Changing slot silences everything, reads the file into the live settings and flashes the slot number, all at once.
// The loop is not a preset: it stays, stopped.
// ============================================================================================
constexpr uint32_t PRESET_FLASH_ON_MS = 140;  // the slot number on the lights, slower than the loop's bar count
constexpr uint32_t PRESET_FLASH_OFF_MS = 220;
constexpr uint32_t PRESET_DEVICE_QUIET_MS = 2000;
const char *const PRESET_DEVICE_FILE = "/device.fw";
const char *const PRESET_TMP_FILE = "/preset.tmp";

// Preset names and the bundle name (2.8, protocol 12). Names live in their own small file, not in the settings image, which has
// no room to spare. They are only labels for Patchling: nothing on the unit reads them. Names 0-15 belong to the slots, name 16
// is the bundle's. Patchling reads and writes four at a time. Names are printable ASCII, zero-padded, like a route's name.
constexpr uint8_t PRESET_NAME_LEN = 24;
constexpr uint8_t PRESET_NAME_COUNT = PRESET_SLOTS_MAX + 1;
constexpr uint8_t PRESET_NAMES_PER_PAGE = 4;
constexpr uint8_t PRESET_NAME_PAGES = (PRESET_NAME_COUNT + PRESET_NAMES_PER_PAGE - 1) / PRESET_NAMES_PER_PAGE;
const char *const PRESET_NAMES_FILE = "/names.fw";
uint8_t presetNames[PRESET_NAME_PAGES * PRESET_NAMES_PER_PAGE][PRESET_NAME_LEN]; // the last three are never used and stay zero
bool presetNamesWritePending = false;
uint8_t presetNamesWritePort = 0;
uint8_t presetNamesWritePage = 0;

void resetButtonRuntimeState(); // defined with the front button, further down

void presetPath(uint8_t slot, char *out) {
  snprintf(out, 16, "/preset%02u.fw", (unsigned)slot + 1);
}

bool presetWriteFile(uint8_t slot, const uint8_t *image, size_t len) {
  if (!loopFsReady || slot >= PRESET_SLOTS_MAX || len == 0 || len > EEPROM_SIZE) return false;
  char path[16];
  presetPath(slot, path);
  File file = LittleFS.open(PRESET_TMP_FILE, "w");
  if (!file) return false;
  bool ok = file.write(image, len) == len;
  file.close();
  ok = ok && LittleFS.rename(PRESET_TMP_FILE, path); // replaces the old file in one step
  if (!ok) { LittleFS.remove(PRESET_TMP_FILE); return false; }
  presetFileMask |= (uint16_t)(1u << slot);
  return true;
}

// Called by saveToFlash() with the image just built. Once a slot has a file it is kept up to date, even with one slot.
void presetSaveActive(size_t len) {
  if (presetSlots > 1 || (presetFileMask & (1u << presetActive))) presetWriteFile(presetActive, EEPROM.getConstDataPtr(), len);
}

// The slot in use has no file yet, so what is saved lives only in the EEPROM. Before it is replaced, the file is made.
void presetEnsureActiveFile() {
  if (presetSlots < 2 || !loopFsReady || (presetFileMask & (1u << presetActive)) || eepromImageLen == 0) return;
  rp2040.wdt_reset();
  pauseHostForFlash();
  presetWriteFile(presetActive, EEPROM.getConstDataPtr(), eepromImageLen);
  resumeHostAfterFlash();
}

bool presetWriteDevice() {
  if (!loopFsReady) return false;
  uint8_t b[8] = {'F', 'P', 'D', 'V', presetSlots, presetActive, 0, 0};
  File file = LittleFS.open(PRESET_TMP_FILE, "w");
  if (!file) return false;
  bool ok = file.write(b, sizeof(b)) == sizeof(b);
  file.close();
  ok = ok && LittleFS.rename(PRESET_TMP_FILE, PRESET_DEVICE_FILE);
  if (!ok) LittleFS.remove(PRESET_TMP_FILE);
  return ok;
}

// The names table into its file, replacing the old one in one step.
bool presetNamesWrite() {
  if (!loopFsReady) return false;
  File file = LittleFS.open(PRESET_TMP_FILE, "w");
  if (!file) return false;
  bool ok = file.write((const uint8_t *)"FPNM", 4) == 4 && file.write(&presetNames[0][0], sizeof(presetNames)) == sizeof(presetNames);
  file.close();
  ok = ok && LittleFS.rename(PRESET_TMP_FILE, PRESET_NAMES_FILE);
  if (!ok) LittleFS.remove(PRESET_TMP_FILE);
  return ok;
}

// Every preset file, the device file and the names go, the unit has one slot again. A factory reset.
void presetWipe() {
  if (loopFsReady) {
    char path[16];
    for (uint8_t slot = 0; slot < PRESET_SLOTS_MAX; ++slot) {
      presetPath(slot, path);
      if (LittleFS.exists(path)) LittleFS.remove(path);
    }
    if (LittleFS.exists(PRESET_DEVICE_FILE)) LittleFS.remove(PRESET_DEVICE_FILE);
    if (LittleFS.exists(PRESET_NAMES_FILE)) LittleFS.remove(PRESET_NAMES_FILE);
  }
  memset(presetNames, 0, sizeof(presetNames));
  presetNamesWritePending = false;
  presetSlots = 1;
  presetActive = 0;
  presetFileMask = 0;
  presetRequest = 0xFF;
  presetDeviceDirty = false;
}

// Note to Feature, CC to Feature or a Launchpad button set to Preset.
bool presetMapped() {
  for (uint8_t k = 0; k < MAP_ENTRIES; ++k) {
    if (noteMap[k].sourcePlusOne && noteMap[k].action.type == ACT_PRESET) return true;
    if (ccMap[k].sourcePlusOne && ccMap[k].action.type == ACT_PRESET) return true;
  }
  for (uint8_t k = 0; k < LAUNCHPAD_BUTTONS; ++k) if (lpActions[k].type == ACT_PRESET) return true;
  return false;
}

// With several presets, a mapping to Preset makes the front button Preset too: a preset without the mapping can then
// always be left.
void presetEnforceButton() {
  if (presetSlots > 1 && globalSettings.buttonAction != BTN_PRESET && presetMapped()) {
    globalSettings.buttonAction = BTN_PRESET;
    resetButtonRuntimeState();
  }
}

// Reads a slot into the live settings. No file is an empty slot, the factory defaults. What belongs to the unit stays.
void presetLoadSlot(uint8_t slot) {
  const uint8_t brightness = globalSettings.ledBrightnessStep;
  const bool buttonPreset = globalSettings.buttonAction == BTN_PRESET;
  File file;
  if (loopFsReady && (presetFileMask & (1u << slot))) {
    char path[16];
    presetPath(slot, path);
    file = LittleFS.open(path, "r");
  }
  if (file) {
    cfgFile = &file;
    cfgLimit = file.size();
    parseSettings();
    cfgFile = nullptr;
    cfgLimit = EEPROM_SIZE;
    file.close();
  } else {
    setFactoryDefaults();
  }
  globalSettings.ledBrightnessStep = brightness;
  if (buttonPreset && presetSlots > 1) globalSettings.buttonAction = BTN_PRESET;
  presetEnforceButton();
  resetButtonRuntimeState();
  applyClockConfig();
}

void presetSwap(uint8_t slot) {
  presetSilence();
  presetEnsureActiveFile(); // the first change away from a slot that was never saved to a file
  presetLoadSlot(slot);
  presetActive = slot;
  presetDeviceDirty = true; // the active slot is written once it is quiet, a flash write would hold the clock
  presetDeviceDirtyMs = millis();
}

// a: 0 next, 1 previous, 2-17 slot 1-16. From the front button, a mapped note, CC or Launchpad button, or Patchling
// (ackPort, which is told once the slot is live). The change happens at the top of the next main loop pass, not in the
// middle of handling a message that may be walking the routes.
void presetRequestAction(uint8_t a, uint8_t ackPort) {
  uint8_t target = presetActive;
  if (a == 0) target = (presetActive + 1) % presetSlots;
  else if (a == 1) target = (presetActive + presetSlots - 1) % presetSlots;
  else if (a >= 2 && a - 2 < presetSlots) target = a - 2;
  else {
    if (ackPort != 0xFF) sendAck(ackPort, CMD_SELECT_PRESET, ACK_ERR_BAD_INDEX, 0, 0);
    return;
  }
  presetRequest = target;
  if (ackPort != 0xFF) presetAckPort = ackPort;
}

void presetSetSlots(uint8_t count) {
  const bool grew = presetSlots < 2 && count > 1;
  presetSlots = count;
  if (grew) presetEnsureActiveFile();
  presetWriteDevice();
  presetEnforceButton();
  if (presetActive >= count) presetRequestAction(2 + count - 1, 0xFF); // that slot is gone, the last one takes over
}

void servicePresets() {
  if (presetRequest != 0xFF) {
    const uint8_t slot = presetRequest;
    presetRequest = 0xFF;
    if (slot != presetActive && slot < presetSlots) presetSwap(slot);
    flashAllLedsCountTimed(presetActive + 1, PRESET_FLASH_ON_MS, PRESET_FLASH_OFF_MS); // already there: just say which
    if (presetAckPort != 0xFF) {
      sendAck(presetAckPort, CMD_SELECT_PRESET, ACK_OK, presetActive, presetSlots);
      presetAckPort = 0xFF;
    }
  }
  if (presetDeviceDirty && loopFsReady) {
    const uint32_t now = millis();
    if (!looper.recording() && !looper.playing() && now - presetDeviceDirtyMs >= PRESET_DEVICE_QUIET_MS && now - lastMusicMs >= PRESET_DEVICE_QUIET_MS) {
      rp2040.wdt_reset();
      pauseHostForFlash();
      presetWriteDevice();
      resumeHostAfterFlash();
      presetDeviceDirty = false;
    }
  }
}

// ============================================================================================
// Another slot's saved image (2.7, protocol 11). Patchling reads and writes the files of the slots that are not live, 64 bytes
// at a time, so Download All and Upload All never switch the unit. The file work waits for the top of the main loop, like a
// slot change, because flash and the filesystem are the deepest chain of calls the firmware has. The live slot is never written
// this way, Patchling saves it as always. An upload goes into its own temporary file and replaces the slot's file in one step at
// the end, so an upload that stops halfway leaves the slot as it was.
// ============================================================================================
constexpr uint8_t PRESET_IMAGE_CHUNK = 64;
constexpr uint32_t PRESET_UPLOAD_IDLE_MS = 10000; // an upload with nothing heard for this long is dropped
const char *const PRESET_UPLOAD_FILE = "/upload.tmp";
enum : uint8_t { PIMG_NONE = 0, PIMG_READ, PIMG_BEGIN, PIMG_DATA, PIMG_END };

struct PresetImageJob {
  uint8_t kind;
  uint8_t slot;
  uint8_t port;
  uint8_t len;
  uint16_t offset; // read and data: where in the image. begin: the whole image's size
  uint8_t data[PRESET_IMAGE_CHUNK];
};
PresetImageJob presetImageJob = {};
File presetUploadFile;
bool presetUploadOpen = false;
uint8_t presetUploadSlot = 0;
uint16_t presetUploadSize = 0, presetUploadNext = 0, presetUploadLastOffset = 0;
uint8_t presetUploadLastLen = 0, presetUploadLastSum = 0;
uint8_t presetUploadMagic[4] = {0, 0, 0, 0};
uint32_t presetUploadMs = 0;

void presetUploadDrop() {
  if (presetUploadOpen) { presetUploadFile.close(); presetUploadOpen = false; }
  if (loopFsReady && LittleFS.exists(PRESET_UPLOAD_FILE)) LittleFS.remove(PRESET_UPLOAD_FILE);
}

void servicePresetImage() {
  if (presetUploadOpen && presetImageJob.kind == PIMG_NONE && millis() - presetUploadMs > PRESET_UPLOAD_IDLE_MS) {
    rp2040.wdt_reset();
    pauseHostForFlash();
    presetUploadDrop();
    resumeHostAfterFlash();
  }
  if (presetImageJob.kind == PIMG_NONE) return;
  const PresetImageJob job = presetImageJob;
  presetImageJob.kind = PIMG_NONE;
  rp2040.wdt_reset();
  switch (job.kind) {
    case PIMG_READ: {
      File file;
      if (loopFsReady && (presetFileMask & (1u << job.slot))) {
        char path[16];
        presetPath(job.slot, path);
        file = LittleFS.open(path, "r");
      }
      if (!file) { sendAck(job.port, CMD_GET_PRESET_IMAGE, ACK_ERR_BAD_INDEX, 0, 0); break; } // nothing saved in that slot
      const uint32_t size = file.size();
      uint8_t raw[PRESET_IMAGE_CHUNK];
      uint8_t n = 0;
      if (job.offset < size && file.seek(job.offset)) {
        const size_t want = min((size_t)PRESET_IMAGE_CHUNK, (size_t)(size - job.offset));
        n = (uint8_t)file.read(raw, want);
      }
      file.close();
      uint8_t packed[96];
      const uint8_t packedLen = pack7(raw, n, packed);
      beginReply(CMD_PRESET_IMAGE);
      appendReply(job.slot);
      appendReply(job.offset & 0x7F);
      appendReply((job.offset >> 7) & 0x7F);
      appendReply(size & 0x7F);
      appendReply((size >> 7) & 0x7F);
      for (uint8_t i = 0; i < packedLen; ++i) appendReply(packed[i]);
      sendReply(job.port);
      break;
    }
    case PIMG_BEGIN: {
      if (!loopFsReady) { sendAck(job.port, CMD_PUT_PRESET_IMAGE, ACK_ERR_FULL, 0, 0); break; }
      if (job.slot == presetActive) { sendAck(job.port, CMD_PUT_PRESET_IMAGE, ACK_ERR_BAD_INDEX, 0, 0); break; } // the live slot is saved the usual way
      if (job.offset < 8 || job.offset > EEPROM_SIZE) { sendAck(job.port, CMD_PUT_PRESET_IMAGE, ACK_ERR_BAD_DATA, 0, 0); break; }
      pauseHostForFlash();
      presetUploadDrop();
      presetUploadFile = LittleFS.open(PRESET_UPLOAD_FILE, "w");
      presetUploadOpen = (bool)presetUploadFile;
      resumeHostAfterFlash();
      if (!presetUploadOpen) { sendAck(job.port, CMD_PUT_PRESET_IMAGE, ACK_ERR_FULL, 0, 0); break; }
      presetUploadSlot = job.slot;
      presetUploadSize = job.offset;
      presetUploadNext = 0;
      presetUploadLastLen = 0;
      presetUploadMs = millis();
      sendAck(job.port, CMD_PUT_PRESET_IMAGE, ACK_OK, 0, presetUploadSize);
      break;
    }
    case PIMG_DATA: {
      if (!presetUploadOpen || job.slot != presetUploadSlot || job.len == 0) { sendAck(job.port, CMD_PUT_PRESET_IMAGE, ACK_ERR_BAD_INDEX, 0, 0); break; }
      const uint8_t sum = checksum7(job.data, job.len);
      if (presetUploadLastLen && job.offset == presetUploadLastOffset && job.len == presetUploadLastLen) { // its ack was lost, the same chunk again
        sendAck(job.port, CMD_PUT_PRESET_IMAGE, ACK_OK, presetUploadLastSum, presetUploadNext);
        break;
      }
      if (job.offset != presetUploadNext || (uint32_t)job.offset + job.len > presetUploadSize || (job.offset == 0 && job.len < 4)) {
        sendAck(job.port, CMD_PUT_PRESET_IMAGE, ACK_ERR_BAD_INDEX, 0, presetUploadNext);
        break;
      }
      pauseHostForFlash();
      const bool ok = presetUploadFile.write(job.data, job.len) == job.len;
      if (!ok) presetUploadDrop();
      resumeHostAfterFlash();
      if (!ok) { sendAck(job.port, CMD_PUT_PRESET_IMAGE, ACK_ERR_FULL, 0, 0); break; }
      if (job.offset == 0) memcpy(presetUploadMagic, job.data, 4);
      presetUploadLastOffset = job.offset;
      presetUploadLastLen = job.len;
      presetUploadLastSum = sum;
      presetUploadNext += job.len;
      presetUploadMs = millis();
      sendAck(job.port, CMD_PUT_PRESET_IMAGE, ACK_OK, sum, presetUploadNext);
      break;
    }
    case PIMG_END: {
      const bool whole = presetUploadOpen && job.slot == presetUploadSlot && presetUploadNext == presetUploadSize;
      uint32_t magic = 0;
      memcpy(&magic, presetUploadMagic, sizeof(magic)); // stored little-endian, like the image in the EEPROM
      const bool known = magic == EEPROM_MAGIC_V2 || magic == EEPROM_MAGIC_V1;
      if (!whole || !known || job.slot == presetActive) {
        pauseHostForFlash();
        presetUploadDrop();
        resumeHostAfterFlash();
        sendAck(job.port, CMD_PUT_PRESET_IMAGE, whole && !known ? ACK_ERR_BAD_DATA : ACK_ERR_BAD_INDEX, 0, 0);
        break;
      }
      char path[16];
      presetPath(job.slot, path);
      pauseHostForFlash();
      presetUploadFile.close();
      presetUploadOpen = false;
      const bool ok = LittleFS.rename(PRESET_UPLOAD_FILE, path); // replaces the slot's file in one step
      if (ok) presetFileMask |= (uint16_t)(1u << job.slot);
      else LittleFS.remove(PRESET_UPLOAD_FILE);
      resumeHostAfterFlash();
      sendAck(job.port, CMD_PUT_PRESET_IMAGE, ok ? ACK_OK : ACK_ERR_FULL, 0, job.slot);
      break;
    }
    default:
      break;
  }
}

// The names file into the table at power on. A file that is not ours, or the wrong size, leaves every name empty.
void presetNamesLoad() {
  memset(presetNames, 0, sizeof(presetNames));
  if (!loopFsReady) return;
  File file = LittleFS.open(PRESET_NAMES_FILE, "r");
  if (!file) return;
  uint8_t magic[4] = {0};
  if (file.size() == 4 + sizeof(presetNames) && file.read(magic, 4) == 4 && memcmp(magic, "FPNM", 4) == 0) {
    if (file.read(&presetNames[0][0], sizeof(presetNames)) != sizeof(presetNames)) memset(presetNames, 0, sizeof(presetNames));
  }
  file.close();
  for (uint8_t i = 0; i < PRESET_NAME_PAGES * PRESET_NAMES_PER_PAGE; ++i) {
    bool ended = i >= PRESET_NAME_COUNT; // the unused names stay empty
    for (uint8_t c = 0; c < PRESET_NAME_LEN; ++c) {
      uint8_t &b = presetNames[i][c];
      if (ended || b < 0x20 || b > 0x7E) { b = 0; ended = true; }
    }
  }
}

// A names write waits for the top of the main loop, like the image commands, then acknowledges.
void servicePresetNames() {
  if (!presetNamesWritePending) return;
  presetNamesWritePending = false;
  rp2040.wdt_reset();
  pauseHostForFlash();
  const bool ok = presetNamesWrite();
  resumeHostAfterFlash();
  sendAck(presetNamesWritePort, CMD_SET_PRESET_NAMES, ok ? ACK_OK : ACK_ERR_FULL, 0, presetNamesWritePage);
}

// At power on, after the filesystem is up: which files exist, the slot count and the slot in use, and its file loaded.
void presetBegin(bool factoryReset) {
  presetSlots = 1;
  presetActive = 0;
  presetFileMask = 0;
  presetRequest = 0xFF;
  presetAckPort = 0xFF;
  presetDeviceDirty = false;
  if (!loopFsReady) return;
  if (factoryReset) presetWipe();
  if (LittleFS.exists(PRESET_UPLOAD_FILE)) LittleFS.remove(PRESET_UPLOAD_FILE); // an upload that a restart cut short
  presetNamesLoad();
  char path[16];
  for (uint8_t slot = 0; slot < PRESET_SLOTS_MAX; ++slot) {
    presetPath(slot, path);
    if (LittleFS.exists(path)) presetFileMask |= (uint16_t)(1u << slot);
  }
  File file = LittleFS.open(PRESET_DEVICE_FILE, "r");
  if (file) {
    uint8_t b[8] = {0};
    if (file.read(b, sizeof(b)) == sizeof(b) && memcmp(b, "FPDV", 4) == 0 && b[4] >= 1 && b[4] <= PRESET_SLOTS_MAX) {
      presetSlots = b[4];
      presetActive = b[5] < b[4] ? b[5] : 0;
    }
    file.close();
  }
  // The EEPROM holds the last slot saved. If that is not the slot in use, or the slot in use was never saved, its own file
  // (or the factory defaults for an empty slot) is what comes up.
  if (presetSlots > 1) presetLoadSlot(presetActive);
  presetEnforceButton();
}

// ============================================================================================
// Per-Note Parameter Lock (1.59). The locks live in their own file, saved like the loop: once it's
// quiet, the host brain paused for the write.
// ============================================================================================
constexpr uint32_t PLOCK_FILE_MAGIC = 0x4B4C5046u; // "FPLK"
const char *const PLOCK_FILE = "/plocks.fw";
const char *const PLOCK_FILE_TMP = "/plocks.tmp";

void plockRouteChanged() {
  plockRouteIdx = 0xFFFF;
  for (uint16_t i = 0; i < routeCount; ++i) {
    if (routes[i].features & FEATURE_PLOCK) { plockRouteIdx = i; break; }
  }
  memset(plockHeld, 0, sizeof(plockHeld));
  memset(plockGlides, 0, sizeof(plockGlides));
  memset(plockLast, 0xFF, sizeof(plockLast));
}

void plockSend(uint8_t device, uint8_t channel, uint8_t cc, uint8_t value) {
  if (plockRouteIdx >= routeCount) return;
  applyRouteOutput(routes[plockRouteIdx], device, channel, MK_CC, cc, 0xB0, cc, value);
  plockLast[cc & 0x7F] = value;
}

// A key into the lock route: held, so CCs can be locked to it, and its locks played back. With
// Delay None they go out right away, ahead of the note.
void plockNote(uint8_t device, uint8_t channel, bool on, uint8_t note) {
  plockHeld[note & 0x7F] = on;
  if (!on) return;
  const uint8_t d = plockSettings.delayPlus1;
  const uint32_t delayUs = d && d <= fw::kMusicalDivisionCount
    ? (uint32_t)fw::divisionDurationUs(arpDivisionFrom(d), clockEngine.bpm()) : 0;
  const bool glide = plockSettings.glide != 0;
  const uint64_t now = time_us_64();
  for (uint16_t i = 0; i < plockCount; ++i) {
    const PlockEntry &e = plocks[i];
    if (e.note != note) continue;
    if (!delayUs || (glide && plockLast[e.cc] == 0xFF)) { plockSend(device, channel, e.cc, e.value); continue; }
    PlockGlide *g = nullptr; // one per CC: a new key takes over that CC's glide
    for (PlockGlide &x : plockGlides) if (x.used && x.cc == e.cc) { g = &x; break; }
    if (!g) for (PlockGlide &x : plockGlides) if (!x.used) { g = &x; break; }
    if (!g) { plockSend(device, channel, e.cc, e.value); continue; }
    *g = PlockGlide{glide ? now : now + delayUs, glide ? delayUs : 0, e.cc,
                    glide ? plockLast[e.cc] : e.value, e.value, 0xFF, device, channel, true};
  }
}

// A CC the lock route receives: locked to every key held right now.
void plockCapture(uint8_t cc, uint8_t value) {
  plockLast[cc & 0x7F] = value;
  bool changed = false;
  for (uint8_t n = 0; n < 128; ++n) {
    if (!plockHeld[n]) continue;
    uint16_t i = 0;
    while (i < plockCount && !(plocks[i].note == n && plocks[i].cc == cc)) ++i;
    if (i < plockCount) {
      if (plocks[i].value != value) { plocks[i].value = value; changed = true; }
      continue;
    }
    if (plockCount >= PLOCK_MAX) continue; // full: the oldest stay
    plocks[plockCount++] = PlockEntry{n, cc, value};
    changed = true;
  }
  if (changed) { ++plockChanges; plockChangedMs = millis(); }
}

void plockClearAll() {
  plockCount = 0;
  memset(plockGlides, 0, sizeof(plockGlides));
  ++plockChanges;
  plockChangedMs = millis();
}

void loadPlocks() {
  File file = LittleFS.open(PLOCK_FILE, "r");
  if (!file) return;
  uint32_t magic = 0;
  uint16_t count = 0;
  bool ok = file.read((uint8_t *)&magic, 4) == 4 && magic == PLOCK_FILE_MAGIC &&
            file.read((uint8_t *)&count, 2) == 2 && count <= PLOCK_MAX &&
            file.read((uint8_t *)plocks, count * sizeof(PlockEntry)) == (int)(count * sizeof(PlockEntry));
  file.close();
  plockCount = ok ? count : 0;
}

bool savePlocks() {
  rp2040.wdt_reset();
  pauseHostForFlash();
  bool ok;
  if (plockCount == 0) {
    ok = !LittleFS.exists(PLOCK_FILE) || LittleFS.remove(PLOCK_FILE);
  } else {
    File file = LittleFS.open(PLOCK_FILE_TMP, "w");
    ok = (bool)file;
    const uint32_t magic = PLOCK_FILE_MAGIC;
    if (ok) ok = file.write((const uint8_t *)&magic, 4) == 4 && file.write((const uint8_t *)&plockCount, 2) == 2 &&
                 file.write((const uint8_t *)plocks, plockCount * sizeof(PlockEntry)) == plockCount * sizeof(PlockEntry);
    if (file) file.close();
    if (ok) {
      LittleFS.remove(PLOCK_FILE);
      ok = LittleFS.rename(PLOCK_FILE_TMP, PLOCK_FILE);
    } else {
      LittleFS.remove(PLOCK_FILE_TMP);
    }
  }
  resumeHostAfterFlash();
  return ok;
}

// Locks waiting out their Delay go out, gliding ones step along, and the file saves when quiet.
void servicePlocks() {
  const uint64_t now = time_us_64();
  bool sent = false;
  for (PlockGlide &g : plockGlides) {
    if (!g.used || now < g.startUs) continue;
    const uint64_t elapsed = now - g.startUs;
    const bool done = g.durUs == 0 || elapsed >= g.durUs;
    const uint8_t v = done ? g.to
      : (uint8_t)((int32_t)g.from + (int32_t)(((int64_t)g.to - g.from) * (int64_t)elapsed / g.durUs));
    if (v != g.sent) { plockSend(g.device, g.channel, g.cc, v); g.sent = v; sent = true; }
    if (done) g.used = false;
  }
  if (sent) flushPending();

  if (!loopFsReady || plockChanges == plockSavedChanges) return;
  const uint32_t ms = millis();
  if ((int32_t)(ms - plockRetryAtMs) < 0) return;
  if (ms - lastMusicMs < LOOP_SAVE_QUIET_MS || ms - plockChangedMs < 750) return;
  const uint32_t changes = plockChanges;
  if (savePlocks()) plockSavedChanges = changes;
  else plockRetryAtMs = ms + 30000;
}


// ============================================================================================
// The mapper (1.40): Note to Feature, CC to Feature and the Launchpad buttons run the same actions.
// A press, a release, or (a CC source) every value. Momentary actions act on press, a CC presses
// when it crosses 64. Value actions (CC Value, Live Velocity following) take the velocity or value.
// ============================================================================================

void sendSysexToPorts(uint16_t mask, const uint8_t *bytes, uint8_t len) {
  if (mask & PORT_TRS) trsSend(bytes, len);
  if (mask & PORT_USB) {
    UsbOutSysexAccum acc;
    for (uint8_t i = 0; i < len; ++i) usbSysexByte(acc, bytes[i]);
  }
  uint8_t ports[LINK_PORTS_MAX];
  const uint8_t n = linkPortsFor(mask, ports);
  if (n) {
    UsbOutSysexAccum acc;
    for (uint8_t i = 0; i < len; ++i) linkSysexByte(acc, ports, n, bytes[i]);
  }
}

// Transport goes out both ways: MMC (F0 7F 7F 06 cmd F7) and, where MIDI has one, Start, Stop or
// Continue. Pause sends MIDI Stop, which keeps the position, Continue picks up from it.
void sendTransport(uint16_t ports, uint8_t id) {
  static const uint8_t MMC[TRANSPORT_COUNT] = {0x02, 0x01, 0x03, 0x09, 0x06, 0x07, 0x05, 0x04, 0x44};
  if (id >= TRANSPORT_COUNT) return;
  ports &= ~launchpadPorts;
  if (id == TRANSPORT_TO_START) {
    const uint8_t locate[13] = {0xF0, 0x7F, 0x7F, 0x06, 0x44, 0x06, 0x01, 0, 0, 0, 0, 0, 0xF7};
    sendSysexToPorts(ports, locate, sizeof(locate));
  } else {
    const uint8_t mmc[6] = {0xF0, 0x7F, 0x7F, 0x06, MMC[id], 0xF7};
    sendSysexToPorts(ports, mmc, sizeof(mmc));
  }
  uint8_t rt = 0;
  if (id == TRANSPORT_PLAY) rt = 0xFA;
  else if (id == TRANSPORT_CONTINUE) rt = 0xFB;
  else if (id == TRANSPORT_STOP || id == TRANSPORT_PAUSE) rt = 0xFC;
  if (rt) sendToOutputs(ports, rt, 0, 0, 0, 1);
}

// Live output channel on or off: what was sounding on the old channels stops, and the arp lets go.
void setLiveChannel(uint16_t routeIndex, int8_t channel) {
  if (liveChannel[routeIndex] == channel) return;
  CRUMB(6);
  routeReplayHeld(routeIndex, false); // every key held on this route goes off where it started
  CRUMB(7);
  const uint16_t oldMask = routeChannelMask(routeIndex);
  const uint16_t ports = routeOutputsNow(routes[routeIndex]);
  for (uint8_t c = 0; c < 16; ++c) if (oldMask & (1u << c)) sendToOutputs(ports, 0xB0, c, 123, 0, 3); // and the old channels are told too
  const uint8_t slot = routes[routeIndex].arpSlot;
  CRUMB(8);
  if (slot && slot <= ARP_SLOTS) arpReleaseSlot(slot - 1);
  liveChannel[routeIndex] = channel;
  CRUMB(9);
  routeReplayHeld(routeIndex, true); // the keys still down start again on the new channel, or the route's own
  CRUMB(10);
}

// Held notes would end up released at the wrong pitch, so the route's channels get All Notes Off
// first, same as a live channel change.
void setLiveOctave(uint16_t routeIndex, int8_t octave) {
  if (liveOctave[routeIndex] == octave) return;
  routeReplayHeld(routeIndex, false); // released at the pitch they started at, then again at the new one
  const uint16_t mask = routeChannelMask(routeIndex);
  const uint16_t ports = routeOutputsNow(routes[routeIndex]);
  for (uint8_t c = 0; c < 16; ++c) if (mask & (1u << c)) sendToOutputs(ports, 0xB0, c, 123, 0, 3);
  const uint8_t slot = routes[routeIndex].arpSlot;
  if (slot && slot <= ARP_SLOTS) arpReleaseSlot(slot - 1);
  liveOctave[routeIndex] = octave;
  routeReplayHeld(routeIndex, true);
}

// After layers hide or show, or the loop changes length mid-play: everything the loop is sounding
// lets go, then whatever should be sounding at this point plays again, each to where it came from.
// Nothing sticks, and a note held across the change doesn't drop out.
void looperRetriggerHeld(void *, uint8_t, uint16_t tag, uint8_t channel, uint8_t note, uint8_t velocity, uint8_t layer) {
  fw::LoopMidiEvent e;
  e.status = 0x90 | channel;
  e.data1 = note;
  e.data2 = velocity;
  e.tag = tag;
  e.layer = layer;
  looperEmit(nullptr, 0, e);
}

void looperRetrigger() {
  looperRelease(nullptr, 0);
  if (looper.playing()) looper.collectHeldNotes(0, looperRetriggerHeld, nullptr);
  flushPending();
}

// Double copies the loop so it's there twice, ready to overdub something twice as long over it;
// Half plays the first half. Half then Double gets the original back, nothing copied. An overdub in
// progress becomes its own layer first, then carries on over the new length. The lights count the
// new length in bars.
// With no loop yet, Double and Half change the length the next take gets, the Length setting, until
// it's saved over. Free counts as one bar to step from. Armed, or taking at a set length, the take
// changes length at once.
void looperResizeNext(bool grow) {
  const uint32_t barUs = looperBarUs();
  const bool taking = looper.recording() && !looper.overdubbing();
  if (taking && looper.recordFixedLengthUs() == 0) return; // a Free take ends when it's ended
  uint8_t bars = looperSettings.bars <= 16 ? looperSettings.bars : 0;
  if (bars == 0) bars = 1;
  const uint8_t was = bars;
  bars = grow ? (bars >= 16 ? 16 : (bars * 2 > 16 ? 16 : bars * 2)) : (bars > 1 ? bars / 2 : 1);
  if (looperSettings.bars != looperBarsExpected) looperBarsShift = 0; // set by hand since, so this starts over
  if (bars != was) looperBarsShift += grow ? 1 : -1;
  looperSettings.bars = bars;
  looperBarsExpected = bars;
  if (taking || looper.recordingArmed()) looper.setRecordFixedLengthUs(barUs * bars);
  flashAllLedsCount(bars);
  lpBlinkBars(bars);
}

void looperResize(bool grow) {
  const fw::LoopTrackState &t = looper.track(0);
  if (t.count == 0 || t.hidden || t.lengthUs == 0) { looperResizeNext(grow); return; }
  if (looper.recording() && !looper.overdubbing()) return; // a first take's length isn't set yet
  const uint64_t now = time_us_64();
  const bool wasOverdubbing = looper.overdubbing();
  if (wasOverdubbing) looperFinish(now, false);
  const uint32_t barUs = looperBarUs();
  const uint32_t beatUs = barUs / (globalSettings.beatsPerBar ? globalSettings.beatsPerBar : 4);
  const uint64_t target = grow ? (uint64_t)t.lengthUs * 2 : t.lengthUs / 2;
  const bool fits = grow ? target <= (uint64_t)barUs * 64 : target >= beatUs; // 64 bars, one beat
  if (fits && looper.resizeTrack(0, (uint32_t)target, now, looperRelease, nullptr)) looperRetrigger();
  if (wasOverdubbing) looperStartOverdub();
  const uint32_t bars = barUs ? (looper.track(0).lengthUs + barUs / 2) / barUs : 1;
  const uint8_t shown = bars < 1 ? 1 : (bars > 64 ? 64 : bars);
  flashAllLedsCount(shown);
  lpBlinkBars(shown);
  flushPending();
}

// The looper's mappable actions. The Button one is the FoxWizard button in Looper mode, hold included.
void looperAction(uint8_t id, bool down) {
  const uint64_t now = time_us_64();
  if (id == LOOP_ACT_BUTTON) {
    if (down) { looperMapHeld = true; looperButtonPress(); }
    else looperMapHeld = false;
    return;
  }
  if (id == LOOP_ACT_NOTE_DELETE) { noteDeleteSet(down); return; }
  if (!down) return;
  switch (id) {
    case LOOP_ACT_PLAY_ARM_REC: looperTap(); break;
    case LOOP_ACT_STOP_CLEAR_UNDO: looperStopPress(); break;
    case LOOP_ACT_PLAY:
      if (looper.recording() || looper.recordingArmed()) looperFinish(now, true);
      else if (looper.paused()) looper.resume(now);
      else if (looperState() == LS_STOPPED) looper.start(now);
      break;
    case LOOP_ACT_STOP: // the next Play starts from the top
      if (looper.recording() || looper.recordingArmed()) looperFinish(now, false);
      looperStop();
      break;
    case LOOP_ACT_PAUSE: // the next Play (or Pause) carries on from here
      if (looper.paused()) {
        looper.resume(now);
      } else if (looper.playing()) {
        if (looper.overdubbing()) looperFinish(now, false);
        looper.pause(now, looperRelease, nullptr);
      }
      break;
    case LOOP_ACT_OVERDUB:
      if (!looper.playing()) break;
      if (looper.overdubbing()) looperFinish(now, false);
      else looperStartOverdub();
      break;
    case LOOP_ACT_CLEAR:
      if (looper.overdubbing()) looper.cancelRecording();
      looperClear();
      break;
    case LOOP_ACT_UNDO:
      if (looper.track(0).hidden) looperUndoAndPlay(now);
      break;
    case LOOP_ACT_UN_OVERDUB: // the newest overdub layer goes, a pass in progress first
      if (looper.unOverdub(now)) looperRetrigger();
      break;
    case LOOP_ACT_RE_OVERDUB:
      if (looper.reOverdub()) looperRetrigger();
      break;
    case LOOP_ACT_DOUBLE: looperResize(true); break;
    case LOOP_ACT_HALF: looperResize(false); break;
    case LOOP_ACT_REC_ARM: // arms, and a second press while armed starts recording right away
      switch (looperState()) {
        case LS_ARMED: looper.beginArmedRecording(now); break;
        case LS_RECORDING: looperFinish(now, true); break;
        case LS_PLAYING:
          if (looper.overdubbing()) looperFinish(now, false);
          else looperStartOverdub();
          break;
        default: looperArm(); break;
      }
      break;
  }
  flushPending();
}

void runAction(uint16_t routeIndex, const MapAction &act, uint8_t phase, uint8_t value, bool &toggle, bool fromCc) {
  CRUMB(5);
  if (routeIndex >= routeCount || act.type == ACT_NONE) return;
  const RouteData &r = routes[routeIndex];
  const uint16_t ports = routeOutputsNow(r);
  const uint16_t chans = routeChannelMask(routeIndex);
  auto each = [&](uint8_t statusHi, uint8_t kind, uint8_t d1, uint8_t d2, uint8_t len) {
    for (uint8_t c = 0; c < 16; ++c) {
      if (!(chans & (1u << c))) continue;
      PendingMsg msg;
      msg.used = true;
      msg.channel = c;
      msg.kind = kind;
      msg.statusHi = statusHi;
      msg.number = d1;
      msg.data1 = d1;
      msg.data2 = d2;
      msg.len = len;
      upsertPendingMask(ports, msg);
    }
  };
  const bool press = phase == PHASE_PRESS, release = phase == PHASE_RELEASE;
  switch (act.type) {
    case ACT_NOTE:
      if (press) each(0x90, MK_NOTE, act.a, max<uint8_t>(1, value), 3);
      else if (release) each(0x80, MK_NOTE, act.a, 0, 3);
      break;
    case ACT_CC_MOMENTARY:
      if (press || release) each(0xB0, MK_CC, act.a, press ? 127 : 0, 3);
      break;
    case ACT_CC_TOGGLE:
      if (press) { toggle = !toggle; each(0xB0, MK_CC, act.a, toggle ? 127 : 0, 3); }
      break;
    case ACT_CC_VALUE: // a note's velocity while held, or a CC's every value
      if (fromCc ? phase == PHASE_VALUE : true) each(0xB0, MK_CC, act.a, release ? 0 : value, 3);
      break;
    case ACT_CC_LEVEL:
      if (press) each(0xB0, MK_CC, act.a, act.b & 0x7F, 3);
      break;
    case ACT_TRANSPORT:
      if (press) sendTransport(ports, act.a);
      break;
    case ACT_PROGRAM:
      if (press) { liveProgram[routeIndex] = act.a & 0x7F; each(0xC0, MK_PC, liveProgram[routeIndex], 0, 2); }
      break;
    case ACT_PROGRAM_STEP:
      if (press) { liveProgram[routeIndex] = (liveProgram[routeIndex] + (act.a ? 1 : 127)) & 0x7F; each(0xC0, MK_PC, liveProgram[routeIndex], 0, 2); }
      break;
    case ACT_LIVE_CHANNEL:
      if (press && act.a < 16) setLiveChannel(routeIndex, liveChannel[routeIndex] == (int8_t)act.a ? -1 : (int8_t)act.a);
      break;
    case ACT_LIVE_VELOCITY:
      if (act.a == 0) { // follows the CC value or the press velocity, 10-200%
        if ((fromCc && phase == PHASE_VALUE) || (!fromCc && press)) liveVelocity[routeIndex] = 10 + (uint16_t)value * 190 / 127;
      } else if (press && act.a <= 20) {
        liveVelocity[routeIndex] = liveVelocity[routeIndex] == act.a * 10 ? 0 : act.a * 10; // pressed again: back to the route's own
      }
      break;
    case ACT_LOOPER:
      if (press || release) looperAction(act.a, press);
      break;
    case ACT_TAP_TEMPO:
      if (press) tapTempo();
      break;
    case ACT_LIVE_CHANNEL_STEP:
      if (press) { // 17 stops: the route's own channels, then channel 1 to 16, and 16 steps on to the route's own again (1.106)
        const int8_t stop = liveChannel[routeIndex] + 1; // 0 is the route's own
        const int8_t next = act.a ? (stop + 1) % 17 : (stop + 16) % 17;
        setLiveChannel(routeIndex, next - 1);
      }
      break;
    case ACT_ARP_DIV_STEP:
      if (press && r.arpSlot && r.arpSlot <= ARP_SLOTS) {
        const uint8_t slot = r.arpSlot - 1;
        int16_t cur = liveArpDivision[slot] >= 0 ? liveArpDivision[slot] : (int16_t)arpDivisionOf(arpSettings[slot]);
        cur += act.a ? 1 : -1; // clamped, not wrapped: a performance control shouldn't jump slow<->fast
        if (cur < 0) cur = 0;
        if (cur >= fw::kMusicalDivisionCount) cur = fw::kMusicalDivisionCount - 1;
        liveArpDivision[slot] = (int8_t)cur;
      }
      break;
    case ACT_STUTTER_LENGTH:
      if ((press || release) && act.a < STUTTER_LENGTH_PRESETS) stutterPress(ARP_SQUARES + 1 + act.a, press);
      break;
    case ACT_QUAD_TOGGLE:
      if (press) quadToggleOff[routeIndex] = !quadToggleOff[routeIndex];
      break;
    case ACT_ECHO_TOGGLE:
      if (press) echoOff = !echoOff;
      break;
    case ACT_NOTE_TOGGLE:
      if (press) { toggle = !toggle; each(toggle ? 0x90 : 0x80, MK_NOTE, act.a, toggle ? 127 : 0, 3); }
      break;
    case ACT_PITCH_RAMP: // a: 0 down, 1 up. b: divisionPlus1, the full sweep's length
      if (press || release) startMapperRamp(&act, press, true, act.a == 0, 0, chans, ports, act.b);
      break;
    case ACT_MOD_RAMP: // b: divisionPlus1. Mod is a CC Ramp fixed to CC 1, matching the button's Mod
      if (press || release) startMapperRamp(&act, press, false, false, 1, chans, ports, act.b);
      break;
    case ACT_CC_RAMP: // a: CC number, b: divisionPlus1
      if (press || release) startMapperRamp(&act, press, false, false, act.a, chans, ports, act.b);
      break;
    case ACT_PANIC:
      if (press) sendPanic();
      break;
    case ACT_PLOCK_CLEAR:
      if (press) plockClearAll();
      break;
    case ACT_PRESET:
      if (press) presetRequestAction(act.a, 0xFF);
      break;
    case ACT_CH_MUTE: case ACT_CH_SOLO: { // a: the channel. b bit0: Global, every output, else this route's outputs. bit1: Toggle
      const bool solo = act.type == ACT_CH_SOLO;
      const uint16_t scope = chScope(ports, act.b & 1);
      if (act.b & 2) { if (press) chModeSet(solo, scope, act.a & 15, !chModeOn(solo, scope, act.a & 15)); }
      else if (press || release) chModeSet(solo, scope, act.a & 15, press); // Momentary: while held
      break;
    }
    case ACT_OCTAVE: { // a: 0 down, 1 up. b: 0 momentary, 1 toggle, like the front button's
      const int8_t target = act.a ? 1 : -1;
      if (press) setLiveOctave(routeIndex, (act.b && liveOctave[routeIndex] == target) ? 0 : target);
      else if (release && !act.b) setLiveOctave(routeIndex, 0);
      break;
    }
  }
  flushPending();
}

bool handleNoteMap(uint16_t routeIndex, bool isNoteOn, uint8_t note, uint8_t velocity) {
  if (!(routes[routeIndex].features & FEATURE_NOTE_TO_CC)) return false;
  for (uint8_t e = 0; e < MAP_ENTRIES; ++e) {
    if (noteMap[e].sourcePlusOne != note + 1) continue;
    runAction(routeIndex, noteMap[e].action, isNoteOn ? PHASE_PRESS : PHASE_RELEASE, velocity, noteMapToggle[e], false);
    return true;
  }
  return false;
}

// CC to Feature: the route's inputs and channels, whatever its data type filters say.
bool handleCcMap(uint16_t routeIndex, uint8_t inputDevice, uint8_t channel, uint8_t cc, uint8_t value) {
  if (!(routes[routeIndex].features & FEATURE_CC_MAP) || !routeAcceptsSource(routes[routeIndex], inputDevice, channel)) return false;
  for (uint8_t e = 0; e < MAP_ENTRIES; ++e) {
    if (ccMap[e].sourcePlusOne != cc + 1) continue;
    const bool down = value >= 64;
    if (down != ccMapHeld[e]) {
      ccMapHeld[e] = down;
      runAction(routeIndex, ccMap[e].action, down ? PHASE_PRESS : PHASE_RELEASE, value, ccMapToggle[e], true);
    }
    runAction(routeIndex, ccMap[e].action, PHASE_VALUE, value, ccMapToggle[e], true);
    return true;
  }
  return false;
}

// ============================================================================================
// Arp. Ported from ARPnMIDI's classic arp: Up, Down, Up-Down 1 (ends once), Up-Down 2 (ends
// twice), and Drum (every note at once, ARPnMIDI's trigger). Each full pass through the notes moves
// up an octave. All slots step on the clock engine's pulses, 96 per quarter, so they share one grid,
// as master or following. The notes a route lets through (after Launchpad, Scale, Auto Chord) are
// held into its slot, and the arp's steps go out through the route like ordinary notes.
// ============================================================================================
constexpr uint32_t ARP_CAPTURE_US = 6000;  // a fresh start waits this long to catch the whole chord
constexpr uint32_t ARP_MIN_GATE_US = 15000;

uint8_t arpModeOf(const ArpSettings &a) { return a.mode < ARP_MODE_COUNT ? a.mode : ARP_UP; }

// ARPnMIDI's pattern tokens: note index into the held notes (low to high), octave and semitone
// offsets. Copied from its kPatterns.
constexpr int8_t TOK_REST = -3, TOK_ALL = -2;
struct ArpToken { int8_t index, octave, semitone; };
const ArpToken ARP_PATTERNS[7][16] = {
  { {0,0,0},{1,0,0},{2,0,0},{3,0,0},{0,0,0},{1,0,0},{2,0,0},{3,0,0},
    {0,0,0},{1,0,0},{2,0,0},{3,0,0},{0,0,0},{1,0,0},{2,0,0},{3,0,0} }, // Up 4-Step (ARPnMIDI's Up 1-Oct)
  { {0,0,0},{TOK_REST,0,0},{0,0,0},{TOK_REST,0,0},{1,0,0},{TOK_REST,0,0},{1,0,0},{TOK_REST,0,0},
    {0,0,0},{TOK_REST,0,0},{2,0,0},{TOK_REST,0,0},{0,0,0},{TOK_REST,0,0},{3,0,0},{TOK_REST,0,0} }, // Rhythm
  { {0,0,0},{1,0,0},{2,0,0},{0,0,0},{1,0,0},{2,0,0},{0,0,0},{1,0,0},
    {2,0,0},{0,0,0},{1,0,0},{2,0,0},{0,0,0},{1,0,0},{2,0,0},{0,0,0} }, // Ostinato
  { {0,0,0},{0,1,0},{0,2,0},{0,3,0},{1,0,0},{1,1,0},{1,2,0},{1,3,0},
    {2,0,0},{2,1,0},{2,2,0},{2,3,0},{3,0,0},{3,1,0},{3,2,0},{3,3,0} }, // Octave Walk
  { {0,0,0},{0,0,7},{1,0,0},{1,0,7},{2,0,0},{2,0,7},{3,0,0},{3,0,7},
    {0,0,0},{0,0,7},{1,0,0},{1,0,7},{2,0,0},{2,0,7},{3,0,0},{3,0,7} }, // Fifth
  { {0,0,0},{TOK_ALL,0,0},{0,0,0},{TOK_ALL,0,0},{1,0,0},{TOK_ALL,0,0},{1,0,0},{TOK_ALL,0,0},
    {2,0,0},{TOK_ALL,0,0},{2,0,0},{TOK_ALL,0,0},{3,0,0},{TOK_ALL,0,0},{3,0,0},{TOK_ALL,0,0} }, // Bass+Chord
  { {TOK_ALL,0,0},{0,0,0},{1,0,0},{2,0,0},{3,0,0},{TOK_ALL,0,0},{3,0,0},{2,0,0},
    {1,0,0},{0,0,0},{TOK_ALL,0,0},{0,0,0},{1,0,0},{2,0,0},{3,0,0},{TOK_ALL,0,0} }  // Chord+Run
};
uint8_t arpOctavesOf(const ArpSettings &a) { return a.octaves >= 1 && a.octaves <= 4 ? a.octaves : 1; }
uint8_t arpGateOf(const ArpSettings &a) { return a.gatePercent >= 5 && a.gatePercent <= 100 ? a.gatePercent : 50; }

fw::MusicalDivision arpDivisionFrom(uint8_t divisionPlus1) {
  if (divisionPlus1 == 0 || divisionPlus1 > fw::kMusicalDivisionCount) return fw::MusicalDivision::Sixteenth;
  return static_cast<fw::MusicalDivision>(divisionPlus1 - 1);
}

// The division playing now: a live Arp Division Up/Down override, else the last held division
// square, else the default square.
fw::MusicalDivision arpCurrentDivision(uint8_t slot) {
  if (liveArpDivision[slot] >= 0) return (fw::MusicalDivision)liveArpDivision[slot];
  const ArpRuntime &r = arps[slot];
  const ArpSettings &a = arpSettings[slot];
  if (r.momentCount) {
    const DivisionSquare &sq = a.squares[r.moment[r.momentCount - 1]];
    if (sq.divisionPlus1) return arpDivisionFrom(sq.divisionPlus1);
  }
  return arpDivisionFrom(a.divisionPlus1);
}

fw::MusicalDivision arpDivisionOf(const ArpSettings &a) {
  if (a.divisionPlus1 == 0 || a.divisionPlus1 > fw::kMusicalDivisionCount) return fw::MusicalDivision::Sixteenth;
  return static_cast<fw::MusicalDivision>(a.divisionPlus1 - 1);
}

bool arpSounding(const ArpRuntime &r, uint8_t note) { return r.hold ? r.latched[note] : r.physical[note]; }

bool arpHasNotes(const ArpRuntime &r) {
  for (uint8_t n = 0; n < 128; ++n) if (arpSounding(r, n)) return true;
  return false;
}

bool otherArpRunning(uint8_t slot) {
  for (uint8_t s = 0; s < ARP_SLOTS; ++s) if (s != slot && arps[s].running) return true;
  return false;
}

void arpReleaseActive(uint8_t slot) {
  ArpRuntime &r = arps[slot];
  if (r.routeIndex < routeCount) {
    for (uint8_t k = 0; k < r.activeCount; ++k) sendRouteNote(r.routeIndex, routes[r.routeIndex], false, r.active[k], 0);
  }
  r.activeCount = 0;
  r.gateOffUs = 0;
}

// A note on one channel through the route's outputs, with its transpose and velocity scale.
void sendChannelNote(const RouteData &r, uint8_t channel, bool on, uint8_t note, uint8_t velocity) {
  const int16_t outNote = (int16_t)note + routeTranspose(r);
  if (outNote < 0 || outNote > 127) return;
  uint16_t scaled = ((uint16_t)velocity * routeVelocityScale(r)) / 100;
  PendingMsg msg;
  msg.used = true;
  msg.channel = channel & 0x0F;
  msg.kind = MK_NOTE;
  msg.statusHi = on ? 0x90 : 0x80;
  msg.number = (uint8_t)outNote;
  msg.data1 = (uint8_t)outNote;
  msg.data2 = on ? max<uint8_t>(1, (uint8_t)min<uint16_t>(127, scaled)) : 0;
  msg.len = 3;
  routeNoteOut(r, msg);
}

// Bypass and bass follow the notes the arp holds (hold included), and so does the route itself while
// the arp is off: whatever changed since last time is sent. releaseAll lets go of everything.
void arpSyncSide(uint8_t slot, bool releaseAll = false) {
  ArpRuntime &r = arps[slot];
  const ArpSettings &a = arpSettings[slot];
  if (r.routeIndex >= routeCount) return;
  const RouteData &rt = routes[r.routeIndex];
  uint8_t lowest = 0xFF;
  for (uint8_t n = 0; n < 128; ++n) {
    const bool sounding = !releaseAll && arpSounding(r, n);
    if (sounding && lowest == 0xFF) lowest = n;
    const bool straight = sounding && arpOff[slot];
    if (straight != r.straightOn[n]) {
      sendRouteNote(r.routeIndex, rt, straight, n, straight ? r.velocity[n] : 0);
      if (!straight) routeNoteFreeSlot(routeNoteTracks[r.routeIndex], n);
      r.straightOn[n] = straight;
    }
    const uint8_t want = (sounding && a.bypassChannel) ? (r.sideOn[n] ? r.sideOn[n] : a.bypassChannel) : 0;
    if (want == r.sideOn[n]) continue;
    if (r.sideOn[n]) sendChannelNote(rt, r.sideOn[n] - 1, false, n, 0);
    if (want) sendChannelNote(rt, want - 1, true, n, r.velocity[n]);
    r.sideOn[n] = want;
  }
  const uint8_t wantBass = (a.bassChannel && lowest != 0xFF && lowest >= 12) ? lowest - 12 + 1 : 0;
  if (wantBass != r.bassNote) {
    if (r.bassNote) sendChannelNote(rt, r.bassCh, false, r.bassNote - 1, 0);
    if (wantBass) {
      r.bassCh = a.bassChannel - 1;
      sendChannelNote(rt, r.bassCh, true, wantBass - 1, r.velocity[lowest]);
    }
    r.bassNote = wantBass;
  }
  flushPending();
}

void arpStop(uint8_t slot) {
  arpReleaseActive(slot);
  arps[slot].running = false;
  arps[slot].pendingStartUs = 0;
  flushPending();
}

// An arp lets go of its notes, held keys and hold included.
void arpReleaseSlot(uint8_t s) {
  arpStop(s);
  ArpRuntime &r = arps[s];
  memset(r.physical, 0, sizeof(r.physical));
  memset(r.latched, 0, sizeof(r.latched));
  r.physicalCount = 0;
  r.hold = false;
  r.momentCount = 0;
  arpSyncSide(s);
}

// Panic: every arp lets go.
void arpPanic() {
  for (uint8_t s = 0; s < ARP_SLOTS; ++s) arpReleaseSlot(s);
}

// Whether a route's notes go to its arp. With a live output channel on, only if the arp follows it.
bool arpTakesRoute(uint16_t routeIndex) {
  const uint8_t slot = routes[routeIndex].arpSlot;
  if (!slot || slot > ARP_SLOTS) return false;
  return liveChannel[routeIndex] < 0 || arpSettings[slot - 1].followsLiveChannel;
}

// After routes change: release what the arps are sounding through the routes as they were, then
// start clean. The clock picks up arp routes appearing or going away.
void arpForgetAll() {
  for (uint8_t s = 0; s < ARP_SLOTS; ++s) {
    arpStop(s);
    arpSyncSide(s, true);
    memset(&arps[s], 0, sizeof(ArpRuntime));
    arps[s].pressure = 127; // full velocity until the keyboard sends pressure
  }
  memset(arpOff, 0, sizeof(arpOff)); // the default square's off lasts until routes change or power off
  memset(arpCcHeld, 0, sizeof(arpCcHeld));
}

// Called with each note the arp route lets through, in place of sending it.
void arpInput(uint16_t routeIndex, uint8_t note, uint8_t velocity, bool on) {
  const uint8_t slot = routes[routeIndex].arpSlot - 1;
  if (slot >= ARP_SLOTS) return;
  ArpRuntime &r = arps[slot];
  r.routeIndex = routeIndex;
  if (on) {
    if (r.hold && r.physicalCount == 0) memset(r.latched, 0, sizeof(r.latched)); // a new phrase replaces the held one
    if (r.physicalCount == 0 || r.pressCount == 0xFFFF) r.pressCount = 0;       // press order restarts with each phrase
    if (!r.physical[note]) ++r.physicalCount;
    r.physical[note] = true;
    r.latched[note] = true;
    r.velocity[note] = velocity;
    r.pressOrder[note] = ++r.pressCount;
    if (!r.running && !r.pendingStartUs && !arpOff[slot]) r.pendingStartUs = time_us_64() + ARP_CAPTURE_US;
  } else {
    if (r.physical[note] && r.physicalCount) --r.physicalCount;
    r.physical[note] = false;
    if (!r.hold) r.latched[note] = false;
    if (!arpHasNotes(r)) arpStop(slot);
  }
  arpSyncSide(slot);
}

void arpSetHold(uint8_t slot, bool hold) {
  if (slot >= ARP_SLOTS) return;
  ArpRuntime &r = arps[slot];
  if (r.hold == hold) return;
  r.hold = hold;
  if (!hold) {
    memcpy(r.latched, r.physical, sizeof(r.latched)); // only the keys still down keep playing
    if (!arpHasNotes(r)) arpStop(slot);
  }
  arpSyncSide(slot);
}

// The division square a note (type 1) or CC (type 2) triggers on this route's arp, -1 none.
int8_t arpSquareFor(const RouteData &rt, uint8_t inputDevice, uint8_t type, uint8_t channel, uint8_t number) {
  if (!rt.arpSlot || rt.arpSlot > ARP_SLOTS) return -1;
  const ArpSettings &a = arpSettings[rt.arpSlot - 1];
  const int8_t k = squareFor(a.squares, a.defaultTriggerType, a.defaultTriggerChannel, a.defaultTriggerNumber, type, channel, number);
  if (k < 0 || !routeAcceptsSource(rt, inputDevice, channel)) return -1;
  return k;
}

// The default square's trigger: the arp stops stepping, and the route plays the held notes straight,
// then it arpeggiates again. Held notes still feed it, so Bypass and Bass keep playing.
void arpToggle(uint8_t slot) {
  ArpRuntime &r = arps[slot];
  arpOff[slot] = !arpOff[slot];
  if (arpOff[slot]) {
    arpStop(slot);
  } else if (arpHasNotes(r) && !r.pendingStartUs) {
    r.pendingStartUs = time_us_64(); // starts like a fresh press: a new grid, or joins a running arp
  }
  arpSyncSide(slot); // the held notes go straight while it's off
}

void arpSquarePress(uint8_t slot, int8_t square, bool down) {
  if (square == ARP_SQUARES) { if (down) arpToggle(slot); return; }
  arpMomentary(slot, square, down);
}

// A division square pressed or released. The new division starts on its own next grid step.
void arpMomentary(uint8_t slot, uint8_t square, bool down) {
  ArpRuntime &r = arps[slot];
  uint8_t n = 0;
  for (uint8_t k = 0; k < r.momentCount; ++k) if (r.moment[k] != square) r.moment[n++] = r.moment[k];
  r.momentCount = n;
  if (down && r.momentCount < ARP_SQUARES) r.moment[r.momentCount++] = square;
  if (r.running) {
    const uint16_t div = fw::divisionPulses(arpCurrentDivision(slot));
    r.nextStepPulse = ((clockEngine.internalPulse() / div) + 1) * div;
  }
}

bool arpHoldMatches(const RouteData &rt, uint8_t inputDevice, uint8_t channel, uint8_t cc) {
  if (!rt.arpSlot || rt.arpSlot > ARP_SLOTS) return false;
  const ArpSettings &a = arpSettings[rt.arpSlot - 1];
  if (a.holdType != 2 || a.holdNumber != cc) return false;
  if (a.holdChannel <= 15 && a.holdChannel != channel) return false;
  return routeAcceptsSource(rt, inputDevice, channel);
}

void arpStep(uint8_t slot, uint64_t nowUs) {
  ArpRuntime &r = arps[slot];
  const ArpSettings &a = arpSettings[slot];
  arpReleaseActive(slot);
  if (r.routeIndex >= routeCount) return;
  // Scratch for one step, static since 1.120 so the 384 bytes are not on the stack under everything an arp note triggers (Echo, the
  // looper, Priority). arpStep runs only from serviceArps and nothing it calls comes back to it.
  static uint8_t notes[128];
  uint8_t n = 0;
  for (uint8_t note = 0; note < 128; ++note) if (arpSounding(r, note)) notes[n++] = note;
  if (n == 0) return;

  const uint8_t octaves = arpOctavesOf(a);
  const uint8_t mode = arpModeOf(a);
  auto play = [&](uint8_t note, uint8_t vel) {
    if (r.activeCount >= ARP_MAX_OUT) return;
    for (uint8_t k = 0; k < r.activeCount; ++k) if (r.active[k] == note) return;
    r.active[r.activeCount++] = note;
    sendRouteNote(r.routeIndex, routes[r.routeIndex], true, note, vel);
  };
  // Aftertouch velocity maps pressure to 33-100%, as ARPnMIDI's drum roll does.
  const uint8_t pressureVel = (uint8_t)map(r.pressure, 0, 127, 42, 127);
  auto velOf = [&](uint8_t note) -> uint8_t {
    if (a.aftertouchVelocity) return pressureVel;
    return a.velocity ? a.velocity : max<uint8_t>(1, r.velocity[note]);
  };
  // Pattern offsets can leave the key, so a Scale route snaps them up to the next scale note.
  const bool snap = routes[r.routeIndex].features & FEATURE_SCALE;
  auto playAt = [&](int16_t note, uint8_t vel) {
    if (note < 0 || note > 127) return;
    if (snap) note = scaleIndexToNote(scaleIndexAtOrAbove((uint8_t)note));
    if (note >= 0 && note <= 127) play((uint8_t)note, vel);
  };
  auto playAll = [&]() {
    for (uint8_t o = 0; o < octaves; ++o) {
      for (uint8_t i = 0; i < n; ++i) playAt(notes[i] + o * 12, velOf(notes[i]));
    }
  };

  const ArpToken *pattern = (mode >= ARP_PAT_UP_4STEP && mode <= ARP_PAT_CHORD_RUN) ? ARP_PATTERNS[mode - ARP_PAT_UP_4STEP] : nullptr;
  const ArpToken token = pattern ? pattern[r.patternStep % 16] : ArpToken{0, 0, 0};
  if (pattern && token.index == TOK_REST) {
    // a rest
  } else if (mode == ARP_DRUM || (pattern && token.index == TOK_ALL)) {
    playAll();
  } else if (mode >= ARP_AS_PLAYED) {
    // Each mode is an order of the held notes, played round; a full pass moves up an octave.
    static uint8_t seq[256]; // see notes above
    uint16_t len = 0;
    if (mode == ARP_AS_PLAYED) {
      for (uint8_t i = 0; i < n; ++i) seq[len++] = i;
      for (uint8_t i = 1; i < n; ++i) { // insertion sort by press order
        const uint8_t v = seq[i];
        uint8_t j = i;
        while (j > 0 && r.pressOrder[notes[seq[j - 1]]] > r.pressOrder[notes[v]]) { seq[j] = seq[j - 1]; --j; }
        seq[j] = v;
      }
    } else if (mode == ARP_CONVERGE || mode == ARP_DIVERGE) {
      for (uint8_t k = 0; k < n; ++k) seq[len++] = (k & 1) ? n - 1 - k / 2 : k / 2;
      if (mode == ARP_DIVERGE) for (uint8_t a2 = 0, b2 = n - 1; a2 < b2; ++a2, --b2) { const uint8_t t = seq[a2]; seq[a2] = seq[b2]; seq[b2] = t; }
    } else if (n == 1) {
      seq[len++] = 0;
    } else if (mode == ARP_THUMB) {
      for (uint8_t i = 1; i < n; ++i) { seq[len++] = 0; seq[len++] = i; }
    } else { // ARP_PINKY
      for (uint8_t i = 0; i < n - 1; ++i) { seq[len++] = i; seq[len++] = n - 1; }
    }
    const uint8_t idx = seq[r.sequenceStep % len];
    const uint8_t octave = (r.sequenceStep / len) % octaves;
    playAt(notes[idx] + octave * 12, velOf(notes[idx]));
  } else if (mode == ARP_PAT_FIFTH) {
    // Each held note then a fifth above it, through however many notes are held. ARPnMIDI's table
    // assumed 4 notes. The fifth is 4 scale positions up on a Scale route, so it stays in key,
    // otherwise a perfect fifth.
    const uint16_t len = n * 2;
    const uint16_t pos = r.sequenceStep % len;
    const uint8_t base = notes[pos / 2];
    const uint8_t octave = (r.sequenceStep / len) % octaves;
    int16_t note = base;
    if (pos & 1) note = snap ? scaleIndexToNote(scaleIndexAtOrAbove(base) + 4) : base + 7;
    playAt(note + octave * 12, velOf(base));
  } else if (pattern) {
    const uint8_t octave = (r.sequenceStep / n) % octaves;
    const uint8_t base = notes[token.index % n];
    playAt(base + token.semitone + (token.octave + octave) * 12, velOf(base));
  } else {
    const uint32_t phase = r.sequenceStep;
    uint8_t idx;
    if (n == 1) {
      idx = 0;
    } else if (mode == ARP_RANDOM) {
      idx = random(n);
    } else if (mode == ARP_DOWN) {
      idx = n - 1 - (phase % n);
    } else if (mode == ARP_UPDOWN1) {
      const uint8_t period = n * 2 - 2, pos = phase % period;
      idx = pos < n ? pos : period - pos;
    } else if (mode == ARP_UPDOWN2) {
      const uint8_t period = n * 2, pos = phase % period;
      idx = pos < n ? pos : period - 1 - pos;
    } else {
      idx = phase % n;
    }
    const uint8_t octave = (phase / n) % octaves;
    const uint16_t note = notes[idx] + octave * 12;
    if (note <= 127) play((uint8_t)note, velOf(notes[idx]));
  }
  flushPending();
  ++r.sequenceStep;
  r.patternStep = (r.patternStep + 1) % 16;

  const uint64_t stepUs = fw::divisionDurationUs(arpCurrentDivision(slot), clockEngine.bpm());
  const uint64_t gateUs = stepUs * arpGateOf(a) / 100;
  r.gateOffUs = nowUs + (gateUs > ARP_MIN_GATE_US ? gateUs : ARP_MIN_GATE_US);
}

void serviceArps() {
  CRUMB(64);
  const uint64_t now = time_us_64();
  static bool loopWasPlaying = false;
  const bool loopActive = looper.recording() || looper.recordingArmed() || looper.playing();
  if (!loopActive) loopGridPlanted = false;
  if (looper.playing() && !loopWasPlaying) { // a loop started from its top: that's the grid's one
    bool anyRunning = false;
    for (uint8_t s = 0; s < ARP_SLOTS; ++s) anyRunning = anyRunning || arps[s].running;
    if (!anyRunning && clockLeads()) clockEngine.start(now);
    loopGridPlanted = true;
  }
  loopWasPlaying = looper.playing();
  // The pulse count starts over at a tempo change (a take adopting its tempo) or an external Start. A running
  // arp's next step was a pulse count from before that, so it sat silent until the count caught up again, as
  // long as the arp had been running (1.85). It starts its grid over with the count instead.
  static uint32_t lastPulse = 0;
  const uint32_t pulseNow = clockEngine.internalPulse();
  if (pulseNow < lastPulse) {
    for (uint8_t s = 0; s < ARP_SLOTS; ++s) {
      if (!arps[s].running) continue;
      const uint16_t div = fw::divisionPulses(arpCurrentDivision(s));
      arps[s].nextStepPulse = ((pulseNow + div - 1) / div) * div;
    }
  }
  for (uint8_t s = 0; s < ARP_SLOTS; ++s) {
    ArpRuntime &r = arps[s];
    if (r.gateOffUs && now >= r.gateOffUs) {
      arpReleaseActive(s);
      flushPending();
    }
    if (r.pendingStartUs && now >= r.pendingStartUs) {
      r.pendingStartUs = 0;
      if (!arpHasNotes(r)) continue;
      const uint16_t div = fw::divisionPulses(arpCurrentDivision(s));
      // A fresh start restarts the master grid. Joining a running arp, or following another clock,
      // lines up with that grid's next step instead.
      if (!otherArpRunning(s) && clockLeads() && !(loopActive && loopGridPlanted)) clockEngine.start(now);
      if (loopActive) loopGridPlanted = true;
      const uint32_t pulse = clockEngine.internalPulse();
      r.nextStepPulse = ((pulse + div - 1) / div) * div;
      r.sequenceStep = 0;
      r.patternStep = 0;
      r.running = true;
    }
    if (!r.running) continue;
    if (!clockEngine.synchronizedAdvanceAllowed(now)) continue;
    const uint32_t pulse = clockEngine.internalPulse();
    // Swing (1.116): a step is due at its swung place, a little after its place on the straight grid, by the clock's position with its
    // fraction. The grid itself stays straight, so nothing builds up, and the clock is untouched. See src/swing.h, which tests this.
    // With swing off, the lines after this block are exactly as they were.
    const uint8_t swing = fw::swingClamp(arpSettings[s].swingPercent);
    if (swing) {
      const double position = clockEngine.pulsePosition(now);
      const uint32_t unit = arpSettings[s].swingBase ? 48 : 24;
      if (fw::swungDue(position, r.nextStepPulse, unit, swing)) {
        const uint16_t div = fw::divisionPulses(arpCurrentDivision(s));
        const uint32_t fired = r.nextStepPulse;
        arpStep(s, now);
        r.nextStepPulse = fw::swungNextStep(fired, div, position, pulse, unit, swing);
      }
      continue;
    }
    if (pulse >= r.nextStepPulse) {
      const uint16_t div = fw::divisionPulses(arpCurrentDivision(s));
      arpStep(s, now);
      // One step per pass. After a stall, skip ahead rather than burst through missed steps.
      r.nextStepPulse += div;
      if (pulse >= r.nextStepPulse) r.nextStepPulse = ((pulse / div) + 1) * div;
    }
  }
  lastPulse = clockEngine.internalPulse(); // after this pass's own restarts, which are already handled
}

// A note going into route i, once it's matched and not taken by a mapping: Scale and Chord, the
// arp (with Bypass and Bass), Mono Retrig, or straight out.
void routeNoteIn(uint16_t i, bool isNoteOn, uint8_t note, uint8_t velocity) {
  if (routes[i].features & (FEATURE_SCALE | FEATURE_AUTO_CHORD)) {
    // A Note Off releases exactly what its Note On played, even if the settings changed between.
    uint8_t outs[CHORD_MAX];
    uint8_t count;
    if (isNoteOn) {
      if (findHeldKey(i, note)) return; // already held (a repeat Note On), keep what's sounding
      count = notesForInput(routes[i], note, outs);
      if (count == 0) return;
    } else {
      HeldKey *h = findHeldKey(i, note);
      if (!h) return;
      count = h->count;
      memcpy(outs, h->out, count);
      h->used = false;
    }
    if (arpTakesRoute(i)) {
      if (isNoteOn) holdKey(i, note, outs, count);
      for (uint8_t k = 0; k < count; ++k) arpInput(i, outs[k], velocity, isNoteOn);
      return;
    }
    if (routes[i].flags2 & 0x01) {
      if (isNoteOn) holdKey(i, note, outs, count);
      handleMonoRetrigNote(i, routes[i], outs[0], velocity, isNoteOn);
      return;
    }
    for (uint8_t k = 0; k < count; ++k) {
      const uint8_t out = outs[k];
      if (heldOutSounding(i, out)) return; // another held key on this route already plays it
      sendRouteNote(i, routes[i], isNoteOn, out, isNoteOn ? velocity : 0);
      if (!isNoteOn) routeNoteFreeSlot(routeNoteTracks[i], out);
    }
    if (isNoteOn) holdKey(i, note, outs, count);
    return;
  }
  if (arpTakesRoute(i)) {
    arpInput(i, note, velocity, isNoteOn);
    return;
  }
  if (routes[i].flags2 & 0x01) {
    handleMonoRetrigNote(i, routes[i], note, velocity, isNoteOn);
  } else {
    sendRouteNote(i, routes[i], isNoteOn, note, velocity);
    // Without Mono Retrig there's no "silenced but still held" concept — every Note Off here
    // is a genuine release, so it's always correct (and necessary, to avoid leaking a slot per
    // distinct note ever played) to free the Round Robin channel-memory slot now.
    if (!isNoteOn) routeNoteFreeSlot(routeNoteTracks[i], note);
  }
}

// The inputHeld code of an input, and the input of a code. A USB Host input is its slot, 1-7.
uint8_t heldCodeFor(uint8_t inputDevice) {
  return inputDevice == DEV_HOST ? currentHostPort : inputDevice == DEV_TRS2 ? 0x80 : inputDevice == DEV_USB ? 0x81 : 0x82;
}

uint8_t heldDeviceFor(uint8_t code) {
  return code == 0x82 ? DEV_TRS : code == 0x81 ? DEV_USB : code == 0x80 ? DEV_TRS2 : DEV_HOST;
}

// Called for every note that reaches the routes: a Note On adds the key, a Note Off removes it.
void heldDispUpdate(uint8_t inputDevice, uint8_t channel, uint8_t note, bool isNoteOn, uint8_t velocity, bool launchpadPad, int16_t skipRoute) {
  const uint8_t dev = heldCodeFor(inputDevice);
  for (uint8_t k = 0; k < heldDispCount; ++k) {
    if (heldDisp[k].ch != channel || heldDisp[k].note != note || heldDisp[k].dev != dev) continue;
    if (isNoteOn) { heldDisp[k].vel = velocity; return; }
    heldDisp[k] = heldDisp[--heldDispCount];
    return;
  }
  if (!isNoteOn || heldDispCount >= HELD_DISP_MAX) return;
  heldDisp[heldDispCount++] = HeldRec{channel, note, dev, velocity, (uint8_t)((launchpadPad ? 0x80 : 0) | (skipRoute >= 0 ? (skipRoute + 1) & 0x7F : 0))};
}

// A key's Note Off or Note On again, through one route only. Not a new press: no actions, division squares, echo or stutter
// triggers, parameter locks or loop recording, and nothing goes to unrouted ports.
bool noteMapHasKey(uint16_t routeIndex, uint8_t note) {
  if (!(routes[routeIndex].features & FEATURE_NOTE_TO_CC)) return false;
  for (uint8_t e = 0; e < MAP_ENTRIES; ++e) if (noteMap[e].sourcePlusOne == note + 1) return true;
  return false;
}

// Plays every key held right now through one route, as Note Offs (on false) or as Note Ons with the velocity they were played
// with. A live channel or octave change on the route releases what is held where it started, the real Note Off a device
// that ignores All Notes Off needs, then starts it again where the route now sends it, with the key still down (1.106).
void routeReplayHeld(uint16_t routeIndex, bool on) {
  const bool outerSwallowed = noteOffSwallowed;
  const uint16_t outerPort = edgeLaunchpadPort;
  const int16_t outerSkip = edgeSkipRoute;
  const uint8_t outerHost = currentHostPort;
  for (uint8_t k = 0; k < heldDispCount; ++k) {
    const HeldRec h = heldDisp[k];
    CRUMB(20 + (k & 0x1F));
    const uint8_t device = heldDeviceFor(h.dev);
    if (device == DEV_HOST) currentHostPort = h.dev;
    noteOffSwallowed = false;
    edgeLaunchpadPort = (h.extra & 0x80) ? sourcePort(device) : 0;
    edgeSkipRoute = (h.extra & 0x7F) ? (int16_t)(h.extra & 0x7F) - 1 : -1;
    edgeOnlyRoute = (int16_t)routeIndex;
    replayingHeld = true;
    dispatchNoteEvent(device, h.ch, on, h.note, on ? h.vel : 0);
    replayingHeld = false;
    edgeOnlyRoute = -1;
  }
  noteOffSwallowed = outerSwallowed;
  edgeLaunchpadPort = outerPort;
  edgeSkipRoute = outerSkip;
  currentHostPort = outerHost;
}

void dispatchNoteEvent(uint8_t inputDevice, uint8_t channel, bool isNoteOn, uint8_t rawNote, uint8_t velocity) {
  CRUMB(replayingHeld ? 4 : 3);
  bool matchedAny = false;
  bool matchedLooperRoute = false; // a route whose own notes these are, with its Looper switch on
  for (uint16_t i = 0; i < routeCount; ++i) {
    if ((int16_t)i == edgeSkipRoute) continue;
    if (edgeOnlyRoute >= 0 && (int16_t)i != edgeOnlyRoute) continue;
    const uint8_t note = rawNote;
    launchpadExcludePorts = (routes[i].features & FEATURE_LAUNCHPAD) ? edgeLaunchpadPort : 0;
    const int8_t square = arpSquareFor(routes[i], inputDevice, 1, channel, rawNote);
    if (square >= 0) { // a division trigger, it doesn't pass through
      matchedAny = true;
      if (replayingHeld) continue;
      // Recorded like the route's own notes, so loop playback changes the division again.
      if (!routeLooperOff(routes[i])) matchedLooperRoute = true;
      if (!noteOffSwallowed) arpSquarePress(routes[i].arpSlot - 1, square, isNoteOn);
      continue;
    }
    const int8_t stutterSquare = stutterSquareFor(i, inputDevice, 1, channel, rawNote);
    if (stutterSquare >= 0) {
      matchedAny = true;
      if (replayingHeld) continue;
      if (!noteOffSwallowed) stutterPress(stutterSquare, isNoteOn);
      continue;
    }
    const int8_t echoSquare = echoSquareFor(i, inputDevice, 1, channel, rawNote);
    if (echoSquare >= 0) {
      matchedAny = true;
      if (replayingHeld) continue;
      if (!noteOffSwallowed) echoPress(echoSquare, isNoteOn);
      continue;
    }
    if (routeMatches(routes[i], inputDevice, channel, MK_NOTE, note)) {
      matchedAny = true;
      if (replayingHeld) { // a held key played again: the music, not a press
        if (!noteMapHasKey(i, note)) routeNoteIn(i, isNoteOn, note, velocity);
        continue;
      }
      // A note a Note to Feature mapping consumes is a control press, not music: recording it would
      // make loop playback fire that action again from inside the looper.
      if (handleNoteMap(i, isNoteOn, note, velocity)) continue;
      if (!routeLooperOff(routes[i])) matchedLooperRoute = true;
      if (noteOffSwallowed) continue; // still recorded below, but the route keeps what the other owner holds
      if (i == plockRouteIdx) plockNote(inputDevice, channel, isNoteOn, note);
      if (!beforeRouteTap(i, isNoteOn, note, velocity)) routeNoteIn(i, isNoteOn, note, velocity);
    }
  }
  launchpadExcludePorts = 0;
  flushPending();
  if (replayingHeld) return;

  if (!matchedAny) {
    if (!noteOffSwallowed) applyModeDefault(inputDevice, isNoteOn ? 0x90 : 0x80, channel, rawNote, velocity, 3);
  } else {
    // still count as "seen" on the input side for the IN LED even if fully consumed by routes
    if (inputDevice == DEV_USB) noteActivity(ledUsb); else noteActivity(ledIn);
  }

  // The looper's input-side capture (1.48): a route whose own notes these are and whose Looper
  // switch is on, or nothing routed it at all and Loop Unrouted Channels is on. A note that only
  // triggered a square, Launchpad button or Break Off a Quad redirect isn't "this route's notes",
  // so it's neither captured here nor counted as unrouted (the quad's own recursive dispatch
  // makes that call for itself).
  if (!looperEmitting && looperRecordsInputs() &&
      (matchedLooperRoute || (!matchedAny && !looperSettings.loopUnroutedOff))) {
    looperCapture((uint16_t)((inputDevice << 8) | (inputDevice == DEV_HOST ? currentHostPort : 0)),
                  (isNoteOn ? 0x90 : 0x80) | channel, rawNote, isNoteOn ? velocity : 0);
  }
  // Recording what goes out, a note no route matched went out by the Main Mode above, which the looper never heard: with no
  // routes it waited armed forever. Recording after the routes records everything sent, on the ports the mode sent it to.
  if (!looperEmitting && looperRecordsOutputs() && !matchedAny && !noteOffSwallowed) {
    const uint16_t mask = modeDefaultPorts(inputDevice);
    if (mask) looperCapture(mask, (isNoteOn ? 0x90 : 0x80) | channel, rawNote, isNoteOn ? velocity : 0);
  }
}

void processIncomingEvent(uint8_t inputDevice, uint8_t statusHi, uint8_t channel, uint8_t data1, uint8_t data2, uint8_t len) {
  CRUMB(2);
  MsgKind kind;
  uint8_t number = 0;
  switch (statusHi) {
    case 0x80: case 0x90: kind = MK_NOTE; number = data1; break;
    case 0xA0: kind = MK_POLY_AT; number = data1; break;
    case 0xB0: kind = MK_CC; number = data1; break;
    case 0xC0: kind = MK_PC; break;
    case 0xD0: kind = MK_CHAN_PRESSURE; break;
    case 0xE0: kind = MK_PITCH; break;
    default: return; // system common/realtime bytes never reach here
  }

  bool isNoteOn = (kind == MK_NOTE) && (statusHi == 0x90 && data2 > 0);
  if (kind == MK_NOTE) lastMusicMs = millis();
  if (kind == MK_NOTE && !looperEmitting) {
    inputHeld[channel & 15][data1 & 127] = !isNoteOn ? 0 :
      (inputDevice == DEV_HOST ? currentHostPort : inputDevice == DEV_TRS2 ? 0x80 : inputDevice == DEV_USB ? 0x81 : 0x82);
  }

  // A Launchpad's grid and side buttons are translated here, at the input edge, before Learn, the
  // Octave buttons, the looper or any route sees them: everything downstream gets real drum pad
  // notes as if a normal controller sent them, and each press is translated exactly once. Loop
  // playback of recorded inputs is already translated, so it skips this.
  uint16_t lpPort = 0;
  int16_t lpSkipRoute = -1;
  if (kind == MK_NOTE && !looperEmitting) {
    int16_t lp = -1;
    for (uint16_t i = 0; i < routeCount; ++i) {
      if ((routes[i].features & FEATURE_LAUNCHPAD) && routeAcceptsSource(routes[i], inputDevice, channel)) { lp = i; break; }
    }
    if (lp >= 0) {
      const uint16_t port = sourcePort(inputDevice);
      lpChannel = channel;
      launchpadLearnPort(port, lp);
      const uint8_t side = launchpadSideButton(number);
      // A mapped side button with a custom color lights with that, otherwise the channel's color.
      const uint8_t litColor = (side < LAUNCHPAD_BUTTONS && lpActions[side].c) ? lpActions[side].c : launchpadChannelColor(channel);
      if (side < LAUNCHPAD_BUTTONS) {
        lpButtonInput(lp, side, isNoteOn, channel, litColor);
        return;
      }
      sendToOutputs(port, isNoteOn ? 0x90 : 0x80, channel, number, isNoteOn ? litColor : 0, 3);
      if (side != 0xFF) return;
      const uint8_t grid = launchpadGridNote(number);
      if (grid != LP_NOT_GRID) {
        lpPort = port;
        const int16_t quadNote = quadRemap(routes[lp], grid);
        if (quadNote >= 0) { // arrives fresh on its own channel, past the route that broke it off
          channel = quadChannel(routes[lp]);
          lpSkipRoute = lp;
          number = data1 = (uint8_t)quadNote;
        } else {
          number = data1 = grid;
        }
      }
    }
  }

  if (captureLearnOrTap(inputDevice, kind, isNoteOn, channel, data1, data2)) return;

  // Octave Up/Down (front button): substitute the shifted note number before anything else sees
  // it, so route matching/aftertouch tracking/dispatch all agree on the same (possibly transposed)
  // note. Gated on the button action itself, not just currentOctaveShift != 0 — a note held from
  // before the shift engages still needs to be tracked here, so a later shift change can find and
  // retrigger it (see retriggerHeldNotesForShiftChange).
  // Loop playback of recorded inputs was recorded after this shift already.
  if (kind == MK_NOTE && !looperEmitting && octaveShiftActionActive() && octaveShiftMatchesChannel(channel)) {
    if (isNoteOn) {
      int16_t shifted = (int16_t)number + currentOctaveShift;
      if (shifted < 0 || shifted > 127) {
        octaveHeldShiftedNote[channel][number] = 0xFF; // out of range: not sounding
        return; // doesn't pass, same as route transpose
      }
      octaveHeldShiftedNote[channel][number] = (uint8_t)shifted;
      octaveHeldVelocity[channel][number] = data2;
      octaveHeldInputDevice[channel][number] = inputDevice;
      number = (uint8_t)shifted;
      data1 = (uint8_t)shifted;
    } else {
      // Release whatever shifted pitch this original note is CURRENTLY sounding as, not whatever
      // the live shift would recompute to — those can differ if the shift changed while the note
      // was held (retriggerHeldNotesForShiftChange already re-pointed this entry at that pitch).
      uint8_t shiftedNote = octaveHeldShiftedNote[channel][number];
      octaveHeldShiftedNote[channel][number] = 0xFF;
      if (shiftedNote == 0xFF) return; // wasn't actually sounding (e.g. was out of range when pressed) — nothing to release
      number = shiftedNote;
      data1 = shiftedNote;
    }
  }

  // Note Delete (1.66): the user's notes erase from the loop instead of playing.
  if (kind == MK_NOTE && !looperEmitting) {
    if (isNoteOn ? (noteDeleteActive() && noteDeleteKeyPress(inputDevice, channel, number, lpSkipRoute))
                 : noteDeleteKeyRelease(inputDevice, channel, number)) return;
  }

  // Keep the note-hold stack (used for poly aftertouch -> CC priority, see noteStacks above) in
  // sync with real Note On/Off and poly aftertouch traffic — but only when some route actually
  // needs it (see anyAftertouchMapRoutes above), so this rare feature costs nothing on every
  // Note/aftertouch message when nobody's using it.
  if (anyAftertouchMapRoutes && (kind == MK_NOTE || kind == MK_POLY_AT)) {
    NoteHoldStack &stack = noteStackFor(inputDevice, channel);
    if (kind == MK_NOTE) {
      uint8_t before = stack.count ? stack.notes[stack.count - 1] : 0xFF;
      if (isNoteOn) noteStackOn(stack, number); else noteStackOff(stack, number);
      uint8_t after = stack.count ? stack.notes[stack.count - 1] : 0xFF;
      if (after != before) emitAftertouchMapUpdate(inputDevice, channel, stack);
    } else {
      noteStackSetPressure(stack, number, data2);
    }
  }

  if (kind == MK_NOTE) {
    // A note held by you and by the loop is held until both let go (1.77).
    uint8_t &owners = noteOwners[channel & 15][number & 127];
    if (!looperEmitting) {
      if (isNoteOn ? owners != 0 : owners == 0) ++(isNoteOn ? perfRepeatOn : perfStrayOff);
      owners = isNoteOn ? 1 : 0;
      if (!isNoteOn && looperCaptureInputs()) loopHeldForget(channel, number); // what an overdub starts with is what's held
    }
    // A note held in an overdub for the whole loop or longer is held everywhere in it, so when you let go the loop
    // takes it over from you right there, instead of staying quiet until it comes round again (1.90).
    if (!looperEmitting && !isNoteOn && looperCaptureInputs() && looper.overdubbing()) {
      const uint16_t holdTag = (uint16_t)((inputDevice << 8) | (inputDevice == DEV_HOST ? currentHostPort : 0));
      if (looper.pendingHoldWholeLoop(channel, number, holdTag, time_us_64()) && !loopSoundingHas(channel, number) && loopSoundingCount < 96) {
        loopSounding[loopSoundingCount++] = LoopSounding{holdTag, channel, number, 1, 0};
      }
    }
    const bool outerSwallowed = noteOffSwallowed; // an action that runs from inside can play loop notes
    // Your Note Off waits for the loop only when the loop plays back through the routes, where the route holds the note for you
    // both. A loop recorded after the routes plays straight to the ports and never sends the route its own Note Off, so holding
    // yours back left the route, and an arp, holding the note forever (2.37).
    noteOffSwallowed = !isNoteOn && (looperEmitting ? owners != 0 : (loopTagsAreInputs && loopSoundingHas(channel, number)));
    edgeLaunchpadPort = lpPort;
    edgeSkipRoute = lpSkipRoute;
    if (!looperEmitting) heldDispUpdate(inputDevice, channel, number, isNoteOn, data2, lpPort != 0, lpSkipRoute);
    dispatchNoteEvent(inputDevice, channel, isNoteOn, number, data2);
    noteOffSwallowed = outerSwallowed;
    edgeLaunchpadPort = 0;
    edgeSkipRoute = -1;
    return;
  }

  bool matchedAny = false;
  bool matchedLooperRoute = false; // a CC that's this route's own (passed, a division square, Hold), Looper switch on
  bool pressureForLoop = false;    // pressure an arp takes its velocity from, on a route with its Looper switch on
  for (uint16_t i = 0; i < routeCount; ++i) {
    if (kind == MK_CC && (routes[i].features & FEATURE_LAUNCHPAD) && number >= LP_TOP_BUTTON_CC && number < LP_TOP_BUTTON_CC + 8) {
      const uint8_t button = number - LP_TOP_BUTTON_CC;
      if (routeAcceptsSource(routes[i], inputDevice, channel)) {
        lpChannel = channel;
        launchpadLearnPort(sourcePort(inputDevice), i);
        // A mapped top button with a custom color (1.48) lights with that instead of echoing the
        // Launchpad's own CC value back.
        const bool acts = lpActions[button].type != ACT_NONE;
        lpButtonInput(acts ? i : 0xFFFF, button, data2 > 0, channel, lpActions[button].c ? lpActions[button].c : data2);
        if (acts) {
          matchedAny = true;
          flushPending();
          continue;
        }
        // Off: its CC goes on to the route's other features, a Stutter square, CC to Feature.
      } else {
        continue;
      }
    }
    if (kind == MK_CC && handleCcMap(i, inputDevice, channel, number, data2)) {
      matchedAny = true;
      continue;
    }
    if (kind == MK_CC) {
      const int8_t square = arpSquareFor(routes[i], inputDevice, 2, channel, number);
      if (square >= 0) {
        matchedAny = true;
        if (!routeLooperOff(routes[i])) matchedLooperRoute = true;
        const uint8_t slot = routes[i].arpSlot - 1;
        const bool down = data2 >= 64;
        if (down != arpCcHeld[slot][square]) arpSquarePress(slot, square, down); // once per press
        arpCcHeld[slot][square] = down;
        continue;
      }
      const int8_t stutterSquare = stutterSquareFor(i, inputDevice, 2, channel, number);
      if (stutterSquare >= 0) {
        matchedAny = true;
        const bool down = data2 >= 64;
        if (down != stutterCcHeld[stutterSquare]) stutterPress(stutterSquare, down);
        stutterCcHeld[stutterSquare] = down;
        continue;
      }
      const int8_t echoSquare = echoSquareFor(i, inputDevice, 2, channel, number);
      if (echoSquare >= 0) {
        matchedAny = true;
        const bool down = data2 >= 64;
        if (down != echoCcHeld[echoSquare]) echoPress(echoSquare, down); // once per press and release
        echoCcHeld[echoSquare] = down;
        continue;
      }
    }
    // Aftertouch velocity follows channel pressure (value in the first data byte) or poly aftertouch
    // (second byte), whichever the controller sends. Pads often send poly. Both still pass through below.
    if ((kind == MK_CHAN_PRESSURE || kind == MK_POLY_AT) && routes[i].arpSlot && routes[i].arpSlot <= ARP_SLOTS &&
        arpSettings[routes[i].arpSlot - 1].aftertouchVelocity && routeAcceptsSource(routes[i], inputDevice, channel)) {
      arps[routes[i].arpSlot - 1].pressure = kind == MK_POLY_AT ? data2 : data1;
      if (!routeLooperOff(routes[i])) pressureForLoop = true;
      // Aftertouch Lite (2.17): the arp uses the pressure up. It doesn't go out of this route, and it counts as taken, so it doesn't
      // fall through to the unrouted rule either. The sound module never sees it.
      if (arpSettings[routes[i].arpSlot - 1].aftertouchVelocity == 2) {
        matchedAny = true;
        continue;
      }
    }
    if (kind == MK_CC && arpHoldMatches(routes[i], inputDevice, channel, number)) {
      matchedAny = true;
      if (!routeLooperOff(routes[i])) matchedLooperRoute = true;
      arpSetHold(routes[i].arpSlot - 1, data2 >= 64);
      continue;
    }
    if (routeMatches(routes[i], inputDevice, channel, kind, number)) {
      matchedAny = true;
      if ((kind == MK_CC || kind == MK_PITCH || kind == MK_CHAN_PRESSURE || kind == MK_POLY_AT) && !routeLooperOff(routes[i])) matchedLooperRoute = true;
      if (kind == MK_CC && i == plockRouteIdx) {
        if (looperEmitting) plockLast[number & 0x7F] = data2; // loop playback isn't locked to the keys
        else plockCapture(number, data2);
      }
      applyRouteOutput(routes[i], inputDevice, channel, kind, number, statusHi, data1, data2);
    }
  }
  flushPending();

  if (!matchedAny) {
    applyModeDefault(inputDevice, statusHi, channel, data1, data2, len);
  } else {
    // still count as "seen" on the input side for the IN LED even if fully consumed by routes
    if (inputDevice == DEV_USB) noteActivity(ledUsb); else noteActivity(ledIn);
  }

  // Pitch bend and pressure on the input side, the same rule as notes (2.28).
  const bool bendPressure = kind == MK_PITCH || kind == MK_CHAN_PRESSURE || kind == MK_POLY_AT;
  const bool bendPressureIn = bendPressure && !looperSettings.recordCcsOff && !looperEmitting && looperRecordsInputs() &&
                              (matchedLooperRoute || (!matchedAny && !looperSettings.loopUnroutedOff));
  if (bendPressureIn) {
    looperCaptureBendPressure((uint16_t)((inputDevice << 8) | (inputDevice == DEV_HOST ? currentHostPort : 0)), statusHi, channel, data1, data2);
  }
  if (bendPressure && !looperEmitting && looperRecordsOutputs() && !matchedAny) { // unrouted, on the output side
    const uint16_t mask = modeDefaultPorts(inputDevice);
    if (mask) looperCaptureBendPressure(mask, statusHi, channel, data1, data2);
  }
  // The pressure an arp's velocity follows is kept with the take, so the loop plays those velocities (1.87), when the rule above
  // didn't take it already (Aftertouch Lite uses it up, so no route passes it).
  if (pressureForLoop && !bendPressureIn && !looperEmitting && looperRecordsInputs()) {
    looperCapturePressure((uint16_t)((inputDevice << 8) | (inputDevice == DEV_HOST ? currentHostPort : 0)),
                          statusHi | channel, kind == MK_POLY_AT ? number : 0, kind == MK_POLY_AT ? data2 : data1);
  }

  // The looper's input-side CC capture, the same rule as notes (see dispatchNoteEvent).
  if (kind == MK_CC && !looperEmitting && looperRecordsInputs() &&
      (matchedLooperRoute || (!matchedAny && !looperSettings.loopUnroutedOff))) {
    looperCaptureCc((uint16_t)((inputDevice << 8) | (inputDevice == DEV_HOST ? currentHostPort : 0)), channel, number, data2);
  }
  // An unrouted CC on the output side, the same rule as unrouted notes (see dispatchNoteEvent).
  if (kind == MK_CC && !looperEmitting && looperRecordsOutputs() && !matchedAny) {
    const uint16_t mask = modeDefaultPorts(inputDevice);
    if (mask) looperCaptureCc(mask, channel, number, data2);
  }
}

// Shared by Sysex, System Common, and System Realtime — none of them are channel-addressed, so
// there's no per-channel dedup table the way Note/CC/etc get; the last matching route's outDevice
// simply wins as the destination, same idea as route-order priority elsewhere, just resolved once
// up front instead of per-message via upsertPending.
uint16_t resolveDestination(uint8_t inputDevice, MsgKind kind) {
  bool matchedAny = false;
  uint16_t chosen = 0;
  for (uint16_t i = 0; i < routeCount; ++i) {
    if (routeMatches(routes[i], inputDevice, 0, kind, 0)) {
      matchedAny = true;
      chosen = routeOutputPorts(routes[i]);
    }
  }
  return matchedAny ? chosen : modeDefaultPorts(inputDevice);
}

// System Common (0xF1-0xF7 minus sysex framing) and System Realtime (0xF8-0xFF, split into Clock
// vs. everything else) carry no channel nibble and no note/cc number, so — unlike Note/CC/etc —
// they never go through applyRouteOutput's per-channel PendingMsg/dedup machinery, just straight to
// whichever physical port(s) resolveDestination() lands on, mirroring exactly how Sysex is already
// handled. The message kind is inferred from the status byte itself so every call site can just
// pass the raw byte through without also having to classify it themselves.
void forwardCommonOrRealtime(uint8_t inputDevice, uint8_t statusByte, uint8_t data1, uint8_t data2, uint8_t len) {
  if (!acceptClockMessage(inputDevice, statusByte)) return;
  MsgKind kind;
  if (statusByte == 0xF8) kind = MK_CLOCK;
  else if (statusByte >= 0xF8) kind = MK_REALTIME;
  else kind = MK_COMMON;
  sendToOutputs(resolveDestination(inputDevice, kind), statusByte, 0, data1, data2, len);
}

// ============================================================================================
// SysEx assembly: peek first two data bytes to tell "our command" apart from arbitrary sysex,
// which is streamed straight through to its resolved destination instead of being buffered (a
// synth patch dump can be far bigger than we want to hold in RAM).
// ============================================================================================
void handleSysexCommand(uint8_t sourcePort, const uint8_t *cmdBuf, uint8_t cmdLen);

// activity: real musical data (routed/forwarded SysEx, a mapped Transport action) lights the LED.
// Patchling's own protocol replies (ACKs, the background status poll every 2 s, route reads) don't
// count — they aren't something the player did, lighting the LED for them would be noise.
void usbSysexByte(UsbOutSysexAccum &accum, uint8_t b, bool activity) {
  accum.buf[accum.len++] = b;
  if (b == 0xF7) {
    uint8_t cin = 0x04 + accum.len;
    uint8_t pkt[4] = {cin, 0, 0, 0};
    for (uint8_t i = 0; i < accum.len; ++i) pkt[1 + i] = accum.buf[i];
    usbSend(pkt);
    accum.len = 0;
    if (activity) noteActivity(ledUsb);
    return;
  }
  if (accum.len == 3) {
    uint8_t pkt[4] = {0x04, accum.buf[0], accum.buf[1], accum.buf[2]};
    usbSend(pkt);
    accum.len = 0;
    if (activity) noteActivity(ledUsb);
  }
}

// Same chunking as usbSysexByte, into link frames for the sidecar. Each finished packet goes to
// every port in ports.
void linkSysexByte(UsbOutSysexAccum &accum, const uint8_t *ports, uint8_t portCount, uint8_t b) {
  accum.buf[accum.len++] = b;
  if (b != 0xF7 && accum.len < 3) return;
  uint8_t pkt[4] = {(uint8_t)(b == 0xF7 ? 0x04 + accum.len : 0x04), 0, 0, 0};
  for (uint8_t i = 0; i < accum.len; ++i) pkt[1 + i] = accum.buf[i];
  for (uint8_t i = 0; i < portCount; ++i) linkSend(ports[i], pkt);
  accum.len = 0;
}

void forwardSysexByte(uint8_t fromInputDevice, uint16_t destPorts, uint8_t b) {
  // Genuinely forwarded SysEx, from whichever input it came in on — never our own protocol bytes,
  // those never reach here (feedSysexByte only calls this once a message is classified FORWARDING).
  noteActivity(fromInputDevice == DEV_USB ? ledUsb : ledIn);
  if (destPorts & PORT_TRS) {
    trsSend(&b, 1);
    noteActivity(ledOut);
  }
  if (destPorts & PORT_USB) usbSysexByte(usbOutFrom[fromInputDevice], b);
  uint8_t ports[LINK_PORTS_MAX];
  uint8_t n = linkPortsFor(destPorts, ports);
  if (n) {
    linkSysexByte(linkOutFrom[fromInputDevice], ports, n, b);
    noteActivity(ledOut);
  }
}

void feedSysexByte(uint8_t inputDevice, SysexState &s, uint8_t b) {
  if (b == 0xF0) {
    s.phase = SysexState::PEEK1;
    s.cmdLen = 0;
    return;
  }

  if (b == 0xF7) {
    if (s.phase == SysexState::OURS) {
      handleSysexCommand(inputDevice, s.cmdBuf, s.cmdLen);
    } else if (s.phase == SysexState::FORWARDING) {
      forwardSysexByte(inputDevice, s.fwdPorts, b);
    } else if (s.phase == SysexState::PEEK1) {
      // F0 F7 — empty/malformed message, still forward transparently
      s.fwdPorts = resolveDestination(inputDevice, MK_SYSEX);
      forwardSysexByte(inputDevice, s.fwdPorts, 0xF0);
      forwardSysexByte(inputDevice, s.fwdPorts, b);
    } else if (s.phase == SysexState::PEEK2) {
      s.fwdPorts = resolveDestination(inputDevice, MK_SYSEX);
      forwardSysexByte(inputDevice, s.fwdPorts, 0xF0);
      forwardSysexByte(inputDevice, s.fwdPorts, 0x7D);
      forwardSysexByte(inputDevice, s.fwdPorts, b);
    }
    s.phase = SysexState::IDLE;
    return;
  }

  if (b & 0x80) {
    // any other new status byte aborts the sysex per spec; caller re-handles it as normal status
    s.phase = SysexState::IDLE;
    return;
  }

  switch (s.phase) {
    case SysexState::PEEK1:
      if (b == SYSEX_MFR_ID) {
        s.phase = SysexState::PEEK2;
      } else {
        s.fwdPorts = resolveDestination(inputDevice, MK_SYSEX);
        forwardSysexByte(inputDevice, s.fwdPorts, 0xF0);
        forwardSysexByte(inputDevice, s.fwdPorts, b);
        s.phase = SysexState::FORWARDING;
      }
      break;
    case SysexState::PEEK2:
      if (b == SYSEX_DEVICE_ID) {
        s.phase = SysexState::OURS;
        s.cmdLen = 0;
      } else {
        s.fwdPorts = resolveDestination(inputDevice, MK_SYSEX);
        forwardSysexByte(inputDevice, s.fwdPorts, 0xF0);
        forwardSysexByte(inputDevice, s.fwdPorts, SYSEX_MFR_ID);
        forwardSysexByte(inputDevice, s.fwdPorts, b);
        s.phase = SysexState::FORWARDING;
      }
      break;
    case SysexState::OURS:
      if (s.cmdLen < sizeof(s.cmdBuf)) s.cmdBuf[s.cmdLen++] = b;
      break;
    case SysexState::FORWARDING:
      forwardSysexByte(inputDevice, s.fwdPorts, b);
      break;
    default:
      break; // stray data byte outside a sysex message; ignore
  }
}

// ============================================================================================
// Cable tester (2.9, protocol 13). Patchling's Tester box. While it is on the TRS/DIN jacks belong to it: the
// unit sends a steady stream of 6-byte frames (F0 7D 4D 49 number F7) out of TRS/DIN, a cable carries them back
// in, and every 10 ms the share that arrived whole becomes one sample, 100 for all of it. Nothing that arrives on
// TRS/DIN is routed and nothing routed goes out of TRS/DIN. Patchling pings over USB every 20 ms, each ping
// answers with the samples since the last one, and Patchling judges USB from how the answers come back.
// The light: green, yellow for a short glitch (a broken byte or under 50 ms lost), red for 50 ms or more lost on
// TRS/DIN, a ping that has not come for 300 ms, or Patchling saying USB is red. A yellow holds for 2 seconds. A red stays until the test starts over.
// No frame in the first 300 ms flags no cable, and the first frame after that starts the test over. A cable
// found once and then lost is a red, never the no-cable flag again. The first 250 ms after a cable is found
// count nothing against it. Stopped by Patchling (its box closed, or Patchling connecting fresh) or a power cycle. Frames are always
// written whole, so a stop never leaves half a message on the wire.
// ============================================================================================
constexpr uint32_t TESTER_BUCKET_US = 10000;
constexpr uint8_t TESTER_FRAME_BYTES = 6;
constexpr uint8_t TESTER_RED_FRAMES = 26;        // 50 ms of frames at 31250 baud, 1.92 ms each
constexpr uint16_t TESTER_SILENT_RED_BYTES = TESTER_RED_FRAMES * TESTER_FRAME_BYTES; // sent with nothing back
constexpr uint32_t TESTER_CABLE_CHECK_MS = 300;
constexpr uint32_t TESTER_HOLD_MS = 2000;
constexpr uint32_t TESTER_USB_LOST_MS = 300;
constexpr uint32_t TESTER_DRAIN_MS = 30;
constexpr uint32_t TESTER_SETTLE_MS = 250;
constexpr uint8_t TESTER_SAMPLE_RING = 64;
constexpr uint8_t TESTER_SAMPLES_PER_REPLY = 40;
enum : uint8_t { TESTER_LIGHT_OFF = 0, TESTER_LIGHT_GREEN = 1, TESTER_LIGHT_YELLOW = 2, TESTER_LIGHT_RED = 3 };

uint32_t testerStartMs = 0;
bool testerCableSeen = false;
bool testerNoCable = false;     // nothing came back in the first 300 ms, Patchling asks for a cable and Restart
uint8_t testerTxSeq = 0;
uint8_t testerTxPos = TESTER_FRAME_BYTES; // TESTER_FRAME_BYTES: no frame being written
uint8_t testerRxPos = 0;        // bytes of the frame being received so far
uint8_t testerRxSeq = 0;        // the last whole frame's number
uint8_t testerRxNum = 0;        // the number of the frame being received
bool testerRxHaveSeq = false;   // the last whole frame's number is known
uint16_t testerSentSinceGood = 0; // bytes written since the last whole frame came back
uint32_t testerBucketUs = 0;
uint16_t testerBucketGood = 0;  // bytes in whole frames this bucket
uint16_t testerBucketLost = 0;  // broken bytes and the bytes of missing frames this bucket
uint8_t testerSamples[TESTER_SAMPLE_RING];
uint8_t testerSampleHead = 0, testerSampleCount = 0;
uint32_t testerYellowUntilMs = 0;
bool testerRedLatched = false; // a red is a bad cable, it stays until the test starts over
uint32_t testerLastPingMs = 0;
uint32_t testerSettleUntilMs = 0; // a plug going in rattles, nothing counts against the cable until then
bool testerRestarted = false;     // started over since the last ping, Patchling clears its graphs

bool testerSettling() { return (int32_t)(testerSettleUntilMs - millis()) > 0; }
void testerYellow() { if (!testerSettling()) testerYellowUntilMs = millis() + TESTER_HOLD_MS; }
void testerRed() { if (!testerSettling()) testerRedLatched = true; }

void testerReset() {
  testerRestarted = true;
  testerStartMs = millis();
  testerLastPingMs = testerStartMs;
  testerCableSeen = false;
  testerNoCable = false;
  testerRxPos = 0;
  testerRxHaveSeq = false;
  testerSentSinceGood = 0;
  testerBucketUs = micros();
  testerBucketGood = testerBucketLost = 0;
  testerSampleHead = testerSampleCount = 0;
  testerYellowUntilMs = testerStartMs;
  testerSettleUntilMs = testerStartMs + TESTER_SETTLE_MS; // a red Patchling sent before it heard of the restart counts for nothing
  testerRedLatched = false;
}

void testerStart() {
  if (!testerOn) {
    while (Serial1.available() > 0) Serial1.read();
    dinSysex.phase = SysexState::IDLE;
    dinParser.runningStatus = 0;
    dinParser.have = 0;
    testerTxPos = TESTER_FRAME_BYTES;
  }
  testerOn = true;
  testerReset();
}

void testerStop() {
  if (!testerOn) return;
  testerOn = false;
  if (testerTxPos > 0 && testerTxPos < TESTER_FRAME_BYTES) { // never half a message on the wire
    while (testerTxPos < 4) { const uint8_t head[4] = {0xF0, SYSEX_MFR_ID, SYSEX_DEVICE_ID, CMD_TESTER_FRAME}; Serial1.write(head[testerTxPos++]); }
    if (testerTxPos == 4) { Serial1.write(testerTxSeq); ++testerTxPos; }
    Serial1.write(0xF7);
    testerTxSeq = (testerTxSeq + 1) & 0x7F;
    testerTxPos = TESTER_FRAME_BYTES;
  }
  testerDrainUntilMs = millis() + TESTER_DRAIN_MS;
  ledOut.currentLevel = ledUsb.currentLevel = ledIn.currentLevel = 0;
  ledOut.phase = ledUsb.phase = ledIn.phase = LED_OFF;
  setAllLedLevels(0, 0, 0);
}

// One whole frame came back. A gap in the numbers is frames lost on the way. The first frame after the
// no-cable message starts the test over by itself.
void testerFrameIn(uint8_t seq) {
  if (testerNoCable) testerReset();
  if (!testerCableSeen) testerSettleUntilMs = millis() + TESTER_SETTLE_MS;
  if (testerRxHaveSeq) {
    const uint8_t missed = (uint8_t)((seq - testerRxSeq - 1) & 0x7F);
    if (missed) {
      testerBucketLost += (uint16_t)missed * TESTER_FRAME_BYTES;
      if (testerCableSeen) { if (missed >= TESTER_RED_FRAMES) testerRed(); else testerYellow(); }
    }
  }
  testerRxSeq = seq;
  testerRxHaveSeq = true;
  testerBucketGood += TESTER_FRAME_BYTES;
  testerSentSinceGood = 0;
  testerCableSeen = true;
}

void testerBrokenBytes(uint8_t count) {
  testerBucketLost += count;
  testerRxHaveSeq = false; // the frame count picks up again from the next whole frame
  if (testerCableSeen) testerYellow();
}

void testerByteIn(uint8_t b) {
  static const uint8_t head[4] = {0xF0, SYSEX_MFR_ID, SYSEX_DEVICE_ID, CMD_TESTER_FRAME};
  if (testerRxPos < 4) {
    if (b == head[testerRxPos]) { ++testerRxPos; return; }
  } else if (testerRxPos == 4) {
    if (b < 0x80) { testerRxNum = b; ++testerRxPos; return; }
  } else if (b == 0xF7) {
    testerRxPos = 0;
    testerFrameIn(testerRxNum);
    return;
  }
  // Not the byte a frame has here: what came so far is broken, and a fresh F0 starts the next frame.
  testerBrokenBytes(testerRxPos + (b == 0xF0 ? 0 : 1));
  testerRxPos = b == 0xF0 ? 1 : 0;
}

void testerCloseBucket() {
  uint8_t sample;
  if (testerSentSinceGood >= TESTER_SILENT_RED_BYTES) sample = 0; // the signal is gone
  else if (testerBucketGood + testerBucketLost == 0) sample = testerSampleCount ? testerSamples[(testerSampleHead + TESTER_SAMPLE_RING - 1) % TESTER_SAMPLE_RING] : 0;
  else sample = (uint8_t)((uint32_t)testerBucketGood * 100 / (testerBucketGood + testerBucketLost));
  testerSamples[testerSampleHead] = sample;
  testerSampleHead = (testerSampleHead + 1) % TESTER_SAMPLE_RING;
  if (testerSampleCount < TESTER_SAMPLE_RING) ++testerSampleCount; // a full ring drops the oldest
  testerBucketGood = testerBucketLost = 0;
}

void serviceTester() {
  // Out: frames back to back, as fast as TRS/DIN carries them. availableForWrite() only says 1 or 0 on this
  // core, so it is one byte at a time, and testerStop() finishes a frame it stops in.
  while (Serial1.availableForWrite() > 0) {
    if (testerTxPos >= TESTER_FRAME_BYTES) testerTxPos = 0;
    uint8_t b;
    switch (testerTxPos) {
      case 0: b = 0xF0; break;
      case 1: b = SYSEX_MFR_ID; break;
      case 2: b = SYSEX_DEVICE_ID; break;
      case 3: b = CMD_TESTER_FRAME; break;
      case 4: b = testerTxSeq; break;
      default: b = 0xF7; testerTxSeq = (testerTxSeq + 1) & 0x7F; break;
    }
    Serial1.write(b);
    ++testerTxPos;
    if (testerSentSinceGood < 0xFFFF) ++testerSentSinceGood;
  }

  // In.
  uint8_t budget = 96;
  while (budget-- && Serial1.available() > 0) testerByteIn((uint8_t)Serial1.read());

  const uint32_t nowMs = millis();
  if (!testerCableSeen && !testerNoCable && nowMs - testerStartMs >= TESTER_CABLE_CHECK_MS) testerNoCable = true;
  if (testerCableSeen && testerSentSinceGood >= TESTER_SILENT_RED_BYTES) testerRed();
  if (testerCableSeen && nowMs - testerLastPingMs >= TESTER_USB_LOST_MS) testerRed();

  uint8_t closes = 0;
  while ((uint32_t)(micros() - testerBucketUs) >= TESTER_BUCKET_US && closes++ < 8) {
    testerBucketUs += TESTER_BUCKET_US;
    testerCloseBucket();
  }
  if ((uint32_t)(micros() - testerBucketUs) >= TESTER_BUCKET_US) testerBucketUs = micros(); // a long stall, start fresh
}

uint8_t testerLight() {
  if (!testerCableSeen) return TESTER_LIGHT_OFF;
  const uint32_t nowMs = millis();
  if (testerRedLatched) return TESTER_LIGHT_RED;
  if ((int32_t)(testerYellowUntilMs - nowMs) > 0) return TESTER_LIGHT_YELLOW;
  return TESTER_LIGHT_GREEN;
}

// The unit's lights show the same light as Patchling's box: red is the OUT light, green USB, yellow IN.
void serviceTesterLeds() {
  const uint8_t light = testerLight();
  setAllLedLevels(light == TESTER_LIGHT_RED ? ledOut.maxLevel : 0, light == TESTER_LIGHT_GREEN ? ledUsb.maxLevel : 0,
                  light == TESTER_LIGHT_YELLOW ? ledIn.maxLevel : 0);
}

void testerCommand(uint8_t sourcePort, const uint8_t *payload, uint8_t payloadLen) {
  if (payloadLen < 1) return;
  if (payload[0] == 0) { testerStop(); return; }
  if (payload[0] == 1) { testerStart(); return; }
  if (payload[0] == 3) { // Patchling reconnecting with its box open. Not a start over to Patchling, it keeps its graphs and its red
    if (!testerOn) { testerStart(); testerRestarted = false; }
    return;
  }
  if (payload[0] != 2 || !testerOn) return;
  testerLastPingMs = millis();
  const uint8_t usbLevel = payloadLen >= 3 ? payload[2] : TESTER_LIGHT_GREEN;
  if (testerCableSeen) {
    if (usbLevel == TESTER_LIGHT_RED) testerRed();
    else if (usbLevel == TESTER_LIGHT_YELLOW) testerYellow();
  }
  beginReply(CMD_TESTER_DATA);
  appendReply(payloadLen >= 2 ? (payload[1] & 0x7F) : 0);
  appendReply(testerLight());
  appendReply((testerCableSeen ? 1 : 0) | (testerNoCable ? 2 : 0) | (testerRestarted ? 4 : 0));
  testerRestarted = false;
  const uint8_t n = testerSampleCount < TESTER_SAMPLES_PER_REPLY ? testerSampleCount : TESTER_SAMPLES_PER_REPLY;
  appendReply(n);
  uint8_t idx = (testerSampleHead + TESTER_SAMPLE_RING - testerSampleCount) % TESTER_SAMPLE_RING;
  for (uint8_t i = 0; i < n; ++i) {
    appendReply(testerSamples[idx]);
    idx = (idx + 1) % TESTER_SAMPLE_RING;
  }
  testerSampleCount -= n;
  sendReply(sourcePort);
}

// ============================================================================================
// SysEx command handling
// ============================================================================================
void beginReply(uint8_t cmd) {
  replyLen = 0;
  replyBuf[replyLen++] = 0xF0;
  replyBuf[replyLen++] = SYSEX_MFR_ID;
  replyBuf[replyLen++] = SYSEX_DEVICE_ID;
  replyBuf[replyLen++] = cmd;
}

void appendReply(uint8_t b) { if (replyLen < sizeof(replyBuf) - 1) replyBuf[replyLen++] = b; }

// A port to answer later, from the top of the loop or when a note comes in. A command from a host slot (USB Host or
// Bluetooth) keeps its slot in the top four bits, because currentHostPort will belong to whatever came in last by then.
uint8_t replyAddress(uint8_t sourcePort) {
  return sourcePort == DEV_HOST ? (uint8_t)((currentHostPort << 4) | DEV_HOST) : sourcePort;
}

void sendReply(uint8_t sourcePort) {
  appendReply(0xF7);
  const uint8_t replySlot = sourcePort >> 4;
  sourcePort &= 0x0F;
  if (sourcePort == DEV_HOST && replySlot) {
    UsbOutSysexAccum accum;
    const uint8_t port = slotLinkPort(replySlot);
    for (uint8_t i = 0; i < replyLen; ++i) linkSysexByte(accum, &port, 1, replyBuf[i]);
  } else if (sourcePort == DEV_TRS) {
    trsSend(replyBuf, replyLen); // a protocol reply, not activity, see usbSysexByte above
  } else if (sourcePort == DEV_HOST || sourcePort == DEV_TRS2) {
    UsbOutSysexAccum accum; // reply goes back out the sidecar port the command came in on
    const uint8_t port = (sourcePort == DEV_HOST) ? slotLinkPort(currentHostPort) : LINK_PORT_DIN;
    for (uint8_t i = 0; i < replyLen; ++i) linkSysexByte(accum, &port, 1, replyBuf[i]);
  } else {
    UsbOutSysexAccum accum; // fresh accumulator: our own replies are always short + self-contained
    for (uint8_t i = 0; i < replyLen; ++i) usbSysexByte(accum, replyBuf[i], false); // a protocol reply, not activity
  }
}

void serviceCommit() {
  if (!commitPending) return;
  commitPending = false;
  saveToFlash();
  sendAck(commitPort, CMD_COMMIT, ACK_OK, 0, 0);
}

void sendAck(uint8_t sourcePort, uint8_t originalCmd, uint8_t status, uint8_t checksum, uint16_t extra) {
  beginReply(CMD_ACK);
  appendReply(originalCmd);
  appendReply(status);
  appendReply(checksum);
  appendReply(extra & 0x7F);
  appendReply((extra >> 7) & 0x7F);
  sendReply(sourcePort);
}

void resetButtonRuntimeState();

uint16_t read16(const uint8_t *buf) { return (uint16_t)buf[0] | ((uint16_t)buf[1] << 7); }

// A route from ADD_ROUTE/SET_ROUTE. Protocol 1 hosts send 41 bytes, the missing port masks stay zero
// with flags bit6 clear, so the route keeps its legacy meaning.
RouteData unpackRoute(const uint8_t *packed, uint8_t packedLen) {
  uint8_t raw[sizeof(((SysexState *)nullptr)->cmdBuf)];
  uint8_t rawLen = unpack7(packed, packedLen, raw);
  RouteData r;
  memset(&r, 0, sizeof(r));
  memcpy(&r, raw, min((size_t)rawLen, sizeof(r)));
  return r;
}

// Clears a half-sent update so a new one can start. One with every byte written but no FW_END
// can't be cleared without staging it, so that case reports failure and needs a power cycle.
bool fwResetUpdate() {
  if (!Update.isRunning()) return true;
  if (Update.isFinished()) return false;
  Update.end(false);
  return !Update.isRunning();
}

// What a block's reply, or its failure, means to the SysEx that carried it.
void fwRelayFinish(const fw::relay::Result &r) {
  using namespace fw::relay;
  const uint8_t sourcePort = fwRelay.sourcePort;
  fwRelayLastMs = millis();
  const uint8_t cmd = fwRelay.block.cmd == UPD_CMD_BEGIN ? CMD_FW_BEGIN : (fwRelay.block.cmd == UPD_CMD_DATA ? CMD_FW_DATA : CMD_FW_END);
  if (r.outcome == DONE) {
    if (cmd == CMD_FW_BEGIN) {
      fwNextChunk = 0;
      sendAck(sourcePort, cmd, ACK_OK, fwRelay.checksum, 0);
    } else if (cmd == CMD_FW_DATA) {
      fwLastChecksum = fwRelay.checksum;
      fwNextChunk++;
      sendAck(sourcePort, cmd, ACK_OK, fwRelay.checksum, fwRelay.chunk);
    } else {
      fwTarget = TARGET_MAIN; // the module restarts itself
      sendAck(sourcePort, cmd, ACK_OK, 0, 0);
    }
    return;
  }
  if (cmd != CMD_FW_DATA) fwTarget = TARGET_MAIN; // a chunk can be tried again, the others start over
  sendAck(sourcePort, cmd, r.status == UPD_BAD_INDEX ? ACK_ERR_BAD_INDEX : ACK_ERR_UPDATE, 0, r.extra);
}

void serviceFwRelay() {
  using namespace fw::relay;
  if (!fwRelay.busy) return;
  const Result r = fwRelay.target == TARGET_HOST ? fwRelay.pump(millis(), linkRtQueue) : fwRelay.pump(millis(), s3RtQueue);
  if (r.outcome != PENDING) fwRelayFinish(r);
}

// A reply frame from a module's link.
void fwRelayReply(uint8_t target, const uint8_t packet[4]) {
  if ((packet[0] >> 4) != UPD_REPLY || !fwRelay.busy || fwRelay.target != target) return;
  const fw::relay::Result r = fwRelay.reply(packet[1], packet[2], packet[3]);
  if (r.outcome != fw::relay::PENDING) fwRelayFinish(r);
}

// A block is still on its way: the same command again (Patchling's retry) just waits for it, anything else is refused.
bool fwRelayBusy(uint8_t sourcePort, uint8_t cmd, uint8_t blockCmd, uint16_t chunk) {
  if (!fwRelay.busy) return false;
  if (fwRelay.block.cmd == blockCmd && (blockCmd != UPD_CMD_DATA || fwRelay.chunk == chunk)) fwRelay.sourcePort = replyAddress(sourcePort);
  else sendAck(sourcePort, cmd, ACK_ERR_UPDATE, 0, fw::relay::ERR_BUSY);
  return true;
}

void fwRelayBegin(uint8_t sourcePort, const uint8_t *payload, uint8_t payloadLen) {
  using namespace fw::relay;
  if (fwRelayBusy(sourcePort, CMD_FW_BEGIN, UPD_CMD_BEGIN, 0)) return;
  const uint8_t target = payload[35];
  uint8_t err = ERR_ABSENT;
  if (target == TARGET_HOST && hostPresent()) err = hostFwVersion < UPDATE_HOST_MIN ? ERR_OLD : 0;
  else if (target == TARGET_BLE && s3Present()) err = s3FwVersion < UPDATE_BLE_MIN ? ERR_OLD : 0;
  if (err) { sendAck(sourcePort, CMD_FW_BEGIN, ACK_ERR_UPDATE, 0, err); return; }
  uint8_t md5[16];
  for (uint8_t i = 0; i < 16; ++i) {
    uint8_t v = 0;
    for (uint8_t k = 0; k < 2; ++k) {
      const char c = (char)payload[3 + i * 2 + k];
      const uint8_t d = c >= '0' && c <= '9' ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : (c >= 'A' && c <= 'F' ? c - 'A' + 10 : 0xFF));
      if (d == 0xFF) { sendAck(sourcePort, CMD_FW_BEGIN, ACK_ERR_BAD_DATA, 0, 0); return; }
      v = (uint8_t)(v << 4 | d);
    }
    md5[i] = v;
  }
  const uint32_t size = (uint32_t)payload[0] | ((uint32_t)payload[1] << 7) | ((uint32_t)payload[2] << 14);
  fwResetUpdate(); // this unit's own half-sent update, if there is one
  fwTarget = target;
  fwRelayLastMs = millis();
  fwRelay.sourcePort = replyAddress(sourcePort);
  fwRelay.checksum = checksum7(payload, payloadLen);
  fwRelay.begin(target, size, md5);
}

void fwRelayData(uint8_t sourcePort, const uint8_t *payload, uint8_t payloadLen) {
  using namespace fw::relay;
  if (payloadLen < 3) { sendAck(sourcePort, CMD_FW_DATA, ACK_ERR_UPDATE, 0, ERR_NOT_READY); return; }
  const uint16_t idx = read16(payload);
  if (fwRelayBusy(sourcePort, CMD_FW_DATA, UPD_CMD_DATA, idx)) return;
  if (fwNextChunk > 0 && idx == fwNextChunk - 1) { sendAck(sourcePort, CMD_FW_DATA, ACK_OK, fwLastChecksum, idx); return; } // its ACK was lost
  if (idx != fwNextChunk) { sendAck(sourcePort, CMD_FW_DATA, ACK_ERR_BAD_INDEX, 0, fwNextChunk); return; }
  const uint8_t packedLen = payloadLen - 2;
  if (packedLen > 147) { sendAck(sourcePort, CMD_FW_DATA, ACK_ERR_BAD_DATA, 0, idx); return; }
  uint8_t raw[FW_CHUNK_BYTES];
  const uint8_t rawLen = unpack7(payload + 2, packedLen, raw);
  if (rawLen == 0) { sendAck(sourcePort, CMD_FW_DATA, ACK_ERR_BAD_DATA, 0, idx); return; }
  fwRelayLastMs = millis();
  fwRelay.sourcePort = replyAddress(sourcePort);
  fwRelay.chunk = idx;
  fwRelay.checksum = checksum7(raw, rawLen);
  fwRelay.data(fwTarget, idx, raw, rawLen);
}

void fwRelayEnd(uint8_t sourcePort) {
  if (fwRelayBusy(sourcePort, CMD_FW_END, UPD_CMD_END, 0)) return;
  fwRelayLastMs = millis();
  fwRelay.sourcePort = replyAddress(sourcePort);
  fwRelay.end(fwTarget);
}

void handleSysexCommand(uint8_t sourcePort, const uint8_t *cmdBuf, uint8_t cmdLen) {
  if (cmdLen < 1) return;
  uint8_t cmd = cmdBuf[0];
  const uint8_t *payload = cmdBuf + 1;
  uint8_t payloadLen = cmdLen - 1;

  switch (cmd) {
    case CMD_IDENTITY_REQUEST: {
      beginReply(CMD_IDENTITY_REPLY);
      appendReply(PROTOCOL_VERSION);
      appendReply(FW_VERSION_MAJOR);
      appendReply(FW_VERSION_MINOR);
      appendReply(MAX_ROUTES & 0x7F);
      appendReply((MAX_ROUTES >> 7) & 0x7F);
      for (uint8_t i = 0; DEVICE_NAME[i] != '\0'; ++i) appendReply((uint8_t)DEVICE_NAME[i] & 0x7F);
      sendReply(sourcePort);
      break;
    }

    case CMD_GET_FEATURE: {
      if (payloadLen < 1) { sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0); break; }
      uint8_t size;
      const uint8_t *data = featureBlockData(payload[0], size);
      if (!data) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
      beginReply(CMD_FEATURE_DATA);
      appendReply(payload[0]);
      uint8_t packed[sizeof(replyBuf)];
      const uint8_t packedLen = pack7(data, size, packed);
      for (uint8_t i = 0; i < packedLen; ++i) appendReply(packed[i]);
      sendReply(sourcePort);
      break;
    }

    case CMD_SET_FEATURE: {
      if (payloadLen < 1) { sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0); break; }
      uint8_t size;
      uint8_t *data = featureBlockData(payload[0], size);
      if (!data) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
      uint8_t raw[sizeof(((SysexState *)nullptr)->cmdBuf)];
      const uint8_t rawLen = unpack7(payload + 1, payloadLen - 1, raw);
      memset(data, 0, size);
      memcpy(data, raw, min(rawLen, size));
      if (payload[0] == FEATURE_TYPE_NOTE_MAP) memset(noteMapToggle, 0, sizeof(noteMapToggle));
      if (payload[0] == FEATURE_TYPE_CC_MAP) { memset(ccMapToggle, 0, sizeof(ccMapToggle)); memset(ccMapHeld, 0, sizeof(ccMapHeld)); }
      if (payload[0] == FEATURE_TYPE_LP_ACTIONS) memset(lpToggle, 0, sizeof(lpToggle));
      presetEnforceButton(); // a Preset mapping puts Preset on the front button
      sendAck(sourcePort, cmd, ACK_OK, checksum7(data, size), payload[0]);
      break;
    }

    case CMD_CLEAR_PLOCKS:
      plockClearAll();
      break;

    case CMD_TESTER:
      testerCommand(sourcePort, payload, payloadLen);
      break;

    case CMD_PLAY_NOTE: {
      if (payloadLen < 3) break;
      const bool on = payload[0] && payload[2];
      for (uint8_t ch = 0; ch < 16; ++ch) {
        sendToOutputs(availablePorts(), on ? 0x90 : 0x80, ch, payload[1] & 0x7F, on ? (payload[2] & 0x7F) : 0, 3);
      }
      break;
    }

    case CMD_LEARN: {
      // The next Note On or CC from any input is captured, consumed, and sent back as LEARN_DATA.
      learnActive = true;
      learnReplyPort = replyAddress(sourcePort);
      learnUntilMs = millis() + LEARN_TIMEOUT_MS;
      break;
    }

    case CMD_GET_STATUS: {
      beginReply(CMD_STATUS_DATA);
      appendReply(hostPresent() ? 1 : 0);
      appendReply(hostPresent() ? ((hostPortMask & 0x0F) | ((hostPortMask >> 1) & 0x70)) : 0); // bit n = slot n+1, 7 bits
      appendReply(hostDropCount & 0x7F);
      appendReply(hostRestartReason & 0x7F);
      appendReply(hostRestartPort & 0x7F);
      appendReply(hostRestartCount & 0x7F);
      const uint16_t bpmNow = (uint16_t)(clockEngine.bpm() + 0.5f);
      appendReply(bpmNow & 0x7F);
      appendReply((bpmNow >> 7) & 0x7F);
      appendReply(clockStatus());
      appendReply(hostPresent() && hostHasTrs ? 1 : 0); // 1.44: whether the host brain has TRS 2-6 wired. 1.76: not before it's said
      // 1.71: what hubs the host brain has, for Patchling to show only the USB Host ports there is room for
      appendReply(hostPresent() && hostHubSeen ? 1 : 0);
      appendReply(hostHubJacks & 0x7F);
      appendReply(hostHubCount & 0x7F);
      appendReply(hostWaiting & 0x7F);
      appendReply(hostPresent() ? (hostFwVersion & 0x7F) : 0); // 1.74: 6 and later have 7 USB Host slots, before that 4
      // 1.83: how hard the main loop has worked since the last status, then reset. Longest pass in
      // microseconds (14 bits), loops stopped at the link input limit and loops input was held back (each
      // 0-127), and the link, TRS and USB queues' fullest as 0-127 of their size.
      appendReply(perfLoopMaxUs & 0x7F);
      appendReply((perfLoopMaxUs >> 7) & 0x7F);
      appendReply(perfLinkLimitHits > 127 ? 127 : perfLinkLimitHits);
      appendReply(perfInputHeldBack > 127 ? 127 : perfInputHeldBack);
      appendReply((uint8_t)((uint32_t)perfLinkHigh * 127 / LINK_RX_BUFFER));
      appendReply((uint8_t)((uint32_t)perfTrsHigh * 127 / TRS_QUEUE_BYTES));
      appendReply((uint8_t)((uint32_t)perfUsbHigh * 127 / USB_QUEUE_PACKETS));
      // 1.87: note counts since the last status, 0-127 each, to tell a device repeating itself from the loop.
      appendReply(perfRepeatOn > 127 ? 127 : perfRepeatOn);
      appendReply(perfStrayOff > 127 ? 127 : perfStrayOff);
      appendReply(perfLoopOrphanOff > 127 ? 127 : perfLoopOrphanOff);
      appendReply(perfLoopRepeatOn > 127 ? 127 : perfLoopRepeatOn);
      // 1.103: the preset in use and how many there are, so Patchling sees a change made on the unit.
      appendReply(presetActive);
      appendReply(presetSlots);
      // 1.108: the lowest the free heap has been, in 512-byte units, and the deepest the main stack has gone, in 16-byte units, 127 at most.
      appendReply((uint8_t)min<uint32_t>(127, (heapLowestFree == 0xFFFFFFFF ? rp2040.getFreeHeap() : heapLowestFree) / 512));
      appendReply((uint8_t)min<uint32_t>(127, stackUsedBytes() / 16));
      // 1.110: the stage the main loop was in when the watchdog last restarted the unit, 0 for none. Two 7-bit bytes.
      appendReply(lastRestartCrumb & 0x7F);
      appendReply((lastRestartCrumb >> 7) & 0x7F);
      // 1.112: the address a hard fault stopped at, 28 bits in four 7-bit bytes, then its top 4 bits with bit 6 set when there was one.
      appendReply(lastFaultPc & 0x7F);
      appendReply((lastFaultPc >> 7) & 0x7F);
      appendReply((lastFaultPc >> 14) & 0x7F);
      appendReply((lastFaultPc >> 21) & 0x7F);
      appendReply((uint8_t)((lastFaultSeen ? 0x40 : 0) | ((lastFaultPc >> 28) & 0x0F)));
      // 1.115: pressure updates sent to the DIN port and thinned away since the last status, each in two 7-bit bytes (up to 16383), then reset.
      appendReply(perfPressureKept & 0x7F);
      appendReply((perfPressureKept >> 7) & 0x7F);
      appendReply(perfPressureThinned & 0x7F);
      appendReply((perfPressureThinned >> 7) & 0x7F);
      // 1.122: the deepest the main stack has gone in 16-byte units, now past 2 KB, in two 7-bit bytes. Byte 29 above stops at 2,032.
      appendReply((stackUsedBytes() / 16) & 0x7F);
      appendReply(((stackUsedBytes() / 16) >> 7) & 0x7F);
      perfPressureKept = perfPressureThinned = 0;
      perfLoopMaxUs = perfLinkLimitHits = perfInputHeldBack = perfLinkHigh = perfTrsHigh = perfUsbHigh = 0;
      perfRepeatOn = perfStrayOff = perfLoopOrphanOff = perfLoopRepeatOn = 0;
      sendReply(sourcePort);
      break;
    }

    case CMD_GET_SLOTS: {
      const uint8_t index = payloadLen ? payload[0] : 0;
      beginReply(CMD_SLOT_DATA);
      appendReply(index);
      if (index == 0) { // the summary
        appendReply((uint8_t)((s3Present() ? 1 : 0) | (bleDeviceUp() ? 2 : 0) | ((s3Present() && (s3Flags & 2)) ? 4 : 0) | ((s3Present() && (s3Flags & 4)) ? 8 : 0) |
                              ((s3Present() && (s3Flags & 8)) ? 16 : 0) | (s3BoardCheck ? 32 : 0)));
        appendReply(s3Present() ? (s3FwVersion & 0x7F) : 0);
        appendReply(slotsGeneration);
        appendReply(s3Present() ? bleFreeSlots() : 0);
        appendReply(s3Present() ? (s3Hosts & 0x7F) : 0);
        appendReply(s3Present() ? ((s3Flags >> 4) & 7) : 0); // the module's USB port: bit 0 a host port, bit 1 the host failed to start and it is a device port, bit 2 the Bluetooth radio is off
        appendReply(s3Present() ? (s3BoardCheck & 0x7F) : 0);
      } else if (index == BLE_DEVICE_SLOT) { // BLE Device: kind 3
        appendReply(3);
        appendReply(bleDeviceUp() ? 1 : 0);
        appendReply(0);
      } else if (index <= BLE_SHARED_SLOT) { // kind, state (bit 0 there now, bit 1 a module device may take it, bit 2 a module device holds it), name
        const fw::slots::Record &r = slotTable.rec[index];
        const bool usbHere = index <= HOST_SLOTS && hostPresent() && (hostPortMask & (1 << hostMaskBit(index)));
        const bool bleHere = (slotTable.bleConnected & fw::slots::slotBit(index)) != 0;
        const bool moduleDev = !usbHere && (r.kind == fw::slots::kBle || r.kind == fw::slots::kModuleUsb); // a device on the Bluetooth module
        const uint8_t kind = usbHere ? fw::slots::kUsb : (r.kind == fw::slots::kModuleUsb ? fw::slots::kUsb : r.kind);
        const char *name = (usbHere && r.kind != fw::slots::kUsb) ? "" : r.name;
        appendReply(kind);
        appendReply((uint8_t)((usbHere || bleHere ? 1 : 0) | (fw::slots::isBleSlot(index) ? 2 : 0) | (moduleDev ? 4 : 0)));
        const uint8_t len = nameLength(name);
        appendReply(len);
        for (uint8_t i = 0; i < len; ++i) appendReply((uint8_t)name[i] & 0x7F);
      }
      sendReply(sourcePort);
      break;
    }

    case CMD_BLE_ACTION: {
      if (payloadLen < 2) { sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0); break; }
      const uint8_t action = payload[0], value = payload[1];
      if (action == 1) { // learning on or off, as the module's own button does
        if (!s3Present()) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
        const uint8_t pkt[4] = {CONTROL_BLE_COMMAND, BLE_CMD_LEARN, (uint8_t)(value ? 1 : 0), 0};
        s3Send(LINK_PORT_CONTROL, pkt);
      } else if (action == 2) { // forget a slot
        if (value < 1 || value > BLE_SHARED_SLOT) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
        bleForgetSlot(value);
      } else if (action == 3) { // the module's USB port, 0 a host port, 1 a device port. The module saves it and restarts
        if (!s3Present()) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
        const uint8_t pkt[4] = {CONTROL_BLE_COMMAND, BLE_CMD_USB_ROLE, (uint8_t)(value ? 1 : 0), 0};
        s3Send(LINK_PORT_CONTROL, pkt);
      } else if (action == 4) { // the module's Bluetooth radio, 0 on, 1 off. The module saves it and restarts
        if (!s3Present()) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
        const uint8_t pkt[4] = {CONTROL_BLE_COMMAND, BLE_CMD_RADIO, (uint8_t)(value ? 1 : 0), 0};
        s3Send(LINK_PORT_CONTROL, pkt);
      } else {
        sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0);
        break;
      }
      sendAck(sourcePort, cmd, ACK_OK, 0, 0);
      break;
    }

    case CMD_GET_HOST_REPORT: {
      uint8_t page = payloadLen ? payload[0] : 0;
      if (page > 2) page = 2;
      bool complete = true;
      for (uint16_t k = 0; k < HOST_REPORT_BYTES / 2; ++k) complete = complete && (hostReportGot[k >> 3] & (1 << (k & 7)));
      beginReply(CMD_HOST_REPORT_DATA);
      appendReply(page);
      appendReply(complete ? 1 : 0);
      uint8_t packed[sizeof(replyBuf)];
      const uint8_t packedLen = pack7(hostReport + page * HOST_REPORT_PAGE, HOST_REPORT_PAGE, packed);
      for (uint8_t i = 0; i < packedLen; ++i) appendReply(packed[i]);
      sendReply(sourcePort);
      break;
    }

    case CMD_GET_GLOBAL: {
      beginReply(CMD_GLOBAL_DATA);
      appendReply(globalSettings.mode);
      appendReply(globalSettings.buttonAction);
      appendReply(globalSettings.buttonParamA);
      appendReply(globalSettings.buttonParamB);
      appendReply(globalSettings.buttonToggleMomentary);
      appendReply(globalSettings.ledBrightnessStep);
      appendReply(globalSettings.clockSource);
      // The values in use: saves from before these fields existed hold zeros, which mean the defaults.
      appendReply(effectiveBpm() & 0x7F);
      appendReply((effectiveBpm() >> 7) & 0x7F);
      appendReply(globalSettings.beatsPerBar ? globalSettings.beatsPerBar : 4);
      appendReply(globalSettings.beatUnit ? globalSettings.beatUnit : 4);
      appendReply(globalSettings.clockOut);
      appendReply(globalSettings.tapType);
      appendReply(globalSettings.tapChannel);
      appendReply(globalSettings.tapNumber);
      sendReply(sourcePort);
      break;
    }

    case CMD_SET_GLOBAL: {
      if (payloadLen < 6) { sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0); break; }
      globalSettings.mode = payload[0];
      globalSettings.buttonAction = payload[1];
      globalSettings.buttonParamA = payload[2];
      globalSettings.buttonParamB = payload[3];
      globalSettings.buttonToggleMomentary = payload[4];
      globalSettings.ledBrightnessStep = payload[5];
      // Protocol 1-2 hosts send only the first 6 bytes, the clock settings stay as they are.
      const uint8_t applied = (payloadLen >= GLOBAL_WIRE_BYTES) ? GLOBAL_WIRE_BYTES : 6;
      if (applied == GLOBAL_WIRE_BYTES) {
        globalSettings.clockSource = payload[6];
        globalSettings.bpm = (uint16_t)payload[7] | ((uint16_t)payload[8] << 7);
        globalSettings.beatsPerBar = payload[9];
        globalSettings.beatUnit = payload[10];
        globalSettings.clockOut = payload[11];
        globalSettings.tapType = payload[12];
        globalSettings.tapChannel = payload[13];
        globalSettings.tapNumber = payload[14];
      }
      presetEnforceButton();
      applyBrightnessToLeds();
      resetButtonRuntimeState();
      applyClockConfig();
      sendAck(sourcePort, cmd, ACK_OK, checksum7(payload, applied), 0);
      break;
    }

    case CMD_GET_ROUTE_COUNT: {
      beginReply(CMD_ROUTE_COUNT);
      appendReply(routeCount & 0x7F);
      appendReply((routeCount >> 7) & 0x7F);
      sendReply(sourcePort);
      break;
    }

    case CMD_GET_ROUTE: {
      if (payloadLen < 2) { sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0); break; }
      uint16_t idx = read16(payload);
      if (idx >= routeCount) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
      beginReply(CMD_ROUTE_DATA);
      appendReply(idx & 0x7F);
      appendReply((idx >> 7) & 0x7F);
      uint8_t packed[64]; // pack7(53 raw bytes) = 61 packed bytes
      uint8_t packedLen = pack7((const uint8_t *)&routes[idx], ROUTE_RAW_BYTES, packed);
      for (uint8_t i = 0; i < packedLen; ++i) appendReply(packed[i]);
      sendReply(sourcePort);
      break;
    }

    case CMD_ADD_ROUTE: {
      if (routeCount >= MAX_ROUTES) { sendAck(sourcePort, cmd, ACK_ERR_FULL, 0, 0); break; }
      RouteData r = unpackRoute(payload, payloadLen);
      routes[routeCount] = r;
      uint16_t newIndex = routeCount;
      routeCount++;
      recomputeAnyAftertouchMapRoutes();
      resetAllRouteNoteTracks();
      sendAck(sourcePort, cmd, ACK_OK, checksum7((const uint8_t *)&r, ROUTE_RAW_BYTES), newIndex);
      break;
    }

    case CMD_SET_ROUTE: {
      if (payloadLen < 2) { sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0); break; }
      uint16_t idx = read16(payload);
      if (idx >= routeCount) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
      RouteData r = unpackRoute(payload + 2, payloadLen - 2);
      routes[idx] = r;
      recomputeAnyAftertouchMapRoutes();
      resetAllRouteNoteTracks();
      sendAck(sourcePort, cmd, ACK_OK, checksum7((const uint8_t *)&r, ROUTE_RAW_BYTES), idx);
      break;
    }

    case CMD_DELETE_ROUTE: {
      if (payloadLen < 2) { sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0); break; }
      uint16_t idx = read16(payload);
      if (idx >= routeCount) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
      for (uint16_t i = idx; i + 1 < routeCount; ++i) routes[i] = routes[i + 1];
      routeCount--;
      fw::rrOrderRemoveRoute(rrOrderPool, idx); // the routes after it moved down one, and so did their orders
      recomputeAnyAftertouchMapRoutes();
      resetAllRouteNoteTracks();
      sendAck(sourcePort, cmd, ACK_OK, 0, idx);
      break;
    }

    case CMD_MOVE_ROUTE: {
      if (payloadLen < 4) { sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0); break; }
      uint16_t from = read16(payload);
      uint16_t to = read16(payload + 2);
      if (from >= routeCount || to >= routeCount) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
      RouteData moved = routes[from];
      if (from < to) {
        for (uint16_t i = from; i < to; ++i) routes[i] = routes[i + 1];
      } else if (from > to) {
        for (uint16_t i = from; i > to; --i) routes[i] = routes[i - 1];
      }
      routes[to] = moved;
      fw::rrOrderMoveRoute(rrOrderPool, from, to);
      resetAllRouteNoteTracks(); // route order changed, so per-index tracking state would be misattributed otherwise
      sendAck(sourcePort, cmd, ACK_OK, 0, to);
      break;
    }

    case CMD_CLEAR_ALL_ROUTES: {
      routeCount = 0;
      memset(rrOrderPool, 0, sizeof(rrOrderPool));
      recomputeAnyAftertouchMapRoutes();
      resetAllRouteNoteTracks();
      sendAck(sourcePort, cmd, ACK_OK, 0, 0);
      break;
    }

    case CMD_PREVIEW_BRIGHTNESS: {
      if (payloadLen < 1) { sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0); break; }
      globalSettings.ledBrightnessStep = payload[0];
      previewBrightness();
      sendAck(sourcePort, cmd, ACK_OK, payload[0], 0);
      break;
    }

    case CMD_GET_PRESETS: {
      const uint16_t used = presetFileMask | (uint16_t)(1u << presetActive);
      beginReply(CMD_PRESET_DATA);
      appendReply(presetSlots);
      appendReply(presetActive);
      appendReply(used & 0x7F);
      appendReply((used >> 7) & 0x7F);
      appendReply((used >> 14) & 0x03);
      sendReply(sourcePort);
      break;
    }

    case CMD_SET_PRESET_SLOTS: {
      if (payloadLen < 1 || payload[0] < 1 || payload[0] > PRESET_SLOTS_MAX) { sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0); break; }
      if (!loopFsReady) { sendAck(sourcePort, cmd, ACK_ERR_FULL, 0, 0); break; } // presets live in the filesystem
      presetSetSlots(payload[0]);
      sendAck(sourcePort, cmd, ACK_OK, presetSlots, presetActive);
      break;
    }

    case CMD_GET_PRESET_IMAGE: {
      if (payloadLen < 3 || payload[0] >= presetSlots) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
      if (presetImageJob.kind != PIMG_NONE) { sendAck(sourcePort, cmd, ACK_ERR_FULL, 0, 0); break; } // the last request is still being served
      presetImageJob.slot = payload[0];
      presetImageJob.offset = read16(payload + 1);
      presetImageJob.port = replyAddress(sourcePort);
      presetImageJob.kind = PIMG_READ; // the top of the main loop reads the file and answers
      break;
    }

    case CMD_PUT_PRESET_IMAGE: {
      if (payloadLen < 2 || payload[0] >= presetSlots) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
      if (presetImageJob.kind != PIMG_NONE) { sendAck(sourcePort, cmd, ACK_ERR_FULL, 0, 0); break; }
      const uint8_t step = payload[1];
      presetImageJob.slot = payload[0];
      presetImageJob.port = replyAddress(sourcePort);
      presetImageJob.len = 0;
      presetImageJob.offset = 0;
      if (step == 0 && payloadLen >= 4) {
        presetImageJob.offset = read16(payload + 2);
        presetImageJob.kind = PIMG_BEGIN;
      } else if (step == 1 && payloadLen >= 5 && payloadLen - 4 <= 74) { // 64 bytes pack7 to 74
        presetImageJob.offset = read16(payload + 2);
        presetImageJob.len = unpack7(payload + 4, payloadLen - 4, presetImageJob.data);
        presetImageJob.kind = PIMG_DATA;
      } else if (step == 2) {
        presetImageJob.kind = PIMG_END;
      } else {
        sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0);
      }
      break;
    }

    case CMD_GET_PRESET_NAMES: {
      if (payloadLen < 1 || payload[0] >= PRESET_NAME_PAGES) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
      beginReply(CMD_PRESET_NAMES);
      appendReply(payload[0]);
      const uint8_t *src = &presetNames[payload[0] * PRESET_NAMES_PER_PAGE][0];
      for (uint8_t i = 0; i < PRESET_NAMES_PER_PAGE * PRESET_NAME_LEN; ++i) appendReply(src[i]);
      sendReply(sourcePort);
      break;
    }

    case CMD_SET_PRESET_NAMES: {
      if (payloadLen < 1 || payload[0] >= PRESET_NAME_PAGES) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
      if (payloadLen != 1 + PRESET_NAMES_PER_PAGE * PRESET_NAME_LEN) { sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0); break; }
      bool printable = true;
      for (uint8_t i = 1; i < payloadLen; ++i) if (payload[i] != 0 && (payload[i] < 0x20 || payload[i] > 0x7E)) printable = false;
      if (!printable) { sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0); break; }
      if (!loopFsReady || presetNamesWritePending) { sendAck(sourcePort, cmd, ACK_ERR_FULL, 0, 0); break; } // no filesystem, or the last write is still being made
      for (uint8_t n = 0; n < PRESET_NAMES_PER_PAGE; ++n) {
        const uint8_t index = payload[0] * PRESET_NAMES_PER_PAGE + n;
        bool ended = index >= PRESET_NAME_COUNT; // the unused names stay empty
        for (uint8_t c = 0; c < PRESET_NAME_LEN; ++c) {
          uint8_t b = payload[1 + n * PRESET_NAME_LEN + c];
          if (b == 0) ended = true;
          presetNames[index][c] = ended ? 0 : b;
        }
      }
      presetNamesWritePort = replyAddress(sourcePort);
      presetNamesWritePage = payload[0];
      presetNamesWritePending = true; // the top of the main loop writes the file and acknowledges
      break;
    }

    case CMD_SELECT_PRESET: {
      if (payloadLen < 1 || payload[0] >= presetSlots) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, 0); break; }
      presetRequestAction(2 + payload[0], replyAddress(sourcePort)); // the swap happens at the top of the main loop, then it acknowledges
      break;
    }

#ifdef FW_DIAG
    case CMD_DIAG_STACK_DIVE: { // built only with -DFW_DIAG: proves how much of the stack is really there
      const uint8_t sink = diagStackDive(payloadLen ? payload[0] : 0);
      sendAck(sourcePort, cmd, ACK_OK, sink & 0x7F, stackUsedBytes() / 16);
      break;
    }
#endif

    case CMD_COMMIT: {
      commitPending = true; // serviceCommit() saves and sends the ACK, from the top of the loop
      commitPort = replyAddress(sourcePort);
      break;
    }

    case CMD_FACTORY_RESET: {
      presetWipe();
      bleWipe();
      if (s3Present()) { // the Bluetooth side goes back to new too: nothing remembered, the radio on, its USB port a host
        const uint8_t pkt[4] = {CONTROL_BLE_COMMAND, BLE_CMD_FACTORY, 0, 0};
        s3Send(LINK_PORT_CONTROL, pkt);
      }
      setFactoryDefaults();
      applyBrightnessToLeds();
      resetButtonRuntimeState();
      applyClockConfig();
      saveToFlash();
      sendAck(sourcePort, cmd, ACK_OK, 0, 0);
      allLedConfirmationFlashes();
      break;
    }

    // Firmware update. Nothing is installed until FW_END checks the size and MD5 of the whole
    // file, so a failed or abandoned transfer leaves the running firmware untouched.
    case CMD_FW_BEGIN: {
      if (payloadLen < 35) { sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, 0); break; }
      if (payloadLen >= 36 && payload[35] != fw::relay::TARGET_MAIN) { fwRelayBegin(sourcePort, payload, payloadLen); break; }
      fwTarget = fw::relay::TARGET_MAIN;
      fwRelay.giveUp();
      uint32_t size = (uint32_t)payload[0] | ((uint32_t)payload[1] << 7) | ((uint32_t)payload[2] << 14);
      char md5[33];
      memcpy(md5, payload + 3, 32);
      md5[32] = '\0';
      rp2040.wdt_reset(); // the first update may format the update partition
      looperStorageMakeRoom(size);
      if (!fwResetUpdate() || !Update.begin(size) || !Update.setMD5(md5)) {
        uint8_t error = Update.getError();
        fwResetUpdate();
        sendAck(sourcePort, cmd, ACK_ERR_UPDATE, 0, error);
        break;
      }
      fwNextChunk = 0;
      sendAck(sourcePort, cmd, ACK_OK, checksum7(payload, 35), 0);
      break;
    }

    case CMD_FW_DATA: {
      if (fwTarget != fw::relay::TARGET_MAIN) { fwRelayData(sourcePort, payload, payloadLen); break; }
      if (payloadLen < 3 || !Update.isRunning()) { sendAck(sourcePort, cmd, ACK_ERR_UPDATE, 0, 0); break; }
      uint16_t idx = read16(payload);
      if (fwNextChunk > 0 && idx == fwNextChunk - 1) {
        sendAck(sourcePort, cmd, ACK_OK, fwLastChecksum, idx);
        break;
      }
      if (idx != fwNextChunk) { sendAck(sourcePort, cmd, ACK_ERR_BAD_INDEX, 0, fwNextChunk); break; }
      uint8_t packedLen = payloadLen - 2;
      if (packedLen > 147) { sendAck(sourcePort, cmd, ACK_ERR_BAD_DATA, 0, idx); break; }
      uint8_t raw[FW_CHUNK_BYTES];
      uint8_t rawLen = unpack7(payload + 2, packedLen, raw);
      if (rawLen == 0 || Update.write(raw, rawLen) != rawLen) {
        sendAck(sourcePort, cmd, ACK_ERR_UPDATE, 0, Update.getError());
        break;
      }
      fwLastChecksum = checksum7(raw, rawLen);
      fwNextChunk++;
      sendAck(sourcePort, cmd, ACK_OK, fwLastChecksum, idx);
      break;
    }

    case CMD_FW_END: {
      if (fwTarget != fw::relay::TARGET_MAIN) { fwRelayEnd(sourcePort); break; }
      if (!Update.isRunning()) { sendAck(sourcePort, cmd, ACK_ERR_UPDATE, 0, 0); break; }
      rp2040.wdt_reset(); // Update.end() re-reads the whole file for its MD5
      if (!Update.end()) { // checks size and MD5, then stages the file for the OTA bootloader
        sendAck(sourcePort, cmd, ACK_ERR_UPDATE, 0, Update.getError());
        break;
      }
      sendAck(sourcePort, cmd, ACK_OK, 0, 0);
      fwRebootPending = true;
      fwRebootAtMs = millis() + FW_REBOOT_DELAY_MS;
      break;
    }

    default:
      break; // unknown command, ignore
  }
}

// ============================================================================================
// DIN input parsing (running status) -> processIncomingEvent / feedSysexByte
// ============================================================================================
uint8_t midiDataLength(uint8_t status) {
  if (status >= 0xF8) return 0;
  if (status >= 0xF0) {
    switch (status) {
      case 0xF1: case 0xF3: return 1;
      case 0xF2: return 2;
      default: return 0;
    }
  }
  switch (status & 0xF0) {
    case 0x80: case 0x90: case 0xA0: case 0xB0: case 0xE0: return 2;
    case 0xC0: case 0xD0: return 1;
    default: return 0;
  }
}

void processDinByte(uint8_t b) {
  if (b >= 0xF8) {
    // realtime: never buffered, never blocks sysex — but now goes through the same route-matching
    // (and Mode fallthrough) as everything else, instead of always auto-passing regardless of route
    // config.
    noteActivity(ledIn);
    forwardCommonOrRealtime(DEV_TRS, b, 0, 0, 1);
    return;
  }

  if (dinSysex.phase != SysexState::IDLE || b == 0xF0) {
    // Not here: a byte that turns out to be one of our own protocol commands isn't activity.
    // Genuinely forwarded DIN SysEx pulses the LED on its own, from forwardSysexByte above.
    feedSysexByte(DEV_TRS, dinSysex, b);
    if (dinSysex.phase != SysexState::IDLE) return;
    if (b == 0xF0 || b == 0xF7) return;
    // fall through: feedSysexByte aborted on an unexpected status byte, reprocess b normally
  }

  noteActivity(ledIn);

  if (b & 0x80) {
    dinParser.runningStatus = b;
    dinParser.needed = midiDataLength(b);
    dinParser.have = 0;
    if (dinParser.needed == 0) {
      // Only reachable for a System Common status with no data bytes (Tune Request 0xF6) — every
      // real channel status (0x80-0xE0) always needs at least 1 data byte per midiDataLength(), and
      // Realtime (0xF8+) is already intercepted above before ever reaching here.
      forwardCommonOrRealtime(DEV_TRS, b, 0, 0, 1);
      dinParser.runningStatus = 0;
    }
    return;
  }

  if (!dinParser.runningStatus || !dinParser.needed) return;
  dinParser.data[dinParser.have++] = b;
  if (dinParser.have < dinParser.needed) return;

  const uint8_t status = dinParser.runningStatus;
  const uint8_t data1 = dinParser.data[0];
  const uint8_t data2 = (dinParser.needed > 1) ? dinParser.data[1] : 0;
  if (status >= 0xF0) {
    // System Common with data bytes: MTC Quarter Frame (0xF1), Song Position Pointer (0xF2), Song
    // Select (0xF3). Previously this fell into processIncomingEvent with `status & 0xF0`, which
    // collapses all three to 0xF0 and silently drops them (0xF0 isn't a case processIncomingEvent
    // handles) — routed through forwardCommonOrRealtime now so they're no longer dropped.
    forwardCommonOrRealtime(DEV_TRS, status, data1, data2, dinParser.needed + 1);
  } else {
    processIncomingEvent(DEV_TRS, status & 0xF0, status & 0x0F, data1, data2, dinParser.needed + 1);
  }
  dinParser.have = 0;
  if (status >= 0xF0) dinParser.runningStatus = 0;
}

void pumpDinIn() {
  if (testerOn) return; // serviceTester reads it
  if ((int32_t)(millis() - testerDrainUntilMs) < 0) { // the tester's last frames, never routed
    while (Serial1.available() > 0) Serial1.read();
    return;
  }
  uint8_t budget = INPUT_BUDGET;
  if (!outputsHaveRoom()) return;
  while (budget-- && Serial1.available() > 0) {
    if ((budget & 0x1F) == 0x1F) serviceTiming(); // every 32 bytes
    processDinByte(static_cast<uint8_t>(Serial1.read()));
  }
}

// ============================================================================================
// USB input parsing (4-byte USB-MIDI packets) -> processIncomingEvent / feedSysexByte
// ============================================================================================
// Shared by the USB device port and the host link, which both carry USB-MIDI packets.
void handleUsbMidiPacket(uint8_t inputDevice, SysexState &sysex, const uint8_t packet[4]) {
  uint8_t cin = packet[0] & 0x0F;
  // Not here for SysEx (0x04/0x06/0x07, and 0x05 closing one already in progress): a byte that
  // turns out to be one of our own protocol commands (GET_STATUS and the like) isn't activity, see
  // usbSysexByte above. Genuinely forwarded SysEx still pulses the LED on its own, from there.
  // Every other kind below is always real data, so it pulses unconditionally.

  if (cin == 0x04) {
    feedSysexByte(inputDevice, sysex, packet[1]);
    feedSysexByte(inputDevice, sysex, packet[2]);
    feedSysexByte(inputDevice, sysex, packet[3]);
    return;
  }
  if (cin == 0x06) {
    feedSysexByte(inputDevice, sysex, packet[1]);
    feedSysexByte(inputDevice, sysex, packet[2]);
    return;
  }
  if (cin == 0x07) {
    feedSysexByte(inputDevice, sysex, packet[1]);
    feedSysexByte(inputDevice, sysex, packet[2]);
    feedSysexByte(inputDevice, sysex, packet[3]);
    return;
  }
  if (cin == 0x05 && sysex.phase != SysexState::IDLE) {
    feedSysexByte(inputDevice, sysex, packet[1]); // lone 0xF7 closing a sysex
    return;
  }

  noteActivity(inputDevice == DEV_USB ? ledUsb : ledIn);

  if (cin == 0x05) {
    // Realtime (>=0xF8) or a 1-byte System Common message (Tune Request 0xF6) — both route through
    // forwardCommonOrRealtime, which tells them apart by the status byte itself.
    forwardCommonOrRealtime(inputDevice, packet[1], 0, 0, 1);
    return;
  }
  if (cin == 0x02) { // 2-byte System Common: MTC Quarter Frame (0xF1) or Song Select (0xF3)
    forwardCommonOrRealtime(inputDevice, packet[1], packet[2], 0, 2);
    return;
  }
  if (cin == 0x03) { // 3-byte System Common: Song Position Pointer (0xF2)
    forwardCommonOrRealtime(inputDevice, packet[1], packet[2], packet[3], 3);
    return;
  }

  uint8_t statusHi = packet[1] & 0xF0;
  uint8_t channel = packet[1] & 0x0F;
  switch (cin) {
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0E:
      processIncomingEvent(inputDevice, statusHi, channel, packet[2], packet[3], 3);
      break;
    case 0x0C: case 0x0D:
      processIncomingEvent(inputDevice, statusHi, channel, packet[2], 0, 2);
      break;
    case 0x0F:
      // Same "Single Byte" convention as CIN 0x05 above — some hosts use 0x0F instead of 0x05 for
      // realtime/single-byte-common; forwardCommonOrRealtime handles either the same way.
      forwardCommonOrRealtime(inputDevice, packet[1], 0, 0, 1);
      break;
    default:
      break;
  }
}

// Read from TinyUSB up to 16 packets at a time (1.113), as the output is written: one packet per call re-armed the USB receive
// transfer for every 4 bytes, and under a flood the unit stalled in there until the watchdog restarted it.
uint8_t usbInBatch[16][4];

void pumpUsbIn() {
  uint8_t budget = INPUT_BUDGET; // a flood (a feedback loop in a DAW) can't starve everything else
  if (!outputsHaveRoom()) return; // an output backed up: the computer waits, nothing is dropped
  while (budget) {
    const uint8_t want = budget < 16 ? budget : 16;
    CRUMB(84);
    const uint8_t got = (uint8_t)tud_midi_packet_read_n(&usbInBatch[0][0], want);
    CRUMB(85);
    if (got == 0) return;
    budget -= got;
    for (uint8_t i = 0; i < got; ++i) handleUsbMidiPacket(DEV_USB, usbSysex, usbInBatch[i]);
    CRUMB(86);
    serviceTiming(); // every 16 packets
    if (got < want) return;
  }
}

// Host brain frames: ports 1-4 are hub ports, 5 is its DIN IN, 15 is control. All parsing is
// bounded per loop and reads only what the PIO receive interrupt has already buffered.
// Releases every key still held, as if its Note Off had arrived on the input it came in on. With includeMain false, just
// the host brain's inputs, and with onlyPort (1-7) just that USB Host slot.
void releaseHeldNotes(uint8_t onlyPort, bool includeMain) {
  for (uint8_t ch = 0; ch < 16; ++ch) {
    for (uint8_t note = 0; note < 128; ++note) {
      const uint8_t held = inputHeld[ch][note];
      if (!held) continue;
      if (held > 0x80 && !includeMain) continue;
      if (onlyPort && held != onlyPort) continue;
      uint8_t device = held == 0x82 ? DEV_TRS : held == 0x81 ? DEV_USB : DEV_TRS2;
      if (held < 0x80) {
        device = DEV_HOST;
        currentHostPort = held;
      }
      processIncomingEvent(device, 0x80, ch, note, 0, 3); // clears inputHeld itself
      inputHeld[ch][note] = 0;
    }
  }
}

// The host brain's inputs only. With onlyPort (1-7), just that USB Host slot.
void releaseSidecarNotes(uint8_t onlyPort = 0) {
  releaseHeldNotes(onlyPort, false);
}

// After the host brain restarts or comes back, its outputs may have missed Note Offs while it was
// gone. All Notes Off on its ports only, the main brain's own ports are left alone.
void silenceSidecarOutputs() {
  const uint16_t ports = PORT_HOST_ALL | (hostHasTrs ? PORT_TRS2_6 : 0);
  for (uint8_t ch = 0; ch < 16; ++ch) sendToOutputs(ports, 0xB0, ch, 123, 0, 3);
}

void serviceStuckNoteGuard() {
  const bool present = hostPresent();
  if (hostRestarted) {
    hostRestarted = false;
    resetLinkConversion();
    releaseSidecarNotes();
    silenceSidecarOutputs();
    applyBrightnessToLeds(); // the sidecar forgot the brightness knob across its own restart
  } else if (hostWasPresent && !present) {
    resetLinkConversion();
    releaseSidecarNotes();
  } else if (!hostWasPresent && present) {
    resetLinkConversion();
    if (hostEverPresent) silenceSidecarOutputs();
    applyBrightnessToLeds(); // first time or returning: give it the current brightness
  }
  hostWasPresent = present;
  hostEverPresent |= present;
}

// The clock and the arps are the timing that has to stay put, so they run first each loop, and again every
// few input messages, instead of waiting for a long run of input to finish (1.84).
// A hard fault saves the address it stopped at and restarts the unit at once, instead of sitting there until the watchdog fires. The
// watchdog's scratch registers survive the restart: 2 holds the stage with a marker in its top half, 3 the address.
extern "C" __attribute__((naked)) void isr_hardfault(void) {
  __asm volatile(
    ".syntax unified\n"
    "mov  r0, lr\n"
    "movs r1, #4\n"
    "tst  r0, r1\n"
    "bne  1f\n"
    "mrs  r0, msp\n"
    "b    2f\n"
    "1: mrs  r0, psp\n"
    "2: ldr  r1, [r0, #24]\n"   // the stacked PC: where it stopped
    "ldr  r2, =0x40058000\n"    // the watchdog
    "str  r1, [r2, #0x18]\n"    // scratch 3
    "ldr  r1, [r2, #0x14]\n"    // scratch 2, the stage
    "ldr  r3, =0xFA170000\n"
    "adds r1, r1, r3\n"   // the stage is below 0x10000, so adding sets the marker
    "str  r1, [r2, #0x14]\n"
    "ldr  r1, =0x80000000\n"
    "str  r1, [r2, #0]\n"       // trigger: restart now
    "3: b 3b\n"
  );
}

void paintStack() {
  const uint8_t *sp = (const uint8_t *)__builtin_frame_address(0);
  for (uint8_t *p = (uint8_t *)&__StackLimit; p + 128 < sp; ++p) *p = 0xA5; // below the live stack, with room to spare
}

uint16_t stackUsedBytes() {
  const uint8_t *p = (const uint8_t *)&__StackLimit;
  while (p < (const uint8_t *)&__StackTop && *p == 0xA5) ++p;
  return (uint16_t)((const uint8_t *)&__StackTop - p);
}

#ifdef FW_DIAG
// Test builds only. Recurses with a frame of about 70 bytes a call, so the stack goes as deep as asked and the readout shows it.
uint8_t (*volatile diagStackDivePtr)(uint8_t) = diagStackDive; // called through a pointer, or the compiler turns the recursion into a loop that uses no stack
__attribute__((noinline)) uint8_t diagStackDive(uint8_t frames) {
  volatile uint8_t pad[48];
  for (uint8_t i = 0; i < sizeof(pad); ++i) pad[i] = (uint8_t)(frames + i);
  uint8_t sum = pad[frames % sizeof(pad)];
  if (frames) sum = (uint8_t)(diagStackDivePtr((uint8_t)(frames - 1)) * 3 + sum);
  return sum;
}
#endif

void sampleMemory() {
  static uint32_t lastMs = 0;
  const uint32_t now = millis();
  if (now - lastMs < 500) return;
  lastMs = now;
  const uint32_t freeNow = rp2040.getFreeHeap();
  if (freeNow < heapLowestFree) heapLowestFree = freeNow;
}

void serviceTiming() {
  serviceClock();
  serviceArps();
}

void pumpHostIn() {
  uint16_t budget = LINK_RX_BUDGET;
  uint8_t sinceTiming = 0;
  if (!outputsHaveRoom()) { ++perfInputHeldBack; return; } // backlog builds, so the host brain is asked to pause
  while (budget-- && linkSerial.available() > 0) {
    if (++sinceTiming >= 40) { sinceTiming = 0; serviceTiming(); } // every 8 frames' worth of bytes
    if (!linkReader.feed((uint8_t)linkSerial.read())) continue;
    uint32_t word;
    bool first;
    const uint8_t port = decodeLinkWord(linkReader.frame, word, first);
    const uint8_t packet[4] = {(uint8_t)(word >> 24), (uint8_t)(word >> 16), (uint8_t)(word >> 8), (uint8_t)word}; // a control frame's bytes

    if (port == LINK_PORT_CONTROL) {
      uint8_t type = packet[0] & 0x0F;
      if (type == CONTROL_PORT_MAP) {
        // A device unplugged mid-note never sends its Note Offs, so its held notes (and any arp they
        // feed) are released here. Bit 4 says whether TRS 2-6 are wired, not a hub port, masked off
        // before comparing mounted ports.
        const uint8_t mounted = packet[1] & ~0x10;
        const uint8_t gone = hostPortMask & ~mounted;
        if (mounted & ~hostPortMask) lpRepaint = true; // a device plugged in might be a Launchpad that's lost its lights
        for (uint8_t p = 1; p <= HOST_SLOTS; ++p) if ((mounted & ~hostPortMask) & (1 << hostMaskBit(p))) usbSlotNew |= (uint8_t)(1 << (p - 1)); // its name will come
        hostPortMask = mounted;
        hostHasTrs = (packet[1] & 0x10) != 0;
        for (uint8_t p = 1; p <= HOST_SLOTS; ++p) if (gone & (1 << hostMaskBit(p))) releaseSidecarNotes(p);
        hostFwVersion = packet[2];
        hostDropCount = packet[3];
        hostLastStatusMs = millis();
      } else if (type == CONTROL_HOST_RESTART) {
        hostRestartReason = packet[1];
        hostRestartPort = packet[2];
        if (hostRestartSeen && packet[3] != hostRestartCount) hostRestarted = true; // any change, a power cycle resets it to 0
        if (!hostRestartSeen || packet[3] != hostRestartCount) memset(hostReportGot, 0, sizeof(hostReportGot)); // a new report follows
        hostRestartCount = packet[3];
        hostRestartSeen = true;
      } else if (type == CONTROL_HOST_HUB) {
        hostHubSeen = true;
        hostHubJacks = packet[1];
        hostHubCount = packet[2];
        hostWaiting = packet[3];
      } else if (type == CONTROL_HOST_REPORT) {
        const uint8_t k = packet[1];
        if (k < HOST_REPORT_BYTES / 2) {
          hostReport[k * 2] = packet[2];
          hostReport[k * 2 + 1] = packet[3];
          hostReportGot[k >> 3] |= 1 << (k & 7);
        }
      } else if (type == CONTROL_FLOW) {
        hostAskedPause = packet[1] == 1;
        hostFlowMs = millis();
      } else if (type == CONTROL_SLOT_RESERVE) { // host firmware 9: the USB Host slots it is keeping free for Bluetooth
        bleReserveHonored = packet[1] & 0x7F;
      } else if (type == CONTROL_DEVICE_NAME) {  // host firmware 9: the name of the USB device in a slot
        usbNameChunk(packet[1] & 0x0F, packet[1] >> 4, packet[2], packet[3]);
      } else if (type == CONTROL_UPDATE) {       // host firmware 10: the answer to a block of a relayed update
        fwRelayReply(fw::relay::TARGET_HOST, packet);
      }
      continue;
    }
    if (!hostPresent()) continue; // MIDI only counts once the sidecar has identified itself
    uint32_t message[4];
    const uint8_t words = linkMessage.feed(word, first, message);
    if (!words) continue;
    // The whole message, as the USB MIDI 1.0 packets the rest of this sketch works in. A MIDI 2.0 message is translated down.
    uint8_t packets[8][4];
    const uint8_t made = linkDown[port].push(message, words, packets);
    for (uint8_t k = 0; k < made; ++k) {
      if (hostSlotFromLink(port)) {
        currentHostPort = hostSlotFromLink(port);
        handleUsbMidiPacket(DEV_HOST, hostSysex[port], packets[k]);
      } else if (port == LINK_PORT_DIN) {
        handleUsbMidiPacket(DEV_TRS2, hostSysex[port], packets[k]);
      }
    }
    // Other ports are reserved. Bluetooth is on its own link.
  }
  if (budget == 0xFFFF && linkSerial.available() > 0) ++perfLinkLimitHits; // stopped at the limit, more waiting
}

// ============================================================================================
// The Bluetooth module (2.2). An ESP32-S3 on its own link, GP14 and GP15, with the same frames as the USB host module's. It connects
// Bluetooth MIDI devices and the main brain gives each one a host slot: slot 8, the spare route bit, or a USB Host slot 5 to 7 the
// host brain is not using. BLE Device, the FoxWizard as a Bluetooth MIDI device, is slot 9. Who has which slot, and their names, are in
// slotTable and saved in /slots.fw. The rules and their tests are in src/ble_slots.h. With no module attached none of this does anything.
// ============================================================================================
const char *const SLOTS_FILE = "/slots.fw";
const char *const SLOTS_FILE_TMP = "/slots.tmp";

bool s3Present() { return s3LastStatusMs != 0 && millis() - s3LastStatusMs < S3_PRESENT_MS; }
// The module sleeps between heartbeats (Bluetooth off, nothing on its USB port). What is for it waits in the queues and goes out in the
// moment after each frame from it, when it listens. Repeats are not sent then, and MIDI for it is dropped, nothing of it is connected.
bool s3Asleep() { return s3Present() && (s3Flags & 0x80); }
bool s3Listening() { return (int32_t)(s3ListenUntilMs - millis()) > 0; }
bool bleDeviceUp() { return s3Present() && (s3Flags & 1); }
bool s3Paused() { return s3AskedPause && millis() - s3FlowMs < FLOW_EXPIRY_MS; }

// The converter index of one of the module's ports: 0 for BLE Device, the handle for a BLE Host, 0xFF for any other.
uint8_t s3Index(uint8_t port) {
  if (port == LINK_PORT_BLE_DEVICE) return 0;
  return (port >= 1 && port <= BLE_MAIN_HANDLES) ? port : 0xFF;
}

// pkt is a USB MIDI 1.0 packet for one of the module's ports, or a control frame's 4 bytes.
void s3Send(uint8_t port, const uint8_t pkt[4]) {
  if (port == LINK_PORT_CONTROL) {
    LinkFrame f;
    encodeLinkFrame(port, pkt, f);
    s3RtQueue.push(f, true);
    return;
  }
  if (!s3Present() || s3Asleep() || fwRelayQuiet(fw::relay::TARGET_BLE)) return;
  uint32_t words[4];
  const uint8_t idx = s3Index(port);
  if (idx == 0xFF) return;
  const uint8_t n = s3Up[idx].push(pkt, words);
  for (uint8_t i = 0; i < n;) {
    const uint8_t len = fw::ump::wordCount(words[i]);
    if (isRealtimeWord(words[i])) pushLinkMessage(s3RtQueue, port, &words[i], len, true);
    else pushLinkMessage(s3NormalQueue, port, &words[i], len, isCriticalWord(words[i]));
    i += len;
  }
}

void pumpS3Out() {
  if (s3Asleep() && !s3Listening()) return;
  while (true) {
    if (s3TxPos >= LINK_FRAME_BYTES) {
      LinkFrame *next = s3RtQueue.peek();
      if (next) {
        s3TxFrame = *next;
        s3RtQueue.pop();
      } else if (!s3Paused() && (next = s3NormalQueue.peek()) != nullptr) {
        s3TxFrame = *next;
        s3NormalQueue.pop();
      } else {
        return;
      }
      s3TxPos = 0;
    }
    while (s3TxPos < LINK_FRAME_BYTES && s3Serial.availableForWrite() > 0) s3Serial.write(s3TxFrame.b[s3TxPos++]);
    if (s3TxPos < LINK_FRAME_BYTES) return; // PIO FIFO full, carry on next loop
  }
}

// Asks the module to pause while received bytes pile up faster than the loop parses them.
void serviceS3Flow() {
  if (s3Asleep()) return;
  const int waiting = s3Serial.available();
  const bool wantPause = pausingS3 ? waiting > (int)(S3_RX_BUFFER / 4) : waiting > (int)(S3_RX_BUFFER / 2);
  if (wantPause == pausingS3 && millis() - lastS3FlowSentMs < FLOW_REPEAT_MS) return;
  pausingS3 = wantPause;
  const uint8_t pkt[4] = {CONTROL_FLOW, (uint8_t)(wantPause ? 1 : 0), 0, 0};
  s3Send(LINK_PORT_CONTROL, pkt);
  lastS3FlowSentMs = millis();
}

void bleMarkChanged() { slotsGeneration = (uint8_t)((slotsGeneration + 1) & 0x7F); }

// Route bits of the Bluetooth module's ports that exist right now.
uint16_t bleAvailablePorts() {
  if (!s3Present()) return 0;
  uint16_t ports = PORT_BLE_DEVICE | PORT_BLE_SHARED;
  for (uint8_t slot = 5; slot <= 7; ++slot) if (bleSlotHandle[slot]) ports |= hostPortBit(slot);
  return ports;
}

// The link port a host slot's messages go out on, for a reply to a command that came in on it.
uint8_t slotLinkPort(uint8_t slot) {
  if (slot == BLE_DEVICE_SLOT) return S3_VPORT + LINK_PORT_BLE_DEVICE;
  if (slot >= 5 && slot <= BLE_SHARED_SLOT && bleSlotHandle[slot]) return S3_VPORT + bleSlotHandle[slot];
  return hostLinkPort(slot);
}

// USB Host slots 1-7 with a USB device in them, slot n at bit n-1. A host brain older than firmware 9 cannot hold a slot back, so
// slots 5 to 7 count as taken for Bluetooth.
uint8_t usbBusyMask() {
  if (!hostPresent()) return 0;
  uint8_t busy = 0;
  for (uint8_t p = 1; p <= HOST_SLOTS; ++p) if (hostPortMask & (1 << hostMaskBit(p))) busy |= (uint8_t)(1 << (p - 1));
  if (hostFwVersion < 9) busy |= 0x70;
  return busy;
}

uint8_t bleClaimedMask() {
  uint8_t claimed = 0;
  for (uint8_t h = 1; h <= BLE_MAIN_HANDLES; ++h) if (bleWaitSlot[h]) claimed |= (uint8_t)(1 << (bleWaitSlot[h] - 1));
  return claimed;
}

uint8_t bleFreeSlots() { return slotTable.freeCount(usbBusyMask() | bleClaimedMask()); }

void bleSendReserve() {
  const uint8_t pkt[4] = {CONTROL_SLOT_RESERVE, bleReserveWanted, 0, 0};
  linkSend(LINK_PORT_CONTROL, pkt);
  bleReserveMs = millis();
}

void bleRefuse(uint8_t h) {
  bleRefused |= (uint8_t)(1 << (h - 1));
  const uint8_t pkt[4] = {CONTROL_BLE_COMMAND, BLE_CMD_DISCONNECT, h, 0};
  s3Send(LINK_PORT_CONTROL, pkt);
}

void bleActivate(uint8_t h, uint8_t slot) {
  const bool usb = bleHandleKind[h] == MODULE_KIND_USB;
  slotTable.bleAssign(slot, bleHandleAddr[h], bleHandleName[h][0] ? bleHandleName[h] : (usb ? "USB device" : "Bluetooth"), usb ? fw::slots::kModuleUsb : fw::slots::kBle);
  bleHandleSlot[h] = slot;
  bleSlotHandle[slot] = h;
  bleWaitSlot[h] = 0;
  if (slot <= HOST_SLOTS) bleReserveWanted |= (uint8_t)(1 << (slot - 1)); // a USB Host slot it holds stays held, whatever the host brain does
  bleKnownDirty = true;
  bleMarkChanged();
}

// A handle's device is gone (or never got a slot). Its notes are released as for a real Note Off.
void bleHandleLeft(uint8_t h) {
  const uint8_t slot = bleHandleSlot[h];
  if (slot) {
    releaseHeldNotes(slot, false);
    slotTable.bleLeft(slot);
    bleSlotHandle[slot] = 0;
    bleHandleSlot[h] = 0;
    if (slot <= HOST_SLOTS && (bleReserveWanted & (1 << (slot - 1)))) {
      bleReserveWanted &= (uint8_t)~(1 << (slot - 1));
      bleSendReserve();
    }
  }
  if (bleWaitSlot[h]) {
    bleReserveWanted &= (uint8_t)~(1 << (bleWaitSlot[h] - 1));
    bleWaitSlot[h] = 0;
    bleSendReserve();
  }
  bleAddrGot[h] = 0;
  bleRefused &= (uint8_t)~(1 << (h - 1));
  memset(bleHandleName[h], 0, sizeof(bleHandleName[h]));
  memset(bleHandleAddr[h], 0, sizeof(bleHandleAddr[h]));
  bleMarkChanged();
}

// A Bluetooth MIDI device has connected and its address is known: find it a slot.
void bleTryAssign(uint8_t h) {
  const uint32_t now = millis();
  if (bleWaitSlot[h] == 0) {
    const uint8_t slot = slotTable.choose(bleHandleAddr[h], usbBusyMask() | bleClaimedMask(), bleHandleKind[h] == MODULE_KIND_USB ? fw::slots::kModuleUsb : fw::slots::kBle);
    if (!slot) { bleRefuse(h); return; } // every slot has a device on it
    if (slot <= HOST_SLOTS && hostPresent()) { // a USB Host slot: the host brain has to agree to keep it free
      bleWaitSlot[h] = slot;
      bleWaitSinceMs[h] = now;
      bleReserveWanted |= (uint8_t)(1 << (slot - 1));
      bleSendReserve();
      return;
    }
    bleActivate(h, slot);
    return;
  }
  const uint8_t slot = bleWaitSlot[h];
  if (bleReserveHonored & (1 << (slot - 1))) { bleActivate(h, slot); return; }
  if ((usbBusyMask() & (1 << (slot - 1))) || now - bleWaitSinceMs[h] > 1500) { // a USB device got there first, or no answer
    bleReserveWanted &= (uint8_t)~(1 << (slot - 1));
    bleSendReserve();
    bleWaitSlot[h] = 0;
    bleRefuse(h);
  }
}

// What the module should reconnect to: the Bluetooth devices the slots remember.
void bleKnownSend() {
  for (uint8_t i = 0; i < fw::slots::kBleCount; ++i) {
    const uint8_t slot = fw::slots::kBleOrder[i];
    const fw::slots::Record &r = slotTable.rec[slot];
    const bool has = r.kind == fw::slots::kBle;
    for (uint8_t part = 0; part < 3; ++part) {
      const uint8_t pkt[4] = {CONTROL_BLE_KNOWN, (uint8_t)((part << 4) | slot), has ? r.addr[part * 2] : (uint8_t)0, has ? r.addr[part * 2 + 1] : (uint8_t)0};
      s3Send(LINK_PORT_CONTROL, pkt);
    }
  }
}

void bleForgetSlot(uint8_t slot) {
  if (slot < 1 || slot > BLE_SHARED_SLOT) return;
  const uint8_t h = bleSlotHandle[slot];
  if (h) {
    const uint8_t pkt[4] = {CONTROL_BLE_COMMAND, BLE_CMD_FORGET, h, 0};
    s3Send(LINK_PORT_CONTROL, pkt);
    bleHandleLeft(h);
  }
  slotTable.forget(slot);
  bleKnownDirty = true;
  bleMarkChanged();
}

// The module's button was held 10 seconds: every Bluetooth device is forgotten. USB names are kept.
void bleClearAll() {
  for (uint8_t i = 0; i < fw::slots::kBleCount; ++i) {
    const uint8_t slot = fw::slots::kBleOrder[i];
    if (slotTable.rec[slot].kind == fw::slots::kBle) slotTable.forget(slot);
  }
  bleKnownDirty = true;
  bleMarkChanged();
}

// Factory reset: no slot remembers anything.
void bleWipe() {
  for (uint8_t h = 1; h <= BLE_MAIN_HANDLES; ++h) if (bleHandleSlot[h] || bleWaitSlot[h]) bleHandleLeft(h);
  slotTable.clear();
  slotTable.dirty = false;
  if (loopFsReady && LittleFS.exists(SLOTS_FILE)) LittleFS.remove(SLOTS_FILE);
  bleKnownDirty = true;
  bleMarkChanged();
}

// A piece of a USB device's name, from the host brain (host firmware 9).
void usbNameChunk(uint8_t slot, uint8_t chunk, uint8_t c0, uint8_t c1) {
  if (slot < 1 || slot > HOST_SLOTS) return;
  if (!nameFeed(usbSlotStage[slot], chunk, c0, c1)) return;
  char clean[NAME_CHARS + 1];
  memcpy(clean, usbSlotStage[slot], sizeof(clean));
  nameClean(clean);
  const uint8_t bit = (uint8_t)(1 << (slot - 1));
  const bool isNew = (usbSlotNew & bit) != 0;
  if (isNew || strncmp(slotTable.rec[slot].name, clean, NAME_CHARS) != 0) bleMarkChanged();
  slotTable.usbSeen(slot, clean, isNew);
  usbSlotNew &= (uint8_t)~bit;
}

void bleNameChunk(uint8_t h, uint8_t chunk, uint8_t c0, uint8_t c1) {
  if (h < 1 || h > BLE_MAIN_HANDLES) return;
  if (!nameFeed(bleNameStage[h], chunk, c0, c1)) return;
  memcpy(bleHandleName[h], bleNameStage[h], sizeof(bleHandleName[h]));
  nameClean(bleHandleName[h]);
  if (bleHandleSlot[h]) {
    if (strncmp(slotTable.rec[bleHandleSlot[h]].name, bleHandleName[h], NAME_CHARS) != 0) bleMarkChanged();
    slotTable.bleName(bleHandleSlot[h], bleHandleName[h]);
  }
}

void handleS3Control(const uint8_t packet[4]) {
  const uint8_t type = packet[0] & 0x0F;
  if (type == CONTROL_PORT_MAP) {
    s3Mask = packet[1];
    s3FwVersion = packet[2];
    s3LastStatusMs = millis();
  } else if (type == CONTROL_BLE_STATUS) {
    if (s3Flags != packet[1] || s3Hosts != packet[2] || s3BoardCheck != packet[3]) bleMarkChanged();
    s3Flags = packet[1];
    s3Hosts = packet[2];
    s3BoardCheck = packet[3];
  } else if (type == CONTROL_BLE_ADDRESS) {
    const uint8_t part = packet[1] >> 4, h = packet[1] & 0x0F;
    if (h >= 1 && h <= BLE_MAIN_HANDLES && part < 3) {
      bleHandleAddr[h][part * 2] = packet[2];
      bleHandleAddr[h][part * 2 + 1] = packet[3];
      bleAddrGot[h] |= (uint8_t)(1 << part);
    } else if (h >= 1 && h <= BLE_MAIN_HANDLES && part == 3) { // what kind of device the handle is
      bleHandleKind[h] = packet[2] == MODULE_KIND_USB ? MODULE_KIND_USB : MODULE_KIND_BLE;
      bleAddrGot[h] |= 8;
    }
  } else if (type == CONTROL_DEVICE_NAME) {
    bleNameChunk(packet[1] & 0x0F, packet[1] >> 4, packet[2], packet[3]);
  } else if (type == CONTROL_UPDATE) {
    fwRelayReply(fw::relay::TARGET_BLE, packet);
  } else if (type == CONTROL_BLE_EVENT) {
    if (packet[1] == BLE_EVENT_CLEAR_ALL) bleClearAll();
    else if (packet[1] == BLE_EVENT_REPLACED && packet[2] >= 1 && packet[2] <= BLE_MAIN_HANDLES) { // module 18: forgotten to make room
      const uint8_t h = packet[2], slot = bleHandleSlot[h];
      if (slot) {
        bleHandleLeft(h);
        slotTable.forget(slot);
        bleKnownDirty = true;
        bleMarkChanged();
      }
    }
  } else if (type == CONTROL_USB_ACTIVITY) {
    if (packet[2] == 1) noteActivity(ledUsb);                    // a USB device port: the USB light, as the FoxWizard's own USB device port
    else if (hostPresent()) linkSend(LINK_PORT_CONTROL, packet); // a USB host port: the USB Host side's light
  } else if (type == CONTROL_FLOW) {
    s3AskedPause = packet[1] == 1;
    s3FlowMs = millis();
  }
}

// The host slot a message from one of the module's ports belongs to, 0 if it has none.
uint8_t s3PortSlot(uint8_t port) {
  if (port == LINK_PORT_BLE_DEVICE) return bleDeviceUp() ? BLE_DEVICE_SLOT : 0;
  if (port >= 1 && port <= BLE_MAIN_HANDLES) return bleHandleSlot[port];
  return 0;
}

void pumpS3In() {
  if (!outputsHaveRoom()) return; // an output is backed up: the module waits, as the host brain does
  uint16_t budget = LINK_RX_BUDGET;
  while (budget-- && s3Serial.available() > 0) {
    if (!s3Reader.feed((uint8_t)s3Serial.read())) continue;
    uint32_t word;
    bool first;
    const uint8_t port = decodeLinkWord(s3Reader.frame, word, first);
    s3ListenUntilMs = millis() + 10; // the module listens 25 ms after its heartbeat
    if (port == LINK_PORT_CONTROL) {
      const uint8_t packet[4] = {(uint8_t)(word >> 24), (uint8_t)(word >> 16), (uint8_t)(word >> 8), (uint8_t)word};
      handleS3Control(packet);
      continue;
    }
    if (!s3Present()) continue; // MIDI only counts once the module has identified itself
    uint32_t message[4];
    const uint8_t words = s3Message.feed(word, first, message);
    if (!words) continue;
    const uint8_t slot = s3PortSlot(port);
    if (!slot) continue;
    uint8_t packets[8][4];
    const uint8_t made = s3Down[s3Index(port)].push(message, words, packets);
    for (uint8_t k = 0; k < made; ++k) {
      currentHostPort = slot;
      handleUsbMidiPacket(DEV_HOST, bleSysex[slot == BLE_DEVICE_SLOT ? 0 : 1], packets[k]);
    }
  }
}

// Saved slots: who had which and their names, so a returning device gets its own slot back.
bool saveSlots() {
  rp2040.wdt_reset();
  pauseHostForFlash();
  uint8_t buf[fw::slots::Table::kFileBytes];
  const uint16_t n = slotTable.save(buf);
  File file = LittleFS.open(SLOTS_FILE_TMP, "w");
  bool ok = (bool)file && file.write(buf, n) == n;
  if (file) file.close();
  if (ok) {
    LittleFS.remove(SLOTS_FILE);
    ok = LittleFS.rename(SLOTS_FILE_TMP, SLOTS_FILE);
  } else {
    LittleFS.remove(SLOTS_FILE_TMP);
  }
  resumeHostAfterFlash();
  if (ok) slotTable.dirty = false;
  return ok;
}

void loadSlots() {
  if (!loopFsReady) return;
  File file = LittleFS.open(SLOTS_FILE, "r");
  if (!file) return;
  uint8_t buf[fw::slots::Table::kFileBytes + 1];
  const int n = file.read(buf, sizeof(buf));
  file.close();
  if (n > 0) slotTable.load(buf, (uint16_t)n);
  bleKnownDirty = true;
}

// Waits for a quiet moment, like the loop and the parameter locks do, then saves.
void serviceSlotsSave() {
  if (!slotTable.dirty) { slotsSaveWait = false; return; }
  if (!loopFsReady) return;
  const uint32_t ms = millis();
  if (!slotsSaveWait) { slotsSaveWait = true; slotsChangedMs = ms; return; }
  if (ms - slotsChangedMs < 2000 || ms - lastMusicMs < LOOP_SAVE_QUIET_MS) return;
  saveSlots();
  slotsSaveWait = false;
  slotsChangedMs = ms;
}

void serviceBle() {
  const uint32_t now = millis();
  const bool present = s3Present();
  if (present != s3WasPresent) {
    s3WasPresent = present;
    s3Message = LinkMessageReader();
    for (uint8_t i = 0; i <= BLE_MAIN_HANDLES; ++i) { s3Up[i].reset(); s3Down[i].reset(); }
    if (!present) { // its notes will never get a Note Off
      for (uint8_t h = 1; h <= BLE_MAIN_HANDLES; ++h) bleHandleLeft(h);
      releaseHeldNotes(BLE_DEVICE_SLOT, false);
      s3Flags = 0;
      s3Mask = 0;
    } else {
      applyBrightnessToLeds(); // it forgot the knob
      bleKnownDirty = true;
      bleAllowedSent = 0xFF;
    }
    bleMarkChanged();
  }
  if (!present) { serviceSlotsSave(); return; }

  static bool deviceWas = false;
  const bool deviceNow = (s3Flags & 1) != 0;
  if (deviceWas && !deviceNow) releaseHeldNotes(BLE_DEVICE_SLOT, false);
  deviceWas = deviceNow;

  for (uint8_t h = 1; h <= BLE_MAIN_HANDLES; ++h) {
    const uint8_t bit = (uint8_t)(1 << (h - 1));
    if (s3Mask & bit) {
      if (!bleHandleSlot[h] && !(bleRefused & bit) && bleAddrGot[h] == 15) bleTryAssign(h);
    } else if (bleHandleSlot[h] || bleAddrGot[h] || bleWaitSlot[h] || (bleRefused & bit)) {
      bleHandleLeft(h);
    }
  }

  // A USB device mounted into a USB Host slot a Bluetooth device holds, which happens after a host brain restart: the USB device keeps it.
  if (hostPresent()) {
    for (uint8_t slot = 5; slot <= 7; ++slot) {
      const uint8_t h = bleSlotHandle[slot];
      if (h && (hostPortMask & (1 << hostMaskBit(slot)))) {
        bleRefuse(h);
        bleHandleLeft(h);
      }
    }
    if (now - bleReserveMs >= 500) bleSendReserve(); // the host brain forgets it when it restarts
  }

  // Keep the module told what it may connect to and how many.
  uint8_t active = 0;
  for (uint8_t h = 1; h <= BLE_MAIN_HANDLES; ++h) if (bleHandleSlot[h] || bleWaitSlot[h]) ++active;
  const uint8_t allowed = (uint8_t)(active + bleFreeSlots());
  if (s3Asleep()) { serviceSlotsSave(); return; } // the repeats wait until it is awake, then go out as usual
  if (allowed != bleAllowedSent || now - bleAllowMs >= 1000) {
    bleAllowedSent = allowed;
    bleAllowMs = now;
    const uint8_t pkt[4] = {CONTROL_BLE_COMMAND, BLE_CMD_ALLOW, allowed, 0};
    s3Send(LINK_PORT_CONTROL, pkt);
  }
  if (bleKnownDirty || now - bleKnownMs >= 5000) {
    bleKnownDirty = false;
    bleKnownMs = now;
    bleKnownSend();
  }
  serviceSlotsSave();
}

// ============================================================================================
// Front button: panic / pitch ramp / mod ramp / cc momentary / cc toggle / octave shift
// ============================================================================================
bool octaveShiftActionActive() {
  return globalSettings.buttonAction == BTN_OCTAVE_UP || globalSettings.buttonAction == BTN_OCTAVE_DOWN;
}

// buttonParamB is the channel Octave Up/Down affects (unlike resolveButtonChannel(), "All" here
// genuinely means every channel rather than collapsing to channel 1 — there's no single message
// being sent that needs one specific channel, this just gates which passing notes get shifted).
bool octaveShiftMatchesChannel(uint8_t ch) {
  return globalSettings.buttonParamB > 15 || globalSettings.buttonParamB == ch;
}

// Kills and immediately retriggers (at the new shift) every note this channel currently has held,
// so a mid-note octave change is heard as a pitch jump on the sustained note rather than a dropout
// that needs the key released and re-pressed to resume. Called before currentOctaveShift is
// actually updated, so octaveHeldShiftedNote's old values are still the currently-sounding pitch.
void retriggerHeldNotesForShiftChange(uint8_t channel, int8_t newShift) {
  for (uint16_t note = 0; note < 128; ++note) {
    uint8_t oldShifted = octaveHeldShiftedNote[channel][note];
    if (oldShifted == 0xFF) continue; // nothing currently held for this original note
    uint8_t inputDevice = octaveHeldInputDevice[channel][note];
    uint8_t velocity = octaveHeldVelocity[channel][note];

    dispatchNoteEvent(inputDevice, channel, false, oldShifted, 0); // kill the old pitch

    int16_t newShiftedI = (int16_t)note + newShift;
    if (newShiftedI < 0 || newShiftedI > 127) {
      // Out of range at the new shift: stays silent (matching route transpose's own out-of-range
      // behavior) until the key is released and pressed again.
      octaveHeldShiftedNote[channel][note] = 0xFF;
      continue;
    }
    uint8_t newShifted = (uint8_t)newShiftedI;
    octaveHeldShiftedNote[channel][note] = newShifted;
    dispatchNoteEvent(inputDevice, channel, true, newShifted, velocity); // start the new pitch
  }
}

void resetButtonRuntimeState() {
  buttonHeld = false;
  ccToggleState = false;
  noteToggleState = false;
  octaveToggleState = false;
  currentOctaveShift = 0;
  rampActive = false;
  rampValue = 0;
  memset(octaveHeldShiftedNote, 0xFF, sizeof(octaveHeldShiftedNote));
}

uint8_t resolveButtonChannel() {
  return (globalSettings.buttonParamB > 15) ? 0 : globalSettings.buttonParamB; // "All" collapses to ch1 for single-channel messages
}

// What panic stops inside the FoxWizard: every held note, arp, echo, stutter and the loop.
void panicStopEngines() {
  memset(noteOwners, 0, sizeof(noteOwners)); // nothing is held by anyone now
  arpPanic(); // otherwise a held arp keeps stepping right after
  echoStop();
  stutterHeldCount = 0;
  stutterStop();
  looper.cancelRecording();
  looperStop(); // the loop stays, a tap plays it again
}

// A preset change (1.103) first releases every held key through the routes as they are, then stops the same things as panic,
// then sends Reset All Controllers, All Notes Off and All Sound Off to where
// the routes send, not to every channel of every port as Panic does, which would hit every device each time a preset is
// picked. For each port: the channels of every enabled route that outputs to it (with a Live Ch override and the Break Off a
// Quad channel), and any channel a note has been sent on, which covers input no route took. The panic goes straight to those
// destinations, not in at the input: a route would filter or remap a CC, and a panic must not be.
void presetSilence() {
  releaseHeldNotes(0, true); // first the keys held right now, in at the input: each route, arp and feature sends its own Note Offs
  panicStopEngines();
  const uint16_t available = availablePorts() & ~launchpadPorts; // a Launchpad's lights are not notes
  uint16_t channelsOn[PORT_COUNT];
  for (uint8_t b = 0; b < PORT_COUNT; ++b) channelsOn[b] = notedChannels[b];
  for (uint16_t i = 0; i < routeCount; ++i) {
    const RouteData &r = routes[i];
    if (!(r.flags & 0x80)) continue;
    uint16_t channels = routeChannelMask(i);
    if (r.launchpadQuad & 0x01) channels |= 1u << quadChannel(r);
    const uint16_t ports = routeOutputsNow(r);
    for (uint8_t b = 0; b < PORT_COUNT; ++b) if (ports & (1u << b)) channelsOn[b] |= channels;
  }
  for (uint8_t channel = 0; channel < 16; ++channel) {
    uint16_t mask = 0;
    for (uint8_t b = 0; b < PORT_COUNT; ++b) if (channelsOn[b] & (1u << channel)) mask |= 1u << b;
    mask &= available;
    if (!mask) continue;
    sendToOutputs(mask, 0xB0, channel, 121, 0, 3);
    sendToOutputs(mask, 0xB0, channel, 123, 0, 3);
    sendToOutputs(mask, 0xB0, channel, 120, 0, 3);
  }
  memset(notedChannels, 0, sizeof(notedChannels));
  memset(notesOut, 0, sizeof(notesOut)); // every note was just sent off
}

// Everything panic does except the confirmation flashes, which hold the main loop.
void panicSilence() {
  panicStopEngines();
  // Deliberately NOT sending an individual Note Off for every note on every channel here — that's
  // 16 x 128 x 2 ports = 4096+ messages, which over a 31250-baud DIN line takes close to 2 seconds
  // of real transmit time and makes "panic" feel broken instead of instant. CC 120 (All Sound Off)
  // and CC 123 (All Notes Off) already silence essentially all MIDI gear immediately; the full
  // per-note sweep is a legacy fallback for very old non-compliant synths that's not worth trading
  // away a responsive panic button for. 96 messages total here, well under 100ms even on DIN.
  for (uint8_t channel = 0; channel < 16; ++channel) {
    sendToOutputs(availablePorts(), 0xB0, channel, 121, 0, 3); // Reset All Controllers
    sendToOutputs(availablePorts(), 0xB0, channel, 123, 0, 3); // All Notes Off
    sendToOutputs(availablePorts(), 0xB0, channel, 120, 0, 3); // All Sound Off
    serviceLeds();
  }
}

void sendPanic() {
  panicSilence();
  drainTrsOut(); // panic goes out before the confirmation flashes
  allLedConfirmationFlashes();
}

// buttonParamA for Pitch/Mod is the ramp's length for a full sweep (1.58): 0 instant, else a
// fw::MusicalDivision + 1 at the current BPM, same as the mapped ramps. Anything past the division
// list (a CC or note number from another button mode) plays as a quarter note.
uint32_t rampLengthMs(uint8_t divisionPlus1) {
  if (divisionPlus1 == 0) return 0;
  const uint8_t d = divisionPlus1 <= fw::kMusicalDivisionCount ? divisionPlus1 : 6;
  return (uint32_t)(fw::divisionDurationUs(arpDivisionFrom(d), clockEngine.bpm()) / 1000);
}

void startRamp(bool rising) {
  rampActive = true;
  rampRising = rising;
  rampStartValue = rampValue;
  rampStartMs = millis();

  bool isPitch = (globalSettings.buttonAction == BTN_PITCH_UP || globalSettings.buttonAction == BTN_PITCH_DOWN);
  int16_t maxVal = isPitch ? 8191 : 127;
  int16_t target = rising ? maxVal : 0;

  // buttonParamA sets how long a FULL 0<->maxVal sweep takes. If this leg only has to cover part
  // of that distance — e.g. the button was released partway through the rise — scale the duration
  // down proportionally so the ramp's actual rate stays constant, instead of a short partial leg
  // taking just as long as a full sweep would.
  const uint32_t fullSweepMs = rampLengthMs(globalSettings.buttonParamA);
  int32_t remainingDistance = abs((int32_t)target - (int32_t)rampStartValue);
  rampDurationMs = (uint32_t)((int64_t)remainingDistance * fullSweepMs / maxVal);
}

void serviceRamp() {
  if (!rampActive) return;
  const uint32_t now = millis();

  bool isPitch = (globalSettings.buttonAction == BTN_PITCH_UP || globalSettings.buttonAction == BTN_PITCH_DOWN);
  int16_t maxVal = isPitch ? 8191 : 127;
  int16_t target = rampRising ? maxVal : 0;

  // Interpolate directly from elapsed time rather than pre-dividing the sweep into a fixed number
  // of steps at a fixed interval: at short durations (well under a second), a handful of coarse
  // steps quantized to whole milliseconds collapses many different speed settings down to the same
  // 0ms or 1ms-per-step timing, making them sound identical. Recomputing the target value fresh
  // from now - rampStartMs every tick uses the device's full time resolution instead, and only
  // actually sends a MIDI message when that recomputed value has changed.
  uint32_t elapsed = now - rampStartMs;
  bool done = (rampDurationMs == 0 || elapsed >= rampDurationMs);
  int16_t newValue = done ? target
    : (int16_t)(rampStartValue + (int32_t)(target - rampStartValue) * (int32_t)elapsed / (int32_t)rampDurationMs);

  if (newValue != rampValue) {
    rampValue = newValue;
    uint8_t channel = resolveButtonChannel();
    if (isPitch) {
      bool down = (globalSettings.buttonAction == BTN_PITCH_DOWN);
      int16_t bend = down ? -rampValue : rampValue;
      uint16_t centered = (uint16_t)(8192 + bend);
      sendToOutputs(availablePorts(), 0xE0, channel, centered & 0x7F, (centered >> 7) & 0x7F, 3);
    } else {
      sendToOutputs(availablePorts(), 0xB0, channel, 1, (uint8_t)rampValue, 3);
    }
  }

  if (done && !rampRising) rampActive = false;
}

void sendCc(uint8_t value) {
  uint8_t channel = resolveButtonChannel();
  sendToOutputs(availablePorts(), 0xB0, channel, globalSettings.buttonParamA, value, 3);
}

// ============================================================================================
// Mapper ramps (1.48): the same Pitch/Mod ramp the front button has (see startRamp/serviceRamp
// above), reachable from any mapping instead of only the one front button. Several can run at
// once, in a small pool of slots rather than one per mapping entry, since a ramp mapped to an
// arbitrary note or CC is rarely held on more than a handful of sources at the same time.
// ============================================================================================
constexpr uint8_t MAPPER_RAMP_SLOTS = 8;
struct MapperRamp {
  bool active = false;
  bool rising = false;
  bool isPitch = false;
  bool pitchDown = false; // only meaningful when isPitch
  uint8_t ccNumber = 0;   // CC and Mod ramps (Mod is a CC Ramp fixed to CC 1)
  uint16_t chans = 0;
  uint16_t ports = 0;
  int16_t startValue = 0;
  int16_t value = 0;
  uint32_t startMs = 0;
  uint32_t durationMs = 0;
  const void *owner = nullptr; // the MapAction this ramp belongs to, so a release finds it again
};
MapperRamp mapperRamps[MAPPER_RAMP_SLOTS];

int8_t findMapperRampSlot(const void *owner) {
  for (uint8_t i = 0; i < MAPPER_RAMP_SLOTS; ++i) if (mapperRamps[i].active && mapperRamps[i].owner == owner) return i;
  return -1;
}

// rising: a press ramps toward the max, a release ramps back to 0, same as the front button.
// divisionPlus1: 0 is instant, 1-19 is a fw::MusicalDivision + 1 — same "divisionPlus1" convention
// Echo and Stutter use, picked from the same dropdown, rather than the front button's raw 0-127
// speed dial (confusing here, with no visible unit).
void startMapperRamp(const void *owner, bool rising, bool isPitch, bool pitchDown, uint8_t ccNumber,
                      uint16_t chans, uint16_t ports, uint8_t divisionPlus1) {
  int8_t slot = findMapperRampSlot(owner);
  if (slot < 0) {
    if (!rising) return; // a release with nothing actively ramping: nothing to fall from
    for (uint8_t i = 0; i < MAPPER_RAMP_SLOTS; ++i) if (!mapperRamps[i].active) { slot = i; break; }
    if (slot < 0) return; // every slot busy, drop it rather than steal one mid-ramp
  }
  MapperRamp &r = mapperRamps[slot];
  const int16_t maxVal = isPitch ? 8191 : 127;
  const int16_t target = rising ? maxVal : 0;
  if (!r.active) r.value = 0; // a fresh ramp always starts from 0, same as the button's at boot
  r.active = true;
  r.rising = rising;
  r.isPitch = isPitch;
  r.pitchDown = pitchDown;
  r.ccNumber = ccNumber;
  r.chans = chans;
  r.ports = ports;
  r.owner = owner;
  r.startValue = r.value;
  r.startMs = millis();
  const uint32_t fullSweepMs = rampLengthMs(divisionPlus1);
  int32_t remainingDistance = abs((int32_t)target - (int32_t)r.startValue);
  r.durationMs = fullSweepMs == 0 ? 0 : (uint32_t)((int64_t)remainingDistance * fullSweepMs / maxVal);
}

void serviceMapperRamps() {
  const uint32_t now = millis();
  for (uint8_t i = 0; i < MAPPER_RAMP_SLOTS; ++i) {
    MapperRamp &r = mapperRamps[i];
    if (!r.active) continue;
    const int16_t maxVal = r.isPitch ? 8191 : 127;
    const int16_t target = r.rising ? maxVal : 0;
    uint32_t elapsed = now - r.startMs;
    bool done = (r.durationMs == 0 || elapsed >= r.durationMs);
    int16_t newValue = done ? target
      : (int16_t)(r.startValue + (int32_t)(target - r.startValue) * (int32_t)elapsed / (int32_t)r.durationMs);
    if (newValue != r.value) {
      r.value = newValue;
      for (uint8_t c = 0; c < 16; ++c) {
        if (!(r.chans & (1u << c))) continue;
        if (r.isPitch) {
          int16_t bend = r.pitchDown ? -r.value : r.value;
          uint16_t centered = (uint16_t)(8192 + bend);
          sendToOutputs(r.ports, 0xE0, c, centered & 0x7F, (centered >> 7) & 0x7F, 3);
        } else {
          sendToOutputs(r.ports, 0xB0, c, r.ccNumber, (uint8_t)r.value, 3);
        }
      }
    }
    if (done && !r.rising) r.active = false;
  }
}

// Note momentary/toggle reuse buttonParamA as the note number (0-127, same field cc actions use
// for the cc number) and buttonParamB as the channel — no protocol/struct changes needed.
void sendNote(bool on) {
  uint8_t channel = resolveButtonChannel();
  uint8_t note = globalSettings.buttonParamA;
  uint8_t statusHi = on ? 0x90 : 0x80;
  uint8_t velocity = on ? 127 : 0;
  sendToOutputs(availablePorts(), statusHi, channel, note, velocity, 3);
}

void setOctaveShift(int8_t newShift) {
  // Unlike resolveButtonChannel()'s single-channel collapse, "All" here needs every channel
  // retriggered, not just channel 1 — octaveShiftMatchesChannel() treats "All" the same way when
  // deciding which passing notes to shift in the first place.
  if (newShift != currentOctaveShift) {
    if (globalSettings.buttonParamB > 15) {
      for (uint8_t ch = 0; ch < 16; ++ch) retriggerHeldNotesForShiftChange(ch, newShift);
    } else {
      retriggerHeldNotesForShiftChange(globalSettings.buttonParamB, newShift);
    }
  }
  currentOctaveShift = newShift;
}

void onButtonPress() {
  buttonHeld = true;
  switch (globalSettings.buttonAction) {
    case BTN_PANIC: sendPanic(); break;
    case BTN_PITCH_UP: case BTN_PITCH_DOWN: startRamp(true); break;
    case BTN_MOD: startRamp(true); break;
    case BTN_CC_MOMENTARY: sendCc(127); break;
    case BTN_CC_TOGGLE:
      ccToggleState = !ccToggleState;
      sendCc(ccToggleState ? 127 : 0);
      break;
    case BTN_OCTAVE_UP:
      if (globalSettings.buttonToggleMomentary) { octaveToggleState = !octaveToggleState; setOctaveShift(octaveToggleState ? 12 : 0); }
      else setOctaveShift(12);
      break;
    case BTN_OCTAVE_DOWN:
      if (globalSettings.buttonToggleMomentary) { octaveToggleState = !octaveToggleState; setOctaveShift(octaveToggleState ? -12 : 0); }
      else setOctaveShift(-12);
      break;
    case BTN_NOTE_MOMENTARY: sendNote(true); break;
    case BTN_NOTE_TOGGLE:
      noteToggleState = !noteToggleState;
      sendNote(noteToggleState);
      break;
    case BTN_TAP_TEMPO: tapTempo(); break;
    case BTN_LOOPER: looperButtonPress(); break;
    case BTN_PRESET: presetRequestAction(0, 0xFF); break;
  }
}

void onButtonRelease() {
  buttonHeld = false;
  switch (globalSettings.buttonAction) {
    case BTN_PITCH_UP: case BTN_PITCH_DOWN: case BTN_MOD:
      startRamp(false);
      break;
    case BTN_CC_MOMENTARY: sendCc(0); break;
    case BTN_OCTAVE_UP: case BTN_OCTAVE_DOWN:
      if (!globalSettings.buttonToggleMomentary) setOctaveShift(0);
      break;
    case BTN_NOTE_MOMENTARY: sendNote(false); break;
    default: break;
  }
}

void serviceButton() {
  const uint32_t now = millis();
  const bool reading = digitalRead(PIN_BUTTON);

  if (reading != lastButtonReading) {
    lastButtonChangeMs = now;
    lastButtonReading = reading;
  }

  if (now - lastButtonChangeMs < BUTTON_DEBOUNCE_MS) return;
  if (reading == stableButtonState) return;

  stableButtonState = reading;
  // In the cable tester the button is Restart and nothing else, its own press and release never reach the
  // Button Action. testerButtonHeld also keeps a press that began in the tester from acting after it ends.
  static bool testerButtonHeld = false;
  if (stableButtonState == LOW && testerOn) { testerButtonHeld = true; testerReset(); return; }
  if (stableButtonState != LOW && testerButtonHeld) { testerButtonHeld = false; return; }
  if (stableButtonState == LOW) onButtonPress();
  else onButtonRelease();
}

// ============================================================================================
// Setup / loop
// ============================================================================================
void setup() {
  paintStack();
  const uint32_t scratch2 = watchdog_hw->scratch[2];
  if ((scratch2 & 0xFFFF0000u) == 0xFA170000u) { // a hard fault saved where it stopped
    lastFaultSeen = true;
    lastFaultPc = watchdog_hw->scratch[3];
    lastRestartCrumb = (uint16_t)scratch2;
  } else if (watchdog_enable_caused_reboot()) { // a timeout, not a restart the unit asked for
    lastRestartCrumb = (uint16_t)scratch2;
  }
  watchdog_hw->scratch[2] = 0;
  watchdog_hw->scratch[3] = 0;
  pinMode(PIN_LED_OUT, OUTPUT);
  pinMode(PIN_LED_USB, OUTPUT);
  pinMode(PIN_LED_IN, OUTPUT);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  setAllLedLevels(0, 0, 0);

  // A button held while plugging in no longer resets the unit (2.1), an accidental press could. Patchling's Factory Reset button does it.

  // Manufacturer/product descriptors must be set before TinyUSBDevice.begin() — that's when USB
  // enumeration happens, and it's what makes the OS/DAW show "FoxWizard" instead of a generic
  // "RP2040" in the MIDI port list.
  TinyUSBDevice.setManufacturerDescriptor(USB_DESCRIPTOR_NAME);
  TinyUSBDevice.setProductDescriptor(USB_DESCRIPTOR_NAME);

  if (!TinyUSBDevice.isInitialized()) {
    TinyUSBDevice.begin(0);
  }

  usb_midi.setStringDescriptor(USB_DESCRIPTOR_NAME);
  usb_midi.begin();

  if (TinyUSBDevice.mounted()) {
    TinyUSBDevice.detach();
    delay(10);
    TinyUSBDevice.attach();
  }

  Serial1.setTX(PIN_DIN_MIDI_TX);
  Serial1.setRX(PIN_DIN_MIDI_RX);
  Serial1.setFIFOSize(256); // room for TRS/DIN input while the loop holds off reading it
  Serial1.begin(DIN_BAUD);

  looper.setEraseHook(looperEraseHook, nullptr); // Note Delete
  linkSerial.begin(LINK_BAUD);
  gpio_pull_up(PIN_LINK_RX); // holds the line idle with no host brain attached, so it reads nothing
  s3Serial.begin(LINK_BAUD);
  gpio_pull_up(PIN_S3_RX); // the same for the Bluetooth module

  loadFromFlash();
  applyBrightnessToLeds();
  resetButtonRuntimeState();
  looperStorageBegin();
  presetBegin(false);
  loadSlots(); // who had which Bluetooth and USB Host slot, and their names
  routeNotesOffArmed = true;

  clockEngine.begin(clockConfig(), time_us_64());
  startupSequence();
  rp2040.wdt_begin(WATCHDOG_MS); // last resort: a hang anywhere reboots instead of staying frozen
}

void loop() {
  const uint32_t loopStartUs = micros();
  rp2040.wdt_reset();

  // The OTA bootloader installs the staged firmware during this reboot, then starts it.
  if (fwRebootPending && (int32_t)(millis() - fwRebootAtMs) >= 0) rp2040.reboot();

#ifdef TINYUSB_NEED_POLLING_TASK
  TinyUSBDevice.task();
#endif

  CRUMB(70);
  serviceTiming(); // before any input, so a long run of it can't hold the clock up
  CRUMB(71);
  pumpUsbIn();
  CRUMB(72);
  pumpDinIn();
  if (testerOn) serviceTester();
  CRUMB(73);
  pumpHostIn();
  pumpS3In();
  CRUMB(74);
  serviceStuckNoteGuard();
  serviceBle();
  serviceButton();
  servicePresets(); // after every input of this pass, before anything that reads the routes
  servicePresetImage();
  servicePresetNames();
  serviceCommit();
  serviceRamp();
  serviceLeds();
  serviceClock();
  serviceArps();
  CRUMB(75);
  serviceMapperRamps();
  serviceRouteNotesOff();
  CRUMB(76);
  serviceLooper();
  CRUMB(77);
  serviceStutter();
  serviceEcho();
  CRUMB(78);
  serviceLaunchpadLights();
  servicePlocks();
  serviceLearnTimeout();
  CRUMB(79);
  pumpTrsOut();
  pumpUsbOut();
  CRUMB(81);
  serviceFwRelay();
  serviceLinkFlow();
  serviceS3Flow();
  CRUMB(82);
  pumpLinkOut();
  pumpS3Out();
  CRUMB(80);
  sampleMemory();

  const uint32_t passUs = micros() - loopStartUs;
  if (passUs > perfLoopMaxUs) perfLoopMaxUs = passUs > 65535 ? 65535 : (uint16_t)passUs;
  const uint16_t waiting = (uint16_t)linkSerial.available();
  if (waiting > perfLinkHigh) perfLinkHigh = waiting;
  const uint16_t trsUsed = TRS_QUEUE_BYTES - 1 - trsFree();
  if (trsUsed > perfTrsHigh) perfTrsHigh = trsUsed;
  const uint16_t usbUsed = USB_QUEUE_PACKETS - 1 - usbQueueFree();
  if (usbUsed > perfUsbHigh) perfUsbHigh = usbUsed;
}
