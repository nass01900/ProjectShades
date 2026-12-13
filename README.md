# SHADES MENU v2.6

**An all-in-one GTA VI mod menu, live engine tuner, and UE5-style Scene Creator Studio — powered by ScriptHookVI & DirectRAGE.**

> [!WARNING]
> **Early Build Disclaimer:** ShadesMenu is currently in a **very early build**. With the sheer number of options packed into the menu, some features may not work as intended or may behave unexpectedly. A lot of systems are actively being worked on for upcoming hotfixes as we speak—especially upgrading and polishing the **Scene Creator Studio** to make it even better. That said, there are already **way more than enough working features** here to completely break the game, mess around, and have a blast!

> **New in v2.6.0:** Body Shape Pro and the Body Shaper Engine, Vehicle Customizer v2, Lua scripts, hosted addons (Heavy Weight), Sequencer v2 with full controller support in the Scene Studio, placeable real water, Terrain Sculpt, a Buildings catalog, automatic save backups and a rebuilt Give Weapons. Many of the new features are marked Experimental. See [CHANGELOG.md](CHANGELOG.md).

> **Licence:** free for noncommercial use. You can fork and modify ShadesMenu, but you cannot sell it or remove the copyright notice. See [LICENSE](LICENSE).

> **One-click download, extract & play.** Every release ships as a single all-in-one `.zip` bundled with ScriptHookVI, the compiled `ShadesMenu.asi`, external catalogs, 26k+ object/MLO data packs, and sample macros.

---

## Quick Install (Players)

1. Download **`ShadesMenu-v2.x.x.zip`** from [**Releases**](../../releases).
2. Extract the entire `.zip` into your game folder (or your ScriptHookVI launcher folder).
3. Launch the game (or run `ScriptHookVI_Injector.exe`).
4. Open the menu with **`F4`** or **`Insert`** — or **`RB + D-Pad Left`** on controller.

### Controls
| Action | Keyboard / Mouse | Controller (Xbox / DualSense) |
|---|---|---|
| **Open / Close Menu** | `F4` or `Insert` | `RB + D-Pad Left` |
| **Navigate** | Arrow Keys / Mouse / Scroll | `D-Pad` |
| **Switch Tabs** | `Q` / `E` or Click | `LB` / `RB` |
| **Select / Toggle** | `Enter` or Click | `A` / `Cross` |
| **Back / Close** | `Backspace` / `Esc` | `B` / `Circle` |
| **Global Search** | `/` or `Ctrl+F` | — |
| **Bookmark / Keybind** | `F2` (Star) / `F3` (Bind Key) | — |
| **Bug Telemetry Snapshot** | `F10` | — |

---

## What's Inside ShadesMenu

### Scene Creator Studio (Director Workspace)
A dedicated **4-zone UE5-style director UI** built right into the DX12 overlay:
- **3D Transform Gizmos** & precision snapping (position, rotation, scale, native resizer).
- **Studio FreeCam** (KB + full controller support), camera bookmarks (`C1–C6`), and a **Catmull-Rom spline Camera Sequencer** for smooth cinematics.
- **Outliner & Hierarchy:** Spawn, adopt crosshair entities, parent/attach objects, freeze/invincible toggles, undo/redo history, and full **`.scene` & `.shades.json`** project save/load.
- **Live Asset & Actor Controls:** Equip weapon kits, factions, roles, walk styles, facial expressions, 113+ animations, world scenarios, vehicle paint/mods, animal breed swapping, and 13 animal vocalizations.

### Spawner, PTFX Spooner & 26,531 World Objects
- Live DirectRAGE pool scanning for **327+ vehicles**, **2,714+ NPCs**, **261+ animals**, and **26,531+ browsable world objects** with automatic bounding-box ground snapping.
- **Bodyguard Spawner** with customizable weapon kits and invincibility.
- **PTFX Spooner & Effects:** **3,487** particle effects with Body Aura, Wheel Trails, Ghost Rider mode, Bullet Impact VFX, Rainbow Cycling, and bone attachment.

### Live Meta Tuning (`CHandlingData` & Ballistics)
- Real-time vehicle physics RAM tuning (grip, top speed, transmission, flat max velocity, gravity, downforce, drift slip) with instant presets: **Street Drift, F1 Aero, Hypercar 400 MPH, Moon Buggy, Zero-G Hover, and Heavy Tank** — plus JSON save/load slots.
- Live weapon ballistics tuning (**Laser Beam, Explosive Minigun, Railgun Sniper, Kinetic Knockback Cannon**), **142 weapons**, **1,353 attachments**, and Special Guns (**Airstrike RPG Rain, Black Hole Gun, Car Slingshot, Triggerbot, One-Hit Kill**).

### Character Swap, Wardrobe, Morphs & Economy
- **Character Swap:** Morph into live NPCs or animals with **116-line live voice scanning**, Clone Self, and safe emergency restore.
- **Wardrobe & Body Studio:** **9,987** wardrobe items, **1,458** tattoos, full body morphs, character scaling, 3D carry bags, outfit randomizer, and 10 custom outfit save slots.
- **Persistent Body & Economy:** Save-persistent muscle/weight/strength/stamina stats, relationship editor, and direct wallet/bank cash tools.

