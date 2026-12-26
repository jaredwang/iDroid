// SPDX-License-Identifier: GPL-3.0-or-later

// Which device the firmware in the root is for: what sysctl and the framebuffer report.
// fwprep writes it beside the IOKit registry (/System/Library/Caches/idroid/identity, lines
// of key=value) from the device tree and the root's SystemVersion.plist; a root without
// the file is the phone's (iPhone19,4 on iOS 27.2.1), as every root was before there was one.
#pragma once
#include <cstdint>

namespace idroid::identity {

struct Identity {
  char machine[32] = "iPhone19,4";      // hw.machine, hw.product
  char board[32] = "V68AP";             // hw.model, hw.target
  char target_type[32] = "V68";         // hw.targettype
  char hostname[32] = "iPhone";
  char os_build[32] = "24B91034";       // kern.osversion
  char os_version[32] = "27.2.1";       // kern.osproductversion
  char kern_version[192] =
      "Darwin Kernel Version 27.2.0: Fri Nov  6 15:16:00 PST 2026; root:xnu-13432.42.3~28/RELEASE_ARM64_T8160";
  uint32_t panel_width = 1398, panel_height = 2034, panel_ppi = 460;
};

// Optional iOS device model identifier override (e.g. "iPhone16,2", "iPad16,6") for this boot.
bool configure_device_model(const char* model);
bool model_overridden();
// Drops MobileGestalt's cache when display geometry, Dynamic Island, or an active --device-model
// override changes from the previous boot. Unmodified iPad boots are left untouched unless an
// earlier override marker must be cleared. Returns true when the cache/marker was updated.
bool sync_mobilegestalt_mode(const char* root, unsigned width, unsigned height, bool dynamic_island);
// Optional phone display for this boot. The dimensions are backing pixels: one of the
// app's phone layouts, or the root's own panel at 2 pixels a point (iPhone19,4: 932x1356@2,
// whose inner panel then draws at 2 as well).
bool configure_display(const char* spec);
unsigned display_scale();

// Read once a process, from the root set at start.
const Identity& get();
// Whether the root is a phone's (the firmware iDroid was made for), a watch's, an Apple TV's, or a Mac's.
bool phone();
bool watch();
bool homeview();
bool tv();  // tvOS family, including HomeView
bool mac();
// Whether the root's system is iOS, a phone's or an iPad's (iPadOS): what the two have in
// common and a watch's has not (launchd's personas).
bool ios();

}  // namespace idroid::identity
