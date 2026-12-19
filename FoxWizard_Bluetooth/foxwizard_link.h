#pragma once

// Shared by the main brain and both modules. Keep the copies in FoxWizard_Main, FoxWizard_USB_Host and
// FoxWizard_Bluetooth identical. Frame format and ports: HARDWARE.md.

#include <stdint.h>
#include <string.h>

#include "ump.h"

constexpr uint32_t LINK_BAUD = 1000000;

constexpr uint8_t LINK_PORT_ALL = 0;      // main -> host: every USB device and every DIN OUT
constexpr uint8_t LINK_PORT_DIN = 5;      // host -> main: DIN IN. main -> host: DIN OUT 1, 6-9 = OUT 2-5
constexpr uint8_t LINK_PORT_CONTROL = 15; // both ways: link control frames, never MIDI
constexpr uint8_t LINK_PORT_COUNT = 16;

// USB Host slots (host firmware 6, main 1.74): 1-7. Slots 1-4 are link ports 1-4, slots 5-7 are link
// ports 10-12, which leaves 13 and 14 for BLE MIDI. In the port map frame's mounted-slots byte,
// slots 1-4 are bits 0-3 and slots 5-7 are bits 5-7, with bit 4 left to say a TRS board is fitted.
constexpr uint8_t HOST_SLOTS = 7;
inline uint8_t hostLinkPort(uint8_t slot) { return slot <= 4 ? slot : slot + 5; }
inline uint8_t hostSlotFromLink(uint8_t port) { return (port >= 1 && port <= 4) ? port : ((port >= 10 && port <= 12) ? port - 5 : 0); }
inline uint8_t hostMaskBit(uint8_t slot) { return slot <= 4 ? slot - 1 : slot; }

// The Bluetooth module (the ESP32-S3) is on its own link with the same frames. Its ports: 1-8 are BLE Host connections (the
// handle the module gives each one), 9 is BLE Device, the FoxWizard's own Bluetooth MIDI port, 15 is control. The main brain
// gives each BLE Host a USB Host slot (5-7) or the shared slot 8, see the slots table in HARDWARE.md.
constexpr uint8_t LINK_PORT_BLE_DEVICE = 9;
constexpr uint8_t BLE_HANDLES = 8;

