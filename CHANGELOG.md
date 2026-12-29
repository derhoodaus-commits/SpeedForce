# Changelog

## 1.3.1 (2026-12-29)

- **New: works with the launcher Larp More Better 0.9.1**, next to VODKA
- Fixed for Larp More Better: slow motion slowed you down as well, because the launcher has a function of its own at one of the places the
  mod uses
- New file `SpeedForce-LMB.asi`: with it the Flash skin (and any other VicePeds character) loads under Larp More Better. Without it the game
  stops there before its start screen. It does nothing under VODKA
- The slide's four settings are in `SpeedForce.ini` now

## 1.3.0 (2026-12-28)

- **New: God Mode.** A switch on the first page of the settings: nothing can hurt or kill you, with the speed mode and without it. Off
  by default
- **New languages: French, Spanish and Russian**, for the whole menu, the display and all messages
- **The Flash model is part of the download** (`Skin/the_flash_rigged.glb`, by Raze 17, CC BY 4.0, rigged and optimized for GTA VI)
- Fixed: two explanations in the German menu were shown in English
- Fixed: a long word for the level no longer runs into the BOOST sign on the display

## 1.2.2 (2026-12-28)

- **Fixed: flickering, jagged picture while running.** The mod hung its camera on the runner anew in every frame, and the game
  takes each of those for a cut to another camera. The upscaler (DLSS) and the smoothing then started from nothing every time, so
  distant trees, roads and signs flickered and looked low in resolution, at 100 km/h already. The camera is now hung on once and
  only moved after that. Running looks as steady as driving at the same speed
- **Fixed: stutters while the police are after you.** Each police car the mod sends caused about five slow frames in a row, some
  as long as a tenth of a second. Police, weapons and the change into Flash are now made without that delay

## 1.2.1 (2026-12-28)

- **Fixed: a crash of the game after running fast in slow motion for long** (0x80000003, after about a minute and a half at
  340 km/h). The game has a fixed number of places for the loaded world and frees them only as its own time passes, so in slow
  motion they filled up until the game stopped itself. The mod now watches this. When it gets tight, the world runs normally for
  less than a second until there is room again. As a second line he runs slower. New switch *Crash guard* (on)
- **Sharper picture while running.** The camera went so far back and so wide that he was tiny and lost his detail. New standard
  values: 12 degrees (was 25) and 3 m (was 5). Both sliders are still in the menu

## 1.2.0 (2026-12-27)

- **Police: they shoot again.** After slow motion the mod kept two clocks running apart while you were wanted. Officers who had to
  notice you anew, all of them after you changed into Flash or back, mixed the two up, never counted you as "seen", aimed and did
  not fire. Now everything is on one clock again as soon as slow motion ends
- New setting *Police: also without the speed mode*: from three stars on they shoot at Jason and Lucia even if you have no gun in
  your hand. The game itself only asks you to surrender then
- **New: slide.** Press the ducking button (Circle / B, left Ctrl) while you run. He goes down on one leg and slides on with his
  speed, with sparks and dust, can be steered a little, knocks people over, then gets up and runs on. Jump or the same button ends
  it. Pressed in a jump, he slides as he lands. Standing or walking, the button ducks as always. In every level and in slow motion, as Flash, Jason and Lucia. It can be put
  on another button, switched off, and set (from which speed, how long, sparks)
- **Black lightning and a black trail** as a ready colour, and by the colour wheel. Really black, with a thin light edge, so it
  shows by day and by night: on the body, in the attacks and in the lightning throw
- **Knife sounds:** the old ones are gone. The mod now has the game play its own knife sounds, in time with the stabs. No game
  files are included
- **The jump button of a controller works while he runs.** Until now only the Space bar did
- A tap on left Ctrl no longer brakes while it starts a slide; holding it still brakes
- New switch *Never falls over* (on): bullets, cars and explosions no longer knock him down as Flash or with the speed mode,
  also while he only walks, during attacks and across a reload of the plugins. Police bullets no longer double him over or spin
  him round either. He loses health as before
- The red edge of the screen and the jerk when a bullet hits him are off now. New switches *Police: red edge when hit* and
  *Police: he jerks when hit*

## 1.1.0 (2026-12-26)

- **Knife attack, new from the ground up.** The knife is shown first, then he dashes in, takes the shoulder with his left hand,
  leans into it and stabs so fast that the arm blurs into after-images. Afterwards he puts the knife away. No dash back and no
  raised fists at the end. His lightning stays on. The victim keeps its distance, flinches, bends and sinks down without shaking.
  Hats, glasses and straps stay where they belong
- New blade sounds in several versions. They are made by the script in `tools`, no recordings
- **Any colour, for lightning and trail apart.** "Your own" opens a colour wheel with brightness, preview and hex value, worked
  by controller, mouse or keyboard. Black and dark grey are really dark and stay visible
- **Reset asks first** ("Really reset?") and then says clearly what was put back. The values in the menu change at once
- **Police:** their hits can be felt: he jerks and the edge of the screen goes red, even with another mod's god mode. New
  setting *Police: their hits* (as in the game, felt, real damage)
- **One star is a chase, two and more are shots.** With one star the police come after you and keep a few metres away; from two
  stars on they shoot at you, and at six it is war
- **Jason and Lucia** attack like Flash does. The body no longer jerks to and fro
- **Slow motion:** the trail starts at his body when he runs, not in front of him
- In the settings file `custom_color` (RRGGBB) takes the place of `custom_hue` and `custom_saturation`

## 1.0.0 (2026-12-26)

First public release.

- Three speed levels (200, 350, 500 km/h) and an everyday level (100 km/h), all adjustable
- Boost: walk normally in every level, run only while the button is held
- Slow motion in which you keep your own pace, with sprinting by the boost button
- Vibrating through doors, safe doors and people, with and without slow motion
- Attacks: speed punch, vibrating hand, lightning combo, lightning throw, knife attack
- Running up buildings, over roofs and down again; running on water
- One lightning colour for everything, seven to choose from and your own
- Police that recognise you in the suit and fight back, with witnesses
- Settings menu for controller and keyboard, every action can be put on another button
- English and German
