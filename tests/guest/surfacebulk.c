// SPDX-License-Identifier: GPL-3.0-or-later

// A surface's bulk attachments: what a set names in its mask is kept, and nothing else is
// changed. Core Animation tells the compositor so that a layer's alpha is not premultiplied.
#include <CoreFoundation/CoreFoundation.h>
#include <IOSurface/IOSurfaceRef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

extern int IOSurfaceSetBulkAttachments2(IOSurfaceRef, const void*, size_t, uint64_t mask);
extern int IOSurfaceGetBulkAttachments(IOSurfaceRef, void*, size_t* size);

int main(void) {
  int bytes = 4096;
  CFNumberRef size = CFNumberCreate(NULL, kCFNumberIntType, &bytes);
  const void* keys[] = {kIOSurfaceAllocSize};
  const void* values[] = {size};
  CFDictionaryRef props = CFDictionaryCreate(NULL, keys, values, 1, &kCFTypeDictionaryKeyCallBacks,
                                              &kCFTypeDictionaryValueCallBacks);
  IOSurfaceRef surface = IOSurfaceCreate(props);
  if (!surface) { puts("create failed"); return 1; }
  uint8_t in[0x84], out[0x84], want[0x84] = {0};
  size_t n = sizeof out;
  if (IOSurfaceGetBulkAttachments(surface, out, &n) || memcmp(out, want, sizeof out)) {
    puts("a new surface has attachments");
    return 1;
  }
  memset(in, 5, sizeof in);
  if (IOSurfaceSetBulkAttachments2(surface, in, sizeof in, 0x4000)) { puts("set failed"); return 1; }
  want[0x64] = 5;
  if (IOSurfaceGetBulkAttachments(surface, out, &n) || memcmp(out, want, sizeof out)) {
    puts("set: other attachments than asked");
    return 1;
  }
  in[0x64] = 0;
  if (IOSurfaceSetBulkAttachments2(surface, in, sizeof in, 0x4000 | 1)) { puts("second set failed"); return 1; }
  memset(want, 5, 0x20);
  want[0x64] = 0;
  if (IOSurfaceGetBulkAttachments(surface, out, &n) || memcmp(out, want, sizeof out)) {
    puts("second set: other attachments than asked");
    return 1;
  }
  CFRelease(surface);
  puts("done");
  return 0;
}
