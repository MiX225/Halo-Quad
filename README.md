# HaloQuad · Halo: Combat Evolved · h1.21-retry

[Русский](README.ru.md) · [Changelog](CHANGELOG.md) · [License](LICENSE.txt)

Online campaign co-op for 3–4 players in Halo: The Master Chief Collection (Steam, Windows x64, 1.3528.0.0).

**Use the DLL built from the `halo1` branch.** The ZIP and DLL in `mod/dist` belong to the older Halo 2 v0.14 beta.

## Test results and limitations

Three- and four-player sessions have been tested. The modified campaign passed the latest playtest. Player collision disabling worked throughout testing.

Custom campaigns have partial support. In a three-player Cursed Halo session, the third player reused the first spawn point. On the next map, one client kept sending input but never started simulating the level. If this happens, regroup and try launching the next mission directly.

## Build once for the lobby

Install Visual Studio 2022 Build Tools with Desktop development with C++ and the Windows SDK. Run from the repository root in an interactive Command Prompt.

```bat
cmd /c mod\build.bat
cmd /c "set LOCALAPPDATA=%CD%\mod\build&& mod\build\selftest.exe mod\build\WTSAPI32.dll"
```

Share the resulting `mod\build\WTSAPI32.dll` with every player.

## Installation on every PC

**Recommended for 3–4 players** — [Halo CE 3/4 Player Co-Op Fixes](https://steamcommunity.com/sharedfiles/filedetails/?id=3686670451) on Steam Workshop. We tested multiplayer with this campaign. Compatibility with the unmodified Halo CE campaign has not been verified. The host should select the Co-Op Fixes campaign in MCC.

1. Close MCC. Back up the files you are about to change.
2. Copy the DLL to `<MCC>\mcc\binaries\Win64\` beside the game executable. Leave Windows system files alone.
3. In `<MCC>\Data\careerdb\careerdb.xml`, set `MaxPlayers="4"` on the `Campaign` element named `$CAMPAIGN_H1_HEADER`. The old XML in `mod/dist` still limits Halo CE to two players.
4. Install the same campaign and map versions on all PCs. Apply the settings below, then launch MCC from Steam with Easy Anti-Cheat disabled.
5. The host creates a campaign lobby, invites the other players and selects the mission.

## Settings

Edit `%LOCALAPPDATA%\HaloQuad\haloquad.ini` under `[haloquad]`. Restart MCC after editing.

**Required on every PC.** Create the file and section if missing.

```ini
[haloquad]
h1_net4=1
```

For diagnostics, add `h1_log=1`. The host retries unchanged records after 50 ms by default (`h1_retry_ms=50`).

The host can set `h1_no_player_collision=1` to let players pass through each other. Collisions are enabled by default.

## Troubleshooting and removal

Check for `v0.14-h1.21-retry` at the top of `%LOCALAPPDATA%\HaloQuad\haloquad.log`. Press F9 during a problem and save each player's log before restarting MCC. Each launch replaces the log unless `LogAlways=1` is set.

To uninstall, close MCC, remove the mod DLL, restore the backed-up files and re-enable Easy Anti-Cheat.

HaloQuad is an unofficial project unaffiliated with Microsoft, 343 Industries or Saber Interactive.
