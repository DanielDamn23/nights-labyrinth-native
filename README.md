# Night's Labyrinth - native DLL and launcher scripts

Source code for the compiled and script files shipped in the Nexus Mods release of
[Night's Labyrinth](https://www.nexusmods.com/eldenringnightreign/mods/981), a co-op labyrinth
mod for ELDEN RING NIGHTREIGN.

| Release file | Source |
|---|---|
| `system\native\labyrinth-depth3.dll` | `native\` (built with `build.ps1`) |
| `Start Night's Labyrinth.bat` | `launcher\Start.bat` |
| `system\Setup-NightsLabyrinth.ps1` | `launcher\Setup-NightsLabyrinth.ps1` |
| `system\nights-labyrinth.me3` | `launcher\nights-labyrinth.me3` |

## What the DLL does

`labyrinth-depth3.dll` is loaded by ME3 (Mod Engine 3) through the mod profile. It

- checks that the game is app version 1.03.3 (SHA-256 of `nightreign.exe`); on another version
  it does not hook anything,
- checks through the game's own Steam API context that the DLC "The Forsaken Hollows" is
  installed; without it, it shows a message and closes the game,
- adds the difficulty vote and the Labyrinth Rating to the expedition menu by hooking a few
  fixed functions of that exact game version,
- reads `labyrinth-depth.ini`, `labyrinth-rating.ini` and `labyrinth-gate-text.tsv` next to the DLL
  and writes a log file `labyrinth-depth3.log` there.

It does not access the network, does not touch files outside the game process and the DLL folder,
and does not modify the game installation.

## What the launcher does

`Start.bat` runs `Setup-NightsLabyrinth.ps1`, then starts the game with
`me3 launch --auto-detect -p system\nights-labyrinth.me3`. The setup script

- removes files from the mod folder that a new version no longer uses (after an update),
- checks ME3 and the game version,
- copies the player's own Seamless Co-op into the mod folder and sets `save_file_extension = nlab`
  in that copy (Seamless Co-op is not included in the release),
- backs up the saves and creates the mod save `NR0000.nlab` as a copy of `NR0000.sl2`.

It never writes into the game installation folder and never writes to `NR0000.sl2`.

## Building the DLL

Requirements: Windows, Python 3, Visual Studio 2022 or Build Tools with "Desktop development with
C++" (MSVC x64), and ELDEN RING NIGHTREIGN app 1.03.3 installed through Steam.

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 -GameDir "C:\Program Files (x86)\Steam\steamapps\common\ELDEN RING NIGHTREIGN\Game"
```

`native\prepare_version.py` reads the original instruction bytes at the hooked addresses from your
own `nightreign.exe` and writes them to `build\depth3_version.h`, so no game code is stored in this
repository. The build then compiles `build\labyrinth-depth3.dll` and runs the integration test
`test-depth3.exe` against it.

The build is reproducible (`/Brepro`), so the DLL you build is byte-identical to the released one:

| Release | `labyrinth-depth3.dll` SHA-256 |
|---|---|
| 0.1.0 | `717b88f4c48a70b55bd6527fee0a19d719509af6a9dcec3c98611e3f3b277575` |

```powershell
Get-FileHash build\labyrinth-depth3.dll
```
