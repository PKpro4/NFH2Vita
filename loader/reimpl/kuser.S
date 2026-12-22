/*
 * Earn to Die 2 — PS Vita so-loader port.
 * Replacements for the Linux ARM "kuser helpers".
 *
 * On Android/Linux the kernel maps small helper routines at fixed addresses at the
 * top of memory (0xffff0fa0 memory barrier, 0xffff0fc0 cmpxchg, ...). libgcc's
 * __sync_* atomics in libEarnToDie2.so (built for old ARM targets) call them
 * directly with `blx`. The Vita has nothing there, so the first atomic op in a game
 * thread prefetch-aborts (crash dump: PC=0xffff0fc0). so_loader.c points the game's
 * references at these copies instead (see docs/PATCHES.md).
 *
 * Both follow the kernel's register contract exactly (arch/arm/kernel/entry-armv.S,
 * SMP / ARMv6K+ variant): only r0, r3 and the flags may change; r1, r2, ip and lr
 * are preserved, because the callers rely on it.
 */
    .syntax unified
    .arm
    .text

/* int kuser_cmpxchg(int oldval, int newval, volatile int *ptr)
 * Atomically: if (*ptr == oldval) *ptr = newval.
 * Returns r0 = 0 (and C set) if the store happened, nonzero otherwise. */
    .global kuser_cmpxchg
    .type   kuser_cmpxchg, %function
    .align  2
kuser_cmpxchg:
    dmb     ish
1:  ldrex   r3, [r2]
    subs    r3, r3, r0
    strexeq r3, r1, [r2]
    teqeq   r3, #1
    beq     1b
    rsbs    r0, r3, #0
    dmb     ish
    bx      lr
    .size   kuser_cmpxchg, . - kuser_cmpxchg

/* void kuser_memory_barrier(void) — full data memory barrier, no registers changed. */
    .global kuser_memory_barrier
    .type   kuser_memory_barrier, %function
    .align  2
kuser_memory_barrier:
    dmb     ish
    bx      lr
    .size   kuser_memory_barrier, . - kuser_memory_barrier

    .section .note.GNU-stack, "", %progbits
