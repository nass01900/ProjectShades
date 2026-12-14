#include "data/sound_catalog.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace shades::data {

namespace {

struct Catalog {
    std::vector<SoundBankRow>          banks;    // sorted by hash
    std::vector<uint32_t>              sounds;   // bank after bank
    std::vector<uint32_t>              bankOf;   // sound index -> bank index
    std::vector<std::array<char, 28>>  labels;   // "Bank XXXXXXXX / YYYYYYYY"
};

std::string catalogPath() {
    HMODULE hm = nullptr;
    char path[MAX_PATH]{};
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&soundBankCount), &hm) && hm &&
        GetModuleFileNameA(hm, path, MAX_PATH) > 0) {
        std::string dir(path);
        const size_t sl = dir.find_last_of("\\/");
        if (sl != std::string::npos) dir.resize(sl + 1);
        return dir + "ShadesData\\sound_banks.bin";
    }
    return "scripts\\ShadesData\\sound_banks.bin";
}

Catalog loadCatalog() {
    Catalog c;
    FILE* f = nullptr;
    if (fopen_s(&f, catalogPath().c_str(), "rb") != 0 || !f) return c;
    uint32_t hdr[4]{};
    bool ok = std::fread(hdr, sizeof(uint32_t), 4, f) == 4 && hdr[0] == 0x42444E53u /* 'SNDB' */ && hdr[1] == 1u &&
              hdr[2] > 0u && hdr[2] <= 100000u && hdr[3] > 0u && hdr[3] <= 1000000u;
    if (ok) {
        c.banks.resize(hdr[2]);
        c.sounds.resize(hdr[3]);
        ok = std::fread(c.banks.data(), sizeof(SoundBankRow), hdr[2], f) == hdr[2] &&
             std::fread(c.sounds.data(), sizeof(uint32_t), hdr[3], f) == hdr[3];
    }
    std::fclose(f);
    if (ok) {
        for (const auto& b : c.banks) {
            if (b.count == 0u || b.first > c.sounds.size() || b.count > c.sounds.size() - b.first) { ok = false; break; }
        }
    }
    if (!ok) return Catalog{};
    c.bankOf.assign(c.sounds.size(), 0u);
    c.labels.resize(c.sounds.size());
    for (uint32_t bi = 0; bi < c.banks.size(); ++bi) {
        const auto& b = c.banks[bi];
        for (uint32_t i = b.first; i < b.first + b.count; ++i) {
            c.bankOf[i] = bi;
            std::snprintf(c.labels[i].data(), c.labels[i].size(), "Bank %08X / %08X", b.hash, c.sounds[i]);
        }
    }
    return c;
}

const Catalog& cat() {
    static const Catalog c = loadCatalog();   // thread-safe, read once, never changed afterwards
    return c;
}

} // namespace

int soundBankCount() { return static_cast<int>(cat().banks.size()); }

SoundBankRow soundBank(int bank) {
    const auto& c = cat();
    if (c.banks.empty()) return SoundBankRow{ 0u, 0u, 0u };
    return c.banks[static_cast<size_t>(std::clamp(bank, 0, static_cast<int>(c.banks.size()) - 1))];
}

int soundCatalogCount() { return static_cast<int>(cat().sounds.size()); }

int soundPresetTotal() { return kSoundPresetCount + soundCatalogCount(); }

SoundPreset soundPresetAt(int preset) {
    if (preset < kSoundPresetCount) return kSoundPresets[preset < 0 ? 0 : preset];
    const auto& c = cat();
    const size_t i = static_cast<size_t>(preset - kSoundPresetCount);
    if (i >= c.sounds.size()) return kSoundPresets[0];
    return SoundPreset{ c.labels[i].data(), "Game sound bank: plays once when you enter", SoundMode::OneShot, 0,
                        c.banks[c.bankOf[i]].hash, c.sounds[i] };
}

int soundPresetBank(int preset) {
    const auto& c = cat();
    const int i = preset - kSoundPresetCount;
    if (i < 0 || i >= static_cast<int>(c.sounds.size())) return -1;
    return static_cast<int>(c.bankOf[static_cast<size_t>(i)]);
}

int soundPresetOf(int bank, int indexInBank) {
    const auto& c = cat();
    if (c.banks.empty()) return 0;
    const auto& b = c.banks[static_cast<size_t>(std::clamp(bank, 0, static_cast<int>(c.banks.size()) - 1))];
    return kSoundPresetCount + static_cast<int>(b.first) + std::clamp(indexInBank, 0, static_cast<int>(b.count) - 1);
}

int soundPresetByLabel(const char* label) {
    if (!label) return -1;
    const char* p = std::strstr(label, "Bank ");
    unsigned bankHash = 0, soundHash = 0;
    if (!p || sscanf_s(p, "Bank %8X / %8X", &bankHash, &soundHash) != 2) return -1;
    const auto& c = cat();
    const auto it = std::lower_bound(c.banks.begin(), c.banks.end(), static_cast<uint32_t>(bankHash),
                                     [](const SoundBankRow& b, uint32_t h) { return b.hash < h; });
    if (it == c.banks.end() || it->hash != bankHash) return -1;
    for (uint32_t i = it->first; i < it->first + it->count; ++i) {
        if (c.sounds[i] == soundHash) return kSoundPresetCount + static_cast<int>(i);
    }
    return -1;
}

} // namespace shades::data
