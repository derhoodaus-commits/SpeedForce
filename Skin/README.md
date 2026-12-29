# The Flash skin

SpeedForce changes you into a VicePeds custom character named **Flash**. The model is here: **`the_flash_rigged.glb`**. It already has a
skeleton with fingers. You turn it into a character once, in a few minutes.

**Why is there no finished `Flash.character` here?** A `.character` file is not only the model. VicePeds builds it on top of parts of the game
(a skeleton, a body and an outfit from the game's own files). Those parts are not ours to share, so you make the file yourself with
your own game.

## Make it

1. Install the VicePeds mod and importer: https://github.com/FrosttysBots/VicePeds#installation
2. The importer needs [Python](https://www.python.org/downloads/) 3.10 or newer (tick *Add python.exe to PATH*; not the one from the
   Microsoft Store) and its picture library. Type this in Command Prompt:
   ```
   python -m pip install pillow
   ```
3. Open **VicePeds Importer.exe**. With **Larp More Better**, click the cog first and choose its folder (the one with `larp.exe` and
   `mods`) as the *VODKA folder*. Then drop `the_flash_rigged.glb` into it.
4. Wait until the bar on the right is full: the bones are matched by themselves.
5. Click **Install...**, type the name **Flash** and click **Save as new character**. The name must be exactly `Flash`.
6. Check that `Flash.character` is in `mods\Custom Characters`, then restart the game.

Any other character works too, as long as it is named `Flash`.

## Credits

- Title: The flash (Season 4 suit)
- Author: Raze 17 (https://sketchfab.com/Raze_177)
- Source: https://sketchfab.com/3d-models/the-flash-season-4-suit-6e6d094b6c5544f38c73abc31855a88f
- Licence: CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/)
- Modified: rigged and optimized for GTA VI (cleaned up, resized to 1.83 m, new skeleton with 52 bones, 30 of them in the fingers)

You may share and change the model as long as you keep these credits. It is not covered by the MIT licence of the mod.

The Flash is a trademark of DC. Unofficial fan project, not affiliated with DC.