// Control frame types, carried in the CIN field of a port 15 frame.
constexpr uint8_t CONTROL_PORT_MAP = 1; // host -> main. byte 1 = port mask, 2 = fw version, 3 = drops
constexpr uint8_t CONTROL_FLOW = 2;     // both ways. byte 1 = 1 pause, 0 resume
constexpr uint8_t CONTROL_HOST_RESTART = 3; // host -> main. byte 1 = last restart reason, 2 = hub port, 3 = restart count
constexpr uint8_t CONTROL_BRIGHTNESS = 4; // main -> host. byte 1 = ledBrightnessStep (0-10), for the USB host module's status LED
constexpr uint8_t CONTROL_HOST_HUB = 6;    // host -> main. byte 1 = downstream jacks of the hubs attached (0 no hub), 2 = hubs attached, 3 = devices waiting for a free slot
constexpr uint8_t CONTROL_HOST_REPORT = 5; // host -> main. byte 1 = index, 2-3 = report bytes 2*index and 2*index+1
// Slots shared by USB Host and BLE Host (host firmware 9, Bluetooth module 1, main 2.2).
constexpr uint8_t CONTROL_SLOT_RESERVE = 7;  // main -> host: byte 1 = USB Host slots held for a Bluetooth device, slot n is bit n-1. host -> main: the ones it is keeping free
constexpr uint8_t CONTROL_DEVICE_NAME = 8;   // host or Bluetooth module -> main: byte 1 = chunk << 4 | slot or handle, 2-3 = two name characters, 0 ends it
constexpr uint8_t CONTROL_BLE_STATUS = 9;    // Bluetooth module -> main: byte 1 = bit 0 BLE Device connected, 1 learning, 2 scanning, 3 peripheral window, 4 USB port is a host port, 5 unused, the port never changes role by itself, 6 Bluetooth radio is off, 7 asleep (module 14), 2 = devices connected on its handles, 3 = board check (0 fine)
constexpr uint8_t CONTROL_BLE_ADDRESS = 10;  // Bluetooth module -> main: byte 1 = part << 4 | handle, 2-3 = two address bytes, parts 0-2. Part 3: byte 2 = MODULE_KIND_*. A USB device's "address" is its vendor id, product id and a hash of its serial number
constexpr uint8_t CONTROL_BLE_KNOWN = 11;    // main -> Bluetooth module: byte 1 = part << 4 | slot, 2-3 = two address bytes, parts 0-2. All zero clears the slot
constexpr uint8_t CONTROL_BLE_COMMAND = 12;  // main -> Bluetooth module: byte 1 = BLE_CMD_*, byte 2 = its value
constexpr uint8_t CONTROL_BLE_EVENT = 13;    // Bluetooth module -> main: byte 1 = BLE_EVENT_*
constexpr uint8_t BLE_EVENT_CLEAR_ALL = 1;   // the button was held 10 seconds: forget every Bluetooth device
constexpr uint8_t BLE_EVENT_REPLACED = 2;    // module 18: byte 2 = the handle it dropped and forgot to make room for a new device while adding
constexpr uint8_t BLE_CMD_LEARN = 1;         // value 1 starts learning (scan, connect and remember compatible devices), 0 stops it
constexpr uint8_t BLE_CMD_ALLOW = 2;         // value = devices (Bluetooth or USB) it may have connected at once, 0 to 8
constexpr uint8_t BLE_CMD_DISCONNECT = 3;    // value = handle
constexpr uint8_t BLE_CMD_FORGET = 4;        // value = handle, disconnects it and removes the Bluetooth bond
constexpr uint8_t BLE_CMD_USB_ROLE = 5;      // value 0 the module's USB port is a USB MIDI host, 1 a USB MIDI device. Saved, then the module restarts
constexpr uint8_t BLE_CMD_RADIO = 6;         // value 0 the Bluetooth radio is on, 1 it is off. Saved, then the module restarts. USB devices on the module carry on
constexpr uint8_t BLE_CMD_FACTORY = 7;       // the main brain was factory reset: forget every Bluetooth device and bond, the USB port is a host, the radio is on, as a new unit. Saved, then the module restarts
constexpr uint8_t MODULE_KIND_USB = 1;       // what a handle on the module is: a USB MIDI device on its USB host port
constexpr uint8_t MODULE_KIND_BLE = 2;       // or a Bluetooth MIDI device
constexpr uint8_t NAME_CHARS = 24;
constexpr uint8_t NAME_CHUNKS = NAME_CHARS / 2;

// Relayed firmware update (main 2.3, host brain 10, Bluetooth module 2). Patchling sends the image to the main brain as it always has,
// and the main brain passes each piece to the chosen module as a block: a head frame, the bytes three to a frame, and a tail frame with
// a CRC-16. The module checks the block, acts on it and answers with a reply frame, and the main brain sends the next block only then.
// So nothing is in flight while the module writes flash, and a block that arrives damaged is sent again. The module's own MD5 check at
// the end covers the whole image. Byte 0 of an update frame is CONTROL_UPDATE in the low nibble and the op in the high nibble.
constexpr uint8_t CONTROL_UPDATE = 14;
// MIDI or a new device on the Bluetooth side's USB port (Bluetooth module 16, main 2.21, host 13). Bluetooth module -> main: byte 1 = 0 MIDI,
// 1 a device plugged in, byte 2 = 0 the port is a USB host, 1 a USB device. Host: the main brain passes it to the USB Host side, whose light
// fades blue or white. Device: the main brain's own USB light flashes. The Bluetooth side's own light stays for Bluetooth.
constexpr uint8_t CONTROL_USB_ACTIVITY = 15;
constexpr uint8_t UPD_HEAD = 1;     // main -> module: byte 1 = UPD_CMD_*, 2 = block length
constexpr uint8_t UPD_BYTES = 2;    // main -> module: three bytes of the block, the last frame padded with zeros
constexpr uint8_t UPD_TAIL = 3;     // main -> module: bytes 1-2 = CRC-16 (high first) of the command, length and block, 3 = UPD_CMD_*
constexpr uint8_t UPD_REPLY = 4;    // module -> main: byte 1 = UPD_CMD_*, 2 = UPD_* status, 3 = see the statuses
constexpr uint8_t UPD_CMD_BEGIN = 1; // block: image size (3 bytes, high first), MD5 (16 bytes). Starts an update, dropping any half-sent one
constexpr uint8_t UPD_CMD_DATA = 2;  // block: chunk number (2 bytes, high first), then up to 128 bytes of the image
constexpr uint8_t UPD_CMD_END = 3;   // no block: checks the size and MD5, stages the image and restarts the module
constexpr uint8_t UPD_OK = 0;        // reply byte 3 = for DATA the chunk number's low byte, else 0
constexpr uint8_t UPD_BAD_BLOCK = 1; // the block arrived damaged or short, send it again
constexpr uint8_t UPD_BAD_INDEX = 2; // a chunk other than the next one, byte 3 = the chunk it wants, low byte
constexpr uint8_t UPD_NOT_READY = 3; // no update was begun
constexpr uint8_t UPD_ERROR = 4;     // the module's updater refused, byte 3 = its error code
constexpr uint8_t UPD_BLOCK_MAX = 132;
constexpr uint8_t UPD_CHUNK_BYTES = 128;
constexpr uint32_t UPD_SILENCE_MS = 15000; // a module with an update open and nothing heard this long gives it up

