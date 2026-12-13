#include "features/hash_override_fx.h"
#include "engine/feature_guard.h"
#include "engine/inline_hook.h"
#include "engine/scene_log.h"
#include "engine/sig_scan.h"
#include "scripthook_vi.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace shades::features::hash_override {
namespace {

namespace E = shades::engine;

// MISC::_IS_CONTENT_COLLECTION_AVAILABLE(Hash) -> BOOL, handler +0x03CD3EC0 in image b99f876b (found by hash below,
// not by address). GTA VI has no IS_DLC_PRESENT; this is the content query that takes a single hash.
constexpr uint64_t    kDefaultNative     = 0x42123B112A826BCCull;
constexpr const char* kDefaultNativeName = "MISC::_IS_CONTENT_COLLECTION_AVAILABLE";

constexpr size_t   kMaxHashes  = 8192;
constexpr int      kSlots      = 4;     // different target natives per session; each keeps its own trampoline
constexpr size_t   kHookLen    = 15;    // push rsi ... js rel8
constexpr uint32_t kRing       = 64;    // recent queries handed from game threads to the script thread
constexpr size_t   kMaxLogged  = 512;   // distinct hashes logged per target

// The game's handler thunk for every BOOL NATIVE(Hash) (239 natives in this build), relative offsets wildcarded:
//   push rsi / push rdi / sub rsp,28h / cmp dword [rcx+10h],0 / mov rsi,rcx / js <hash block>
//   lea rdi,[lock] / mov rcx,rdi / call lock
//   mov rax,[rsi] / mov ecx,[rax]             first argument as a 32-bit hash
//   call <implementation>
//   mov rcx,[rsi+8] / movzx eax,al / mov [rcx],rax   BOOL result
// The native context is { u64* args @0, u64* result @8, i32 argCount @10h }. A negative count asks the thunk to write
// its own native hash into args[0]: that is the hash block, `mov rax,[rsi] / mov rcx,<hash> / mov [rax],rcx / jmp`.
constexpr const char* kThunkShape =
    "56 57 48 83 EC 28 83 79 10 00 48 89 CE 78 ?? "
    "48 8D 3D ?? ?? ?? ?? 48 89 F9 E8 ?? ?? ?? ?? "
    "48 8B 06 8B 08 E8 ?? ?? ?? ?? "
    "48 8B 4E 08 0F B6 C0 48 89 01";

using ThunkFn = uint64_t (*)(void*);

struct Slot {
    E::inline_hook::Hook hook;
    void* volatile       orig = nullptr;   // trampoline: the game's own thunk
    uint64_t             native = 0;
    uintptr_t            thunk = 0;
};

Slot                  g_slots[kSlots];
std::atomic<bool>     g_slotActive[kSlots];
volatile LONG         g_inflight = 0;      // game threads inside a detour right now
int                   g_curSlot = -1;      // slot whose hook is in (script thread)

// Hash list: sorted, read by game threads under the shared lock.
SRWLOCK  g_listLock = SRWLOCK_INIT;
uint32_t g_list[kMaxHashes];
size_t   g_listCount = 0;

std::atomic<uint32_t> g_queries{ 0 };
std::atomic<uint32_t> g_forced{ 0 };
std::atomic<uint32_t> g_lastHash{ 0 };
std::atomic<bool>     g_haveLast{ false };
std::atomic<uint64_t> g_ring[kRing];
std::atomic<uint32_t> g_ringHead{ 0 };

// Script thread only.
uint64_t                     g_wantNative = kDefaultNative;
uint64_t                     g_failedNative = 0;    // last native the hook could not go in for (cleared by Reload)
std::string                  g_err;
std::string                  g_listInfo = "Not loaded yet";
uint32_t                     g_ringTail = 0;
std::unordered_set<uint32_t> g_seen;
bool                         g_seenCapped = false;
uint64_t                     g_seenFor = 0;          // target native g_seen belongs to

// ---- game threads --------------------------------------------------------------------------------------------

bool readCtx(void* ctx, uint32_t& hash, uint64_t*& result) {
    __try {
        const uint8_t* c = static_cast<const uint8_t*>(ctx);
        if (*reinterpret_cast<const int32_t*>(c + 0x10) < 0) return false;   // "tell me your hash" call
        const uint64_t* args = *reinterpret_cast<uint64_t* const*>(c);
        uint64_t* res = *reinterpret_cast<uint64_t* const*>(c + 8);
        if (!args || !res) return false;
        hash = *reinterpret_cast<const uint32_t*>(args);
        result = res;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool writeTrue(uint64_t* result) {
    __try {
        *result = 1;   // the thunk stores the BOOL as a zero-extended qword
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint64_t readResult(const uint64_t* result) {
    __try {
        return *result;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool isListed(uint32_t hash) {
    AcquireSRWLockShared(&g_listLock);
    const bool hit = g_listCount != 0 && std::binary_search(g_list, g_list + g_listCount, hash);
    ReleaseSRWLockShared(&g_listLock);
    return hit;
}

void noteQuery(uint32_t hash, bool forced, uint64_t result) {
    const uint32_t i = g_ringHead.fetch_add(1, std::memory_order_relaxed);
    g_ring[i % kRing].store((1ull << 63) | (forced ? (1ull << 33) : 0) | ((result & 1ull) << 32) | hash,
                            std::memory_order_release);
}

uint64_t handleCall(void* ctx, ThunkFn orig) {
    uint32_t hash = 0;
    uint64_t* result = nullptr;
    if (!readCtx(ctx, hash, result)) return orig(ctx);
    g_queries.fetch_add(1, std::memory_order_relaxed);
    g_lastHash.store(hash, std::memory_order_relaxed);
    g_haveLast.store(true, std::memory_order_relaxed);
    if (isListed(hash) && writeTrue(result)) {
        g_forced.fetch_add(1, std::memory_order_relaxed);
        noteQuery(hash, true, 1);
        return 0;
    }
    const uint64_t r = orig(ctx);
    noteQuery(hash, false, readResult(result));
    return r;
}

// One detour per slot, so a thread that entered through an old hook always runs that hook's own trampoline.
template <int N>
uint64_t thunkDetour(void* ctx) {
    _InterlockedIncrement(&g_inflight);
    const ThunkFn orig = reinterpret_cast<ThunkFn>(g_slots[N].orig);   // set before the jump went live
    const uint64_t r = g_slotActive[N].load(std::memory_order_acquire) ? handleCall(ctx, orig) : orig(ctx);
    _InterlockedDecrement(&g_inflight);
    return r;
}

void* const kDetours[kSlots] = {
    reinterpret_cast<void*>(&thunkDetour<0>), reinterpret_cast<void*>(&thunkDetour<1>),
    reinterpret_cast<void*>(&thunkDetour<2>), reinterpret_cast<void*>(&thunkDetour<3>),
};

// ---- finding the handler -------------------------------------------------------------------------------------

// Horspool search of one readable run. Returns the number of hits (addresses of the first `maxHits` in `hits`), or
// -1 if the memory faulted.
int sehSearch(const uint8_t* base, size_t len, const uint8_t* needle, size_t n, const size_t* skip,
              uintptr_t* hits, int maxHits) {
    int count = 0;
    __try {
        size_t i = 0;
        while (i + n <= len) {
            const uint8_t last = base[i + n - 1];
            if (last == needle[n - 1] && std::memcmp(base + i, needle, n - 1) == 0) {
                if (count < maxHits) hits[count] = reinterpret_cast<uintptr_t>(base + i);
                ++count;
            }
            i += skip[last];
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
    return count;
}

bool readablePage(const MEMORY_BASIC_INFORMATION& mbi) {
    if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
    const DWORD p = mbi.Protect & 0xFF;
    return p == PAGE_READONLY || p == PAGE_READWRITE || p == PAGE_WRITECOPY || p == PAGE_EXECUTE_READ ||
           p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
}

// Every place in the game's code where `mov rcx, <native>` appears (the thunk's hash block has one).
int findHashImmediates(uint64_t native, uintptr_t* hits, int maxHits) {
    const auto& mod = E::mainModule();
    if (!mod.textBase || !mod.textSize) return -1;
    uint8_t needle[10] = { 0x48, 0xB9 };
    std::memcpy(needle + 2, &native, sizeof(native));
    const size_t n = sizeof(needle);
    size_t skip[256];
    for (size_t& v : skip) v = n;
    for (size_t i = 0; i + 1 < n; ++i) skip[needle[i]] = n - 1 - i;

    E::scene_log::ProbeScope probe;
    int total = 0;
    const uintptr_t end = mod.textBase + mod.textSize;
    uintptr_t at = mod.textBase;
    while (at < end) {
        // One run of contiguous readable pages.
        uintptr_t runEnd = at;
        MEMORY_BASIC_INFORMATION mbi{};
        while (runEnd < end && VirtualQuery(reinterpret_cast<const void*>(runEnd), &mbi, sizeof(mbi)) &&
               readablePage(mbi)) {
            runEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        }
        if (runEnd > end) runEnd = end;
        if (runEnd > at) {
            const int got = sehSearch(reinterpret_cast<const uint8_t*>(at), runEnd - at, needle, n, skip,
                                      hits + total, maxHits - total);
            if (got < 0) return -1;
            total += got;
            if (total >= maxHits) return total;
            at = runEnd;
        } else {
            // Skip the unreadable region.
            if (!VirtualQuery(reinterpret_cast<const void*>(at), &mbi, sizeof(mbi))) break;
            at = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        }
    }
    return total;
}

// The handler thunk of `native`, if it is exactly a one-hash BOOL native. Script thread (scans ~95 MB once).
uintptr_t findBoolHashThunk(uint64_t native, std::string& why) {
    uintptr_t hits[16];
    const int n = findHashImmediates(native, hits, 16);
    if (n < 0) { why = "the game code could not be read"; return 0; }
    uintptr_t found = 0;
    int matches = 0;
    for (int k = 0; k < n && k < 16; ++k) {
        const uintptr_t block = hits[k] - 3;
        uint8_t pre[3]{}, post[4]{};
        if (!E::safeReadBytes(block, pre, 3) || !E::safeReadBytes(hits[k] + 10, post, 4)) continue;
        if (pre[0] != 0x48 || pre[1] != 0x8B || pre[2] != 0x06) continue;                      // mov rax,[rsi]
        if (post[0] != 0x48 || post[1] != 0x89 || post[2] != 0x08 || post[3] != 0xEB) continue;  // mov [rax],rcx; jmp
        for (uintptr_t rel = 0; rel < 128; ++rel) {
            const uintptr_t cand = block - kHookLen - rel;
            uint8_t js = 0;
            if (!E::safeRead<uint8_t>(cand + kHookLen - 1, js) || js != rel) continue;
            if (!E::matchPatternAt(cand, kThunkShape)) continue;
            if (cand != found) { found = cand; ++matches; }
        }
    }
    if (matches == 1) return found;
    if (matches > 1) { why = "more than one handler carries this native hash"; return 0; }
    why = n == 0 ? "no handler carries this native hash (wrong hash, or not a native of this game)"
                 : "this native is not BOOL NATIVE(Hash), so it cannot be overridden";
    return 0;
}

// ---- script thread -------------------------------------------------------------------------------------------

std::string configPath() {
    std::string base = "scripts";
    HMODULE hm = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&configPath), &hm) && hm) {
        char path[MAX_PATH]{};
        const DWORD len = GetModuleFileNameA(hm, path, MAX_PATH);
        if (len > 0 && len < MAX_PATH) {
            std::string dir(path);
            const size_t slash = dir.find_last_of("\\/");
            if (slash != std::string::npos) base = dir.substr(0, slash);
        }
    }
    const std::string dir = base + "\\config";
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir + "\\hash_overrides.txt";
}

void writeDefaultFile(const std::string& path) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return;
    f << "# Shades - Hash Check Override list\r\n"
         "# Menu: Settings > Developer & Diagnostics > Hash Check Override (off by default).\r\n"
         "# After editing this file press \"Reload Hash List\" in the same menu.\r\n"
         "#\r\n"
         "# One hash per line, written as 0xXXXXXXXX (8 hex digits), for example:\r\n"
         "#   0x1A2B3C4D\r\n"
         "# Anything after # or ; is a comment. While the override is on, the hooked check returns TRUE for every\r\n"
         "# hash listed here; any other hash goes to the game's own function.\r\n"
         "#\r\n"
         "# The hooked check must be a native of the form BOOL NATIVE(Hash). GTA VI has no IS_DLC_PRESENT, so the\r\n"
         "# default is MISC::_IS_CONTENT_COLLECTION_AVAILABLE. To hook another one, remove the # in front of the\r\n"
         "# line below and put that native's 64-bit hash there:\r\n"
         "# native = 0x42123B112A826BCC\r\n";
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// "0x1A2B3C4D" or "1A2B3C4D", at most maxDigits hex digits.
bool parseHex(const std::string& tok, int maxDigits, uint64_t& out) {
    size_t i = 0;
    if (tok.size() >= 2 && tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X')) i = 2;
    if (i >= tok.size() || static_cast<int>(tok.size() - i) > maxDigits) return false;
    uint64_t v = 0;
    for (; i < tok.size(); ++i) {
        const char c = tok[i];
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return false;
        v = (v << 4) | static_cast<uint64_t>(d);
    }
    out = v;
    return true;
}

std::string nativeLabel(uint64_t native) {
    if (native == kDefaultNative) return kDefaultNativeName;
    char b[40];
    std::snprintf(b, sizeof(b), "native 0x%016llX", static_cast<unsigned long long>(native));
    return b;
}

void turnOff(const std::string& why) {
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_state.hashCheckOverride = false;
    }
    pushToast("Hash Check Override is off: " + why);
}

// Takes the hook out (pass-through first, so a failed removal is harmless). Returns false if it is still in.
bool unhook() {
    if (g_curSlot < 0) return true;
    Slot& sl = g_slots[g_curSlot];
    g_slotActive[g_curSlot].store(false, std::memory_order_release);
    if (!E::inline_hook::remove(sl.hook)) return false;
    E::scene_log::event("HASHCHK", "hook removed from %s", nativeLabel(sl.native).c_str());
    g_curSlot = -1;
    return true;
}

bool ensureHooked() {
    if (g_curSlot >= 0 && g_slots[g_curSlot].native != g_wantNative && !unhook()) {
        g_err = "the old hook could not be taken out yet";
        return false;
    }
    if (g_curSlot >= 0) {
        g_slotActive[g_curSlot].store(true, std::memory_order_release);
        return true;
    }
    if (g_failedNative == g_wantNative) return false;   // g_err still says why

    int idx = -1;
    for (int i = 0; i < kSlots && idx < 0; ++i) if (g_slots[i].native == g_wantNative) idx = i;
    for (int i = 0; i < kSlots && idx < 0; ++i) if (g_slots[i].native == 0) idx = i;
    if (idx < 0) {
        g_err = "too many different natives were hooked this session (restart the game)";
        g_failedNative = g_wantNative;
        return false;
    }
    Slot& sl = g_slots[idx];
    if (!sl.thunk) {
        std::string why;
        const ULONGLONG t0 = GetTickCount64();
        const uintptr_t thunk = findBoolHashThunk(g_wantNative, why);
        E::scene_log::event("HASHCHK", "handler search for %s: %s (%llu ms)", nativeLabel(g_wantNative).c_str(),
                            thunk ? "found" : why.c_str(), static_cast<unsigned long long>(GetTickCount64() - t0));
        if (!thunk) {
            g_err = why;
            g_failedNative = g_wantNative;
            return false;
        }
        sl.thunk = thunk;
    }
    uint8_t expect[kHookLen]{};
    if (!E::safeReadBytes(sl.thunk, expect, kHookLen) || !E::matchPatternAt(sl.thunk, kThunkShape)) {
        g_err = "the handler's code changed (another mod hooked it?)";
        g_failedNative = g_wantNative;
        return false;
    }
    sl.native = g_wantNative;   // claims the slot (keeps its trampoline for this native)
    const char* err = nullptr;
    if (!E::inline_hook::installJccTail(sl.hook, "HashCheckOverride", sl.thunk, expect, kHookLen, kDetours[idx],
                                        &sl.orig, &err)) {
        g_err = err ? err : "the hook could not be installed";
        g_failedNative = g_wantNative;
        E::scene_log::event("HASHCHK", "hook not installed on %s: %s", nativeLabel(sl.native).c_str(), g_err.c_str());
        return false;
    }
    g_slotActive[idx].store(true, std::memory_order_release);
    g_curSlot = idx;
    g_err.clear();
    const auto base = E::mainModule().base;
    E::scene_log::event("HASHCHK", "hook installed on %s, handler +0x%08llX", nativeLabel(sl.native).c_str(),
                        static_cast<unsigned long long>(sl.thunk - base));
    return true;
}

void drainQueries() {
    if (g_seenFor != g_wantNative) {
        g_seen.clear();
        g_seenCapped = false;
        g_seenFor = g_wantNative;
    }
    const uint32_t head = g_ringHead.load(std::memory_order_acquire);
    if (head - g_ringTail > kRing) g_ringTail = head - kRing;
    for (; g_ringTail != head; ++g_ringTail) {
        const uint64_t v = g_ring[g_ringTail % kRing].exchange(0, std::memory_order_acq_rel);
        if (!(v >> 63)) continue;
        const uint32_t h = static_cast<uint32_t>(v);
        if (g_seen.count(h)) continue;
        if (g_seen.size() >= kMaxLogged) {
            if (!g_seenCapped) {
                g_seenCapped = true;
                E::scene_log::event("HASHCHK", "%zu different hashes logged, further new ones are not", kMaxLogged);
            }
            continue;
        }
        g_seen.insert(h);
        const bool forced = (v >> 33) & 1ull;
        const bool res = (v >> 32) & 1ull;
        E::scene_log::event("HASHCHK", "query 0x%08X -> %s", h,
                            forced ? "TRUE (forced by the list)" : (res ? "TRUE (game)" : "FALSE (game)"));
    }
}

} // namespace

void reloadList(bool toast) {
    const std::string path = configPath();
    if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) writeDefaultFile(path);

    std::vector<uint32_t> hashes;
    uint64_t native = kDefaultNative;
    int bad = 0;
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        g_listInfo = "Could not open config\\hash_overrides.txt";
        if (toast) pushToast(g_listInfo);
        return;
    }
    std::string line;
    int lineNo = 0;
    while (std::getline(f, line)) {
        ++lineNo;
        const size_t cut = line.find_first_of("#;");
        if (cut != std::string::npos) line.resize(cut);
        line = trim(line);
        if (line.empty()) continue;
        if (line.size() > 6 && _strnicmp(line.c_str(), "native", 6) == 0 &&
            (line[6] == '=' || std::isspace(static_cast<unsigned char>(line[6])))) {
            std::string v = trim(line.substr(6));
            if (!v.empty() && v[0] == '=') v = trim(v.substr(1));
            uint64_t n = 0;
            if (parseHex(v, 16, n) && n != 0) native = n;
            else {
                ++bad;
                E::scene_log::event("HASHCHK", "line %d: bad native hash \"%s\"", lineNo, v.c_str());
            }
            continue;
        }
        for (char& c : line) if (c == ',') c = ' ';
        size_t i = 0;
        while (i < line.size()) {
            while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) ++i;
            size_t j = i;
            while (j < line.size() && !std::isspace(static_cast<unsigned char>(line[j]))) ++j;
            if (j > i) {
                const std::string tok = line.substr(i, j - i);
                uint64_t v = 0;
                if (parseHex(tok, 8, v)) hashes.push_back(static_cast<uint32_t>(v));
                else {
                    ++bad;
                    if (bad <= 8) E::scene_log::event("HASHCHK", "line %d: not a 0xXXXXXXXX hash: \"%s\"", lineNo, tok.c_str());
                }
            }
            i = j;
        }
    }
    std::sort(hashes.begin(), hashes.end());
    hashes.erase(std::unique(hashes.begin(), hashes.end()), hashes.end());
    const size_t total = hashes.size();
    if (hashes.size() > kMaxHashes) hashes.resize(kMaxHashes);

    AcquireSRWLockExclusive(&g_listLock);
    std::copy(hashes.begin(), hashes.end(), g_list);
    g_listCount = hashes.size();
    ReleaseSRWLockExclusive(&g_listLock);

    if (native != g_wantNative) {
        g_wantNative = native;
        g_err.clear();
    }
    g_failedNative = 0;   // Reload = try the hook again

    char b[160];
    int k = std::snprintf(b, sizeof(b), "%zu hash%s | config\\hash_overrides.txt", hashes.size(),
                          hashes.size() == 1 ? "" : "es");
    if (total > kMaxHashes && k > 0 && k < static_cast<int>(sizeof(b)))
        k += std::snprintf(b + k, sizeof(b) - k, " | %zu over the %zu limit ignored", total - kMaxHashes, kMaxHashes);
    if (bad && k > 0 && k < static_cast<int>(sizeof(b)))
        std::snprintf(b + k, sizeof(b) - k, " | %d bad entr%s (see ShadesScene.log)", bad, bad == 1 ? "y" : "ies");
    g_listInfo = b;
    E::scene_log::event("HASHCHK", "list loaded: %zu hashes, %d bad entries, target %s (%s)", hashes.size(), bad,
                        nativeLabel(g_wantNative).c_str(), path.c_str());
    if (toast) pushToast("Hash list reloaded: " + g_listInfo);
}

void tick(ShadesState& s, HudSnapshot& snap) {
    bool want = false;
    if (FG_SCOPE(s.hashCheckOverride); s.hashCheckOverride) {
        want = ensureHooked();
        if (!want) {
            s.hashCheckOverride = false;
            turnOff(g_err.empty() ? "the hook could not be installed" : g_err);
        }
    }
    if (!want) unhook();   // retried every tick until it is out
    drainQueries();

    const std::string target = nativeLabel(g_wantNative);
    if (g_curSlot >= 0 && want) {
        std::snprintf(snap.hashOvrStatus, sizeof(snap.hashOvrStatus), "On - %s hooked (+0x%08llX)", target.c_str(),
                      static_cast<unsigned long long>(g_slots[g_curSlot].thunk - E::mainModule().base));
    } else if (g_curSlot >= 0) {
        std::snprintf(snap.hashOvrStatus, sizeof(snap.hashOvrStatus), "Off - taking the hook out of %s", target.c_str());
    } else if (!g_err.empty()) {
        std::snprintf(snap.hashOvrStatus, sizeof(snap.hashOvrStatus), "Off - %s", g_err.c_str());
    } else {
        std::snprintf(snap.hashOvrStatus, sizeof(snap.hashOvrStatus), "Off - target %s", target.c_str());
    }
    if (g_haveLast.load(std::memory_order_relaxed)) {
        std::snprintf(snap.hashOvrActivity, sizeof(snap.hashOvrActivity), "%u queries | %u forced TRUE | last 0x%08X",
                      g_queries.load(std::memory_order_relaxed), g_forced.load(std::memory_order_relaxed),
                      g_lastHash.load(std::memory_order_relaxed));
    } else {
        std::snprintf(snap.hashOvrActivity, sizeof(snap.hashOvrActivity), "No queries seen yet");
    }
    std::snprintf(snap.hashOvrList, sizeof(snap.hashOvrList), "%s", g_listInfo.c_str());
}

void shutdown() {
    for (auto& a : g_slotActive) a.store(false, std::memory_order_release);
    bool removed = false;
    for (int i = 0; i < 5 && !(removed = unhook()); ++i) Sleep(2);
    if (!removed) {
        E::inline_hook::pinModule();   // a jump still points here: keep this module mapped
        shviLog("[ShadesMenu][HashCheck] could not take the hook out");
        return;
    }
    // Game threads that entered before the jump was removed are finishing inside a detour.
    for (int i = 0; i < 1000 && g_inflight != 0; ++i) Sleep(1);
    if (g_inflight != 0) E::inline_hook::pinModule();
    Sleep(5);   // the few instructions after the counter drops
}

void emergencyUnhook() {
    for (auto& a : g_slotActive) a.store(false, std::memory_order_release);
    for (auto& sl : g_slots) if (sl.hook.installed && !E::inline_hook::remove(sl.hook)) E::inline_hook::pinModule();
}

} // namespace shades::features::hash_override
