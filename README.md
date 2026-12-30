# SpeedForce

**A speedster mod for GTA VI on PC, running with Larp More Better or VODKA.** Change into Flash, run at up to 500 km/h, slow down the world, run up
buildings and over water, walk through doors, and fight with lightning.

![Running at 200 km/h with lightning and a trail of light](docs/images/run.jpg)

Version 1.3.1 · Free · Open source ([MIT](LICENSE)) · English, German, French, Spanish, Russian, Chinese (Simplified) · Unofficial fan project

No installer, no internet access, no telemetry: you only copy files.

**Contents:** [What you need](#what-you-need) · [Installation](#installation) · [First steps](#first-steps) · [Controls](#controls) ·
[What it can do](#what-it-can-do) · [Settings](#settings) · [Good to know](#good-to-know) · [Known problems](#known-problems) ·
[Uninstall](#uninstall) · [Build it yourself](docs/BUILDING.md) · [Credits](#licence-and-credits)

| | |
| --- | --- |
| ![Sliding with sparks](docs/images/slide.jpg) Slide | ![Running up a glass tower](docs/images/wall.jpg) Run up buildings |
| ![Throwing lightning at night](docs/images/throw.jpg) Lightning throw | ![The trail at full speed](docs/images/trail.jpg) Level 3 (top speed set to 700) |

## What you need

| | Tested with | Link |
| --- | --- | --- |
| Your own copy of GTA VI for Xbox Series | version 1.0.2.1 | |
| **A launcher** that runs the game on your PC: **Larp More Better** or **VODKA** | Larp More Better 0.9.1, VODKA 0.9.2 | see the note below |
| **ViceHook** (loads mods) | 0.29.2 | https://github.com/0x000NULL/vicehook/releases |
| **VicePeds** (**required for the Flash skin**) | 1.0.4 | https://github.com/FrosttysBots/VicePeds/releases |
| **Python** and its picture library Pillow (only for making the skin, see [Skin/README.md](Skin/README.md)) | 3.10 or newer | https://www.python.org/downloads/ |

You have to download these yourself. They belong to other people and are not part of this download. Without **ViceHook** the mod does
not load, without **VicePeds** there is no Flash skin. Newer versions exist and may work, but only the versions above were tested:
[ViceHook 0.29.2](https://github.com/0x000NULL/vicehook/releases/tag/v0.29.2),
[VicePeds 1.0.4](https://github.com/FrosttysBots/VicePeds/releases/tag/v1.0.4).

**The Flash model is included** (`Skin\the_flash_rigged.glb`). You turn it into a character once, with the VicePeds importer.

**The launchers:**

- **Larp More Better:** https://github.com/larp-more-better/larp-more-better. It uses your own copy of the game.
- **VODKA:** its website (vodka.build) was offline on 28 December 2026, and its GitHub page on 26 December. There is no official
  link to give you, and this page does not link to copies.

Other ways of running the game are not tested.

## Installation

1. **Close the game.**
2. Open your launcher's **mods folder**. Everything below goes in there:
   - **Larp More Better:** the folder `mods` next to `larp.exe`. If it isn't there, make it.
   - **VODKA:** usually this one (paste it into File Explorer's address bar), or `mods` next to `vodka.exe`:
     ```
     %LOCALAPPDATA%\VODKA\mods
     ```
3. Install **ViceHook** the way [its page](https://github.com/0x000NULL/vicehook#install) says, or by hand: copy `ViceHook.dll` from
   the `bin` folder of its zip into the mods folder.
4. Install **VicePeds** the way [its page](https://github.com/FrosttysBots/VicePeds#installation) says: the mod and the importer. Copy
   everything inside the `mods` folder of its zip into your mods folder.
5. Unzip `SpeedForce-1.3.1.zip`. Copy **everything inside its `mods` folder** into your mods folder.
6. Add the Flash skin: make `Flash.character` from the model in the `Skin` folder, as [Skin/README.md](Skin/README.md) says. It takes
   a few minutes, once. The character must be named **Flash**.
7. Start the game and load your story. "SpeedForce: 1.3.1 loaded" appears at the bottom left.

It should look like this:

```
mods\
├── ViceHook.dll                 from ViceHook
├── VicePeds.asi  (and more)     from VicePeds
├── Custom Characters\
│   └── Flash.character          your skin, made in step 6
├── SpeedForce.asi               this mod
├── SpeedForce.ini               its settings
├── SpeedForce-LMB.asi           only for Larp More Better: lets the skin load there
└── SpeedForce\
    ├── lang\                    en, de, fr, es, ru, zh-CN (.txt)
    └── sounds\                  41 sound files
```

Without the skin the mod still works: you get the speed, but you stay Jason or Lucia.

## First steps

1. Go outside, on foot. **Hold sprint and press Triangle / Y five times** (keyboard: hold **Shift**, press **X** five times).
   The same again changes you back.
2. Run. Press **Triangle / Y once** for the next level: Everyday 100, Level 1: 200, Level 2: 350, Level 3: 500 km/h.
3. Open the settings: hold **L3 + R3** for a second, or press **O**.

## Controls

Every action can be changed in the settings menu under *Controls*. It warns you when a button is taken twice, and it can put
the default back.

| Action | Controller | Keyboard |
| --- | --- | --- |
| Change into Flash and back | hold sprint, 5 x Triangle / Y | hold Shift, 5 x X |
| Next level | Triangle / Y | Shift + X |
| Boost (when the boost setting is on) | hold R2 / RT | hold Alt |
| Slow motion on and off | D-pad left, twice | Shift + C, twice |
| Knife attack | D-pad left, once | T |
| Vibrate (walk through doors and people) | R1 / RB | Shift + V |
| Pick the Lightning Fist | open the weapon wheel on the fist, then D-pad right | open the weapon wheel, then right mouse button |
| Speed punch * | R2 + D-pad up | left mouse button + 1 |
| Vibrating hand * | R2 + D-pad down | left mouse button + 2 |
| Lightning combo * | R2 + D-pad right | left mouse button + 3 |
| Lightning throw * | L2 + R2 | both mouse buttons |
| Run up a building | run at the wall, at least 60 km/h | same |
| Jump off the wall | X / A | Space |
| Slide | Circle / B while you run | tap left Ctrl while you run |
| Brake | L2 / LT | hold left Ctrl |
| Settings | hold L3 + R3 | O |
| Read SpeedForce.ini again | none | Ctrl + Page Up |
| Debug display | none | Ctrl + Page Down |

\* needs the Lightning Fist.

In the menu: D-pad or arrow keys move and change values, A / Enter chooses, B / Escape closes, L1 and R1 change the page.

## What it can do

- **Speed:** three levels and a gentle everyday level for the city. Every top speed can be set.
- **Boost:** switch it on and you walk and sprint like anybody. You only run at the level's speed while you hold the button.
  While you aim a gun, R2 shoots as usual.
- **Slow motion:** the world slows down, you don't. With the boost you sprint at full speed through the slow world.
- **Vibrating:** go through doors, safe doors and people. People you walk through don't survive it.
- **Attacks:** speed punch, vibrating hand, lightning combo, lightning throw, knife attack.
- **Slide:** press the ducking button while you run (from 40 km/h). He slides on with his speed on one leg, sparks flying, and runs on.
  Steer a little, knock people over. Pressed in a jump, he slides as he lands. Jump or the same button ends it. When you stand or walk, the button ducks as in the game.
- **Buildings and water:** run up walls, across the roof and down the other side. Run on water from 100 km/h.
- **Colours:** orange, red, yellow, blue, purple, green, white, black, or your own from a colour wheel with a hex value.
  Lightning and trail can have a colour each. All the shades are worked out for you.
- **Police:** they recognise you in the suit. One star: they chase you. Two and more: they shoot at you and call for help, harder
  with every star. Without the speed mode they shoot from three stars on, even if you have no gun in your hand. Attacks count as
  crimes, and witnesses call it in. You feel their hits. Can be switched off. If you
  like, he jerks and the edge of the screen goes red with every hit (two switches, both off by default).
- **Never falls over:** bullets, cars and explosions don't knock him down as Flash or with the speed mode. He still loses health.
  Can be switched off.
- **God Mode:** a switch on the first page of the settings. Nothing can hurt or kill you, with the speed mode and without it.
  Off by default.
- **Route:** your waypoint's route is drawn on the minimap while you run.
- **Languages:** English, German, French, Spanish, Russian and Chinese (Simplified). Pick one at the top of the settings; the mod
  starts in English. The texts are plain files in `SpeedForce\lang`, so a better translation is easy to make.

## Settings

![The settings menu](docs/images/menu.jpg)

The menu in the game has 259 entries on 11 pages, each with a short explanation. The most used ones are on the first page:
language, colours, boost, speed of every level, length of the trail, amount of lightning, field of view, slow motion, strength of the
vibration effect, blood, display, God Mode and police.

They are saved in `SpeedForce.ini`. If a value there is broken, the default counts. If the file is gone, all defaults count.

"Vibration" is the shimmering effect on the body. Your controller only shakes when the
police hit you (switch: *Police: their hits*).

## Good to know

- **Saving:** the game's own autosave waits while you are Flash and is made when you change back. Don't save by hand as Flash.
  Make a copy of your saved games before you use any mod.
- **Only for single player.**
- **Blood and violence:** the attacks are brutal. The setting *Blood* goes down to 0.
- **Flashing light:** lightning and pulsing screen edges can be a problem with photosensitive epilepsy. You can turn both down or
  off on the page *Lightning & trail*.

### Warnings from Windows or your antivirus

`SpeedForce.asi` is a normal Windows library (DLL) with another ending. It is **not signed**, and it does what game mods do: it
loads into the game, reads your keyboard and controller, and changes the game's memory. An antivirus program may report that
as suspicious. Windows may also block files from a downloaded zip: right-click the zip, *Properties*, tick *Unblock*, then
unzip it.

You don't have to trust the file. The full source code is on this page, [docs/BUILDING.md](docs/BUILDING.md) says how to build it, and
`SHA256SUMS.txt` lets you check that your download is the original.

## Known problems

- Version 1.3.1 was tested with Larp More Better. With VODKA the last full test was version 1.3.0; what 1.3.1 changes has no effect there.
- Only tested on one PC, with the versions above. Every other version of the game, the launchers, ViceHook or VicePeds is untested.
- Played with a DualShock 4 on USB, and tested with simulated controller, mouse and keyboard input. Xbox and DualSense controllers were
  never tested by hand.
- The French, Spanish and Russian texts were not read by native speakers.
- If another mod has its own God Mode switched on (Kerosene, for example), you stay invulnerable after you switch this one off.
- The game crashed once in its own story script (`gamemodes`), seconds after slow motion was switched on with police around. It is
  not clear whether the mod had a part in it, and it did not happen again. Save now and then.
- Running up buildings: he slows down where the top of a wall sticks out further than the bottom. At high speed he can clip an edge
  for a moment. There is no wall running in slow motion or inside tunnels.
- Hitting a boat at full speed while running on water can drop you into the water or put you back a few metres.
- Above 350 km/h the city may load more slowly than you run.
- Loose clothes and long hair of the person in a close attack can slip a little.
- Loose clothes of Jason and Lucia can slip a little in the slide. The Flash suit fits.
- Another mod's god mode (not the one of this mod) also makes you invincible against the police. You see and feel their hits all the same. For real damage
  switch that god mode off, or set *Police: their hits* to *Real damage*.

## Uninstall

Close the game. Delete these from your mods folder:

- `SpeedForce.asi` and `SpeedForce-LMB.asi`
- `SpeedForce.ini`
- `SpeedForce.log`, `SpeedForce.old.log` and `SpeedForce-LMB.log`
- the folder `SpeedForce`

Change back to your own character and save before you uninstall. ViceHook and VicePeds stay; their pages say how to remove them.

## Problems?

- **Nothing loads:** is `ViceHook.dll` in the mods folder? Without it no mod is started.
- **Larp More Better stops while loading, before the start screen:** is `SpeedForce-LMB.asi` in the mods folder? Without it the
  launcher reads the files of a custom character wrongly. This is about any VicePeds character, not only Flash. Also check that the
  drive with your Windows user folder has some GB left: the launcher keeps its shaders there and stops when the drive is full.
- **Larp More Better's log says "SpeedForce did not load (Windows error 126)":** that is normal. The launcher tries it before ViceHook is
  there; ViceHook loads it a moment later.
- **You run, but stay Jason or Lucia:** `Flash.character` is missing in `Custom Characters`, has another name than *Flash*, or the game was
  not restarted after you made it. Or *Change into Flash* is switched off in the settings.

Look at `SpeedForce.log` and `ViceHook.log` in the mods folder. If you post them, read them first: logs can contain folder names from
your PC.

## Licence and credits

The code is under the [MIT licence](LICENSE): use it, change it, share it. The skin and other people's work have their own licences,
see [CREDITS.md](CREDITS.md).

**The skin** is a changed version of ["The flash (Season 4 suit)"](https://sketchfab.com/3d-models/the-flash-season-4-suit-6e6d094b6c5544f38c73abc31855a88f)
by [Raze 17](https://sketchfab.com/Raze_177), licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). Modified: rigged
and optimized for GTA VI.

**Thanks to** the makers of [ViceHook](https://github.com/0x000NULL/vicehook), [VicePeds](https://github.com/FrosttysBots/VicePeds) and
[Kerosene](https://github.com/ACDevkit/Kerosene).

The Flash is a trademark of DC. Unofficial fan project, not affiliated with DC. Grand Theft Auto is a trademark of Take-Two
Interactive. Not affiliated with Rockstar Games or Take-Two.
