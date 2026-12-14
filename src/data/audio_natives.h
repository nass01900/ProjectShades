#pragma once
// ============================================================================
// GTA VI script audio natives used by the Scene Studio Sound zones.
//
// GTA VI scripts do not play sounds by name. They open a "sound set" (asset) or a sound bank by hash,
// create an item / sound in it by hash, and switch that on and off. Hashes, argument counts and what
// each call does come from the rage.tools native list (medium confidence) and from the disassembly of
// the Circles of Hell script (story000_script, program 0x1CCE7D2B), which calls them in this order:
//   asset = _AUDIO_ASSET_CREATE(kind, hash, 0)
//   item  = _AUDIO_ASSET_ITEM_CREATE(asset, hash, 1, 0)
//   _AUDIO_ASSET_ITEM_ACTIVATE_FROM_FRONTEND(item) / _FROM_ENTITY(item, ped)   ...   _DEACTIVATE_...
//   bank  = _AUDIO_SOUNDBANK_CREATE(hash, 0); sound = _AUDIO_SOUNDBANK_SOUND_CREATE(bank, hash, &create)
//   _AUDIO_SOUNDBANK_SOUND_PLAY(sound, &params)
// Every wrapper checks that the native exists and that the handle is in range, so a wrong id does nothing.
// ============================================================================
#include "scripthook_vi.h"
#include "native_caller.h"
#include "engine/script_ctx.h"

#include <cstdint>
#include <cstring>

