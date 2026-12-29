# Building SpeedForce.asi

You need:

- Windows 10 or 11, 64-bit
- [Build Tools for Visual Studio 2022](https://visualstudio.microsoft.com/downloads/) with *Desktop development with C++* (includes the
  Windows SDK)
- [Python](https://www.python.org/downloads/) 3.10 or newer (writes the menu and the language files; no packages needed)

Open **x64 Native Tools Command Prompt for VS 2022** from the Start menu, go to the folder with `build.rsp` and type these lines:

```
mkdir build
python tools\gen_menu.py
ml64 /nologo /c /Fobuild\ctxhook.obj src\ctxhook.asm
lib /nologo /machine:x64 /def:sdk\ViceHook.def /out:build\ViceHook.lib
cl /experimental:deterministic "/pathmap:%CD%=." @build.rsp
cl /experimental:deterministic "/pathmap:%CD%=." @build-lmb.rsp
```

The results are `build\SpeedForce.asi`, the mod, and `build\SpeedForce-LMB.asi`, a small helper for Larp More Better. The build is reproducible: with the same compiler version (the release was made with
MSVC 19.44.35230) you get the same files, byte for byte, in whatever folder you build. With another version they differ but do the same.

What goes where:

| File | Place in the launcher's mods folder |
| --- | --- |
| `build\SpeedForce.asi` | `SpeedForce.asi` |
| `build\SpeedForce-LMB.asi` | `SpeedForce-LMB.asi` (only needed for Larp More Better) |
| `tools\defaults.ini` | `SpeedForce.ini` |
| `lang\*.txt` | `SpeedForce\lang\` |
| `assets\sounds\*.wav` | `SpeedForce\sounds\` |

The sounds can be made again with `python tools\make_sounds.py`.

## The source

- `src/main.cpp`: the plugin and its tick
- `src/movement.cpp`, `steer.cpp`, `collide.cpp`, `wall.cpp`, `water.cpp`, `slide.cpp`: running
- `src/speedster.cpp`, `timewarp.cpp`, `pclock.cpp`: slow motion
- `src/attack.cpp`, `knife.cpp`, `fist.cpp`, `pose.cpp`: attacks
- `src/police.cpp`: police and witnesses; `make.cpp`: making people, cars and weapons
- `src/audio.cpp`, `gamesound.cpp`: the mod's sounds, and the game's own played by the game
- `src/gfx.cpp`, `streaks.cpp`, `bolts.cpp`, `tone.cpp`, `fx.cpp`: the picture (a window over the game)
- `src/bind.cpp`, `menu.cpp`, `lang.cpp`: buttons, settings, languages. All settings are listed once, in `tools/settings.py`
- `src/lmb/skinfix.cpp`: the helper for Larp More Better, a library of its own
- `src/test.cpp`, `animlab.cpp`, `research.cpp`, `clothlab.cpp`, `hwwatch.cpp`, `tracer.cpp`, `rec.cpp`: tools for testing and measuring, off by
  default (`[test]` and `[research]` in `SpeedForce.ini`)
