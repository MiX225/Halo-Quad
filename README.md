# HaloQuad — h1.21-retry

Experimental source build h1.21-retry. The kit in mod/dist and the release guide below cover v0.14 beta for Halo 2. This branch builds a separate WTSAPI32.dll in mod/build. Use the same build throughout the lobby.

In [haloquad] in %LOCALAPPDATA%\HaloQuad\haloquad.ini, set h1_no_player_collision=1 to disable player collisions (off by default). Enable expanded Halo CE co-op with h1_net4=1. The default retry interval is 50 ms.

Build and test from the repository root in a Windows batch file with VS 2022 C++ Build Tools.

~~~bat
setlocal
call mod\build.bat || exit /b 1
set "LOCALAPPDATA=%CD%\mod\build"
mod\build\selftest.exe "%CD%\mod\build\WTSAPI32.dll"
endlocal
~~~

## Halo 2 · v0.14 beta

**4-player online co-op for the Halo 2 (Anniversary) campaign in Halo: The Master Chief Collection (Steam).**

The stock game caps a Halo 2 campaign lobby at two players. HaloQuad lifts that cap for both the
lobby and the engine, so three friends can join the host through a regular Steam campaign lobby.
Nothing is installed: the mod is one proxy DLL next to the game's exe plus one data file, and it
patches the game **in memory only**.

**Status: beta (v0.14).**

| | |
|---|---|
| 3 players, full campaign | tested and working |
| 4 players | not tested yet (same mechanism) |
| Halo: Combat Evolved campaign | not supported |
| Game version | MCC 1.3528.0.0 (Steam, Windows x64) |

Tested with three players across the whole campaign: player interactions, deaths and respawns,
checkpoint reload when everybody dies, vehicles, level changes, Save & Quit. See
[Known issues](#known-issues) before you start.

[README по-русски](README.ru.md)

## Install

Every player in the lobby has to do this, with the same version of the mod.

1. In Steam, open the launch options of MCC and choose **Disable Easy Anti-Cheat**. The mod only
   works this way.
2. Copy `WTSAPI32.dll` from the release kit into `<MCC>\mcc\binaries\Win64\`, replacing the file
   there. The real system library is untouched: the proxy sits next to the game and forwards the
   game's calls to it.
3. Back up `<MCC>\Data\careerdb\careerdb.xml`, then copy the kit's `careerdb.xml` there. This file
   raises the lobby's player cap.
4. No settings file is needed. To change a setting, put `haloquad.ini` into
   `%LOCALAPPDATA%\HaloQuad\` (all values in the kit's ini are the defaults).

Each MCC launch starts a fresh log by default (`LogAlways = 0`). To keep previous sessions, set `LogAlways = 1` under `[haloquad]` in `%LOCALAPPDATA%\HaloQuad\haloquad.ini` before launching MCC.

To check the installation, open `%LOCALAPPDATA%\HaloQuad\haloquad.log` after starting MCC:

```
---- HaloQuad v0.14 start: ...
mcc: campaign start cap of the shell: 3 of 3 places open for 4 players
patch h2 player count 2 -> 4       applied 02 -> 04
patch h2 validity 1|2 -> any       applied 75 -> EB
extra: the control state of players 3..4 and the events of a tick reach every guest
```

`SKIPPED` or `FAILED` on one of these lines means the game was updated to a build the mod does
not know; please attach the log to an issue.

## Play

Every player need to download "Halo 2 3/4 Player Co-Op Fixes" mod from Steam Workshop and Halo's 2 MP component. 
Mod link is:
https://steamcommunity.com/sharedfiles/filedetails/?id=3730810482

The host opens a Halo 2 custom campaign lobby, invites up to three friends and starts the mission. On the
guests' screens a waiting message can stay for a few seconds after loading; it closes by itself.
Difficulty, skulls and the rest are set by the host as in ordinary co-op.

## Known issues
- **Armory** The modded Armory is crashing lobby, so it is reccomended to sart the game from Cairo Station. This was tested in 2-player vanilla engine too.
- **End of the game.** After the final cutscenes the lobby is disbanded with a "connection
  interrupted" message. The campaign is over at that point, so nothing is lost; form the lobby
  again to keep playing.
- **Four players** have not been tested yet. Reports are welcome.
- The mod is built for MCC **1.3528.0.0**. After a game update it refuses to patch an unknown
  build (see the log) instead of guessing.

## Settings (`%LOCALAPPDATA%\HaloQuad\haloquad.ini`)

```ini
[haloquad]
h2_quit_to_mcc=-1     ; Save & Quit returns to MCC: -1 = automatic, 0 = never, 1 = always
h2_sync_blocks=1      ; carry the state of players 3-4 to every guest; 0 = off
                      ; (a third player cannot start the game with 0)
mcc_campaign_cap=1    ; MCC's shell lets a Halo 2 campaign start with four players, 0 = off
mcc_log=1             ; log the shell's message boxes and launch errors
```

## How it works

The two-player limit lives in three places, none of them in the game data alone:

- **MCC's shell** hardcodes "a Halo CE or Halo 2 campaign has at most two players" before a
  campaign starts. Three bytes in `MCC-Win64-Shipping.exe` are patched in memory.
- **The lobby** reads its cap from `careerdb.xml` (`MaxPlayers`), hence the file from the kit.
- **The Halo 2 engine** has two checks at simulation start (a player count compare and a validity
  rule) — two bytes in `halo2.dll`, patched in memory.

Lifting those three is enough for the lobby and for the level to load, but the game then froze at
the start with a third player: the engine's record of one game tick has room for exactly two
player blocks and one guest's event queue, so every update sent to the guests failed their checks.
The mod hooks the engine's record maker, sender and receivers and carries what the record cannot
hold: the control blocks of players 3 and 4 travel inside the update message, and every guest gets
his own copy of the tick's events.

Every patch and hook checks the bytes it expects before it is applied, and the engine is
unloaded and loaded again for every mission, so all of it is re-applied on each load.

## Build from source

Requirements: Visual Studio 2022 Build Tools with the "Desktop development with C++" workload
(MSVC x64 and the Windows SDK). No other dependencies.

```
mod\build.bat
```

This builds `mod\build\WTSAPI32.dll` and a self-test. The self-test checks the hooking code on
synthetic functions and compares every byte the mod expects with the real game files:

```
mod\build\selftest.exe mod\build\WTSAPI32.dll <MCC>\halo2\halo2.dll <MCC>\mcc\binaries\Win64\MCC-Win64-Shipping.exe
```

Exit code 0 means every signature matches the installed build.

```
mod\src\haloquad.cpp   the proxy DLL: patches, hooks, logging
mod\src\hq_offsets.h   every patched or hooked place, with the bytes expected there
mod\src\hq_hook.h      inline hooking (trampolines, whole-instruction check)
mod\src\hq_sync.h      the carrier for the state of players 3-4 and the tick events
mod\src\hq_vtlog.h     logger for the engine <-> MCC interface
mod\tools\selftest.cpp
```

## Uninstall

Delete `WTSAPI32.dll` from `mcc\binaries\Win64\` and restore the original `careerdb.xml` ("Verify
integrity of game files" in Steam brings it back). Turn EAC back on. The game keeps nothing of the
mod.

## Disclaimer

HaloQuad is not affiliated with Microsoft, 343 Industries or Saber Interactive. Use it at your own
risk: with EAC disabled MCC may deny access to some online playlists. Only use it with a legally
owned copy of the game. All rights reserved, see [LICENSE.txt](LICENSE.txt).