// The host report (host fw 3): what the host brain knew when it last restarted, sent a few times
// after a recovery restart. Multi-byte values are little-endian.
constexpr uint8_t HOST_REPORT_LAYOUT = 2;      // 1: 4 slots, 16 events from byte 112, 240 bytes
constexpr uint16_t HOST_REPORT_BYTES = 360;
constexpr uint8_t HOST_REPORT_PORT_BYTES = 24; // per slot, 7 of them from byte 16. Byte 0: bit 0 mounted, 1 writable, 2-4 its hub port, 5-6 tier
constexpr uint8_t HOST_REPORT_EVENTS = 22;     // 8 bytes each, from byte 184, oldest first
// Host report event types
constexpr uint8_t HOST_EVENT_BOOT = 1;     // a = restart reason
constexpr uint8_t HOST_EVENT_MOUNT = 2;    // VID and PID are in the port block
constexpr uint8_t HOST_EVENT_UNMOUNT = 3;
constexpr uint8_t HOST_EVENT_SKIP = 4;     // the port accepted nothing for 1 s, its output is being dropped
constexpr uint8_t HOST_EVENT_RESTART = 5;  // a = reason
constexpr uint8_t HOST_EVENT_FAULT = 6;    // a = USB driver fault code
constexpr uint8_t HOST_EVENT_FULL = 7;     // a = device address. It came while all four USB Host slots were taken, and waits
constexpr uint8_t HOST_EVENT_TRACE = 8;    // port = what (FOXWIZARD_TRACE_*), a and b as that says
constexpr uint8_t HOST_EVENT_DEVICE = 9;   // a USB device finished enumerating. port = its hub port, a = its address, b = speed (0 full, 1 low, 2 high)
// Where the host brain's loop was, for a restart the watchdog caused
constexpr uint8_t HOST_STAGE_USB_TASK = 1, HOST_STAGE_LINK_IN = 2, HOST_STAGE_DIN_IN = 3, HOST_STAGE_USB_IN = 4,
                  HOST_STAGE_DISPATCH = 5, HOST_STAGE_USB_OUT = 6, HOST_STAGE_DIN_OUT = 7, HOST_STAGE_CONTROL = 8,
                  HOST_STAGE_LINK_OUT = 9, HOST_STAGE_LEDS = 10;

// Why the host brain last restarted, for CONTROL_HOST_RESTART and GET_STATUS.
constexpr uint8_t RESTART_NONE = 0;  // powered up normally
constexpr uint8_t RESTART_HANG = 1;  // watchdog: the loop stopped, usually the USB driver halting on a device error
constexpr uint8_t RESTART_WEDGE = 2; // queued output to one USB Host port stopped draining
constexpr uint8_t RESTART_DATA_SEQ = 3; // the USB driver hit a data sequence (DATA0/DATA1) mismatch
constexpr uint8_t RESTART_BUF_CTRL = 4; // the USB driver armed a buffer that was already armed
constexpr uint8_t RESTART_STALL = 5;    // the USB driver was asked to clear a device's stalled endpoint

constexpr uint32_t FLOW_REPEAT_MS = 100; // flow state is resent this often
constexpr uint32_t FLOW_EXPIRY_MS = 500; // a pause with no repeat this long is treated as resume

