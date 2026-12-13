# Heavy Weight

An addon for [Kerosene](https://kerosene.gg): GTA VI, Xbox Series build 1.0.2.1, story mode, offline only.

<p>
  <img src="screenshots/lucia-on-the-couch.jpg" height="300" alt="Lucia on the couch">
  <img src="screenshots/jason.jpg" height="300" alt="Jason in an open shirt">
  <img src="screenshots/lucia-at-the-store.jpg" height="300" alt="Lucia eating a snack at the store">
</p>

The game has four body fat levels. This adds ten more on top for Lucia and Jason: Chubby 1-4, High 1-5 and Max.
Eat too much and sleep, and they go on gaining; train and eat less, and they lose it again, one stage a night.

## What it does

- Body, face and clothes follow the stage, for the one you play, the companion, the wardrobe and the pause menu.
- Belly physics, arms that keep clear of wide hips, and fit settings for each garment.
- Muscle shows on top of the fat, as the game has it for your level.
- The Fitness app and the pause menu show the stage's name; the pause menu shows a weight to match.
- Stages are kept per save slot.

## You need

- Kerosene 0.10.0 or newer with its ViceHook: https://kerosene.gg
- Game build 1.0.2.1. Made and tested under Vodka. Other layers (larp and its forks, VIctory, darner..) are untested;
  where the layer differs, faces keep the game's own shape.

## Install

1. Close the game. Back up your saves.
2. Download the zip from Releases and copy its "mods" folder over the one that has Kerosene.asi in it.
3. Start the game, open Kerosene's menu: Addons > Heavy Weight.
   Belly Physics, Arms Avoid Hips, Clothes Fit and the stage names can be switched off there.

Don't use Kerosene's own Wardrobe > Body Shape for Jason and Lucia at the same time: both want to shape the same body.

## Remove

Delete HeavyWeight.asi and the folder `mods\Kerosene\addons\heavy-weight`. The game's own level is never set above
what it was, so your saves go on working without the addon.

## Make it yours

The files in `mods\Kerosene\addons\heavy-weight` can be edited while the game runs; then Tools > Reload Settings Files.
- lucia_fat_medium.ini (her Chubby 4), lucia_fat_max.ini, jason_fat_max.ini: the bodies at those stages; the stages between are blended.
  body.* percent, face.* percent, fit.arms_out degrees, fit.hips_gap cm, fit.shoulder_w cm, physics.belly* percent, stats.weight pounds.
- garments.ini: clothes, made on the addon's Clothes page.

## How it works

Nothing in the game's files is changed. The addon works in memory, with a handful of hooks, and takes them out again when it unloads.

### More stages than the game has

The game knows four fat levels: Low, Medium, High and Max. Once a night its fitness script works out whether a character gains or loses one.
The addon listens in on that:

- Below High nothing changes: the game moves its own levels.
- At **High**, a night that would go to Max is put back to High, and one of our stages is added instead. So the game stays at High while the stages go on
  above it: Chubby 1-4, High 1-5, Max.
- A night of losing takes our stages off first, one at a time. When none are left, the game's own loss happens.

The body itself is a set of named controls (belly fat, hip width, calf muscle..), each a number. Whenever the game writes its own body, the addon puts the
stage's numbers in their place. Those come from the files in `settings`: the game's Max is the start, each file is a point further on, and the stages between are
blended. Fat and shape are replaced, muscle is added to what the game has for your muscle level. The wardrobe's and the pause menu's copies of a
character are found and shaped the same way.

### The face

The body controls don't reach the face, so it has shapes of its own. A face in the game is a list of small offsets on a shared head mesh. Three soft shapes were
modelled on Lucia's and Jason's heads, for each level of detail: fuller **cheeks**, **jowls** along the jaw, and a **double chin** that also hangs a little. They keep
away from the mouth, so speech still looks right. A stage adds so much percent of each to the offsets in memory. `faces.bin` holds only those three shapes;
the original faces are read from your own game and put back when the addon is switched off.

### Belly physics

The game has springs for breasts and butt, none for the belly. The addon adds two per character, for the upper and the lower belly: a weight on a damped spring that
follows the place the animation gives the belly, so it lags behind, overshoots and settles. The belly's skin bones take a share of that swing each, and the front of the
clothes takes the same, fading out towards the chest, sides and thighs. It grows with the stage, and the swing is limited softly to 6 cm.

### Arms and hips

In every frame, and for each arm by itself, the addon works out the angle at which that arm would just clear its own hip, seen from the shoulder. If the arm hangs
closer than that, it is turned out to there; a hip that swings away lets it come back. The angle is evened out over about a tenth of a second, so it looks like a soft push.
The more the elbow is bent, or the arm reaches forward or back, the less it does: a hand on the hip stays there. `fit.arms_out` sets a least angle besides.

## Problems

Send mods\ViceHook.log and say which layer (emulator) and Kerosene version you use.

## Build

Windows, Visual Studio 2022 with "Desktop development with C++". Clone Kerosene beside this folder, then run `build.bat`:

```
git clone https://github.com/ACDevkit/Kerosene ..\Kerosene
build.bat
```

`settings\` goes into `mods\Kerosene\addons\heavy-weight\`, `build\HeavyWeight.asi` into `mods\`.

## Credits

Built on the work of **KLVS and Z-ROX** (the body controls) and of **Modmee** (the Modmee Character Editor), by way of Kerosene's Body Shape, and on that of
the Kerosene contributors, NaVAWU, letilav0 and 0x000NULL. The full list is in [CREDITS.txt](CREDITS.txt).

## License

GPL-3.0-or-later, see [LICENSE](LICENSE), as the work the body shaping goes back to. Reused code keeps its own licences: [LICENCES.txt](LICENCES.txt).

A fan project, not affiliated with Rockstar Games or Take-Two. No game files are included.
