#include "features/save_backup_fx.h"
#include "engine/scene_log.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <string>
#include <system_error>
#include <unordered_map>
#include <vector>

namespace shades::features::savebackup {
namespace {

namespace fs = std::filesystem;
namespace SL = shades::engine::scene_log;

constexpr DWORD  kCheckEveryMs = 30000;
constexpr int    kQuietSeconds = 6;     // a save must be untouched this long before it is copied
constexpr size_t kKeepClean = 8, kKeepModded = 6;

struct Root { fs::path saves; fs::path backups; };   // ...\data\<title>\saves and ...\data\<title>\save_backups\auto

bool  g_tried = false, g_ok = false;
DWORD g_nextCheck = 0;
std::vector<Root> g_roots;
std::unordered_map<std::wstring, long long> g_done;   // save folder -> write time already backed up
std::atomic<bool> g_foreign{ false };

long long toUnix(fs::file_time_type t) {
    using namespace std::chrono;
    const auto sys = time_point_cast<system_clock::duration>(t - fs::file_time_type::clock::now() + system_clock::now());
    return duration_cast<seconds>(sys.time_since_epoch()).count();
}

bool startsWith(const std::wstring& s, const wchar_t* p) { return s.rfind(p, 0) == 0; }

// Newest write time of any file in a save folder (v<N>\0, 1, manifest); 0 if it has none.
long long newestWrite(const fs::path& dir) {
    long long best = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2)) continue;
        const auto t = it->last_write_time(e2);
        if (!e2) best = std::max(best, toUnix(t));
    }
    return best;
}

void findRoots() {
    wchar_t exe[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return;
    std::error_code ec;
    const fs::path data = fs::path(exe).parent_path().parent_path() / L"data";   // <Larp>\bin\larp.exe -> <Larp>\data
    if (!fs::is_directory(data, ec)) return;
    for (fs::directory_iterator t(data, ec), tend; !ec && t != tend; t.increment(ec)) {
        const fs::path saves = t->path() / L"saves";
        std::error_code e2;
        if (!fs::is_directory(saves, e2)) continue;
        g_roots.push_back(Root{ saves, t->path() / L"save_backups" / L"auto" });
    }
}

// Every folder under `saves` whose name starts with SARC (the game's save slots), at most 4 levels down.
std::vector<fs::path> saveFolders(const fs::path& saves) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(saves, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_directory(e2)) continue;
        if (startsWith(it->path().filename().wstring(), L"SARC")) { out.push_back(it->path()); it.disable_recursion_pending(); }
        else if (it.depth() >= 3) it.disable_recursion_pending();
    }
    return out;
}

// Backup folders are named <save time>_<save slot>. Pruned per save slot, so the autosave (rewritten every couple
// of minutes) can never push out the copies of the manual saves: the newest `keep` copies of a slot stay, and
// behind them one copy per clock hour for up to 24 more hours.
void prune(const fs::path& kindDir, size_t keep) {
    std::error_code ec;
    std::unordered_map<std::wstring, std::vector<fs::path>> bySlot;
    for (fs::directory_iterator it(kindDir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_directory(e2)) continue;
        const std::wstring name = it->path().filename().wstring();
        const size_t us = name.find(L'_');
        if (us == std::wstring::npos || name.size() > 5 && name.compare(name.size() - 5, 5, L".part") == 0) continue;
        bySlot[name.substr(us + 1)].push_back(it->path());
    }
    for (auto& kv : bySlot) {
        std::vector<fs::path>& dirs = kv.second;
        if (dirs.size() <= keep) continue;
        std::sort(dirs.begin(), dirs.end(), [](const fs::path& x, const fs::path& y) { return x.filename() > y.filename(); });
        std::wstring lastHour;
        size_t hourly = 0;
        for (size_t i = keep; i < dirs.size(); ++i) {
            const std::wstring hour = dirs[i].filename().wstring().substr(0, 11);   // YYYYMMDD-HH
            if (hour != lastHour && hourly < 24) { lastHour = hour; ++hourly; continue; }
            std::error_code e2;
            fs::remove_all(dirs[i], e2);
        }
    }
}

void checkRoot(const Root& r, long long now) {
    for (const fs::path& dir : saveFolders(r.saves)) {
        const long long w = newestWrite(dir);
        if (w == 0 || now - w < kQuietSeconds) continue;   // empty, or the game may still be writing it
        const std::wstring key = dir.wstring();
        const auto seen = g_done.find(key);
        if (seen != g_done.end() && seen->second == w) continue;

        std::tm tmv{};
        const std::time_t tt = static_cast<std::time_t>(w);
        localtime_s(&tmv, &tt);
        wchar_t stamp[32]{};
        std::wcsftime(stamp, 32, L"%Y%m%d-%H%M%S", &tmv);
        const std::wstring name = std::wstring(stamp) + L"_" + dir.filename().wstring();
        const bool modded = g_foreign.load(std::memory_order_relaxed);

        std::error_code ec;
        // Already there from an earlier session (either kind)?
        if (fs::exists(r.backups / L"clean" / name, ec) || fs::exists(r.backups / L"modded" / name, ec)) {
            g_done[key] = w;
            continue;
        }
        const fs::path kindDir = r.backups / (modded ? L"modded" : L"clean");
        const fs::path dst = kindDir / name;
        const fs::path tmp = kindDir / (name + L".part");
        fs::create_directories(kindDir, ec);
        fs::remove_all(tmp, ec);
        ec.clear();
        fs::copy(dir, tmp, fs::copy_options::recursive, ec);
        // The game wrote the save again while it was being copied: throw the copy away, next round gets it.
        if (ec || newestWrite(dir) != w) { std::error_code e2; fs::remove_all(tmp, e2); continue; }
        fs::rename(tmp, dst, ec);
        if (ec) { std::error_code e2; fs::remove_all(tmp, e2); continue; }
        g_done[key] = w;
        SL::event("SAVEBACKUP", "%ls backed up as %ls\\%ls", dir.filename().c_str(), modded ? L"modded" : L"clean", name.c_str());
        prune(kindDir, modded ? kKeepModded : kKeepClean);
    }
}

} // namespace

void noteForeignPart() {
    if (!g_foreign.exchange(true))
        SL::event("SAVEBACKUP", "a part from another vehicle was fitted: saves from now on are filed under 'modded'");
}

void tick() {
    const DWORD nowTick = GetTickCount();
    if (g_tried && (!g_ok || static_cast<int>(nowTick - g_nextCheck) < 0)) return;
    try {
        if (!g_tried) {
            g_tried = true;
            findRoots();
            g_ok = !g_roots.empty();
            if (g_ok) SL::event("SAVEBACKUP", "watching %d save folder(s); backups go to %ls", static_cast<int>(g_roots.size()),
                                g_roots[0].backups.c_str());
            else SL::event("SAVEBACKUP", "off: no <game>\\data\\<title>\\saves folder next to the game's exe");
        }
        g_nextCheck = nowTick + kCheckEveryMs;
        if (!g_ok) return;
        const long long now = static_cast<long long>(std::time(nullptr));
        for (const Root& r : g_roots) checkRoot(r, now);
    } catch (...) {
        g_nextCheck = nowTick + kCheckEveryMs;   // a filesystem hiccup must never reach the game
    }
}

} // namespace shades::features::savebackup
