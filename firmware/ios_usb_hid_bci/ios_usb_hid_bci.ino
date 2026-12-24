// SPDX-License-Identifier: GPL-3.0-or-later
// ESP32-S3 USB-OTG to target, 115200 UART0 to controller. No BLE stack.
#include <Arduino.h>
#include <USB.h>
#include <USBHID.h>
#include <tusb.h>
#include "protocol.h"

#if ARDUINO_USB_MODE || ARDUINO_USB_CDC_ON_BOOT
#error "Use USB-OTG (TinyUSB) with CDC On Boot disabled."
#endif

static const uint8_t reportMap[] = {
  0x05, 0x60,       // Usage Page (Brain Control Interface)
  0x09, 0x01,       // Usage 1 (BCI Application)
  0xA1, 0x01,       // Collection (Application)

  // Report ID 1: Signal Quality (Input, 2 bytes)
  0x05, 0x60,       //   Usage Page (Brain Control Interface)
  0x09, 0x02,       //   Usage 2 (Signal Quality)
  0x85, 0x01,       //   Report ID (1)
  0xA1, 0x02,       //   Collection (Logical)
  0x09, 0x02,       //     Usage 2 (0x2)
  0x15, 0x00,       //     Logical Minimum (0)
  0x26, 0xFF, 0x00, //     Logical Maximum (255)
  0x75, 0x08,       //     Report Size (8)
  0x95, 0x02,       //     Report Count (2)
  0x81, 0x06,       //     Input (Data, Variable, Relative)
  0xC0,             //   End Collection

  // Report ID 2: 32 BCI Buttons (Input, 4 bytes)
  0x05, 0x09,       //   Usage Page (Button)
  0x09, 0x01,       //   Usage 1 (0x1)
  0x85, 0x02,       //   Report ID (2)
  0xA1, 0x00,       //   Collection (Physical)
  0x19, 0x01,       //     Usage Minimum (1)
  0x29, 0x20,       //     Usage Maximum (32)
  0x15, 0x00,       //     Logical Minimum (0)
  0x25, 0x01,       //     Logical Maximum (1)
  0x75, 0x01,       //     Report Size (1)
  0x95, 0x20,       //     Report Count (32)
  0x81, 0x02,       //     Input (Data, Variable, Absolute)
  0xC0,             //   End Collection

  // Report ID 3: Pointer x/y/z (Input, 3 bytes; -128 = axis absent)
  0x05, 0x01,       //   Usage Page (Generic Desktop)
  0x09, 0x01,       //   Usage (Pointer)
  0x85, 0x03,       //   Report ID (3)
  0xA1, 0x00,       //   Collection (Physical)
  0x09, 0x30,       //     Usage (X)
  0x09, 0x31,       //     Usage (Y)
  0x09, 0x32,       //     Usage (Z)
  0x15, 0x81,       //     Logical Minimum (-127)
  0x25, 0x7F,       //     Logical Maximum (127)
  0x75, 0x08,       //     Report Size (8)
  0x95, 0x03,       //     Report Count (3)
  0x81, 0x06,       //     Input (Data, Variable, Relative; change to 0x02 for Absolute)
  0xC0,             //   End Collection

  // Report ID 4: Item Selection (Input, 1 byte)
  0x05, 0x60,       //   Usage Page (Brain Control Interface)
  0x09, 0x04,       //   Usage 4 (BCI - Item Selection)
  0x85, 0x04,       //   Report ID (4)
  0xA1, 0x02,       //   Collection (Logical)
  0x09, 0x04,       //     Usage 4 (0x4)
  0x15, 0x00,       //     Logical Minimum (0)
  0x26, 0xFF, 0x00, //     Logical Maximum (255)
  0x75, 0x08,       //     Report Size (8)
  0x95, 0x01,       //     Report Count (1)
  0x81, 0x06,       //     Input (Data, Variable, Relative)
  0xC0,             //   End Collection

  // Report ID 4: Scan Info (Output, 6 bytes: Host -> Device)
  0x05, 0x60,       //   Usage Page (Brain Control Interface)
  0xA1, 0x02,       //   Collection (Logical)
  0x85, 0x04,       //     Report ID (4)
  0x09, 0x03,       //     Usage 3 (BCI - Number of item)
  0x15, 0x00,       //     Logical Minimum (0)
  0x26, 0xFF, 0x00, //     Logical Maximum (255)
  0x75, 0x08,       //     Report Size (8)
  0x95, 0x06,       //     Report Count (6)
  0x91, 0x03,       //     Output (Constant) — exact Apple reference bytes
  0xC0,             //   End Collection

  0xC0              // End Collection
};

