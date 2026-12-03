# umu Big Picture

A Qt6 fullscreen game launcher for Windows games (through umu-launcher), Linux games,
Steam games and emulator ROMs.

## Build

    # Arch
    sudo pacman -S qt6-base cmake ninja
    # Fedora
    sudo dnf install qt6-qtbase-devel cmake ninja-build gcc-c++
    # Debian / Ubuntu 24.04+
    sudo apt install qt6-base-dev cmake ninja-build g++

    cmake -B build -G Ninja
    cmake --build build
    ./build/umu-bigpicture

Needs Qt 6.2+ (Widgets and Network, with TLS support), and `umu-run` at runtime. `gamescope`, `mangohud` and `gamemoderun` are optional.

## Controls

| Input | Action |
|---|---|
| Left / Right, wheel | Change game |
| Enter, double click | Play |
| Right click, Menu key, Shift+F10 | Play or Stop, Configure, Download artwork, Remove |
| A / S | Add games / Settings |
| O | Sort by name, type, console, recently added, recently played or most played (all time, last 3 days) |
| / or Ctrl+F | Search by name (Enter or Down: back to games, Esc: clear) |
| Up / Down (config pages) | Move between categories or fields |
| Right, Enter / Left, Esc | Enter the fields / back to categories |
| Enter, Space | Toggle a checkbox, open a list, press a button |
| PgUp / PgDn | Previous / next category |
| Esc on categories / Ctrl+S | Leave page / Save |
| F11 / Ctrl+Q | Toggle fullscreen / Quit |

## SteamGridDB artwork

1. Create a free API key at steamgriddb.com (Preferences, API).
2. Paste it into Settings, Artwork, and save.

New games then get missing art automatically, using the first search match.
For a wrong match, or for games added earlier, use **Download artwork** in the game menu
to search and pick the game. It replaces the current images.

## Adding games

Press **A** and choose:

- **Windows games:** one or more `.exe` files, run through umu.
- **Installed Linux games:** read from desktop entries (SuperTuxKart and so on, including Flatpak and Snap).
- **Installed Steam games:** read from your Steam libraries and started by Steam.
- **Emulator ROMs:** emulator chosen by file extension (Settings, Emulators).
- **Linux program or AppImage:** any executable file (AppImages need `chmod +x`).
- **Custom command:** for example `fceux ~/Games/smb.nes`.

Emulators and games are not bundled; install them first.
Gamescope, MangoHud, GameMode and exports apply to everything except Steam games.

## Categories

Tabs appear for **UMU** (Windows games), **Steam**, **Linux** and **Emulators**, with a second row per console.
Use Q / E or PgUp / PgDn for categories and Up / Down for consoles.

The console comes from the file extension. For disc images (`.iso`, `.bin`, `.cue`, `.m3u`) the file is read.
Compressed images such as `.chd` and `.rvz` and zipped ROMs usually cannot be read, so keep them in a folder
named after the console (for example `roms/ps2/`) or set **Console category** in Configure.

## Launch transition

The selected card expands to fill the screen with a loading wheel, and shrinks back when the game closes.
Press **Esc** to return to the library while a game is running; this does not stop the game.

## Playtime

Total playtime and the last 3 days (a rolling 72 hours) are shown under the game name and stored in
`library.json`. Games are timed only when started from this launcher. Steam games are timed by watching
for Steam's game process, and the launcher must stay open. Time includes loading and first-run downloads.

## Files

- Library: `~/.config/umu-bigpicture/library.json`
- Artwork copies and logs: `~/.local/share/umu-bigpicture/`

## Notes

- **steamrt4 folder:** applied by symlinking `~/.local/share/umu/steamrt4` to it.
  Clearing the setting leaves the link in place; remove it with `rm` (no trailing slash).
- **No runtime updates** does not pin Proton. Choose a Proton folder path for that.
- No gamepad input: Qt6 has no gamepad module (SDL would be the way to add it).
- One game can run at a time.
