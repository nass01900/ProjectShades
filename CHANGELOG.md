# Changelog

## v2.7.2 — 2026-12-15

The current full Project Shades release, built around the new Shades Launcher.

### Mod Hub updates
- Installed Hub mods are checked at startup and once an hour.
- Linked GitHub releases are also discovered, even if they have not reached the Hub yet.
- The launcher shows **Update** or **Update all** and preserves each mod's profile position and approved plugin permissions.
- Downloads are verified with their published SHA-256 when available.

### Account and creator tools
- Sign in with GitHub, then comment and upvote from inside Shades.
- Mod creators can prepare an upload, submit it for review and manage published versions and pictures.
- GitHub-linked projects can publish future releases automatically.

## v2.7.1 — 2026-12-14

The first public creator and account update for Shades.

- Added a Creator page for making, uploading and managing mods.
- Added GitHub sign-in. Existing vice-city.fun accounts are matched by verified email.
- Added Mod Hub photos, in-launcher comments and upvotes, and a review workflow for uploaded mods.
- Added GitHub-linked mod releases and an immediate **Check GitHub now** action.

## v2.7.0 — 2026-12-14

The first launcher-led release of Project Shades.

- Added one-button game launching with preflight checks for the game folder, runtime, loader and menu.
- Bundled larp and VODKA runtime options, runtime release browsing and SHA-256-checked updates.
- Added Mod Hub browsing and installation, mod imports, profiles, dependency handling and conflict checks.
- Added SixM server browsing and joining, save preservation and restore tools.
- Bundled Shades Menu 2.6.5, ScriptHookVI, ShadesCore and ShadesLoader.
- Added launcher, menu and runtime update handling.

## v2.6.5 — 2026-12-14

A Scene Studio update: a rebuilt Content Browser, a faster renderer for the Studio, sound zones and a first DLC pack.

**Read this first:** as with 2.6.0, much of this is new and not all of it has been playtested. Entries marked **(BETA)** or **(Experimental)** may do nothing or misbehave on your setup. Everything is built for game build 1.0.2.1.

### Scene Studio
- **Content Browser, rebuilt:** a toolbar with path, search and a Tiles / List switch, a folder tree with groups (Actors, Props, Effects, DLC) and item counts, and a **Favorites** folder.
- **Own renderer (BETA):** Controls & HUD > Scene Studio Renderer draws the Studio with ShadesMenu's own D3D12 renderer on the game's swap chain. It removes the 32,768-vertex limit of the classic overlay, so large panels no longer lose parts. Off by default and not saved between sessions.
- **Panels no longer vanish** in the classic overlay when the Content Browser is full: the Details panel keeps a reserved share of the draw budget.
- **Sound zones (BETA):** place a zone that plays a game sound, from the zone's position or everywhere. The Details panel has a bank and sound browser over 6,142 sound banks (8,373 sounds). The game has no names for them, so they are listed by id.
- **Home Fetch (Experimental):** many props only exist while their part of the map is loaded. The Studio now remembers where it has seen each prop and can briefly load that area to spawn a prop that would otherwise be refused. Buildings > Survey Map fills this in for the whole map.
- **Prop spawning** checks the game's live model table first, which removes most spawn timeouts. A refused prop now says why.
- **Static NPCs stay put:** actors set to static ignore events and are put back on their mark (option, on by default).
- **Sequencer:** fixed an endless loop on very large rotation values.

### DLC packs
- **DLC folder** in the Content Browser, with the first pack: **Satanic Mission Stuff** (props, characters, fire effects and sounds from the Circles of Hell mission).
- **Hell warps (Teleport, Experimental):** Hell Set, Ritual Site and Circles of Hell House. A warp waits for the ground to load and puts you back if the place is not there.

### Developer & Diagnostics
- **Mission Capture:** records the sound, effect, look and map calls the game's own scripts make to `ShadesScene.log` (tag `CAPTURE`). Session only.
- **Session Telemetry** logs each new model it sees once.
- `tools\fetch_thumbnails.ps1` downloads rage.tools asset pictures for the Studio (optional, about 135 MB, run outside the game).

