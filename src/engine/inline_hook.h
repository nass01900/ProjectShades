#pragma once

// Minimal inline (jump) hooks for game functions whose first bytes are known exactly.
//
// Only for prologues made of position-independent instructions that end exactly at `len` bytes (14..32):
// those bytes are copied unchanged into a trampoline, so no instruction decoding or relocation is needed.
// The bytes at the target must match `expect`, otherwise nothing is touched (other game build, or another
// mod already hooked it). While bytes change, every other thread of the process is suspended, and a thread
// stopped inside the patched bytes is moved to the same instruction in the copy (and back on removal), so a
// thread can never run half-written code.
//
// install()/remove() are for the script thread only. The trampoline memory is never freed, because a game
// thread may still be inside it when ShadesMenu unloads.

#include <cstddef>
#include <cstdint>

namespace shades::engine::inline_hook {

struct Hook {
    const char* name = "";
    uintptr_t   target = 0;
    uintptr_t   detour = 0;
    size_t      len = 0;
    uintptr_t   jccDest = 0;   // installJccTail only: where the prologue's short conditional jump goes
    size_t      jccLen = 0;    // Jcc-tail hooks: 2 (short Jcc) or 6 (near Jcc, 0F 8x rel32)
    uint8_t     original[32]{};
    uint8_t*    tramp = nullptr;
    bool        installed = false;
};

// Hooks `target`. `*origOut` is set to the trampoline (call it to run the original function) BEFORE the
// jump goes live, so the detour can always reach the original. Returns false with `*err` set on failure.
bool install(Hook& h, const char* name, uintptr_t target, const uint8_t* expect, size_t len,
             void* detour, void* volatile* origOut, const char** err);

// Same as install(), for a prologue whose LAST instruction is a short conditional jump (Jcc rel8, 70..7F), such
// as the game's native handler thunks (`... mov rsi, rcx / js rel8`). Everything before that jump must be
// position-independent. In the trampoline the jump becomes a near Jcc to an absolute jump to the same place, so
// the copy branches exactly like the original. Use remove() to take it out.
bool installJccTail(Hook& h, const char* name, uintptr_t target, const uint8_t* expect, size_t len,
                    void* detour, void* volatile* origOut, const char** err);

// Same again for a prologue whose last instruction is a NEAR conditional jump (0F 80..8F rel32, 6 bytes).
bool installJccNearTail(Hook& h, const char* name, uintptr_t target, const uint8_t* expect, size_t len,
                        void* detour, void* volatile* origOut, const char** err);
// Puts the original bytes back. Returns false (and leaves the bytes alone) if the jump at the target is no
// longer ours, or game threads could not be paused.
bool remove(Hook& h);

// Keeps this module loaded for the rest of the process. Call it when a hook could not be taken out, or a game
// thread may still be inside a detour, before the menu unloads: the jump then still lands in mapped code
// (the detours pass straight through once their feature is off) instead of crashing the game.
void pinModule();

// A small in-place change to game code, such as a new immediate or displacement (at most 16 bytes).
struct CodePatch {
    uintptr_t at = 0;
    size_t    len = 0;
    uint8_t   from[16]{};   // the bytes that must be there now
    uint8_t   to[16]{};     // the bytes to write
};

// Writes every patch with all other threads of the process suspended, all or nothing: nothing is written unless
// every site holds its `from` bytes. While a suspended thread's next instruction lies in one of the `avoid`
// ranges [lo, hi) nothing is written either and *busy is set (try again later): for code that must never run
// with a mix of old and new bytes. Script thread only.
bool applyPatches(const CodePatch* patches, size_t count, const uintptr_t (*avoid)[2], size_t avoidCount,
                  bool* busy, const char** err);

} // namespace shades::engine::inline_hook