// The link carries UMP, the MIDI 2.0 packet (ump.h), one 32-bit word to a frame. Each side converts to and from the USB
// MIDI 1.0 packets its own code uses at the edge of the link, so a MIDI 2.0 message passes through unchanged and a MIDI 1.0
// one is a UMP packet that carries it exactly.
//
// A frame is 6 bytes. Byte 0 is the only one with bit 7 set: bits 6-3 the port, bit 2 set on the first word of a message.
// Bytes 1-5 are the 32 bit word, 7 bits at a time, most significant first (4 bits in byte 1). A message is 1 to 4 words, its
// length the Message Type of its first word, so a message type added later passes through without being understood.
constexpr uint8_t LINK_FRAME_BYTES = 6;

struct LinkFrame {
  uint8_t b[LINK_FRAME_BYTES];
};

struct MidiPacket {
  uint8_t b[4];
};

inline void encodeLinkWord(uint8_t port, uint32_t word, bool first, LinkFrame &f) {
  f.b[0] = 0x80 | ((port & 0x0F) << 3) | (first ? 0x04 : 0x00);
  f.b[1] = (uint8_t)((word >> 28) & 0x0F);
  f.b[2] = (uint8_t)((word >> 21) & 0x7F);
  f.b[3] = (uint8_t)((word >> 14) & 0x7F);
  f.b[4] = (uint8_t)((word >> 7) & 0x7F);
  f.b[5] = (uint8_t)(word & 0x7F);
}

// Returns the port.
inline uint8_t decodeLinkWord(const LinkFrame &f, uint32_t &word, bool &first) {
  word = ((uint32_t)(f.b[1] & 0x0F) << 28) | ((uint32_t)f.b[2] << 21) | ((uint32_t)f.b[3] << 14) | ((uint32_t)f.b[4] << 7) | f.b[5];
  first = (f.b[0] & 0x04) != 0;
  return (f.b[0] >> 3) & 0x0F;
}

// Control frames (port 15) are one word whose 4 bytes are the type then 3 bytes of data.
inline void encodeLinkFrame(uint8_t port, const uint8_t pkt[4], LinkFrame &f) {
  encodeLinkWord(port, ((uint32_t)pkt[0] << 24) | ((uint32_t)pkt[1] << 16) | ((uint32_t)pkt[2] << 8) | pkt[3], true, f);
}

inline uint8_t decodeLinkFrame(const LinkFrame &f, uint8_t pkt[4]) {
  uint32_t word; bool first;
  const uint8_t port = decodeLinkWord(f, word, first);
  pkt[0] = (uint8_t)(word >> 24); pkt[1] = (uint8_t)(word >> 16); pkt[2] = (uint8_t)(word >> 8); pkt[3] = (uint8_t)word;
  return port;
}

inline uint16_t updCrc16(const uint8_t *p, uint16_t n, uint16_t crc = 0xFFFF) {
  for (uint16_t i = 0; i < n; ++i) {
    crc ^= (uint16_t)p[i] << 8;
    for (uint8_t b = 0; b < 8; ++b) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
  }
  return crc;
}

inline void updControl(uint8_t op, uint8_t d1, uint8_t d2, uint8_t d3, uint8_t pkt[4]) {
  pkt[0] = (uint8_t)(CONTROL_UPDATE | (op << 4));
  pkt[1] = d1; pkt[2] = d2; pkt[3] = d3;
}

struct UpdBlock {
  uint8_t cmd = 0;
  uint8_t len = 0;
  uint8_t data[UPD_BLOCK_MAX];

  uint16_t crc() const {
    const uint8_t head[2] = {cmd, len};
    return updCrc16(data, len, updCrc16(head, 2));
  }
  uint8_t frames() const { return (uint8_t)(2 + (len + 2) / 3); }
  // Frame i of the block: 0 is the head, the last is the tail, the ones between carry the bytes.
  void frame(uint8_t i, LinkFrame &f) const {
    uint8_t pkt[4];
    const uint8_t last = (uint8_t)(frames() - 1);
    if (i == 0) {
      updControl(UPD_HEAD, cmd, len, 0, pkt);
    } else if (i == last) {
      const uint16_t c = crc();
      updControl(UPD_TAIL, (uint8_t)(c >> 8), (uint8_t)c, cmd, pkt);
    } else {
      const uint8_t at = (uint8_t)((i - 1) * 3);
      updControl(UPD_BYTES, at < len ? data[at] : 0, at + 1 < len ? data[at + 1] : 0, at + 2 < len ? data[at + 2] : 0, pkt);
    }
    encodeLinkFrame(LINK_PORT_CONTROL, pkt, f);
  }
};

