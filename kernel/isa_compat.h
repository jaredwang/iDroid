// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <sys/ucontext.h>

#include <cstdint>

namespace idroid::isa_compat {

void init();
bool emulates_address_pac();
// Software PACGA (a host without FEAT_PAuth): its key, and whether trapping sites are
// rewritten to stubs (on unless --pacga-trap; kernel/pacga.h).
bool emulates_generic_pac();
const uint64_t* generic_key();
void set_pacga_stubs(bool on);
void set_soft_pacga(bool on);
bool pacga_stubs();
bool emulate(ucontext_t* uc);

// FEAT_CSSC in the shared cache's code, on a processor without it: an instruction that traps
// often is replaced by a branch to code that does the same, in a slab of memory the loader
// keeps within a branch's reach of that code.
bool wants_slabs();
void reset_slabs();  // the cache is being mapped anew: all slabs are gone
void reset_exe_slabs();  // execve keeps shared-cache slabs and drops the previous executable's
void add_slab(uint64_t code_lo, uint64_t code_hi, uint64_t slab, uint64_t len);
void add_exe_slab(uint64_t code_lo, uint64_t code_hi, uint64_t slab, uint64_t len);
void leave_alone(uint64_t lo, uint64_t hi);  // code that has to stay as it is
// Code outside the shared cache: an image whose header was mapped at `header` with the `len` bytes
// of its file after it, executable and private to this process. Its pages lose the instructions
// this processor lacks as they first trap. Nothing for bytes that are no arm64 Mach-O.
void note_image(uint64_t header, uint64_t len);
// Code of such an image mapped a second time, at dst (libobjc makes methods from blocks by
// remapping a page of trampolines, each of which ends in an authenticated branch).
void note_copy(uint64_t src, uint64_t dst, uint64_t len);
// The memory goes, or becomes something else.
void forget(uint64_t addr, uint64_t len);
// The address space starts anew (exec); and in a fork's child, whose images stay.
void forget_all();
void reset_after_fork();

}  // namespace idroid::isa_compat
