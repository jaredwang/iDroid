// SPDX-License-Identifier: GPL-3.0-or-later

#include "isa_compat.h"

#include <asm/sigcontext.h>
#include <sys/auxv.h>
#include <sys/random.h>
#include <sys/uio.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <new>

#include "loader.h"
#include "lock.h"
#include "log.h"
#include "pacga.h"
#include "plain_forms.h"
#include "vm.h"

namespace idroid::isa_compat {
namespace {

bool g_jscvt, g_address_pac, g_generic_pac, g_rcpc, g_sha3;
std::atomic<bool> g_cntpct{false};
std::atomic<bool> g_pauth_lr{false};
bool g_pacga_stubs = true;
bool g_soft_pacga = false;
std::array<uint64_t, 2> g_generic_key;

fpsimd_context* fp_context(mcontext_t& m) {
  auto* p = m.__reserved;
  auto* end = p + sizeof m.__reserved;
  while (static_cast<size_t>(end - p) >= sizeof(_aarch64_ctx)) {
    auto* header = reinterpret_cast<_aarch64_ctx*>(p);
    if (header->size < sizeof *header || (header->size & 15) || header->size > end - p)
      break;
    if (header->magic == FPSIMD_MAGIC && header->size == sizeof(fpsimd_context))
      return reinterpret_cast<fpsimd_context*>(p);
    p += header->size;
  }
  return nullptr;
}

// FJCVTZS truncates toward zero modulo 2^32. The Z flag records whether the
// signed conversion was exact, with negative zero treated as inexact.
bool jscvt(mcontext_t& m, uint32_t insn) {
  auto* fp = fp_context(m);
  if (!fp || (fp->fpcr & 3)) return false;  // Alternate FP modes (AH/FIZ).
  const uint64_t bits = fp->vregs[(insn >> 5) & 31];
  const unsigned exponent = (bits >> 52) & 0x7ff;
  const uint64_t fraction = bits & ((1ull << 52) - 1);
  const bool negative = bits >> 63;
  constexpr uint32_t kInvalid = 1u, kInexact = 1u << 4, kInputDenormal = 1u << 7;
  uint32_t result = 0, exception = 0;
  bool exact = bits == 0;

  if (exponent == 0x7ff) {
    exception = kInvalid;
  } else if (exponent < 1023) {
    if (exponent || fraction)
      exception = exponent == 0 && (fp->fpcr & (1u << 24)) ? kInputDenormal : kInexact;
  } else {
    const unsigned shift = exponent - 1023;
    const uint64_t significand = (1ull << 52) | fraction;
    uint64_t magnitude = 0;
    bool integral = true;
    if (shift < 52) {
      const unsigned right = 52 - shift;
      magnitude = significand >> right;
      integral = (significand & ((1ull << right) - 1)) == 0;
    } else if (shift < 84) {
      magnitude = significand << (shift - 52);
    }
    result = static_cast<uint32_t>(negative ? 0 - magnitude : magnitude);
    const bool in_range = shift <= 31 && magnitude <= (negative ? 0x80000000ull : 0x7fffffffull);
    exception = !in_range ? kInvalid : !integral ? kInexact : 0;
    exact = exception == 0;
  }
  if (fp->fpcr & (exception << 8)) return false;  // Trapping FP exceptions.
  fp->fpsr |= exception;
  if ((insn & 31) != 31) m.regs[insn & 31] = result;
  m.pstate = (m.pstate & ~0xf0000000ull) | (exact ? 1ull << 30 : 0);
  m.pc += 4;
  return true;
}

// Software PACGA yields a keyed 32-bit code in the upper half of the result
// (kernel/pacga.cpp). Keep the key across guest forks so related processes compute the
// same code; the stubs that replace a trapping PACGA read this same key (patch_pacga).
uint64_t generic_code(uint64_t pointer, uint64_t modifier) {
  return pacga::code(g_generic_key.data(), pointer, modifier);
}

// PACGA Xd, Xn, Xm|SP.
bool generic_pac(mcontext_t& m, unsigned rm, unsigned rn, unsigned rd) {
  if (rd != 31) m.regs[rd] = generic_code(rn == 31 ? 0 : m.regs[rn], rm == 31 ? m.sp : m.regs[rm]);
  m.pc += 4;
  return true;
}

// ---- traps replaced by plain instructions ----
//
// Each instruction the processor lacks costs a signal and its return, some microseconds, every
// time. The shared cache has its plain forms already (tools/fwprep/cache.go); the programs, their
// frameworks and the GPU's Metal bundle have not, and nearly every function of theirs returns with
// one. So the first trap in a page of such an image rewrites the page: only the pages that run are
// copied, and only what the Mach-O header calls instructions is looked at. PACGA and FJCVTZS have no
// plain form and go on being done in software.
plain_forms::CodeRanges g_ranges;
Lock g_ranges_lock;

plain_forms::Lacks lacks() {
  return {g_address_pac, g_rcpc, g_cntpct.load(std::memory_order_relaxed),
          g_pauth_lr.load(std::memory_order_relaxed)};
}

// The trap at pc: true when its page has been rewritten and the instruction is to run again.
bool rewrite_page(uint64_t pc) {
  static uint32_t words[vm::kPage / 4];  // (under the lock)
  const auto l = lacks();
  if (!l.address_pac && !l.rcpc && !l.cntpct && !l.pauth_lr) return false;
  Hold hold(g_ranges_lock);
  if (!g_ranges.contains(pc)) return false;
  const uint64_t page = vm::round_down(pc), page_end = page + vm::kPage;
  // Runs of sections are written each for itself: what lies between them may not even be mapped.
  bool done = false;
  for (int i = 0; i < g_ranges.count; ++i) {
    const auto& r = g_ranges.ranges[i];
    const uint64_t lo = r.lo > page ? r.lo : page;
    const uint64_t hi = r.hi < page_end ? r.hi : page_end;
    if (lo >= hi) continue;
    const size_t count = (hi - lo) / 4;
    memcpy(words, reinterpret_cast<const void*>(lo), count * 4);
    bool changed = false;
    for (size_t k = 0; k < count; ++k)
      if (const uint32_t p = plain_forms::plain_form(words[k], l)) words[k] = p, changed = true;
    if (!changed) continue;
    if (!vm::write_code(lo, words, count * 4)) continue;
    if (pc >= lo && pc < hi) done = true;
  }
  return done;
}

// The trap at pc was taken before another thread rewrote its page: the word is plain by now.
bool rewritten_meanwhile(uint64_t pc) {
  const auto l = lacks();
  if (!l.address_pac && !l.rcpc && !l.cntpct && !l.pauth_lr) return false;
  Hold hold(g_ranges_lock);
  return g_ranges.contains(pc) && plain_forms::is_plain(*reinterpret_cast<const uint32_t*>(pc));
}

// The cache already contains unsigned addresses and ikernel disables guest
// address-authentication keys on hosts that implement them. The shared cache's
// authenticated branches, PAC/AUT, XPACD and most LDRAA are rewritten to plain forms when
// it is prepared, and XPACI and the stubs' BRAA where fwprep ran on a host without PAuth
// (tools/fwprep/cache.go: rewriteCode); what reaches here is the LDRAA whose offset no LDR
// takes, corecrypto, and code outside the cache (dyld, the programs).
bool address_pac(mcontext_t& m, uint32_t insn) {
  const uint32_t op = insn & 0xffffe000u;
  const uint32_t unary = insn & 0xffffffe0u;
  if (op == 0xdac10000u || (op == 0xdac12000u && ((insn >> 5) & 31) == 31) ||
      unary == 0xdac143e0u || unary == 0xdac147e0u) {
    m.pc += 4;  // PAC/AUT, their zero-modifier variants, and XPAC.
    return true;
  }

  const uint32_t branch = insn & 0xffdff800u;
  const bool reg_branch = branch == 0xd71f0800u ||
      (branch == 0xd61f0800u && (insn & 31) == 31);
  const bool ret = insn == 0xd65f0bffu || insn == 0xd65f0fffu;
  if (reg_branch || ret) {
    const unsigned reg = ret ? 30 : (insn >> 5) & 31;
    if (reg == 31) return false;
    const uint64_t target = m.regs[reg];
    if ((target & 3) || !vm::range_in_guest(target, 4)) return false;
    if (!ret && (insn & (1u << 21))) m.regs[30] = m.pc + 4;
    m.pc = target;
    return true;
  }

  if ((insn & 0xff200400u) != 0xf8200400u) return false;  // LDRAA/LDRAB.
  const unsigned rn = (insn >> 5) & 31;
  const unsigned rt = insn & 31;
  const bool write_back = insn & (1u << 11);
  if (write_back && rn == rt && rn != 31) return false;
  if (rn == 31 && (m.sp & 15)) return false;
  const int imm = static_cast<int>((insn >> 12) & 0x1ff) - static_cast<int>((insn >> 13) & 0x200);
  const uint64_t addr = (rn == 31 ? m.sp : m.regs[rn]) + imm * 8;
  uint64_t value;
  if (!vm::range_in_guest(addr, sizeof value)) return false;
  iovec local{&value, sizeof value};
  iovec remote{reinterpret_cast<void*>(addr), sizeof value};
  // A bad guest operand should fail without faulting in the host signal handler.
  const int saved_errno = errno;
  const auto bytes = process_vm_readv(getpid(), &local, 1, &remote, 1, 0);
  errno = saved_errno;
  if (bytes != sizeof value) return false;
  if (rt != 31) m.regs[rt] = value;
  if (write_back) {
    if (rn == 31) m.sp = addr;
    else m.regs[rn] = addr;
  }
  m.pc += 4;
  return true;
}

// FEAT_PAuth_LR (ARMv9.5, arm64e_x1): pointers are unsigned with keys disabled, so PC-salted
// PAC/AUT instructions are no-ops and RET{AA,AB}SPPC{,R} return via x30.
bool pauth_lr(mcontext_t& m, uint32_t insn) {
  if ((insn & 0xffffdbffu) == 0xdac183feu ||  // PAC{I,NBI}{A,B}SPPC
      (insn & 0xffffcbffu) == 0xdac18bfeu ||  // {PAC,AUT}I{A,B}171615
      (insn & 0xfffff81fu) == 0xdac1901eu ||  // AUTI{A,B}SPPCR Xm
      (insn & 0xffc0001fu) == 0xf380001fu) {  // AUTI{A,B}SPPC #imm
    m.pc += 4;
    return true;
  }
  if ((insn & 0xffc0001fu) == 0x5500001fu ||  // RET{AA,AB}SPPC #imm
      (insn & 0xfffffbe0u) == 0xd65f0be0u) {  // RET{AA,AB}SPPCR Xm
    const uint64_t target = m.regs[30];
    if ((target & 3) || !vm::range_in_guest(target, 4)) return false;
    m.pc = target;
    return true;
  }
  if ((insn & 0xffe0e000u) == 0x9a002000u || (insn & 0xffe0e000u) == 0xda002000u) {  // ADDPT/SUBPT
    const bool is_sub = (insn >> 30) & 1u;
    const unsigned rm = (insn >> 16) & 31u, shift = (insn >> 10) & 7u;
    const unsigned rn = (insn >> 5) & 31u, rd = insn & 31u;
    const uint64_t lhs = rn == 31u ? m.sp : m.regs[rn];
    const uint64_t rhs = (rm == 31u ? 0ull : m.regs[rm]) << shift;
    const uint64_t res = is_sub ? (lhs - rhs) : (lhs + rhs);
    if (rd == 31u) m.sp = res;
    else m.regs[rd] = res;
    m.pc += 4;
    return true;
  }
  if ((insn & 0xffe00000u) == 0x9b600000u) {  // MADDPT/MSUBPT
    const bool is_sub = (insn >> 15) & 1u;
    const unsigned rm = (insn >> 16) & 31u, ra = (insn >> 10) & 31u;
    const unsigned rn = (insn >> 5) & 31u, rd = insn & 31u;
    const uint64_t vn = rn == 31u ? 0ull : m.regs[rn];
    const uint64_t vm = rm == 31u ? 0ull : m.regs[rm];
    const uint64_t va = ra == 31u ? 0ull : m.regs[ra];
    const uint64_t prod = vn * vm;
    if (rd != 31u) m.regs[rd] = is_sub ? (va - prod) : (va + prod);
    m.pc += 4;
    return true;
  }
  // FEAT_CSSC (ARMv8.9): ABS, CNT, CTZ, SMAX/UMAX/SMIN/UMIN (reg and imm).
  const uint32_t cssc1 = insn & 0x7ffffc00u;
  if (cssc1 == 0x5ac01800u || cssc1 == 0x5ac01c00u || cssc1 == 0x5ac02000u) {
    const bool is64 = (insn >> 31) != 0;
    const unsigned rn = (insn >> 5) & 31u, rd = insn & 31u;
    const uint64_t v = rn == 31u ? 0ull : (is64 ? m.regs[rn] : static_cast<uint32_t>(m.regs[rn]));
    uint64_t res = 0;
    if (cssc1 == 0x5ac01800u) {  // CTZ
      res = is64 ? std::countr_zero(v) : std::countr_zero(static_cast<uint32_t>(v));
    } else if (cssc1 == 0x5ac01c00u) {  // CNT
      res = is64 ? std::popcount(v) : std::popcount(static_cast<uint32_t>(v));
    } else {  // ABS
      if (is64) {
        int64_t sv = static_cast<int64_t>(v);
        res = sv < 0 ? static_cast<uint64_t>(0ull - v) : v;
      } else {
        uint32_t v32 = static_cast<uint32_t>(v);
        int32_t sv = static_cast<int32_t>(v32);
        res = sv < 0 ? static_cast<uint32_t>(0u - v32) : v32;
      }
    }
    if (rd != 31u) m.regs[rd] = is64 ? res : static_cast<uint32_t>(res);
    m.pc += 4;
    return true;
  }
  if ((insn & 0x7fe0f000u) == 0x1ac06000u || (insn & 0x7ff00000u) == 0x11c00000u) {
    const bool is_reg = (insn & 0x7fe0f000u) == 0x1ac06000u;
    const bool is64 = (insn >> 31) != 0;
    const unsigned opc = is_reg ? ((insn >> 10) & 3u) : ((insn >> 18) & 3u);
    const unsigned rn = (insn >> 5) & 31u, rd = insn & 31u;
    const uint64_t lhs = rn == 31u ? 0ull : (is64 ? m.regs[rn] : static_cast<uint32_t>(m.regs[rn]));
    uint64_t rhs = 0;
    if (is_reg) {
      const unsigned rm = (insn >> 16) & 31u;
      rhs = rm == 31u ? 0ull : (is64 ? m.regs[rm] : static_cast<uint32_t>(m.regs[rm]));
    } else {
      const uint8_t imm8 = static_cast<uint8_t>((insn >> 10) & 0xffu);
      const bool is_signed = (opc == 0u || opc == 2u);
      rhs = is_signed ? static_cast<uint64_t>(static_cast<int64_t>(static_cast<int8_t>(imm8))) : uint64_t{imm8};
    }
    uint64_t res = 0;
    if (is64) {
      switch (opc) {
        case 0: res = static_cast<int64_t>(lhs) > static_cast<int64_t>(rhs) ? lhs : rhs; break;
        case 1: res = lhs > rhs ? lhs : rhs; break;
        case 2: res = static_cast<int64_t>(lhs) < static_cast<int64_t>(rhs) ? lhs : rhs; break;
        default: res = lhs < rhs ? lhs : rhs; break;
      }
    } else {
      uint32_t a = static_cast<uint32_t>(lhs), b = static_cast<uint32_t>(rhs);
      switch (opc) {
        case 0: res = static_cast<int32_t>(a) > static_cast<int32_t>(b) ? a : b; break;
        case 1: res = a > b ? a : b; break;
        case 2: res = static_cast<int32_t>(a) < static_cast<int32_t>(b) ? a : b; break;
        default: res = a < b ? a : b; break;
      }
    }
    if (rd != 31u) m.regs[rd] = is64 ? res : static_cast<uint32_t>(res);
    m.pc += 4;
    return true;
  }
  // Apple TPRO permission toggle (tchangeb/tchangef) and MTE irg/stg/ldg fallbacks.
  if ((insn & 0xfff80000u) == 0xd5900000u) {
    m.pc += 4;
    return true;
  }
  if ((insn & 0xffe0fc00u) == 0x9ac01000u) {  // IRG Xd, Xn, Xm
    const unsigned rn = (insn >> 5) & 31u, rd = insn & 31u;
    const uint64_t v = rn == 31u ? m.sp : m.regs[rn];
    if (rd == 31u) m.sp = v;
    else m.regs[rd] = v;
    m.pc += 4;
    return true;
  }
  return false;
}

// ---- FEAT_CSSC replaced in place -----------------------------------------------------------------
//
// A trap and its emulation take microseconds; code that draws in software meets these
// instructions once a pixel. One of the shared cache's that has trapped kHot times in this
// process becomes a branch to the same in other instructions (and no flag, register or word
// of the stack above the red zone changed), in the slab of its mapping. Children inherit it
// (fork) and their programs go on with it (exec keeps the cache's code: vm::reset_keeping).

struct Slab { uint64_t code_lo, code_hi, slab_lo, at, end; };
constexpr int kMaxSlabs = 256;
Slab g_slabs[kMaxSlabs];
int g_nslabs;
int g_cache_nslabs;
Slab g_left_alone;  // code_lo, code_hi
bool g_cssc;  // the processor has it
std::atomic_flag g_slab_lock = ATOMIC_FLAG_INIT;

struct SlabLock {
  SlabLock() { while (g_slab_lock.test_and_set(std::memory_order_acquire)) {} }
  ~SlabLock() { g_slab_lock.clear(std::memory_order_release); }
};

constexpr uint32_t kHot = 32;
struct Site { std::atomic<uint64_t> pc; std::atomic<uint32_t> hits; };
Site g_sites[4096];  // by address, one to a place: a collision starts the count again

// Whether what is at a place now is a replacement's branch: another thread's, made after
// this one's trap.
bool to_slab(uint64_t pc, uint32_t insn) {
  if ((insn >> 26) != 5) return false;
  const uint64_t to = pc + static_cast<int64_t>(static_cast<int32_t>(insn << 6) >> 4);
  SlabLock lock;
  for (int i = 0; i < g_nslabs; ++i)
    if (pc >= g_slabs[i].code_lo && pc < g_slabs[i].code_hi &&
        to >= g_slabs[i].slab_lo && to < g_slabs[i].end)
      return true;
  return false;
}

// The instructions that do what `insn` does, or 0 of them: one that is not handled.
int replacement(uint32_t insn, uint32_t* w) {
  const uint32_t sf = insn & 0x80000000u;
  const unsigned rn = (insn >> 5) & 31u, rd = insn & 31u;
  int n = 0;
  if ((insn & 0x7ffffc00u) == 0x5ac01800u) {  // CTZ
    w[n++] = sf | 0x5ac00000u | rn << 5 | rd;  // rbit rd, rn
    w[n++] = sf | 0x5ac01000u | rd << 5 | rd;                  // clz rd, rd
    return n;
  }
  const bool abs = (insn & 0x7ffffc00u) == 0x5ac02000u;
  const bool reg = (insn & 0x7fe0f000u) == 0x1ac06000u;
  const bool imm = (insn & 0x7ff00000u) == 0x11c00000u;
  if (!abs && !reg && !imm) return 0;
  const unsigned opc = reg ? (insn >> 10) & 3u : (insn >> 18) & 3u;
  unsigned rm = abs ? 31u : (insn >> 16) & 31u;
  // Two registers that the instruction has nothing to do with, put below the red zone.
  unsigned t[2];
  for (unsigned r = 9, k = 0; k < 2; ++r)
    if (r != rd && r != rn && (imm || r != rm)) t[k++] = r;
  w[n++] = 0xa9800000u | (static_cast<uint32_t>(-160 / 8) & 0x7f) << 15 | t[1] << 10 | 31u << 5 | t[0];  // stp, [sp, #-160]!
  w[n++] = 0xd53b4200u | t[0];  // mrs t0, nzcv
  if (imm) {
    rm = t[1];
    const uint32_t imm8 = (insn >> 10) & 0xffu;
    if (!(opc & 1) && (imm8 & 0x80)) w[n++] = 0x92800000u | (~imm8 & 0xffu) << 5 | rm;  // movn
    else w[n++] = 0xd2800000u | imm8 << 5 | rm;                                          // movz
  }
  w[n++] = sf | 0x6b00001fu | rm << 16 | rn << 5;  // cmp rn, rm
  if (abs) {
    w[n++] = sf | 0x5a800400u | rn << 16 | 5u << 12 | rn << 5 | rd;  // csneg rd, rn, rn, pl
  } else {
    static const uint32_t kCond[] = {10, 2, 13, 9};  // SMAX ge, UMAX hs, SMIN le, UMIN ls
    w[n++] = sf | 0x1a800000u | rm << 16 | kCond[opc] << 12 | rn << 5 | rd;  // csel rd, rn, rm
  }
  w[n++] = 0xd51b4200u | t[0];  // msr nzcv, t0
  w[n++] = 0xa8c00000u | (160 / 8) << 15 | t[1] << 10 | 31u << 5 | t[0];  // ldp, [sp], #160
  return n;
}

void trapped(uint64_t pc, uint32_t insn) {
  if (!g_nslabs || (pc >= g_left_alone.code_lo && pc < g_left_alone.code_hi)) return;
  Site& site = g_sites[(pc >> 2) % std::size(g_sites)];
  if (site.pc.load(std::memory_order_relaxed) != pc) {
    site.pc.store(pc, std::memory_order_relaxed);
    site.hits.store(1, std::memory_order_relaxed);
    return;
  }
  if (site.hits.fetch_add(1, std::memory_order_relaxed) + 1 < kHot) return;
  uint32_t w[12];
  int n = replacement(insn, w);
  if (!n || g_slab_lock.test_and_set(std::memory_order_acquire)) return;
  site.hits.store(0, std::memory_order_relaxed);  // and where it cannot be, not soon again
  for (int i = 0; i < g_nslabs; ++i) {
    Slab& s = g_slabs[i];
    if (pc < s.code_lo || pc >= s.code_hi) continue;
    const uint64_t at = s.at;
    const auto branch = [](uint64_t from, uint64_t to) {
      return 0x14000000u | (static_cast<uint32_t>(static_cast<int64_t>(to - from) >> 2) & 0x3ffffffu);
    };
    w[n] = branch(at + n * 4, pc + 4);
    const uint64_t len = (n + 1) * 4;
    uint32_t now;
    memcpy(&now, reinterpret_cast<void*>(pc), 4);
    if (now != insn || at + len > s.end) break;
    const int saved_errno = errno;
    const uint32_t b = branch(pc, at);
    if (vm::write_code(at, w, len, true)) {
      s.at += len;
      vm::write_code(pc, &b, 4, true);
    }
    errno = saved_errno;
    break;
  }
  g_slab_lock.clear(std::memory_order_release);
}

// LDAPR{B,H}: a load-acquire, done as LDAR's stronger one. The shared cache's are LDAR
// already where fwprep ran on a host without RCpc (tools/fwprep/cache.go); this is for the
// rest (corecrypto, dyld, the programs).
bool ldapr(mcontext_t& m, uint32_t insn) {
  const unsigned size = 1u << (insn >> 30);
  const unsigned rn = (insn >> 5) & 31;
  const unsigned rt = insn & 31;
  const uint64_t addr = rn == 31 ? m.sp : m.regs[rn];
  // What the hardware would fault on faults here too: unaligned, or not readable (looked at
  // without touching it, so as not to fault in the signal handler).
  if ((addr & (size - 1)) || !vm::range_in_guest(addr, size)) return false;
  uint64_t probe;
  iovec local{&probe, size};
  iovec remote{reinterpret_cast<void*>(addr), size};
  const int saved_errno = errno;
  const auto bytes = process_vm_readv(getpid(), &local, 1, &remote, 1, 0);
  errno = saved_errno;
  if (bytes != static_cast<ssize_t>(size)) return false;
  uint64_t value;
  switch (size) {
    case 1: value = __atomic_load_n(reinterpret_cast<uint8_t*>(addr), __ATOMIC_ACQUIRE); break;
    case 2: value = __atomic_load_n(reinterpret_cast<uint16_t*>(addr), __ATOMIC_ACQUIRE); break;
    case 4: value = __atomic_load_n(reinterpret_cast<uint32_t*>(addr), __ATOMIC_ACQUIRE); break;
    default: value = __atomic_load_n(reinterpret_cast<uint64_t*>(addr), __ATOMIC_ACQUIRE); break;
  }
  if (rt != 31) m.regs[rt] = value;
  m.pc += 4;
  return true;
}

// FEAT_SHA3 (EOR3, BCAX, RAX1, XAR): Apple Silicon arm64e binaries (such as macOS
// Installer Progress and SecurityAgent) emit these without a runtime capability check,
// trapping with SIGILL on ARMv8.2-A CPUs like Cortex-A76/A55.
bool sha3(mcontext_t& m, uint32_t insn) {
  auto* fp = fp_context(m);
  if (!fp) return false;
  const unsigned rd = insn & 31;
  const unsigned rn = (insn >> 5) & 31;
  const unsigned rm = (insn >> 16) & 31;
  if ((insn & 0xffe08000u) == 0xce000000u) {  // EOR3 Vd.16B, Vn.16B, Vm.16B, Va.16B
    const unsigned ra = (insn >> 10) & 31;
    fp->vregs[rd] = fp->vregs[rn] ^ fp->vregs[rm] ^ fp->vregs[ra];
  } else if ((insn & 0xffe08000u) == 0xce200000u) {  // BCAX Vd.16B, Vn.16B, Vm.16B, Va.16B
    const unsigned ra = (insn >> 10) & 31;
    fp->vregs[rd] = fp->vregs[rn] ^ (fp->vregs[rm] & ~fp->vregs[ra]);
  } else if ((insn & 0xffe0fc00u) == 0xce608c00u) {  // RAX1 Vd.2D, Vn.2D, Vm.2D
    uint64_t n[2], b[2], d[2];
    memcpy(n, &fp->vregs[rn], sizeof n);
    memcpy(b, &fp->vregs[rm], sizeof b);
    d[0] = n[0] ^ std::rotl(b[0], 1);
    d[1] = n[1] ^ std::rotl(b[1], 1);
    memcpy(&fp->vregs[rd], d, sizeof d);
  } else if ((insn & 0xffe00000u) == 0xce800000u) {  // XAR Vd.2D, Vn.2D, Vm.2D, #imm6
    const int imm6 = static_cast<int>((insn >> 10) & 63u);
    uint64_t n[2], b[2], d[2];
    memcpy(n, &fp->vregs[rn], sizeof n);
    memcpy(b, &fp->vregs[rm], sizeof b);
    d[0] = std::rotr(n[0] ^ b[0], imm6);
    d[1] = std::rotr(n[1] ^ b[1], imm6);
    memcpy(&fp->vregs[rd], d, sizeof d);
  } else {
    return false;
  }
  m.pc += 4;
  return true;
}

}  // namespace

bool emulates_address_pac() { return g_address_pac; }
bool emulates_generic_pac() { return g_generic_pac; }
const uint64_t* generic_key() { return g_generic_key.data(); }
void set_pacga_stubs(bool on) { g_pacga_stubs = on; }
void set_soft_pacga(bool on) { g_soft_pacga = on; }
bool pacga_stubs() { return (g_generic_pac || g_soft_pacga) && g_pacga_stubs; }

void init() {
  const unsigned long hwcap = getauxval(AT_HWCAP);
  g_jscvt = !(hwcap & HWCAP_JSCVT);
  g_address_pac = !(hwcap & HWCAP_PACA);
  g_generic_pac = !(hwcap & HWCAP_PACG);
  g_rcpc = !(hwcap & HWCAP_LRCPC);
  g_cssc = getauxval(AT_HWCAP2) & (1ull << 34);  // HWCAP2_CSSC
  g_sha3 = !(hwcap & HWCAP_SHA3);
  // (also where the processor has PACGA: the shared cache may ask for it all the same, see emulate())
  if (getrandom(g_generic_key.data(), sizeof g_generic_key, 0) != sizeof g_generic_key)
    fatal("cannot initialize software PACGA key");
  if (g_jscvt || g_address_pac || g_generic_pac || g_rcpc || g_sha3)
    ILOG(kLoad, "software ARM64 instructions:%s%s%s%s%s", g_jscvt ? " JSCVT" : "",
         g_address_pac ? " address PAuth" : "", g_generic_pac ? " PACGA" : "",
         g_rcpc ? " RCpc" : "", g_sha3 ? " SHA3" : "");
}

bool wants_slabs() { return !g_cssc; }

void reset_slabs() {
  g_nslabs = 0;
  g_cache_nslabs = 0;
  g_left_alone = {};
  g_slab_lock.clear();
}

void reset_exe_slabs() {
  g_nslabs = g_cache_nslabs;
  g_slab_lock.clear();
  for (Site& s : g_sites) {
    const uint64_t pc = s.pc.load(std::memory_order_relaxed);
    if (!pc) continue;
    bool in_cache = false;
    for (int i = 0; i < g_cache_nslabs; ++i) {
      if (pc >= g_slabs[i].code_lo && pc < g_slabs[i].code_hi) {
        in_cache = true;
        break;
      }
    }
    if (!in_cache) {
      s.pc.store(0, std::memory_order_relaxed);
      s.hits.store(0, std::memory_order_relaxed);
    }
  }
}

void add_slab(uint64_t code_lo, uint64_t code_hi, uint64_t slab, uint64_t len) {
  if (g_nslabs < kMaxSlabs) {
    g_slabs[g_nslabs++] = {code_lo, code_hi, slab, slab, slab + len};
    g_cache_nslabs = g_nslabs;
  }
}

void add_exe_slab(uint64_t code_lo, uint64_t code_hi, uint64_t slab, uint64_t len) {
  SlabLock lock;
  if (g_nslabs < kMaxSlabs) g_slabs[g_nslabs++] = {code_lo, code_hi, slab, slab, slab + len};
}

void leave_alone(uint64_t lo, uint64_t hi) { g_left_alone = {lo, hi, 0, 0, 0}; }

// The host lets a guest read these counters only where its kernel enables them at EL0 (CNTKCTL_EL1),
// and Android leaves the physical counter off: a guest that times its frames reads CNTPCT_EL0 and
// takes SIGILL. Both counters count the same ticks at the same rate, so the physical one answers
// with the virtual one's reading, and CNTFRQ_EL0 with the host's rate.
static uint64_t host_counter() {
  uint64_t v;
  asm volatile("isb; mrs %0, cntvct_el0" : "=r"(v));
  return v;
}

static uint64_t host_frequency() {
  uint64_t f;
  asm volatile("mrs %0, cntfrq_el0" : "=r"(f));
  return f;
}

void note_image(uint64_t header, uint64_t len) {
  Hold hold(g_ranges_lock);
  g_ranges.forget(header, header + len);
  plain_forms::each_code_section(header, len, [](uint64_t lo, uint64_t hi) { g_ranges.add(lo, hi); });
}

void note_copy(uint64_t src, uint64_t dst, uint64_t len) {
  Hold hold(g_ranges_lock);
  g_ranges.copy(src, dst, len);
}

void forget(uint64_t addr, uint64_t len) {
  {
    Hold hold(g_ranges_lock);
    g_ranges.forget(addr, addr + len);
  }
  const uint64_t hi = addr + len;
  if (hi <= addr) return;
  bool dropped_slab = false;
  {
    SlabLock lock;
    for (int i = g_cache_nslabs; i < g_nslabs;) {
      const Slab& s = g_slabs[i];
      if ((s.code_lo < hi && s.code_hi > addr) || (s.slab_lo < hi && s.end > addr)) {
        g_slabs[i] = g_slabs[--g_nslabs];
        dropped_slab = true;
      } else {
        ++i;
      }
    }
  }
  if (dropped_slab) {
    for (Site& s : g_sites) {
      const uint64_t pc = s.pc.load(std::memory_order_relaxed);
      if (pc >= addr && pc < hi) {
        s.pc.store(0, std::memory_order_relaxed);
        s.hits.store(0, std::memory_order_relaxed);
      }
    }
  }
}

void reset_after_fork() {
  new (&g_ranges_lock) Lock();  // (the lock may be another thread's, not here)
  g_slab_lock.clear(std::memory_order_relaxed);
}

void forget_all() {
  reset_after_fork();
  g_ranges.count = 0;
}

bool emulate(ucontext_t* uc) {
  auto& m = uc->uc_mcontext;
  const uint64_t pc = m.pc;
  uint32_t insn;
  memcpy(&insn, reinterpret_cast<void*>(pc), sizeof insn);
  if (to_slab(pc, insn)) return true;
  // Before the feature flags: a host that has all of JSCVT, PAuth and RCpc still traps these.
  const uint32_t op = insn & 0xffffffe0u;
  if (op == 0xd53be020u) {  // mrs xN, CNTPCT_EL0
    g_cntpct.store(true, std::memory_order_relaxed);
    if (rewrite_page(m.pc)) return true;
  }
  if (op == 0xd53be000u ||  // mrs xN, CNTFRQ_EL0
      op == 0xd53be020u ||  // mrs xN, CNTPCT_EL0
      op == 0xd53be040u) {  // mrs xN, CNTVCT_EL0
    const unsigned rt = insn & 31;
    if (rt != 31) m.regs[rt] = op == 0xd53be000u ? host_frequency() : host_counter();
    m.pc += 4;
    return true;
  }
  if (plain_forms::plain_pauth_lr(insn)) {
    g_pauth_lr.store(true, std::memory_order_relaxed);
    if (rewrite_page(m.pc)) return true;
  }
  if (pauth_lr(m, insn)) {
    trapped(pc, insn);
    return true;
  }
  // PACGA where fwprep found the host's cores to disagree on it: UDF #(1<<15 | m<<10 | n<<5 | d), in
  // the shared cache alone (tools/fwprep/cache.go: Options.SoftPacga).
  if (pacga::is_soft_pacga(insn) && m.pc >= vm::kSharedRegionBase && m.pc < vm::kAllocHint) {
    const uint64_t site = m.pc;
    generic_pac(m, (insn >> 10) & 31, (insn >> 5) & 31, insn & 31);
    if (pacga_stubs()) loader::patch_pacga(site, insn);
    return true;
  }
  // Another thread may have rewritten a shared-cache PACGA or SoftPacga UDF to its stub after this thread trapped.
  if (pacga_stubs() && loader::is_pacga_branch(m.pc, insn)) return true;
  if (!g_jscvt && !g_address_pac && !g_generic_pac && !g_rcpc && !g_sha3)
    return rewritten_meanwhile(m.pc);
  if (plain_forms::plain_form(insn, lacks()) && rewrite_page(m.pc)) return true;
  if (g_jscvt && (insn & 0xfffffc00u) == 0x1e7e0000u)
    return jscvt(m, insn);
  if (g_sha3 && (insn & 0xff000000u) == 0xce000000u)
    return sha3(m, insn);
  if (g_generic_pac && pacga::is_pacga(insn)) {
    const unsigned rd = insn & 31;
    const unsigned rn = (insn >> 5) & 31;
    const unsigned rm = (insn >> 16) & 31;
    if (rd != 31) m.regs[rd] = generic_code(rn == 31 ? 0 : m.regs[rn], rm == 31 ? m.sp : m.regs[rm]);
    // This one is done; the next run at this site takes a stub instead, where it can.
    if (pacga_stubs()) loader::patch_pacga(m.pc, insn);
    m.pc += 4;
    return true;
  }
  if (g_rcpc && (insn & 0x3ffffc00u) == 0x38bfc000u)
    return ldapr(m, insn);
  if (g_address_pac && address_pac(m, insn)) return true;
  return rewritten_meanwhile(m.pc);
}

}  // namespace idroid::isa_compat