// The module's end: feed it each update frame, it says when a block is whole (DONE, block holds it) or arrived damaged (BAD, block.cmd
// is the command, 0 if the head was lost).
struct UpdBlockReader {
  enum Result : uint8_t { NONE, DONE, BAD };
  UpdBlock block;
  uint8_t got = 0;
  bool open = false;

  Result feed(const uint8_t pkt[4]) {
    const uint8_t op = pkt[0] >> 4;
    if (op == UPD_HEAD) {
      block.cmd = pkt[1];
      block.len = pkt[2];
      got = 0;
      open = block.len <= UPD_BLOCK_MAX;
      return open ? NONE : BAD;
    }
    if (op == UPD_BYTES) {
      for (uint8_t i = 1; i <= 3 && open && got < block.len; ++i) block.data[got++] = pkt[i];
      return NONE;
    }
    if (op == UPD_TAIL) {
      const bool whole = open && got == block.len && block.cmd == pkt[3] && block.crc() == (uint16_t)(((uint16_t)pkt[1] << 8) | pkt[2]);
      if (!whole) block.cmd = pkt[3];
      open = false;
      return whole ? DONE : BAD;
    }
    return NONE;
  }
};

// Clock, Start, Continue, Stop, Active Sensing, Reset. These skip every normal queue.
inline bool isRealtimeWord(uint32_t w) { return (w >> 28) == 0x1 && ((w >> 16) & 0xFF) >= 0xF8; }

// Messages that leave notes or sustain stuck if lost. Same set as ARPnMIDI's secondary link, plus sustain release, for
// MIDI 1.0 and MIDI 2.0 channel voice messages. Judged on a message's first word, and its other words follow it.
inline bool isCriticalWord(uint32_t w) {
  const uint8_t type = (uint8_t)(w >> 28), op = (uint8_t)((w >> 16) & 0xF0);
  const uint8_t d1 = (uint8_t)(w >> 8), d2 = (uint8_t)w;
  if (type == 0x2) {
    if (op == 0x80) return true;
    if (op == 0x90 && d2 == 0) return true;
    if (op == 0xB0 && (d1 == 120 || d1 == 123)) return true;
    if (op == 0xB0 && d1 == 64 && d2 < 64) return true;
  } else if (type == 0x4) {
    if (op == 0x80) return true;
    if (op == 0xB0 && (d1 == 120 || d1 == 123 || d1 == 64)) return true; // sustain's value is in the second word
  }
  return false;
}

// Puts a message's words back together from frames. A real time message can sit between the words of another, it goes first
// on the link, so it comes out whole without disturbing the one in progress. A frame marked as a first word that arrives
// mid-message drops what was waiting, and the words of a message whose start was lost are ignored.
struct LinkMessageReader {
  uint32_t words[4];
  uint8_t have = 0;
  uint8_t need = 0;

  // Returns the number of words in out when a message is whole, else 0.
  uint8_t feed(uint32_t word, bool first, uint32_t out[4]) {
    if (first) {
      if (isRealtimeWord(word)) { out[0] = word; return 1; }
      have = 0;
      need = fw::ump::wordCount(word);
    } else if (need == 0) {
      return 0;
    }
    words[have++] = word;
    if (have < need) return 0;
    for (uint8_t i = 0; i < need; ++i) out[i] = words[i];
    const uint8_t n = need;
    have = need = 0;
    return n;
  }
};

// Collects link bytes into frames. Only byte 0 of a frame has bit 7 set, so any glitch costs at
// most the frame it hit.
struct LinkFrameReader {
  LinkFrame frame;
  uint8_t len = 0;

  bool feed(uint8_t byte) {
    if (byte & 0x80) {
      frame.b[0] = byte;
      len = 1;
      return false;
    }
    if (len == 0) return false;
    frame.b[len++] = byte;
    if (len < LINK_FRAME_BYTES) return false;
    len = 0;
    return true;
  }
};

