// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/ucontext.h>

#include <cstdint>

namespace idroid::isa_compat {

void init();
bool emulate(ucontext_t* uc);

// FEAT_CSSC in the shared cache's code, on a processor without it: an instruction that traps
// often is replaced by a branch to code that does the same, in a slab of memory the loader
// keeps within a branch's reach of that code.
bool wants_slabs();
void reset_slabs();  // the cache is being mapped anew: the slabs are gone
void add_slab(uint64_t code_lo, uint64_t code_hi, uint64_t slab, uint64_t len);
void leave_alone(uint64_t lo, uint64_t hi);  // code that has to stay as it is

}  // namespace idroid::isa_compat
