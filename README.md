<div align="center">

<a href="https://github.com/nass01900/ProjectShades/releases"><img src="assets/banner.svg" width="100%" alt="Project Shades: GTA VI modding. Launcher, Mod Hub, multiplayer, mod menu and Scene Studio."></a>

<br>

<a href="https://github.com/nass01900/ProjectShades/releases"><img src="https://img.shields.io/github/v/release/nass01900/ProjectShades?include_prereleases&style=for-the-badge&label=newest&labelColor=5b1aa8&color=ff3d9a" alt="Newest version"></a>
<a href="https://github.com/nass01900/ProjectShades/releases"><img src="https://img.shields.io/github/downloads/nass01900/ProjectShades/total?style=for-the-badge&label=downloads&labelColor=5b1aa8&color=f0469f" alt="Total downloads"></a>
<a href="#licences"><img src="https://img.shields.io/badge/free-not%20for%20sale-ffa25c?style=for-the-badge&labelColor=5b1aa8" alt="Free, not for sale"></a>
<a href="https://github.com/nass01900/ProjectShades/stargazers"><img src="https://img.shields.io/github/stars/nass01900/ProjectShades?style=for-the-badge&labelColor=5b1aa8&color=ff8a7a" alt="Stars"></a>

<br><br>

<a href="https://github.com/nass01900/ProjectShades/releases/latest/download/Shades.zip"><img src="assets/download-launcher.svg" width="49%" alt="Download Shades Launcher: everything included, updates itself"></a> <a href="https://github.com/nass01900/ProjectShades/releases/latest/download/ShadesMenu.zip"><img src="assets/download-menu.svg" width="49%" alt="Download Shades Menu only, with ScriptHookVI"></a>

<br>

**Project Shades is everything you need to mod GTA VI, free.**<br>
**Shades Launcher** runs the game, your mods, your runtimes and multiplayer from one window.<br>
**Shades Menu** is the in-game mod menu with a full Scene Studio for building and filming scenes.

