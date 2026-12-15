// SPDX-License-Identifier: GPL-3.0-or-later

// The environment sensors' events (barometer, proximity, ambient light) as kernel/iokit.cpp
// puts them in a sensor's event queue, read back through the path the event system reads a
// queue with, and compared with the bytes the firmware's own IOKit makes of the same event.
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>

typedef struct __IOHIDEvent* IOHIDEventRef;
IOHIDEventRef IOHIDEventCreateAtmosphericPressureEvent(CFAllocatorRef, uint64_t, double, uint32_t, uint32_t);
IOHIDEventRef IOHIDEventCreateProximtyEvent(CFAllocatorRef, uint64_t, uint32_t, uint32_t);  // mask, options
IOHIDEventRef IOHIDEventCreateAmbientLightSensorEvent(CFAllocatorRef, uint64_t, uint32_t, uint32_t);
IOHIDEventRef IOHIDEventCreateWithBytesInternal(CFAllocatorRef, const uint8_t*, CFIndex);
CFDataRef IOHIDEventCreateData(CFAllocatorRef, IOHIDEventRef);
uint32_t IOHIDEventGetType(IOHIDEventRef);
double IOHIDEventGetFloatValue(IOHIDEventRef, uint32_t);
CFIndex IOHIDEventGetIntegerValue(IOHIDEventRef, uint32_t);
void IOHIDEventSetFloatValue(IOHIDEventRef, uint32_t, double);
void IOHIDEventSetIntegerValue(IOHIDEventRef, uint32_t, CFIndex);

struct Header {  // the queue's, before each event
  uint64_t timestamp, sender;
  uint32_t options, attribute_length, event_count;
} __attribute__((packed));

struct Base {  // every event's data starts so
  uint32_t size, type, options;
  uint8_t depth, reserved[3];
} __attribute__((packed));

// The event's data as IOKit serializes it: what follows the 28-byte header. IOKit marks each
// of these absolute (options bit 0), as kernel/iokit.cpp does.
static int same_as_firmware(const char* name, IOHIDEventRef made, const void* ours, size_t size) {
  CFDataRef d = IOHIDEventCreateData(NULL, made);
  const uint8_t* b = CFDataGetBytePtr(d);
  const CFIndex n = CFDataGetLength(d);
  const int same = n == (CFIndex)(sizeof(struct Header) + size) && !memcmp(b + sizeof(struct Header), ours, size);
  printf("%s: firmware's %ld bytes %s ours\n", name, (long)n, same ? "match" : "differ from");
  if (!same) {
    for (CFIndex i = 0; i < n; ++i) printf("%s%02x", i % 4 ? "" : " ", b[i]);
    printf("\n");
  }
  return !same;
}

// Barometer: type 31, the pressure in kPa as 16.16, a sequence number.
static int pressure(void) {
  struct {
    struct Header h;
    struct Base e;
    int32_t level;
    uint32_t sequence;
  } __attribute__((packed)) q;
  memset(&q, 0, sizeof q);
  q.h.timestamp = 5678;
  q.h.event_count = 1;
  q.e.size = sizeof q - sizeof q.h;
  q.e.type = 31;
  q.e.options = 1;
  q.level = 101 << 16 | 0x5333;  // 101.325
  q.sequence = 7;
  int bad = same_as_firmware("pressure", IOHIDEventCreateAtmosphericPressureEvent(NULL, 1234, q.level / 65536.0, 7, 0),
                             &q.e, sizeof q - sizeof q.h);
  IOHIDEventRef r = IOHIDEventCreateWithBytesInternal(NULL, (const uint8_t*)&q, sizeof q);
  if (!r) return printf("pressure: no event\n"), 1;
  const double kpa = IOHIDEventGetFloatValue(r, 31 << 16);
  printf("pressure: type %u level %.3f sequence %ld\n", IOHIDEventGetType(r), kpa,
         (long)IOHIDEventGetIntegerValue(r, 31 << 16 | 1));
  return bad | (IOHIDEventGetType(r) != 31 || kpa < 101.32 || kpa > 101.33 ||
                IOHIDEventGetIntegerValue(r, 31 << 16 | 1) != 7);
}

