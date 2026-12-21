# The Sonic 3D palette trick (John Burton, Coding Secrets)

Summary of John Burton's Coding Secrets video on the full-screen Sega logo
and Game Over animation in Sonic 3D. Notes in our own words, for the palette
motion demo in `demos/palball`.

## What Sonic 3D did

- **Problem:** a full-screen 16-colour image is over 28 KB, and the console
  can copy only about 7 KB per frame, so full-screen animation tops out near
  15 fps even before unpacking.
- **Trick:** each 16-colour image holds four 2-colour frames, one per bit of
  the colour index. Painting the colours with a given bit set white and the
  rest black shows one frame; the four bit choices give four positions.
- **Rates:** the image is unpacked and shown at 7.5 fps, and only the
  palette changes at 30 fps, so the letters move at 30 fps. Burton puts the
  cost at about 500 bytes per frame.

## How the demo lines up

| Demo row | Sonic 3D equivalent |
| --- | --- |
| 15 Hz + 4 palettes, 2 colours | The same layout (one bit per frame, four frames per image), at twice the rates: tiles every 4th frame, palette every frame, motion at 60 Hz. |
| 30 Hz + 2 palettes, 4 colours | Two bits per frame instead of one, so two frames per image with 3 shades each. |
| 15 Hz + 2 palettes, 4 colours | Our extension: two 2-bit tile sets per update, so 4 positions with shading. It costs twice the VRAM and tile DMA of the 4-palette row, plus one sprite table change on frame 2. |

Burton's case is a full-screen background animation, where copying new tiles
every frame is impossible. For a few moving sprites, moving the sprites is
already cheap, so the trick pays most for plane graphics.
