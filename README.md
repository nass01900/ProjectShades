# Shades Menu

**A free mod menu for GTA VI.** Spawn anything, change your character, tune cars, control the weather, and build and film your own scenes, all from one menu inside the game.

**[Download the latest version](../../releases/latest)** · [What's new](CHANGELOG.md) · Current version: **2.6.0**

> [!WARNING]
> **This is an early build.** The menu has a huge number of options and not all of them have been tested. Some may do nothing, and some may crash your game. **Back up your saves before you try anything marked "Experimental".** Use it in story mode only.

---

## Install

1. **Download** `ShadesMenu-v2.6.0.zip` from the [Releases page](../../releases/latest).
2. **Extract everything** from the zip into your game folder. Keep the `scripts` folder as it is.
3. **Start the game.** If the menu does not appear, run `ScriptHookVI_Injector.exe` from the same folder.
4. **Press `F4` or `Insert`** to open the menu. On a controller, hold `RB` and press `D-Pad Left`.

Everything you need is in the zip. There is nothing else to download.

**Updating from an older version?** Extract the new zip over the old files and let it replace them. Your settings and saved scenes are kept.

## Controls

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

---

## What you can do

### Your character
- Play as any character or animal in the game, and switch back whenever you like.
- Change your body: fat, muscle, height, face shape and the size of individual body parts.
- Wear nearly 10,000 clothing items and about 1,500 tattoos, save outfits, or copy another character's whole look.
- God mode, super speed, no-clip flying, first-person view, clear your wanted level.
- Edit your money, stats and relationships.

### Vehicles
- Spawn any of the 327 vehicles.
- **Mod shop:** fit any part the game has for your car, change paint, or roll a random build.
- **Handling:** change grip, top speed and gravity, or pick a preset such as Street Drift, 400 MPH Hypercar, Moon Buggy or Heavy Tank.
- Put a police siren on any car, add nitrous, drive in the air.

### Weapons
- Get any weapon, a whole category, or all of them, with attachments and ammo.
- Retune how guns behave: laser beam, explosive minigun, railgun sniper, knockback cannon.
- Special guns: black hole gun, airstrike, car slingshot, one-hit kill.

### The world
- Teleport to over 1,400 named places and 1,357 building interiors, or save your own spots.
- 168 kinds of weather, time of day, 143 radio stations, and thousands of colour and lighting looks.
- Flood the map, make big waves, or place your own swimmable water.
- Zombie outbreak, chaos mode, tornado, zero gravity.
- Spawn any of 2,700 people and 260 animals, hire bodyguards, and place any of 26,000 objects.
- Start missions and side activities from a list.

### Scene Creator Studio
A full editor inside the game for building scenes and filming them.

- Place vehicles, people, animals, props, lights, fog and effects, then move, rotate and resize them with the mouse.
- Give your actors weapons, animations, outfits, expressions and things to do.
- Fly a free camera and save camera positions.
- **Sequencer:** a video-editor style timeline. Set keyframes for the camera and for anything in your scene, then play it back as a cutscene.
- Save your scene to a file and load it again later.
- Works with mouse and keyboard or with a controller.

### Scripts and addons
- **Lua scripts:** drop `.lua` files into `scripts\ShadesScripts\lua\` and run them from **World > Lua Scripts**. A sample script is included.
- **Addons:** other people's addons can plug into the menu. One is included: **Heavy Weight**, which adds extra body-weight stages for Jason and Lucia.
- **Macros:** simple text files that run several menu actions in a row.

> Only run scripts and addons from people you trust. They can do anything the menu can.

---

## If something goes wrong

- **An option crashed the game.** The menu remembers which option it was and switches it off the next time you play, so the rest keeps working.
- **Everything is acting strange.** Go to **Settings > Panic Reset All Mods**. It switches every active mod off at once.
- **Your save is broken.** The menu copies your saves automatically while you play. Look in the `save_backups` folder next to your game's saves.
- **You want to report a bug.** Press `F10` in the game when it happens, then [open an issue](../../issues) and attach `ShadesScene.log` from your game folder. Say what you were doing just before.

## What's new in 2.6

- Real body shaping for Jason and Lucia, a second wardrobe, and "wear their look".
- A proper mod shop for vehicles.
- Lua scripts and addons.
- A rebuilt Sequencer, and controller support in the Scene Creator Studio.
- Placeable water, terrain sculpting and a building catalog.
- A rebuilt weapon giver that also gives food, meds and tools.
- Automatic save backups.

Many of these are marked **Experimental** in the menu. The full list, including known problems, is in the [changelog](CHANGELOG.md).

---

## Can I use the code?

Yes, with two rules. Shades Menu is **free to use, copy and change, but not to sell.**

- **You can** read the code, make your own version, and share it for free.
- **You must** keep the copyright notice and the licence file with it, so people can see where it came from.
- **You cannot** sell it, put it behind a paywall, or include it in anything paid.

The exact terms are in [LICENSE](LICENSE) (PolyForm Noncommercial 1.0.0). A few parts were made by other people and keep their own licences: see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

<details>
<summary><b>For developers: building from source</b></summary>

You need **Visual Studio 2022 Build Tools** (x64 C++) and the **ScriptHookVI SDK**.

```powershell
# Build ShadesMenu.asi (looks for the SDK in ..\ScriptHookVI_v1.0_Public_Release\sdk)
.\build.ps1

# Or point it at your own SDK and output folders
.\build.ps1 -SdkDir "C:\path\to\ScriptHookVI\sdk" -OutDir "C:\path\to\scripts"

# Debug build
.\build.ps1 -DebugBuild

# Make the release zip
.\package_release.ps1 -Version v2.6.0
```

- A full build takes several minutes.
- `addons\build_addons.ps1` builds the Heavy Weight addon into its own DLL. `build.ps1` runs it for you.
- `tools\build_shades_data.py` builds the data packs from the `vi-data` datasets.
- Lua 5.4 is included in `third_party\lua` and is compiled as part of the build.

**Writing Lua scripts.** Each script runs on its own and has these functions: `wait(ms)`, `toast(text)`, `log(text)`, `player_ped()`, `player_pos()`, `now()`, `joaat(name)` and `native(hash, ...)`, plus `native_float`, `native_bool`, `native_entity` and `native_vec3` for natives that return those types. A script that loops without calling `wait()` is stopped so it cannot freeze the game. See `samples\lua\hello.lua`.

</details>

## Credits

- **ScriptHookVI** by Travers, which the menu runs on.
- **Kerosene** by ACDevkit and contributors: several body, wardrobe, police vehicle and teleport features are ported from it, and addons use its addon format.
- **Heavy Weight** by sweetbellly, included as an addon.
- **Lua** by Lua.org, PUC-Rio.
- **SixM**, **VISE**, **ViceHook**, **Pocket-iOS for GTA VI**, **rage.tools**, **GTA VI NativeDB** and **gtadb.org** for research, ideas and data.

Full details and licence texts are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

*Shades Menu is a fan project. It is not affiliated with Rockstar Games or Take-Two, and it contains no game files.*