// Proximity: type 14, a detection mask (bit 0: a large body near) and a level.
static int proximity(void) {
  struct {
    struct Header h;
    struct Base e;
    uint32_t detection_mask, level;
  } __attribute__((packed)) q;
  memset(&q, 0, sizeof q);
  q.h.timestamp = 5678;
  q.h.event_count = 1;
  q.e.size = sizeof q - sizeof q.h;
  q.e.type = 14;
  q.e.options = 1;
  q.detection_mask = 1;
  q.level = 1000;
  IOHIDEventRef made = IOHIDEventCreateProximtyEvent(NULL, 1234, 1, 0);
  IOHIDEventSetIntegerValue(made, 14 << 16 | 1, 1000);
  int bad = same_as_firmware("proximity", made, &q.e, sizeof q - sizeof q.h);
  IOHIDEventRef r = IOHIDEventCreateWithBytesInternal(NULL, (const uint8_t*)&q, sizeof q);
  if (!r) return printf("proximity: no event\n"), 1;
  printf("proximity: type %u mask %ld level %ld\n", IOHIDEventGetType(r), (long)IOHIDEventGetIntegerValue(r, 14 << 16),
         (long)IOHIDEventGetIntegerValue(r, 14 << 16 | 1));
  return bad | (IOHIDEventGetType(r) != 14 || IOHIDEventGetIntegerValue(r, 14 << 16) != 1 ||
                IOHIDEventGetIntegerValue(r, 14 << 16 | 1) != 1000);
}

// Ambient light: type 12, the integer level and four raw channels, two flag bytes, then
// doubles: three colour components, the illuminance (field 10) and the colour temperature
// (field 11).
static int ambient_light(void) {
  struct {
    struct Header h;
    struct Base e;
    uint32_t level, channel[4];
    uint8_t brightness_changed, color_space, reserved[2];
    double color[3], illuminance, color_temperature;
  } __attribute__((packed)) q;
  memset(&q, 0, sizeof q);
  q.h.timestamp = 5678;
  q.h.event_count = 1;
  q.e.size = sizeof q - sizeof q.h;
  q.e.type = 12;
  q.e.options = 1;
  q.level = q.channel[0] = 320;
  q.illuminance = 320.5;
  q.color_temperature = 5000;
  IOHIDEventRef made = IOHIDEventCreateAmbientLightSensorEvent(NULL, 1234, 320, 0);
  IOHIDEventSetFloatValue(made, 12 << 16 | 1, 320);
  IOHIDEventSetFloatValue(made, 12 << 16 | 10, 320.5);
  IOHIDEventSetFloatValue(made, 12 << 16 | 11, 5000);
  int bad = same_as_firmware("ambient light", made, &q.e, sizeof q - sizeof q.h);
  IOHIDEventRef r = IOHIDEventCreateWithBytesInternal(NULL, (const uint8_t*)&q, sizeof q);
  if (!r) return printf("ambient light: no event\n"), 1;
  const double lux = IOHIDEventGetFloatValue(r, 12 << 16 | 10), kelvin = IOHIDEventGetFloatValue(r, 12 << 16 | 11);
  printf("ambient light: type %u level %ld lux %.1f kelvin %.0f\n", IOHIDEventGetType(r),
         (long)IOHIDEventGetIntegerValue(r, 12 << 16), lux, kelvin);
  return bad | (IOHIDEventGetType(r) != 12 || IOHIDEventGetIntegerValue(r, 12 << 16) != 320 || lux != 320.5 ||
                kelvin != 5000);
}

int main(void) {
  int bad = pressure();
  bad |= proximity();
  bad |= ambient_light();
  if (!bad) printf("done\n");
  return bad;
}
