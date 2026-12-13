#pragma once

// The game's 64-bit model key: the low 64 bits of MurmurHash3_x64_128 (seed 0) of the lower-case model name.
// From Kerosene 0.11 (MIT) util::modelKey, which checked it against all 327 keys of the game's vehicle table and the
// protagonist key 0x6B13B6B43F959856 = "player_story000_00".

#include <cstdint>
#include <cstring>
#include <string>

namespace shades::engine {

inline uint64_t modelKey(const char* name) {
    if (!name) return 0;
    std::string s(name);
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c + 32);
    auto rotl = [](uint64_t x, int r) { return (x << r) | (x >> (64 - r)); };
    auto fmix = [](uint64_t k) {
        k ^= k >> 33; k *= 0xff51afd7ed558ccdULL; k ^= k >> 33; k *= 0xc4ceb9fe1a85ec53ULL; k ^= k >> 33;
        return k;
    };
    const uint8_t* data = reinterpret_cast<const uint8_t*>(s.data());
    const size_t len = s.size(), nblocks = len / 16;
    uint64_t h1 = 0, h2 = 0;
    const uint64_t c1 = 0x87c37b91114253d5ULL, c2 = 0x4cf5ad432745937fULL;
    for (size_t i = 0; i < nblocks; ++i) {
        uint64_t k1, k2;
        std::memcpy(&k1, data + i * 16, 8);
        std::memcpy(&k2, data + i * 16 + 8, 8);
        k1 *= c1; k1 = rotl(k1, 31); k1 *= c2; h1 ^= k1;
        h1 = rotl(h1, 27); h1 += h2; h1 = h1 * 5 + 0x52dce729;
        k2 *= c2; k2 = rotl(k2, 33); k2 *= c1; h2 ^= k2;
        h2 = rotl(h2, 31); h2 += h1; h2 = h2 * 5 + 0x38495ab5;
    }
    const uint8_t* tail = data + nblocks * 16;
    uint64_t k1 = 0, k2 = 0;
    const size_t rem = len & 15;
    for (size_t i = rem; i > 8; --i) k2 ^= uint64_t(tail[i - 1]) << ((i - 9) * 8);
    if (rem > 8) { k2 *= c2; k2 = rotl(k2, 33); k2 *= c1; h2 ^= k2; }
    for (size_t i = rem < 8 ? rem : 8; i > 0; --i) k1 ^= uint64_t(tail[i - 1]) << ((i - 1) * 8);
    if (rem > 0) { k1 *= c1; k1 = rotl(k1, 31); k1 *= c2; h1 ^= k1; }
    h1 ^= len; h2 ^= len;
    h1 += h2; h2 += h1;
    h1 = fmix(h1); h2 = fmix(h2);
    h1 += h2;
    return h1;
}
inline uint64_t modelKey(const std::string& name) { return modelKey(name.c_str()); }

} // namespace shades::engine
