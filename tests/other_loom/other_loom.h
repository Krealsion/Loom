// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (c) 2026 Joshua DeMoss

#ifndef ZEN_TEST_OTHER_LOOM_H
#define ZEN_TEST_OTHER_LOOM_H

// A second copy of Loom in the test's process: a library that links Loom for itself, driven
// through these C calls and nothing else, as a host's newer core is by the older one. No C++ type
// crosses here, so a case cannot reach the other copy's objects by mistake.

#include <zen/kernel/hand_over.h>

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Words a call answers with: written to `text`, cut to `room`.
typedef struct OtherWords {
    char text[1024];
} OtherWords;

typedef struct OtherLoom OtherLoom; // a Switchboard and a Kernel of the other copy

typedef struct OtherLoomApi {
    void (*mark)(OtherWords* out);
    // `speaks` 0: the policy admits an artifact and grants it no speech; 1: it grants all;
    // 2: it admits none; 3: it admits an image and refuses what it may say.
    OtherLoom* (*make)(int speaks);
    void (*drop)(OtherLoom*);

    int (*load)(OtherLoom*, const char* name, const char* path, const char* role, OtherWords* why);
    int (*unload)(OtherLoom*, const char* name);
    int (*reload)(OtherLoom*, const char* name, const char* path);
    int (*holds)(OtherLoom*, const char* name);
    int (*hold_role)(OtherLoom*, const char* role); // with a native weave of its own

    void (*offer)(OtherLoom*, OtherWords* text);
    int (*withdraw)(OtherLoom*, const char* offer);
    int (*adopt)(OtherLoom*, const ZenHandOver*, OtherWords* why);
    // The door is good until the next `release` or `let_go`, which drop the release.
    const ZenHandOver* (*release)(OtherLoom*, const char* name, const char* offer, int copy,
                                  OtherWords* why);
    void (*let_go)(OtherLoom*);

    void (*ping)(OtherLoom*, const char* name, int64_t seq);
    void (*turn)(OtherLoom*); // until its bus is idle
    // The Ping seqs delivered to `name`'s weave so far, in order, spelled "1 2 3".
    void (*pings)(OtherLoom*, OtherWords* out);
    int64_t (*count)(OtherLoom*, const char* name); // the plain fixture's, or -1
    // The state the weave says, as value bytes.
    int (*state)(OtherLoom*, const char* name, ZenByteSink out);
    int (*send)(OtherLoom*, const char* name, const uint8_t* value, size_t len);
    // The last loom.kernel.Adopted its bus published, spelled "name role... giver kind", or "".
    void (*said_adopted)(OtherLoom*, OtherWords* out);
    // What the last adoption could not deliver, a line each; what it gave away last, spelled
    // "name kind to loom n".
    void (*refused)(OtherLoom*, OtherWords* out);
    void (*given)(OtherLoom*, OtherWords* out);
    // Call `then` from inside a handler on its bus.
    void (*inside)(OtherLoom*, void (*then)(void*), void* ctx);
    // An ask of the plain fixture's Ping, by a weave of its own; how it ended: "Pong", "AskEnded",
    // each as often as it was told, or "" while it waits.
    void (*ask)(OtherLoom*, const char* name, int64_t seq);
    void (*asked)(OtherLoom*, OtherWords* out);
    // The other copy's own count of the instances it made, and of those it destroyed.
    int64_t (*made)(void);
    int64_t (*destroyed)(void);
    int (*let_go_of_modules)(void); // loom::let_go_of_modules, of that copy
} OtherLoomApi;

typedef const OtherLoomApi* (*OtherLoomFn)(void);

#ifdef __cplusplus
} // extern "C"
#endif

#endif // ZEN_TEST_OTHER_LOOM_H