[Which one do I want?](#which-one-do-i-want) &nbsp;·&nbsp; [Shades Launcher](#shades-launcher) &nbsp;·&nbsp; [Shades Menu](#shades-menu) &nbsp;·&nbsp; [What's changing](#whats-changing) &nbsp;·&nbsp; [Help](#if-something-goes-wrong) &nbsp;·&nbsp; [Report a bug](https://vice-city.fun/report) &nbsp;·&nbsp; [Licences](#licences)

</div>

> [!WARNING]
> **Project Shades is early.** It does a lot, and not all of it has been tested on every PC. Some options may do nothing, and some may crash your game. **Back up your saves** before you try anything marked "Experimental". Story mode and SixM servers only. Built for game build 1.0.2.1.

<a href="https://vice-city.fun/report"><img src="assets/report.svg" width="100%" alt="Found a bug? Report it at vice-city.fun/report. It takes a minute and needs no account."></a>

<img src="assets/divider.svg" width="100%" alt="">

## Which one do I want?

| | **Shades Launcher** &nbsp;`2.7.7` | **Shades Menu** &nbsp;`2.6.6` |
|---|---|---|
| **What it is** | A desktop app that starts GTA VI for you and manages everything around it | A mod menu you open inside the game |
| **What you get** | Runtimes, Mod Hub, mods and profiles, SixM multiplayer, saves, updates. **Shades Menu is included.** | Your character, vehicles, weapons, the world, the Scene Studio, Lua scripts and addons |
| **Updates** | Every update, as soon as it's ready, in one click | Bigger drops, every now and then |
| **Download** | [`Shades.zip`](https://github.com/nass01900/ProjectShades/releases/latest/download/Shades.zip) (newest launcher, everything included) | [`ShadesMenu.zip`](https://github.com/nass01900/ProjectShades/releases/latest/download/ShadesMenu.zip) (newest menu, with ScriptHookVI) |
| **Best for** | **Almost everyone.** It's the easiest way to play modded. | People who already have their own setup and only want the menu |

Both buttons always download the newest version. The files ending in `-updates.zip` on the [Releases page](https://github.com/nass01900/ProjectShades/releases) are for Shades' own one-click updates: you don't need them.

**New to Project Shades? Start with Shades Launcher.** It checks the setup, manages the mods and opens GTA VI for you. Use the standalone menu only if you already manage runtimes and ScriptHookVI yourself.

<img src="assets/divider.svg" width="100%" alt="">

## Shades Launcher

**One app for everything you mod GTA VI with.** Shades starts the game through the runtime of your choice and hands it your mods. It finds and installs what those mods need, gets you into multiplayer servers, and looks after your saves. Your game files are never changed.

<p align="center">
<img src="assets/card-play.svg" width="49.5%" alt="One-click Play: checks game, runtime, loader and menu first; tells you in plain words what to fix; Series X or Series S quality; your game files are never changed; a summary of every play session; every log in one place"> <img src="assets/card-runtimes.svg" width="49.5%" alt="Runtimes: larp and VODKA included; build library ranked by BuildWatch; every release listed, install in one click; downloads checked against SHA-256; roll back an update; add any other runtime from GitHub">
<img src="assets/card-hub.svg" width="49.5%" alt="Mod Hub: browse the vice-city.fun mods inside Shades; install in seconds or from the site's button; missing dependencies come with the mod; sign in to comment, upvote and upload; mods that run programs ask first; new versions offered"> <img src="assets/card-mods.svg" width="49.5%" alt="Mods and profiles: import any mod from a folder or zip; switch mods on and off; profiles; drag to choose which mod wins a clash; conflicts shown before you play; VISE and ViceHook handled for you">
<img src="assets/card-multiplayer.svg" width="49.5%" alt="Multiplayer: SixM server list with search and filters; join a server with one click; join buttons on the website open Shades; SixM installed and kept up to date; bring the save you pick; autosave off on servers"> <img src="assets/card-saves.svg" width="49.5%" alt="Saves: every save with mission name and completion; Find and Preserve, a safe copy per day; restore any copy; Shades Menu's auto-backups listed; pick the save the game starts with; reminders to back up">
</p>

### What's new in Shades Launcher 2.7.7
- **Mod cards open up:** description, how-to, read-me and every setting inside each mod's card, and Fluxer Showcase cards show the full description and GitHub read-me.
- **Keybinds panel:** every key your mods use in one list, clashes first; press a new key and it is saved into the mod.
- Shades now also finds keys set in a mod's own code.

### What's new in Shades Launcher 2.7.6
- **Mod settings for every mod:** Shades reads each mod's own settings files (INI, TOML, JSON, VISE Luau CONFIG tables) and shows every option with the maker's help text. Set keybinds by pressing the key or controller button. Your changes survive mod updates, and keybind clashes between mods are marked.
- **Showcase descriptions** in the Fluxer Showcase list, and a fix for the ShadesMenu 2.6.6 update that kept being offered.

### What's new in Shades Launcher 2.7.5
- **Fluxer Showcase in the Mod Hub:** the GitHub mods posted in the GTA VI Modding showcase on Fluxer, credited to their makers. Install straight from the maker's GitHub release, checksum checked, with the mod's description and how-to taken from its README.
- **Releases and rollback:** see every release of a mod with its files and notes, install any version, roll back, hold a version, take pre-releases, and pick which zip to install.
- **Smarter update checks** that ask GitHub in rounds and stay under its hourly limit.

### What's new in Shades Launcher 2.7.4
- **Settings page** with **seven themes** (Vice Night, Outrun, Terminal, Inferno, Graphite, West Coast '92, Ocean Drive), your own background picture (kept on your PC only), Liquid, Frosted or Solid glass, and layout options such as an icons-only side bar that opens when you point at it.
- **Lighter and smoother:** almost no CPU while idle, much less while you use it, and pages open without stutter.
- **Search your installed mods**, and more compact Home, Profiles, Logs and About pages.
- **Shades Menu 2.6.6:** the **Smooth Renderer (DX12)** now draws the whole menu, with an on/off switch at the top of its Settings.

### What's new in Shades Launcher 2.7.3
- **Update all:** Shades, Shades Menu and now **ShadesCore** update themselves; when more than one update is out, one click installs them all.
- **My profile:** sign in and see your vice-city.fun profile in Shades (banner, picture, bio, stats) with your **Mods, Scenes and Photos** in tabs, newest first. **Pin up to three** posts per tab; pins show on your public vice-city.fun page too, which now lists your mods as well.
- **Runtime settings on Home** and **Recommended for your PC:** your runtime's own game and launch options in Shades, with settings suggested for your graphics card and screen.
- **VODKA starts straight from Shades** with VODKA's own settings, shaders are prepared before the game starts, and ViceHook plugins run on ShadesCore under VODKA.
- **ShadesCore 0.3.1:** mods are never edited; ShadesCore runs the original files.

### Shades Launcher 2.7
Shades Launcher 2.7 is the biggest change in how Project Shades is delivered. Compared with the standalone Shades Menu 2.6.5 release, the launcher is not just a shortcut to the menu—it is a complete place to prepare, launch and manage a modded game.

- **Everything starts from one app:** choose a profile, check the setup and launch GTA VI with one Play button.
- **Runtime management:** install and switch between larp and VODKA, browse ranked community builds, install older or newer releases, verify SHA-256 downloads and roll back updates.
- **One place for mods:** browse the vice-city.fun Mod Hub, install with one click, import folders or ZIPs, reorder overrides, manage dependencies and create profiles.
- **Automatic mod updates:** Shades checks installed Mod Hub mods at startup and once an hour. It also watches linked GitHub releases and offers **Update** or **Update all** when a newer version is available.
- **Creator and account tools:** sign in with GitHub, upload mods for review, manage your published mods, and receive comments and upvotes inside Shades.
- **Safer launch checks:** the launcher checks the game folder, runtime, loader and menu before play and explains missing or conflicting setup in plain language.
- **SixM multiplayer:** find servers, filter and search the list, join with one click and bring a chosen save.
- **Save management:** view every save, preserve clean copies, restore backups and choose which save the game starts with.
- **Shades Menu included:** this release ships with Shades Menu 2.6.6, ScriptHookVI and the supporting setup.
- **Updates stay in-app:** the launcher checks for a newer Shades Launcher or Shades Menu and can install updates without making you download and copy a ZIP manually.

The standalone Shades Menu 2.6.5 remains available for people who already manage their own runtime and mod setup. It contains the full 2.6.5 menu, Scene Studio and Lua/addon features, but it does not include the launcher, Mod Hub, runtime management or save tools.

### Press Play
- **One button.** Pick your profile and press Play. Shades starts the game the way your runtime needs it.
- **Checks first, in plain words.** Before the game starts, Shades checks the game folder, the runtime, the mod loader and the menu. If something is missing, it tells you what and how to fix it, often with a button that does it.
- **Series X or Series S quality**, switched in one click: full quality, or lighter on your PC.
- **Your game folder is only read.** Mods are handed to the game while it runs, and the files on disk stay original.
- **After every session** you get a short summary: what was loaded, and any errors. The **Logs** page shows the launcher's, the loader's, the runtime's and the menu's logs side by side, refreshing live.

### Runtimes
A **runtime** is the compatible game/mod environment that runs GTA VI on your PC. Shades comes with two and keeps them up to date.
- **larp** and **VODKA** are included. Switch between them in one click.
- **Build library:** a list of runtime builds from around the community, **ranked by BuildWatch** and kept current. Add any of them to your runtimes with one click.
- **Every release of every runtime**, compared with what you have installed. Install, update or go back to an older one in one click.
- **Safe updates:** each download is checked against its published **SHA-256**. Updates replace only program files, so your saves, caches and settings stay. **Roll back** an update if it misbehaves.
- **Add any runtime from GitHub** by pasting its link, or use a runtime folder you already have.

### Mod Hub
- **The vice-city.fun Mod Hub, inside Shades.** Browse, search and read about community mods, then install them in seconds.
- **"Install with Shades" buttons** on vice-city.fun open straight in the launcher.
- **Dependencies handled:** if a mod needs another mod or a library, Shades finds it and installs it with the mod.
- **Your account (optional):** sign in with your vice-city.fun account to **comment**, **upvote** and **upload your own mods**. Every upload is reviewed before it shows in the Hub. Everything else works without an account.
- **New versions offered:** Shades checks installed mods automatically and also watches linked GitHub releases, so updates can appear before they reach the Hub.

### Mods and profiles
- **Import any mod** from a folder or a zip. Shades shows you what it found before anything is copied, and the original stays where it is.
- **Switch mods on and off** with one click. **Drag** them into the order you want: when two mods change the same file, the one higher up wins.
- **Conflicts** are listed before you press Play, so you know which mod is overriding which.
- **Profiles:** make as many mod lists as you like ("Story", "Cars", "Chaos", ...) and switch between them. **Vanilla** plays with nothing loaded.
- **Safety first:** a mod that runs its own programs inside the game is not enabled without your permission.

### Libraries
Some mods need a library to run. Shades sorts that out for you.
- **VISE** (Lua scripts and plugins) is installed, updated and switched on by Shades when a mod needs it.
- **ViceHook** and other libraries come with the mods that bring them, and other mods can share them.
- The **Libraries** page shows what each of your mods needs and what is still missing.

### Multiplayer (SixM)
- **Live server list** with players, tags, search and filters. **Join with one click.**
- **Join buttons on the SixM website** open in Shades.
- **SixM is installed and updated for you.**
- **Your real saves stay safe.** Choose which save to bring into multiplayer (a spare one if you like). Shades can switch off autosave while you're on a server.

### Saves
- **Every save in one list**, with its **mission name and completion %**. Sort by progress or date, search, and filter.
- **Find & Preserve:** one click copies your current saves into a safe vault, one clearly named folder per run (for example "31% - Afternoon Delight"). It only copies what changed and reminds you every few days.
- **Restore** any preserved copy, or one of Shades Menu's automatic backups, into its slot. The current file is backed up first.
- **Start the game with** any save you choose.

### Also inside
- **Shades Menu 2.6.6** with ScriptHookVI, set up and started with the game. Its **Mods** tab shows everything that's running and how to open each mod.
- **ShadesCore:** runs **ViceHook** and **ScriptHookVI** plugins beside each other and contains plugin faults where possible, so one crashing plugin is less likely to take down the whole setup.
- **ShadesLoader:** handles the mods you selected for the active profile and hands them to the game while it runs.
- **Self-updating:** Shades checks for new versions of itself, Shades Menu and ShadesCore when it starts, and updates them all in one click. Your settings, mods, profiles and saves stay.

### Install the launcher
1. Download **[`Shades.zip`](https://github.com/nass01900/ProjectShades/releases/latest/download/Shades.zip)** (the newest launcher, everything included).
2. Extract it into **a folder of its own**, for example `C:\Games\Shades`. Not into the game folder.
3. Start **`Shades.exe`**, and point it at your game folder once.
4. Press **Play**.

Everything Shades writes goes into the `ShadesData` folder beside it, so you can move or delete the whole thing at any time. Needs Windows 10 or 11 (64-bit), your own copy of the game, and WebView2, which is already part of Windows 11 and up-to-date Windows 10.

> Already using Shades Menu on its own? Shades brings its own copy. Remove the old ScriptHookVI and Shades Menu files so only one copy runs, and copy your `ShadesScenes` folder over if you want your saved scenes.

<img src="assets/divider.svg" width="100%" alt="">

## Shades Menu

**A free mod menu for GTA VI.** Spawn anything, change your character, tune cars, control the world, and build and film your own scenes in the **Scene Studio**, all from one menu inside the game.

<p align="center">
<img src="assets/stats.svg" width="100%" alt="327 vehicles to spawn, 2,900+ people and animals, 26,000+ objects to place, 10,000 clothing items">
</p>

<p align="center">
<img src="assets/card-character.svg" width="49.5%" alt="Your character: play as any character or animal, reshape your body and face, 10,000 clothing items and 1,500 tattoos, save outfits or copy a look, god mode, super speed, no-clip, first person, edit money, stats and relationships"> <img src="assets/card-vehicle.svg" width="49.5%" alt="Vehicles: spawn any of the 327 vehicles, mod shop with every part the game has for your car, paint, wheels and random builds, handling presets, police siren and nitrous on any car, drive in the air">
<img src="assets/card-weapons.svg" width="49.5%" alt="Weapons: any weapon, a whole category or all of them, attachments, ammo, food, meds and tools, laser beam, explosive minigun, railgun sniper, black hole gun, airstrike, car slingshot, one-hit kill"> <img src="assets/card-world.svg" width="49.5%" alt="The world: teleport to 1,400 places and 1,357 interiors, 168 weathers, time of day, 143 radio stations, flood the map or place water, zombies, chaos mode, tornado, zero gravity, bodyguards, crowds, animals, missions">
<img src="assets/card-studio.svg" width="49.5%" alt="Scene Creator Studio: a full scene editor inside the game, place and move anything with the mouse, direct actors, Sequencer keyframe timeline for cutscenes, free camera, scene files, mouse and keyboard or controller"> <img src="assets/card-scripts.svg" width="49.5%" alt="Scripts and addons: run your own Lua scripts, load addons made by other people, Heavy Weight addon included, macros, only run scripts from people you trust">
</p>

### What's new in 2.6.6
- **Smooth Renderer (DX12)** draws the whole menu: smoother, with rounded corners. On by default; switch it off at the top of the Settings tab for the classic overlay.

### What's new in 2.6.5
- **Menu sounds:** soft clicks and chimes as you use the menu. Four sets to choose from, or use your own sounds.
- **Mods tab:** every mod you're running in one list, with how to open each one, and a warning when two menus share a key.
- **VISE Trainer addon:** VISE's trainer opens from World > Addons and no longer pops up on its own.
- **Scene Studio:** a rebuilt Content Browser with search and Favorites, sound zones, props from anywhere on the map, NPCs that stay on their mark, and an optional faster renderer.
- **First DLC pack:** props, characters and fire effects from the Circles of Hell mission, plus warps to its locations.

**And from 2.6.0:** real body shaping for Jason and Lucia, Bone Scaler, a second wardrobe with 6,311 items, "wear their look", a proper vehicle mod shop, Lua scripts and addons, a rebuilt Sequencer with controller support, placeable swimmable water, terrain sculpting, a building catalog, a rebuilt weapon giver, and automatic save backups.

Many of these are marked **Experimental** in the menu. The full list, with known problems, is in the [changelog](CHANGELOG.md).

### Install the menu on its own
1. Download **[`ShadesMenu.zip`](https://github.com/nass01900/ProjectShades/releases/latest/download/ShadesMenu.zip)** (the newest menu, with ScriptHookVI).
2. **Extract everything** into your game folder. Keep the `scripts` folder as it is.
3. **Start the game.** If the menu does not appear, run `ScriptHookVI_Injector.exe` from the same folder.
4. **Press `F4` or `Insert`** to open the menu. On a controller, hold `RB` and press `D-Pad Left`.

**Updating?** Extract the new zip over the old files and let it replace them. Your settings and saved scenes are kept.

### Controls

| What you want to do | Keyboard and mouse | Controller |
|---|---|---|
| Open or close the menu | `F4` or `Insert` | `RB` + `D-Pad Left` |
| Move around | Arrow keys, mouse or scroll wheel | `D-Pad` |
| Switch tabs | `Q` / `E`, or click a tab | `LB` / `RB` |
| Select or switch on | `Enter` or click | `A` / `Cross` |
| Go back | `Backspace` or `Esc` | `B` / `Circle` |
| Search every option | `/` or `Ctrl+F` | |
| Favourite an option | `F2` | |
| Give an option its own hotkey | `F3` | |

**New to mod menus?** The menu starts in **Simple mode**, which hides the expert sliders and explains each option in plain English. You can switch to Advanced in Settings.

> Lua scripts go in `scripts\ShadesScripts\lua\` and run from **World > Lua Scripts**. Only run scripts and addons from people you trust: they can do anything the menu can.

<img src="assets/divider.svg" width="100%" alt="">

## What's changing

**Shades Launcher is now the main way to get Project Shades.**

- **The launcher gets every update as soon as it's ready.** Fixes and new features for the launcher, Shades Menu and the runtimes arrive there first, and install in one click. No downloading zips, no copying files.
- **The standalone Shades Menu zip continues, but less often:** as bigger drops that bundle several updates, for people who only want the menu.
- **Nothing is taken away.** The menu is the same either way, and your settings and scenes come with you.

**In short:** want the newest things first? Use the launcher. Happy with just the menu? Keep using the zip, and update when a new drop comes out.

## If something goes wrong

- **An option crashed the game.** Shades Menu remembers which option it was and switches it off the next time you play, so the rest keeps working.
- **Everything is acting strange.** In the game, go to **Settings > Panic Reset All Mods**. In the launcher, switch to the **Vanilla** profile to play with nothing loaded.
- **Your save is broken.** Open the launcher's **Saves** page and restore a preserved copy or a backup. Without the launcher, look in the `save_backups` folder next to your game's saves.
- **The game won't start from the launcher.** Read what the Home page says, then open **Logs**. The play log usually names the problem.
- **You want to report a bug.** Press `F10` in the game when it happens, then fill in the form at [vice-city.fun/report](https://vice-city.fun/report) and say what you were doing just before. If you can share your logs, [open a GitHub issue](https://github.com/nass01900/ProjectShades/issues) and attach them there.

<img src="assets/divider.svg" width="100%" alt="">

## Licences

Everything in Project Shades is **free**.

- **Shades Menu** is free to use, copy and change, but **not to sell**: keep the copyright notice and the licence with it, and don't put it behind a paywall or in anything paid. Exact terms: [LICENSE](LICENSE) (PolyForm Noncommercial 1.0.0). Parts made by others keep their own licences: see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- **Shades Launcher** is free to use.
- **larp**, **VODKA** and **ShadesLoader**, included with the launcher, are GPL-3.0. Their source is on their GitHub pages, linked from the launcher's Runtimes page. **ScriptHookVI** is MIT. All licence texts are in the launcher's `licenses` folder.

<details>
<summary><b>For developers: building Shades Menu from source</b></summary>

You need **Visual Studio 2022 Build Tools** (x64 C++) and the **ScriptHookVI SDK**.

```powershell
# Build ShadesMenu.asi (looks for the SDK in ..\ScriptHookVI_v1.0_Public_Release\sdk)
.\build.ps1

# Or point it at your own SDK and output folders
.\build.ps1 -SdkDir "C:\path\to\ScriptHookVI\sdk" -OutDir "C:\path\to\scripts"

# Debug build
.\build.ps1 -DebugBuild

# Make the release zip
.\package_release.ps1 -Version v2.6.5
```

- A full build takes several minutes.
- `addons\build_addons.ps1` builds the addons (Heavy Weight, VISE Trainer) into their own DLLs. `build.ps1` runs it for you. `addons\vise-trainer\test\run_test.ps1` tests the VISE Trainer off-game.
- `tools\build_shades_data.py` builds the data packs from the `vi-data` datasets.
- Lua 5.4 is included in `third_party\lua` and is compiled as part of the build.

**Writing Lua scripts.** Each script runs on its own and has these functions: `wait(ms)`, `toast(text)`, `log(text)`, `player_ped()`, `player_pos()`, `now()`, `joaat(name)` and `native(hash, ...)`, plus `native_float`, `native_bool`, `native_entity` and `native_vec3` for natives that return those types. A script that loops without calling `wait()` is stopped so it cannot freeze the game. See `samples\lua\hello.lua`.

</details>

## Credits

- **larp** by LarpCity and **VODKA** by skuza: the runtimes that come with the launcher.
- **ScriptHookVI** by Travers, which Shades Menu runs on.
- **SixM** for multiplayer, **VISE** by letilav0 and **ViceHook**, which the launcher installs and runs mods for.
- **BuildWatch** for the ranked runtime build library, and **vice-city.fun** for the Mod Hub.
- **Kerosene** by ACDevkit and contributors: several body, wardrobe, police vehicle and teleport features are ported from it, and addons use its addon format.
- **Heavy Weight** by sweetbellly, included as an addon.
- **Lua** by Lua.org, PUC-Rio.
- **Pocket-iOS for GTA VI**, **rage.tools**, **GTA VI NativeDB** and **gtadb.org** for research, ideas and data. The VISE Trainer addon opens VISE's own trainer; it ships none of VISE's code.

Full details and licence texts are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and the launcher's `licenses\CREDITS.md`.

*Project Shades is a fan project. It is not affiliated with Rockstar Games or Take-Two, and it contains no game files.*