static USBHID hid;
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
static QueueHandle_t scans;
static uint32_t dropped;

class WiredDevice : public USBHIDDevice {
 public:
  uint16_t _onGetDescriptor(uint8_t *buffer) override {
    memcpy(buffer, reportMap, sizeof(reportMap));
    return sizeof(reportMap);
  }
  void _onOutput(uint8_t id, const uint8_t *data, uint16_t size) override {
    Scan ev;
    if (scanReport(id,data,size,ev) && xQueueSend(scans,&ev,0)!=pdTRUE)
      __atomic_fetch_add(&dropped,1u,__ATOMIC_RELAXED);
  }
  // ESP32 Arduino 3.3.12 routes nonzero-ID control SET_REPORT here.
  void _onSetFeature(uint8_t id, const uint8_t *data, uint16_t size) override {
    _onOutput(id,data,size);
  }
} device;

static bool configured, online;
static uint32_t sent, failed;
static uint8_t releaseId, releaseSize;
static char line[256];
static size_t used;
static bool discard;

static bool mounted() {
  return configured && tud_mounted() && !tud_suspended();
}

static bool transmit(uint8_t id, const uint8_t *data, uint8_t size) {
  if (mounted() && hid.ready() && hid.SendReport(id, data, size, 60)) {
    ++sent;
    return true;
  }
  ++failed;
  return false;
}

static bool releasePending() {
  static const uint8_t zero[8] = {};
  if (releaseId && !transmit(releaseId, zero, releaseSize)) return false;
  releaseId = 0;
  return true;
}

// Never replay a press. Block further input until any uncertain press is released.
static bool emitReport(uint8_t id, const uint8_t *data, uint8_t size, unsigned hold) {
  if (releaseId || !size || size > 8) return false;
  if (!hold) return transmit(id, data, size);
  releaseId = id;
  releaseSize = size;
  bool ok = transmit(id, data, size);
  if (ok) delay(hold);
  bool up = releasePending();
  delay(10);
  return ok && up;
}

void setup() {
  Serial0.begin(115200);
  scans = xQueueCreate(16,sizeof(Scan));
  if (!scans) { Serial0.println("ERR scan queue"); return; }
  if (!USBHID::addDevice(&device, sizeof(reportMap))) {
    Serial0.println("ERR descriptor");
    return;
  }
  hid.begin();
  USB.productName("iHIDCore USB BCI");
  configured = USB.begin();
  if (!configured) Serial0.println("ERR USB");
}

static void dispatch() {
  if (!strcmp(line, "s")) {
    Serial0.printf("usb=%d pending=%u sent=%lu fail=%lu\n", mounted(), releaseId,
                   (unsigned long)sent, (unsigned long)failed);
    Serial0.printf("scanDropped=%lu\n",(unsigned long)__atomic_load_n(&dropped,__ATOMIC_RELAXED));
  } else if (!mounted()) Serial0.println("ERR offline");
  else if (releaseId) Serial0.println("ERR release pending");
  else Serial0.println(command(line, emitReport));
}

void loop() {
  bool ready = mounted();
  if (ready != online) {
    online = ready;
    used = 0;
    discard = false;
    for (int n = Serial0.available(); n > 0; --n) Serial0.read();
    Serial0.println(online ? "USB mounted" : "USB unavailable");
  }
  if (online && releaseId && hid.ready()) {
    if (releasePending()) Serial0.println("OK released");
    else delay(10);
  }
  Scan ev;
  for (int i=0; i<4 && xQueueReceive(scans,&ev,0)==pdTRUE; ++i) {
    Serial0.printf("OUT ID4 sel=%u num=%u seed=%u ctrlType=%u lat=%.3fs\n",
                   ev.selection, ev.count, ev.seed, ev.type, ev.seconds+ev.fraction/255.0);
  }
  for (int i=0; i<128 && Serial0.available(); ++i) {
    int c = Serial0.read();
    if (c == '\r' || c == '\n') {
      if (discard) Serial0.println("ERR line");
      else if (used) {
        line[used] = 0;
        dispatch();
      }
      used = 0;
      discard = false;
      break;
    }
    if (c < 32 || c == 127 || used >= sizeof(line)-1) discard = true;
    else if (!discard) line[used++] = char(c);
  }
  delay(1);
}
