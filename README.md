# Resize Any Cursor

A [Windhawk](https://windhawk.net/) mod for Windows 10/11 that lets you **resize any custom (`.cur` / `.ani`) or built-in Windows cursor to any size (8 px – 256 px or 20% – 400%)** across all 17 Windows cursor roles — including shrinking cursors far smaller than Windows' built-in 32 px limit without blurry upscaling.

## Why?

Windows Settings (**Mouse pointer and touch → Size**) only scales built-in vector cursors and never lets you shrink cursors below 32 px — and custom `.cur` / `.ani` cursor packs are ignored or stretched awkwardly. **Resize Any Cursor** solves this cleanly at the system cursor scheme level.

## Features

- **Shrink smaller than 32 px (down to 8 px)**: Uses transparent canvas padding matching `SM_CXCURSOR` so Windows renders tiny cursors 1:1 with zero blurry upscaling.
- **All 17 Windows cursor types**: Resizes Normal Arrow, Text I-Beam, Busy, Working in Background, Link Hand, Precision Crosshair, Move, all Resize arrows, Unavailable, Help, Pen, Pin, Person, and Alternate together.
- **Full static `.cur` & animated `.ani` support**:
  - Parses both PNG-compressed and classic DIB `.cur` files (1/4/8/24/32-bit) and selects the highest-resolution frame.
  - Parses RIFF `ACON` `.ani` containers, scales every frame with exact proportional hotspots, preserves `anih`/`rate`/`seq` timing, and loads as a native hardware cursor (0% CPU).
- **Zero-glitch crisp alpha**: Premultiplied high-quality bicubic scaling with `WrapModeTileFlipXY` eliminates dark edge halos and jagged borders, plus a **Pixel-Art (Nearest Neighbor)** mode for retro/Minecraft cursors.
- **Compatible with Pointer Afterimage Motion Blur & Shake-to-Find**: Safely backs up your original cursor scheme in `HKCU\Software\ResizeAnyCursor\OriginalCursors` and registers the resized files in the active cursor scheme so `SPI_SETCURSORS` reloads never reset your cursor size — and motion-blur trails automatically match your resized cursor!
- **Live theme watcher & clean restore**: Detects when you switch cursor packs in Windows Mouse Properties and automatically resizes the new pack. Disabling the mod restores your exact original cursor scheme and cleans up cached files.

## Installation

1. Install [Windhawk](https://windhawk.net/).
2. Click **Create a new mod** in Windhawk.
3. Paste the contents of [`resize-any-cursor.wh.cpp`](resize-any-cursor.wh.cpp) and click **Compile mod**.
4. Open the mod's **Settings** tab to choose your exact pixel size (`8`–`256 px`) or relative percentage (`20%`–`400%`).

## License

MIT License — see [LICENSE](LICENSE) for details.
