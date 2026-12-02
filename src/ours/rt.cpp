// Freestanding runtime support for the map player on NBT Evo (QNX 6.5 ARMv7, clang + lld, no QNX SDK).
// The QNX libc has no compiler helper routines (st1ng: "no __aeabi_uidiv in the QNX libc"), so the few the compiler
// may call are defined here, hidden, so they never clash with anything in the host process.
#include <stddef.h>
#include <stdint.h>
extern "C" {
void *malloc(size_t);
void free(void *);
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
void abort(void) __attribute__((noreturn));
}
#define HID extern "C" __attribute__((visibility("hidden"), used))

// C++ allocation (no libstdc++ on the link line)
void *operator new(size_t n) { return malloc(n ? n : 1); }
void *operator new[](size_t n) { return malloc(n ? n : 1); }
void operator delete(void *p) noexcept { free(p); }
void operator delete[](void *p) noexcept { free(p); }
void operator delete(void *p, size_t) noexcept { free(p); }
void operator delete[](void *p, size_t) noexcept { free(p); }
HID void __cxa_pure_virtual() { abort(); }
// Static destructors are never needed: the process ends with _exit().
HID int __cxa_atexit(void (*)(void *), void *, void *) { return 0; }
HID void *__dso_handle = 0;

// ARM EABI memory helpers
HID void __aeabi_memcpy(void *d, const void *s, size_t n) { memcpy(d, s, n); }
HID void __aeabi_memcpy4(void *d, const void *s, size_t n) { memcpy(d, s, n); }
HID void __aeabi_memcpy8(void *d, const void *s, size_t n) { memcpy(d, s, n); }
HID void __aeabi_memmove(void *d, const void *s, size_t n) { memmove(d, s, n); }
HID void __aeabi_memmove4(void *d, const void *s, size_t n) { memmove(d, s, n); }
HID void __aeabi_memmove8(void *d, const void *s, size_t n) { memmove(d, s, n); }
HID void __aeabi_memset(void *d, size_t n, int c) { memset(d, c, n); }
HID void __aeabi_memset4(void *d, size_t n, int c) { memset(d, c, n); }
HID void __aeabi_memset8(void *d, size_t n, int c) { memset(d, c, n); }
HID void __aeabi_memclr(void *d, size_t n) { memset(d, 0, n); }
HID void __aeabi_memclr4(void *d, size_t n) { memset(d, 0, n); }
HID void __aeabi_memclr8(void *d, size_t n) { memset(d, 0, n); }

// Division. 32-bit division uses the Cortex-A15's UDIV/SDIV instructions (built with -mcpu=cortex-a15), but keep
// the 32-bit helpers in case the compiler still emits a call; 64-bit division always needs a helper.
static uint64_t udivmod64(uint64_t n, uint64_t d, uint64_t *rem) {
  if (!d) { *rem = 0; return ~0ull; }
  uint64_t q = 0, r = 0;
  for (int i = 63; i >= 0; --i) {
    r = (r << 1) | ((n >> i) & 1);
    if (r >= d) { r -= d; q |= 1ull << i; }
  }
  *rem = r;
  return q;
}
HID unsigned __aeabi_uidiv(unsigned n, unsigned d) { uint64_t r; return (unsigned)udivmod64(n, d, &r); }
HID int __aeabi_idiv(int n, int d) {
  int neg = (n < 0) != (d < 0);
  uint64_t r, q = udivmod64(n < 0 ? -(int64_t)n : n, d < 0 ? -(int64_t)d : d, &r);
  return neg ? -(int)q : (int)q;
}
// {quotient, remainder} are returned in r0/r1: a 64-bit return value has exactly that register layout.
HID uint64_t __aeabi_uidivmod(unsigned n, unsigned d) {
  uint64_t r, q = udivmod64(n, d, &r);
  return (uint32_t)q | ((uint64_t)(uint32_t)r << 32);
}
HID uint64_t __aeabi_idivmod(int n, int d) {
  int q = __aeabi_idiv(n, d);
  int r = n - q * d;
  return (uint32_t)q | ((uint64_t)(uint32_t)r << 32);
}
// 64-bit: quotient in r0:r1, remainder in r2:r3. The C part writes both to memory; the assembly wrapper loads them.
HID void mp_uldivmod_c(uint64_t n, uint64_t d, uint64_t *out) { out[0] = udivmod64(n, d, &out[1]); }
HID void mp_ldivmod_c(int64_t n, int64_t d, int64_t *out) {
  uint64_t r, q = udivmod64(n < 0 ? -(uint64_t)n : n, d < 0 ? -(uint64_t)d : d, &r);
  out[0] = ((n < 0) != (d < 0)) ? -(int64_t)q : (int64_t)q;
  out[1] = n < 0 ? -(int64_t)r : (int64_t)r;
}
__asm__(
    ".text\n.align 2\n"
    ".globl __aeabi_uldivmod\n.hidden __aeabi_uldivmod\n.type __aeabi_uldivmod,%function\n"
    "__aeabi_uldivmod:\n"
    "  push {r4, lr}\n  sub sp, sp, #24\n  add r4, sp, #8\n  str r4, [sp]\n"   // 5th arg (out) on the stack
    "  bl mp_uldivmod_c\n"
    "  ldrd r0, r1, [sp, #8]\n  ldrd r2, r3, [sp, #16]\n  add sp, sp, #24\n  pop {r4, pc}\n"
    ".globl __aeabi_ldivmod\n.hidden __aeabi_ldivmod\n.type __aeabi_ldivmod,%function\n"
    "__aeabi_ldivmod:\n"
    "  push {r4, lr}\n  sub sp, sp, #24\n  add r4, sp, #8\n  str r4, [sp]\n"
    "  bl mp_ldivmod_c\n"
    "  ldrd r0, r1, [sp, #8]\n  ldrd r2, r3, [sp, #16]\n  add sp, sp, #24\n  pop {r4, pc}\n");