namespace shades::xaud {

namespace hash {
    inline constexpr uint64_t ASSET_CREATE              = 0x9A1EC039FD93F37DULL;   // (kind, hash, bool) -> slot 0..15
    inline constexpr uint64_t ASSET_IS_LOADED           = 0xDD2C81B69A33AB27ULL;
    inline constexpr uint64_t ASSET_CLEANUP             = 0x4FFB01E04EA762C6ULL;
    inline constexpr uint64_t ITEM_CREATE               = 0x67CFF02EF5DC43A0ULL;   // (asset, hash, bool, bool) -> slot 0..31
    inline constexpr uint64_t ITEM_IS_LOADED            = 0x18FA57490F9BD54CULL;
    inline constexpr uint64_t ITEM_IS_ACTIVE            = 0x454D276746C6CF29ULL;
    inline constexpr uint64_t ITEM_ACTIVATE_FRONTEND    = 0xD248BA70D9C37382ULL;
    inline constexpr uint64_t ITEM_DEACTIVATE_FRONTEND  = 0xF3129B08E12A6992ULL;
    inline constexpr uint64_t ITEM_ACTIVATE_ENTITY      = 0x79D1FF578D38C62BULL;
    inline constexpr uint64_t ITEM_DEACTIVATE_ENTITY    = 0xCF10B9349B27F688ULL;
    inline constexpr uint64_t ITEM_ACTIVATE_POSITION    = 0xEC81D1643DB667B2ULL;   // (item, x, y, z): 142 script calls
    inline constexpr uint64_t ITEM_DEACTIVATE_POSITION  = 0x5BCDDC748EB011D2ULL;   // (item, x, y, z): 92 script calls
    inline constexpr uint64_t SOUND_SET_POSITION        = 0xB05553D0CDF5D425ULL;   // (sound, x, y, z): 14 script calls
    inline constexpr uint64_t ITEM_CLEANUP              = 0xEF18DF7F60B7E66FULL;
    inline constexpr uint64_t BANK_CREATE               = 0x75974C32670BA685ULL;   // (hash, bool) -> slot 0..39
    inline constexpr uint64_t BANK_IS_LOADED            = 0x89AAC13D88289B4EULL;
    inline constexpr uint64_t BANK_LOAD                 = 0xA8423A60990371F0ULL;
    inline constexpr uint64_t BANK_CLEANUP              = 0x8CEF1452C8BFAFA2ULL;
    inline constexpr uint64_t BANK_HAS_SOUND            = 0xD98399CEB2DD4D4BULL;   // (bank, hash) -> bool
    inline constexpr uint64_t SOUND_CREATE              = 0xEA8BDD2E7DA931BAULL;   // (bank, hash, struct*) -> slot 0..99
    inline constexpr uint64_t SOUND_PREPARE             = 0x7D02B81E75B54F63ULL;
    inline constexpr uint64_t SOUND_IS_PREPARED         = 0xF705EC66ECA84EBEULL;
    inline constexpr uint64_t SOUND_IS_PLAYING          = 0xCC76678D9B79D22DULL;
    inline constexpr uint64_t SOUND_PLAY                = 0x8EC3AB43B3C128B2ULL;   // (sound, struct*)
    inline constexpr uint64_t SOUND_STOP                = 0x39C7B1995522E6E6ULL;   // (sound, int)
    inline constexpr uint64_t SOUND_CLEANUP             = 0x06400395719392FDULL;
    inline constexpr uint64_t CANCEL_MUSIC_EVENT        = 0x07A9CA3BC0D587C8ULL;   // (hash): 133 script calls
    // Sound-set objects (a third family; the mission: CREATE(set hash) -> SOUND_CREATE(set, sound hash) -> PLAY_FRONTEND -> STOP)
    inline constexpr uint64_t SNDSET_CREATE              = 0x4B41572D497CC750ULL;
    inline constexpr uint64_t SNDSET_CLEANUP             = 0xDD9CFCED8AC3AD81ULL;
    inline constexpr uint64_t SNDSET_SOUND_CREATE        = 0x89D2DB8B713E6164ULL;
    inline constexpr uint64_t SNDSET_SOUND_CLEANUP       = 0xEA1371159A8FA03DULL;
    inline constexpr uint64_t SNDSET_SOUND_PLAY_FRONTEND = 0x313C58355FADCAEAULL;
    inline constexpr uint64_t SNDSET_SOUND_STOP          = 0x536AF9217F976D97ULL;
    inline constexpr uint64_t TRIGGER_MUSIC_EVENT       = 0x4B2BD70BFA29E6A0ULL;   // (hash) -> bool
}

constexpr int kAssetSlots = 16, kItemSlots = 32, kBankSlots = 40, kSoundSlots = 100;

// True when every native a Sound zone can call is present in this game build.
inline bool available() noexcept {
    static const uint64_t kAll[] = {
        hash::ASSET_CREATE, hash::ASSET_IS_LOADED, hash::ASSET_CLEANUP, hash::ITEM_CREATE, hash::ITEM_IS_LOADED,
        hash::ITEM_IS_ACTIVE, hash::ITEM_ACTIVATE_FRONTEND, hash::ITEM_DEACTIVATE_FRONTEND, hash::ITEM_ACTIVATE_ENTITY,
        hash::ITEM_DEACTIVATE_ENTITY, hash::ITEM_CLEANUP, hash::BANK_CREATE, hash::BANK_IS_LOADED, hash::BANK_LOAD,
        hash::BANK_CLEANUP, hash::SOUND_CREATE, hash::SOUND_PREPARE, hash::SOUND_IS_PREPARED, hash::SOUND_IS_PLAYING,
        hash::SOUND_PLAY, hash::SOUND_STOP, hash::SOUND_CLEANUP, hash::TRIGGER_MUSIC_EVENT,
    };
    for (uint64_t h : kAll) if (!shviIsNativeAvailable(h)) return false;
    return true;
}

namespace detail {
    template <class R, class... A>
    inline R call(uint64_t h, R fallback, A... a) noexcept {
        if (!shviIsNativeAvailable(h)) return fallback;
        shades::engine::ScriptCtxGuard ctx;
        if (!ctx.active()) return fallback;
        return shvi::invoke<R>(h, a...);
    }
    template <class... A>
    inline void run(uint64_t h, A... a) noexcept {
        if (!shviIsNativeAvailable(h)) return;
        shades::engine::ScriptCtxGuard ctx;
        if (!ctx.active()) return;
        shvi::invoke<void>(h, a...);
    }
    inline bool inRange(int v, int n) noexcept { return v >= 0 && v < n; }
}

// ---- Sound sets (assets) and their items ----
inline int assetCreate(int kind, uint32_t h) noexcept {
    if (h == 0u || kind < 0 || kind > 6) return -1;
    const int a = detail::call<int>(hash::ASSET_CREATE, -1, kind, static_cast<int>(h), false);
    return detail::inRange(a, kAssetSlots) ? a : -1;
}
inline bool assetIsLoaded(int a) noexcept { return detail::inRange(a, kAssetSlots) && detail::call<bool>(hash::ASSET_IS_LOADED, false, a); }
inline void assetCleanup(int a) noexcept { if (detail::inRange(a, kAssetSlots)) detail::run(hash::ASSET_CLEANUP, a); }

inline int itemCreate(int asset, uint32_t h) noexcept {
    if (h == 0u || !detail::inRange(asset, kAssetSlots)) return -1;
    const int i = detail::call<int>(hash::ITEM_CREATE, -1, asset, static_cast<int>(h), true, false);
    return detail::inRange(i, kItemSlots) ? i : -1;
}
inline bool itemIsLoaded(int i) noexcept { return detail::inRange(i, kItemSlots) && detail::call<bool>(hash::ITEM_IS_LOADED, false, i); }
inline bool itemIsActive(int i) noexcept { return detail::inRange(i, kItemSlots) && detail::call<bool>(hash::ITEM_IS_ACTIVE, false, i); }
inline void itemActivateFrontend(int i) noexcept   { if (detail::inRange(i, kItemSlots)) detail::run(hash::ITEM_ACTIVATE_FRONTEND, i); }
inline void itemDeactivateFrontend(int i) noexcept { if (detail::inRange(i, kItemSlots)) detail::run(hash::ITEM_DEACTIVATE_FRONTEND, i); }
inline void itemActivateEntity(int i, shvi::Entity e) noexcept   { if (detail::inRange(i, kItemSlots) && e.valid()) detail::run(hash::ITEM_ACTIVATE_ENTITY, i, e); }
inline void itemDeactivateEntity(int i, shvi::Entity e) noexcept { if (detail::inRange(i, kItemSlots) && e.valid()) detail::run(hash::ITEM_DEACTIVATE_ENTITY, i, e); }
// Positional forms (optional: positional() says whether this game build has them).
inline bool positional() noexcept {
    return shviIsNativeAvailable(hash::ITEM_ACTIVATE_POSITION) && shviIsNativeAvailable(hash::ITEM_DEACTIVATE_POSITION) &&
           shviIsNativeAvailable(hash::SOUND_SET_POSITION);
}
inline void itemActivateAt(int i, shvi::Vec3 p) noexcept   { if (detail::inRange(i, kItemSlots)) detail::run(hash::ITEM_ACTIVATE_POSITION, i, p); }
inline void itemDeactivateAt(int i, shvi::Vec3 p) noexcept { if (detail::inRange(i, kItemSlots)) detail::run(hash::ITEM_DEACTIVATE_POSITION, i, p); }
inline void soundSetPosition(int sidx, shvi::Vec3 p) noexcept { if (detail::inRange(sidx, kSoundSlots)) detail::run(hash::SOUND_SET_POSITION, sidx, p); }
inline void itemCleanup(int i) noexcept { if (detail::inRange(i, kItemSlots)) detail::run(hash::ITEM_CLEANUP, i); }

// ---- Sound banks and their sounds ----
inline int bankCreate(uint32_t h) noexcept {
    if (h == 0u) return -1;
    const int b = detail::call<int>(hash::BANK_CREATE, -1, static_cast<int>(h), false);
    return detail::inRange(b, kBankSlots) ? b : -1;
}
inline void bankLoad(int b) noexcept { if (detail::inRange(b, kBankSlots)) detail::run(hash::BANK_LOAD, b); }
inline bool bankIsLoaded(int b) noexcept { return detail::inRange(b, kBankSlots) && detail::call<bool>(hash::BANK_IS_LOADED, false, b); }
inline bool bankHasSound(int b, uint32_t h) noexcept {
    return detail::inRange(b, kBankSlots) && shviIsNativeAvailable(hash::BANK_HAS_SOUND) &&
           detail::call<bool>(hash::BANK_HAS_SOUND, false, b, static_cast<int>(h));
}
inline void bankCleanup(int b) noexcept { if (detail::inRange(b, kBankSlots)) detail::run(hash::BANK_CLEANUP, b); }

// The two struct arguments are script objects: 8 bytes of object header, then the fields. Captured from the
// mission itself on 2026-12-14 (native capture): the CREATE object carries the value 2 at +0x18 and is zero
// otherwise, and the PLAY object is all zero. (Before that the 2 was put in the PLAY object at +8, and only
// two of the seven stingers were audible.)
inline int soundCreate(int bank, uint32_t h) noexcept {
    if (h == 0u || !detail::inRange(bank, kBankSlots)) return -1;
    alignas(16) static uint8_t createObj[0x60];
    std::memset(createObj, 0, sizeof(createObj));
    const int32_t two = 2;
    std::memcpy(createObj + 0x18, &two, sizeof(two));
    const int sidx = detail::call<int>(hash::SOUND_CREATE, -1, bank, static_cast<int>(h), static_cast<void*>(createObj));
    return detail::inRange(sidx, kSoundSlots) ? sidx : -1;
}
inline void soundPrepare(int sidx) noexcept { if (detail::inRange(sidx, kSoundSlots)) detail::run(hash::SOUND_PREPARE, sidx); }
inline bool soundIsPrepared(int sidx) noexcept { return detail::inRange(sidx, kSoundSlots) && detail::call<bool>(hash::SOUND_IS_PREPARED, false, sidx); }
inline bool soundIsPlaying(int sidx) noexcept { return detail::inRange(sidx, kSoundSlots) && detail::call<bool>(hash::SOUND_IS_PLAYING, false, sidx); }
inline void soundPlayFrontend(int sidx) noexcept {
    if (!detail::inRange(sidx, kSoundSlots)) return;
    alignas(16) static uint8_t playObj[0xA0];
    std::memset(playObj, 0, sizeof(playObj));
    detail::run(hash::SOUND_PLAY, sidx, static_cast<void*>(playObj));
}
inline void soundStop(int sidx) noexcept { if (detail::inRange(sidx, kSoundSlots)) detail::run(hash::SOUND_STOP, sidx, 0); }
inline void soundCleanup(int sidx) noexcept { if (detail::inRange(sidx, kSoundSlots)) detail::run(hash::SOUND_CLEANUP, sidx); }

inline bool triggerMusicEvent(uint32_t h) noexcept {
    return h != 0u && detail::call<bool>(hash::TRIGGER_MUSIC_EVENT, false, static_cast<int>(h));
}

inline void cancelMusicEvent(uint32_t h) noexcept { if (h != 0u) detail::run(hash::CANCEL_MUSIC_EVENT, static_cast<int>(h)); }

// ---- Sound-set objects (pools: 4 sets, 16 sounds). No load step: the mission plays right after creating. ----
constexpr int kSetSlots = 4, kSetSoundSlots = 16;
inline bool setAvailable() noexcept {
    return shviIsNativeAvailable(hash::SNDSET_CREATE) && shviIsNativeAvailable(hash::SNDSET_CLEANUP) &&
           shviIsNativeAvailable(hash::SNDSET_SOUND_CREATE) && shviIsNativeAvailable(hash::SNDSET_SOUND_CLEANUP) &&
           shviIsNativeAvailable(hash::SNDSET_SOUND_PLAY_FRONTEND) && shviIsNativeAvailable(hash::SNDSET_SOUND_STOP);
}
inline int setCreate(uint32_t h) noexcept {
    if (h == 0u || !setAvailable()) return -1;
    const int v = detail::call<int>(hash::SNDSET_CREATE, -1, static_cast<int>(h));
    return detail::inRange(v, kSetSlots) ? v : -1;
}
inline void setCleanup(int v) noexcept { if (detail::inRange(v, kSetSlots)) detail::run(hash::SNDSET_CLEANUP, v); }
inline int setSoundCreate(int set, uint32_t h) noexcept {
    if (h == 0u || !detail::inRange(set, kSetSlots)) return -1;
    const int v = detail::call<int>(hash::SNDSET_SOUND_CREATE, -1, set, static_cast<int>(h));
    return detail::inRange(v, kSetSoundSlots) ? v : -1;
}
inline void setSoundPlayFrontend(int v) noexcept { if (detail::inRange(v, kSetSoundSlots)) detail::run(hash::SNDSET_SOUND_PLAY_FRONTEND, v); }
inline void setSoundStop(int v) noexcept    { if (detail::inRange(v, kSetSoundSlots)) detail::run(hash::SNDSET_SOUND_STOP, v); }
inline void setSoundCleanup(int v) noexcept { if (detail::inRange(v, kSetSoundSlots)) detail::run(hash::SNDSET_SOUND_CLEANUP, v); }

} // namespace shades::xaud
