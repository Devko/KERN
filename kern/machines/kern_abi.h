/* KERN: the block and clock constants the harvested machines were written against (Enaga's abi.h
 * on STRATA). KERN renders 64-frame blocks (ADR-0005) and sequences at 96 PPQN. The sample rate is
 * NOT here: every machine takes it in init(). */
#ifndef KERN_MACHINES_ABI_H
#define KERN_MACHINES_ABI_H
#define KERN_BLOCK_FRAMES 64u
#define KERN_CLOCK_PPQN 96u
#endif
