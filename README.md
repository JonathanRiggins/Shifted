# Shifted

A **LeviLamina** Minecraft Bedrock **client** mod that shuffles your hotbar after placing blocks — with weighted random, organic noise, vertical gradient, and checkerboard selection modes.

Press **R** in-world to toggle Hotbar Shuffle on/off (key is configurable).

## Features

- **Toggle** — enable/disable shuffle without leaving the world
- **Slot weights** — per-hotbar weights; set a slot to `0` to lock it out of the palette
- **Ignore non-full blocks** — optionally skip slabs, stairs, doors, etc.
- **Selection modes**
  - **Weighted Random** — pick the next slot by weight after each place
  - **Organic Noise** — coherent blobs from world position (noise scale controls patch size)
  - **Vertical Gradient** — band by Y between configurable start/end heights
  - **Checkerboard** — deterministic `(x + y + z)` pattern
- **No-repeat** — avoid the same slot twice in a row when 3+ slots are eligible
- **Clump / batch size** — keep the chosen slot for N placements
- **ModMenuBE** — in-game settings UI (optional dependency for config UI)

Works with click and hold-to-place in survival and creative.

## Requirements

- Minecraft Bedrock **Windows** client
- [LeviLamina](https://github.com/LiteLDev/LeviLamina) **client** build matching the version range in [`lip.toml`](lip.toml) (currently `26.60.x`)
- Optional: [ModMenuBE](https://github.com/AFAlimru/ModMenuBE) for the settings screen

## Install

1. Install LeviLamina for your Bedrock client instance (e.g. via LeviLauncher).
2. Download the **client** zip from the [latest release](https://github.com/JonathanRiggins/Shifted/releases/latest).
3. Extract so you have `mods/shifted/` containing `shifted.dll`, `manifest.json`, and `modmenu.json`.
4. Launch the game, press **R** to toggle shuffle, and open Mod Menu to tweak modes/weights if ModMenuBE is installed.

### lip (optional)

```bash
lip install github.com/JonathanRiggins/Shifted
```

## Build from source

```bash
xmake f -y -p windows -a x64 -m release --target_type=client
xmake -y
```

Output: `bin/shifted/` (`shifted.dll`, `manifest.json`, `modmenu.json`).

## Config

Settings are stored under the mod config directory (and editable via ModMenuBE). Highlights:

| Setting | Description |
| --- | --- |
| Slot weights 1–9 | `0` = locked; higher = more likely / larger territory |
| Selection mode | Weighted / Organic Noise / Vertical Gradient / Checkerboard |
| Noise scale | Organic Noise only — lower = larger blobs |
| Gradient start/end Y | Vertical Gradient band range (buttons can set from player Y) |
| Clump size | Keep the same slot for N places |
| No-repeat | Skip immediate repeats when 3+ slots are eligible |

## Acknowledgments

This mod was created with the assistance of AI (Cursor).

Built on [LeviLamina](https://github.com/LiteLDev/LeviLamina). Settings UI integrates with [ModMenuBE](https://github.com/AFAlimru/ModMenuBE) when present.

## License

[CC0 1.0](LICENSE) — public domain dedication.
