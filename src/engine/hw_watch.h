#pragma once
// Hardware write watch: finds which game code writes an address. Puts the address in the CPU debug registers of
// every game thread for a short time and records where each write came from (a vectored handler, no allocation).
// Used by the Bone Scaler to find the code that rebuilds the skeleton every frame. Written 2026-12-12, unverified.

#include <cstddef>
#include <cstdint>

namespace shades::engine::hw_watch {

struct Hit {
    uintptr_t rip = 0;          // the instruction after the write
    uint32_t  tid = 0;
    int       slot = 0;         // which of the watched addresses
    int       count = 0;        // writes seen from this rip
    int       nstack = 0;
    uintptr_t stack[6] = {};    // return addresses into the game found on the stack
};

// Watches up to 4 addresses (8-byte aligned, 8 bytes each). textLo/textHi: the game image, for the stack scan.
// Returns the number of threads armed (0 = failed).
int  arm(const uintptr_t* addrs, int count, uintptr_t textLo, uintptr_t textHi);
void disarm();
bool armed();
int  hits(Hit* out, int max);    // unique write sites seen since arm
void shutdown();                 // disarm + remove the handler (before the menu unloads)

} // namespace shades::engine::hw_watch