## v2.6.0 — 2026-12-13

Four days of work and the largest update yet: about 56,000 new lines. It adds real body shaping, a proper mod shop, Lua scripting, addons, controller support for the Scene Studio and a set of world-editing tools.

**Read this first:** a lot of this release reaches into game memory in new ways and has not all been playtested. Features marked **(Experimental)** below may do nothing or may crash on your setup. Feature Guard switches off an option that crashes, and saves are now backed up automatically. Everything is built for game build 1.0.2.1; features that depend on exact game code check it first and stay off on any other build.

### Licence
- ShadesMenu is now under the **PolyForm Noncommercial License 1.0.0**: free to use, fork and modify for noncommercial purposes, with the copyright notice kept. It may not be sold. See `LICENSE` and `THIRD_PARTY_NOTICES.md`.

### Body & character
- **Body Shape Pro (Experimental):** Jason's and Lucia's real body controls (fat and muscle per body part and more), face shape, clothes fit and bounce.
- **Body Shaper Engine (Experimental):** face and body shaping across every expression track, with **Learn My Body**, which measures what each value moves on your character. The older Body Sculptor is still there, unchanged.
- **Bone Scaler (Experimental):** scale single bones (head, neck, spine, arms, hands, legs, feet).
- **Wardrobe 2 (Experimental):** a second wardrobe with 6,311 clothing, hair and cosmetic items in 43 categories.
- **Wear Their Look (Experimental):** stay Jason or Lucia and wear another character's whole look.
- **Player+ (Experimental):** Heat Clear, First Person view, Fight As and Animal Controls.

### Vehicles
- **Vehicle Customizer v2:** a mod shop built on the game's own part lists, so every part shown fits the car you are in. Includes Random Build.
- **Part crash guard:** cars carrying parts from other vehicles could crash the game when you got out. A guard now catches that case.
- **Tyres no longer vanish** when swapping wheels.
- **Police & Service Vehicles (Experimental):** police siren on any car or motorbike, service presets, trackers and nitrous.

### World
- **Real Water (Experimental):** place swimmable water that boats float on, plus a local World Flood. Fixed water you could not swim in, and placed water that vanished or crashed World Flood.
- **Terrain Sculpt (Experimental):** raise, lower, flatten and smooth the ground's collision. The visible terrain does not change, only what you stand and drive on.
- **Buildings catalog:** a Buildings folder in the Scene Studio Content Drawer, read from the buildings the game has placed.
- **World AI:** vehicle AI and anchors for every vehicle type, **Mesh Swap** for any character (replaces Copy Look, which did nothing), and the "unhinged" morphs.
- **Teleport Landing & Locations (Experimental):** teleports wait for the ground to load instead of dropping you under the map, with a locations list you can add to (`scripts\ShadesData\locations.txt`).
- **In-Game Phone** options, including Phone Landscape (Experimental).

### Weapons & items
- **Give Weapons, rebuilt:** any gun, a whole category or every weapon, ammo, drop as a pickup, remove weapons, and store items (food, meds, tools).