// Bounded FIFO that keeps its last CriticalReserve slots for critical messages, so Note Offs
// still fit after ordinary traffic fills it. Same policy as ARPnMIDI's secondary link queue.
// Main loop only, never touched from an interrupt.
template <typename T, uint16_t Capacity, uint16_t CriticalReserve>
class MidiQueue {
 public:
  static_assert(CriticalReserve < Capacity - 1, "reserve must leave room for ordinary traffic");

  uint16_t size() const { return (uint16_t)((head_ + Capacity - tail_) % Capacity); }
  bool empty() const { return head_ == tail_; }

  uint16_t freeSlots(bool critical) const {
    const uint16_t usable = (uint16_t)(Capacity - 1 - (critical ? 0 : CriticalReserve));
    const uint16_t used = size();
    return used >= usable ? 0 : (uint16_t)(usable - used);
  }

  bool push(const T &value, bool critical) {
    if (freeSlots(critical) == 0) {
      ++dropped_;
      if (critical) ++criticalDropped_;
      return false;
    }
    entries_[head_] = value;
    head_ = (uint16_t)((head_ + 1) % Capacity);
    const uint16_t used = size();
    if (used > highWater_) highWater_ = used;
    return true;
  }

  T *peek() { return empty() ? nullptr : &entries_[tail_]; }
  T *peekAt(uint16_t i) { return i < size() ? &entries_[(tail_ + i) % Capacity] : nullptr; } // the i-th waiting entry
  void pop() { if (!empty()) tail_ = (uint16_t)((tail_ + 1) % Capacity); }
  void clear() { head_ = tail_ = 0; }

  void countDrop(bool critical) {
    ++dropped_;
    if (critical) ++criticalDropped_;
  }
  uint32_t dropped() const { return dropped_; }
  uint32_t criticalDropped() const { return criticalDropped_; }
  uint16_t highWater() const { return highWater_; }

 private:
  T entries_[Capacity];
  uint16_t head_ = 0;
  uint16_t tail_ = 0;
  uint16_t highWater_ = 0;
  uint32_t dropped_ = 0;
  uint32_t criticalDropped_ = 0;
};

// Puts a whole message into a frame queue or none of it, so a message never goes out in part.
template <typename Q>
inline bool pushLinkMessage(Q &q, uint8_t port, const uint32_t *words, uint8_t n, bool critical) {
  if (q.freeSlots(critical) < n) {
    q.countDrop(critical);
    return false;
  }
  for (uint8_t i = 0; i < n; ++i) {
    LinkFrame f;
    encodeLinkWord(port, words[i], i == 0, f);
    q.push(f, critical);
  }
  return true;
}

// A device name in control frames: printable ASCII, NAME_CHARS at most, sent as NAME_CHUNKS frames of two characters. Characters
// past the end of the name are zeros. The receiver commits the name when the last chunk arrives, and the sender repeats the whole
// name now and then, so a lost frame is made good by the next pass.
inline uint8_t nameLength(const char *name) {
  uint8_t n = 0;
  while (n < NAME_CHARS && name[n]) ++n;
  return n;
}

inline void nameChunk(const char *name, uint8_t chunk, uint8_t out[2]) {
  const uint8_t n = nameLength(name);
  for (uint8_t i = 0; i < 2; ++i) {
    const uint8_t at = (uint8_t)(chunk * 2 + i);
    out[i] = at < n ? (uint8_t)((uint8_t)name[at] & 0x7F) : (uint8_t)0;
  }
}

// staging holds NAME_CHARS + 1 bytes. True when this chunk was the last, and staging is then a whole name.
inline bool nameFeed(char *staging, uint8_t chunk, uint8_t c0, uint8_t c1) {
  if (chunk >= NAME_CHUNKS) return false;
  staging[chunk * 2] = (char)(c0 & 0x7F);
  staging[chunk * 2 + 1] = (char)(c1 & 0x7F);
  if (chunk != NAME_CHUNKS - 1) return false;
  staging[NAME_CHARS] = 0;
  return true;
}

// Printable ASCII only, so a name is safe in a SysEx and on a page. Anything else becomes '?'.
inline void nameClean(char *name) {
  for (uint8_t i = 0; i < NAME_CHARS && name[i]; ++i) if (name[i] < 0x20 || name[i] > 0x7E) name[i] = '?';
}