### World, Teleports, Chaos & Macros
- **1,357 positioned MLO interiors**, curated Leonida locations & secret warps, plus 5 saved teleport slots.
- **Atmosphere & Audio:** **168 weathers**, **4,564 timecycle modifiers**, **143 radio stations** (including hidden stations), Flood World (live sea-level & wave control), and Freeze Nearby World.
- **Sandbox & Fun Modes:** **Arthur Morgan & Horse Mode** (rideable/morphable horse, whistle summon, Dead Eye slow-mo, greet/antagonize, custom `.wav` voice pack support), **Zombie Apocalypse & Horde**, **Chaos Mode**, Tornado Vortex, World Zero-G, and Drive-in-Air.
- **`.ms` Macro Engine:** Automate multi-step sequences with built-in sample macros (`tactical_starter.ms`, `vice_city_flood.ms`) + **145 mission launchers**.
- **Lua Scripts (World → Lua Scripts):** Drop `.lua` files in `scripts\ShadesScripts\lua\` and run, stop or reload them from the menu. Each script gets its own Lua 5.4 state with a trimmed standard library (no file, OS or package access) with `wait(ms)`, `toast()`, `log()`/`print()`, `player_ped()`, `player_pos()`, `now()`, `joaat()` and `native(hash, ...)` (plus `native_float/bool/entity/vec3`). Natives the game build doesn't have are refused, a crashing native call is blocked, and a script that loops without `wait()` (about 5M instructions or 100 ms in one go) is stopped instead of freezing the game. Scripts can call any game native through `native()`, so they are as trusted as an `.asi`: only run scripts you trust. Sample: `samples\lua\hello.lua`.

### DX12 UI & Dual-Layer CrashShield
- **CrashShield:** Per-subsystem SEH isolation (`/EHa` stack-unwinding safe) + pattern-verified engine VEH guards with automatic per-module quarantine so faults don't crash your session.
- **Customizable Overlay:** 6 themes (Vice Sunset Palms + more), 3 layouts (Executive Rail, Top Bar, Classic Trainer), Tactical Radar, Mini-HUD, Top Compass, ESP, Aim Inspector, live conflict resolver, and 1-click **Panic Reset**.

---

## Building From Source (Developers)

Requires **Visual Studio 2022 Build Tools** (x64 MSVC) and the **ScriptHookVI SDK** (`scripthook_vi.h`, `natives.h`, `native_caller.h`, `nod_renderer.h`, `ScriptHookVI.lib`).

```powershell
# Compile & link ShadesMenu.asi (uses sibling ..\ScriptHookVI_v1.0_Public_Release\sdk by default)
.\build.ps1

# Or pass custom SDK / output paths (or set SHVI_SDK_DIR / SHVI_SCRIPTS_DIR)
.\build.ps1 -SdkDir "C:\path\to\ScriptHookVI\sdk" -OutDir "C:\path\to\scripts"

# Debug build
.\build.ps1 -DebugBuild
```

### Packaging a Consumer Release `.zip`
Builds a single ready-to-launch `release\ShadesMenu-<version>.zip` containing ScriptHookVI, `ShadesMenu.asi`, `ShadesCatalog.json`, `ShadesData\*.spack`, `ShadesScripts\*.ms`, and `INSTALL.txt`:

```powershell
.\package_release.ps1 -Version v2.6.0
```

### Optional Data & Audio Tools
- `tools/build_shades_data.py`: Compiles `vi-data` JSON datasets into `.spack` packs (`python tools/build_shades_data.py <vi-data-dir> [out-dir]` or set `VI_DATA_DIR`).
- `extract_arthur_audio.ps1`: Optional local helper for custom audio packs (`-Rdr2Dir`, `-ToolsDir`).

---

## Credits
- **ScriptHookVI & Nod Renderer SDK:** Travers (MIT License)
- **Lua 5.4:** Lua.org, PUC-Rio (MIT License), vendored in `third_party/lua`
- **Lua script runner design** (one state per script, coroutine `wait`, per-resume instruction budget, trimmed standard library) inspired by [SixM](https://github.com/CodingRule/SixM) (MIT License); no SixM code is included
- **Kerosene** by ACDevkit and the Kerosene contributors (MIT License): Body Shape Pro, Player+, Police & Service Vehicles, Teleport Landing, Wear Their Look and Wardrobe 2 are ports of Kerosene 0.11 features, and the addon host runs addons written for Kerosene's addon API
- **Heavy Weight** by sweetbellly (GPL-3.0): shipped as a separate addon in `addons/heavy-weight`, ported to ScriptHookVI for ShadesMenu
- **VISE** (letilav0), **ViceHook** (0x000NULL), **Pocket-iOS for GTA VI** (FaZeBuns), **rage.tools**, **GTA VI NativeDB** (modpapi) and **gtadb.org** for research, headers and data
- Full list and licence texts: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)

## Licence
ShadesMenu is **source-available**, under the [PolyForm Noncommercial License 1.0.0](LICENSE). In short:
- You may use it, read the code, fork it, change it and share your version, for any noncommercial purpose.
- You must keep the `Required Notice` copyright line and the licence with every copy, changed or not.
- You may not sell it, paywall it, or ship it inside a paid product or service.

The vendored Lua sources, the Kerosene SDK headers and the Heavy Weight addon keep their own licences (MIT, MIT and GPL-3.0).
