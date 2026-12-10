// SPDX-License-Identifier: GPL-3.0-or-later

// The slices libdyld takes for launchable (macho_best_slice), by which installd judges an app's
// architecture: the firmware's own programs among them, whatever their arm64e is.

#include <assert.h>
#include <mach-o/utils.h>
#include <stdio.h>

int main(int argc, char** argv) {
  assert(macho_best_slice("/sbin/launchd", NULL) == 0);
  assert(macho_best_slice("/Applications/Preferences.app/Preferences", NULL) == 0);
  assert(macho_best_slice(argv[0], NULL) == 0);
  puts("done");
}