### Scripting & addons
- **Lua Scripts (World > Lua Scripts):** drop `.lua` files in `scripts\ShadesScripts\lua\`. Each script runs in its own Lua 5.4 state and is stopped if it hangs. Scripts can call any game native, so only run scripts you trust, as you would an `.asi`. Sample: `hello.lua`.
- **Addons (World > Addons):** ShadesMenu can now host addons written for Kerosene's addon API. The first one, **Heavy Weight** (GPL-3.0, by sweetbellly, ported to ScriptHookVI), ships in `scripts\ShadesAddons`.
- **Hash Check Override (Settings > Developer & Diagnostics):** a debug tool that makes one hash-check native answer TRUE for the hashes listed in `scripts\config\hash_overrides.txt`.

### Scene Studio & Sequencer
- **Sequencer v2:** a rebuilt timeline panel on a new shared UI core.
- **Controller support:** the Studio and Sequencer can be driven with a controller pointer (right stick on any controller, or the touchpad on DualSense / DualShock 4, which are now read natively).
- **Vanishing panels fixed:** ScriptHookVI's overlay silently drops anything past 32,768 vertices per frame, which made panels and popups disappear on busy screens. The menu now budgets its drawing to stay under that limit.
- Keyboard input is read once per frame for every panel, so keys are no longer swallowed and typing while alt-tabbed is ignored.

### Safety
- **Automatic save backups:** changed saves are copied to a `save_backups` folder, kept apart as clean or modded, so one bad autosave no longer costs you the save.
- More crash shielding around the new features, and more detail in `ShadesScene.log`.

### Fixed in the pre-release code review
- **Unloading the menu:** every feature now shuts down in its own guard, so one failure cannot leave hooks or code patches pointing into the unloaded menu. A hook that cannot be taken out keeps the menu loaded instead of crashing the game.
- **Menu lists rebuilt while being drawn** (Teleport places, Police & Service, Wardrobe 2, Wear Their Look, Body Shape Pro extras) could crash. They are now swapped in safely.
- **Body Shape Pro:** presets, Random, the Resets, saved shapes and the Fat / Muscle masters were overwritten by the menu on the next frame. They now stick.
- **Player+:** the heat icon toggles restarted a full memory scan every frame, Game First Person repeated its "not available" message every frame, and switching Animal Controls off left the animal's reactions blocked.
- **Addons:** an error thrown inside an addon is contained, addon rows reach the menu complete, and one addon's fault no longer stops the others.
- **Lua:** a text pattern that backtracks without end now stops with a script error instead of freezing the game.
- Also: an entity left frozen when a teleport was cut short, the Vehicle Customizer working on a car you had left, nitrous left fitted at unload, Rig Self-Test writing an invalid value, and Restore Look putting one character's clothes on the other.

### Known issues
- Raised weapon carry limits are not put back for a character you switched away from.
- A centaur's rider can be left without ragdoll and collision if the animal half disappears.
- Wear Their Look can cause a small stutter about twice a second while a look is worn.
- In the Sequencer's curve view, dragging keys sideways also moves selected keys on tracks that are not shown.
- Save backups cannot be switched off yet.
- When an addon changes its menu rows, the menu returns to the top level.

## v2.5.0 — 2026-12-09

The biggest update so far: a cinematic sequencer, a much safer menu core, a friendlier Scene Studio and a batch of new features sourced from the rage.tools GTA VI natives database.

### Crash fixes & stability
- **Resized vehicle crash fixed.** Entering a vehicle that was resized in the Scene Studio crashed the game. Resized scene vehicles now keep their doors locked. If someone ends up inside anyway, the vehicle returns to normal size until it is empty. NPCs are never seated into resized vehicles.
- **Current Vehicle Scale** now resets your car to 1.0x when you get out or switch cars. Warp-into-vehicle and seat-change actions refuse resized cars with a clear message.
- **Scene Studio panels no longer vanish.** The Sequencer panel raised an error that closed the whole workspace (the "details tabs disappear" bug). It is fixed, and an error in any single panel now only skips that panel for one frame.
- **Feature Guard.** If a menu option crashes, it is switched off and remembered across restarts, and the rest of the menu keeps running. Actions that fail twice are blocked.
- **Freeze blacklist.** Spawns or scripts that froze or crashed the game are recorded and blocked next time.
- **Scene Safe Mode and crash breadcrumbs** in `ShadesScene.log` make playtest crashes much easier to trace.

### Cinematic Sequencer (BETA)
- Keyframe timeline for cameras, scene items, time of day and events.
- **Add any Outliner item** as a track through a picker (vehicles, NPCs, animals, props, FX) or with one-click "+ Add Selected". Tracks whose item was deleted show as "(missing item)" and can be rebound.
- **Delete keyframes your way:** the selected key (Delete key), one channel, one group (Location, Rotation, Scale, FOV, Shake), everything at the playhead, the playback range, a whole track, or clear a track. Large deletes ask first.
- **Undo/redo** inside the sequencer (40 steps; a whole drag is one step).
- New tracks: **Scale**, **Visibility**, **Slow Motion**, **Text Cards** (subtitle, title, lower third with fades), and a **handheld camera shake** channel.
- Ease In / Ease Out / Ease In-Out, copy / paste / duplicate keys, snapping, a ruler in seconds or frames, previous/next key on `,` and `.`, tooltips and an empty-state guide.
- Saved inside scene projects. Older projects still load.

### Scene Studio
- **Dropdowns:** they stay on screen, close when you change tab or selection, no longer flicker when you clear their search, and support PgUp/PgDn/Home/End.
- **Details panel:** it resets when you select a different item, scrolls by the real content height, and is guarded against empty lists.
- **Confirmation prompts** for Clear Scene and Delete (Cancel is the default; works with keyboard and controller).
- **Content Drawer filter box**, tooltips, empty-state hints and higher-contrast text.
- **Water FX kit:** 12 fountain and water props, 23 looped water effects, and **Water & Waves** controls for sea level (-20 to +30 m) and wave strength (0–12). The ocean returns to normal when you close the workspace or clear the scene. These are visual effects, not swimmable water: GTA VI's water is baked into the map and cannot be moved.
- **Sharper asset previews:** preview pack v2 with 64 px pictures (was 40 px), smoother alpha edges and light sharpening, 1,471 previews in total. Old v1 packs still load.
- Looped fog and water effects no longer restart repeatedly while you drag an item.

### Main menu
- **Simple / Advanced mode.** Simple mode hides expert options and rewrites descriptions in plain English.
- **Encounters & Side Content:** a browser for 352 random encounters, stranger missions, robberies, gang hideouts, drug stash tips, activities and side jobs, with a safe launcher (stream timeout, confirmation if a mission is already running, Stop button).
- **Safe mission launcher** for story missions.
- **You Are Here:** shows your neighbourhood, city and county using 161 map regions.
- **Map Pins:** 8 named pins. Drop a pin, pin your waypoint, set a GPS route, teleport, show pins on screen. Pins are saved.
- New options from the rage.tools natives database:
  - **Player:** Health / Stamina / Special Ability buffs, Noise You Make, Stay Clean & Dry, Cops Overlook Me
  - **Weapons:** Keep Gun Raised Near Walls, Shoot Underwater
  - **Vehicles:** Engine Shield, Rigid Wheels, Damage You Take in Vehicles, Siren Chirp
  - **World:** Polite Pedestrians, Crowd Reaction Range, Snow Cover (Experimental, Advanced only)
  - **Radio / audio:** Mute My Character, Slurred Drunk Voice, Distant Police Sirens
  - Improved: "Clean Blood, Dirt & Wetness" now cleans your outfit and hair too; "Stealth Vehicle" also registers the car to you
- **UI polish:** the selection bar glides between row sizes, the footer shows what each key does on the highlighted row, and the bookmark and search empty states are friendlier.
- **Performance:** label lookups use a hash map, active-option counts are worked out once per frame, the HUD refreshes at 10 Hz while the menu is open, and there are fewer per-frame allocations.

### Known limitations
- Several new rage.tools options rely on community-researched natives. Their exact effect may differ in game.
- The Sequencer's Slow Motion track and the Studio's own slow-mo both change game speed, so avoid using both at once.
- Some water props may not stream everywhere; a message tells you when one fails.

---

## v2.0.2
- Expanded the NPC speech bank (235+ lines), added a Voice Take picker and an SEH speech probe, and fixed relationship HUD spam.

## v2.0.1
- Hardened release with the all-in-one installer package.

## v2.0.0
- Baseline public release.
