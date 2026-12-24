// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#ifndef ZEN_KERNEL_HAND_OVER_H
#define ZEN_KERNEL_HAND_OVER_H

/*
 * One released weave, between two copies of Loom in one process: the door the giver's copy hands
 * out and the adopter's opens. A host that puts newer code of its own in its place while it runs
 * has two for a moment, each with a Loom of its own, built apart and perhaps of another version.
 * So only C crosses: what the release says crosses as value bytes the adopter admits through its
 * own gate, and a refusal as a status with its words.
 *
 * A Kernel makes one (`loom::Released::between_looms`) and a Kernel takes one (`Kernel::adopt`);
 * a host carries the pointer from the one to the other and calls nothing here itself.
 *
 * The struct grows as zen/kernel/abi.h's do: it says its size, a slot is only ever appended, and
 * a slot past the size is absent. docs/reference/kernel.md#between-two-copies-of-loom
 */

#include <zen/kernel/abi.h>

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What a reader has to know to read a ZenHandOver. It moves only when a reader of the version
 * before would misread one, never for an appended slot, and an adopter refuses any other than its
 * own before it calls into it, naming both. */
#define ZEN_HAND_OVER_VERSION 1u

/* The weave as its giver runs it, for a move: the table of the image it runs and the instance, or
 * both NULL for a boxed weave, which goes by `box`. The adopter says the size it reads; the giver
 * fills what that size reaches. Valid while the weave is the giver's, and the instance after
 * `take` answered ZEN_OK. */
typedef struct ZenRunningWeave {
    uint32_t size; /* sizeof(ZenRunningWeave) as the adopter built it */
    const ZenWeaveAbi* abi;
    void* instance;
} ZenRunningWeave;

typedef struct ZenHandOver {
    uint32_t version; /* ZEN_HAND_OVER_VERSION as the giver built it */
    uint32_t size;    /* sizeof(ZenHandOver) as the giver built it */
    void* ctx;
    /* Which offer it was released to: the SHA-256 of the offer's number, in lower-case
     * hexadecimal, NUL-terminated. Its maker finds the offer by it; it tells nobody the number. */
    char offer_digest[65];

    /* What the release says, to whoever names the offer's number: `loom.kernel.HandOverRelease`
     * as value bytes to `release`, and for a move the running weave to `running`. Changes nothing
     * and may be asked again. ZEN_ERR_REFUSED, with the reason to `why` and nothing else written,
     * when the number is another, the release was adopted, the giver is gone or dispatching, or it
     * no longer runs the weave as it was released. */
    ZenStatus (*open)(void* ctx, const char* number, ZenRunningWeave* running,
                      ZenByteSink release, ZenByteSink why);

    /* The adopter runs it: a move leaves the giver now, and what waited for it there, or for a
     * copy a duplicate of that, is written to `waiting` as `loom.kernel.HandOverWaiting`.
     * `adopter` is the adopter's identity in its own copy of Loom, `adopter_loom` that copy's
     * mark, and `where` the words the giver's journal says it moved to. Refused as `open` is, and
     * then the weave is the giver's as it was. It answers ZEN_OK once. */
    ZenStatus (*take)(void* ctx, const char* number, uint64_t adopter, const char* adopter_loom,
                      const char* where, ZenByteSink waiting, ZenByteSink why);

    /* A boxed weave that moves (`HandOverRelease.boxed`): its box is a store of the giver's copy of
     * Loom and stays, and what it holds goes: its memory, byte for byte, to `memory`, and what the
     * giver keeps beside it to `beside` as `loom.kernel.HandOverBox`. Changes nothing; asked after
     * `open` and before `take`, with nothing run between them. Refused as `open` is, for a weave
     * that is not boxed, and for a box that is quarantined or keeps more than its memory. */
    ZenStatus (*box)(void* ctx, const char* number, ZenByteSink beside, ZenByteSink memory,
                     ZenByteSink why);
} ZenHandOver;

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ZEN_KERNEL_HAND_OVER_H */
