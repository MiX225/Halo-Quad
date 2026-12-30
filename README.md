# HaloQuad · Halo 2 · h2.6-retry

[Русский](README.ru.md) · [Changelog](CHANGELOG.md) · [License](LICENSE.txt)

Online campaign co-op for 3–4 players in Halo: The Master Chief Collection (Steam, Windows x64, 1.3528.0.0).

**Use the DLL built from the `halo2` branch.** The ZIP and DLL in `mod/dist` belong to the older Halo 2 v0.14 beta.

## Test results and limitations

**Start at Cairo Station.** The Armory can still disband a four-player lobby. The subsequent four-player test passed, including player collision disabling. The lobby may also close after the final cutscenes.

This build limits repeated network requests without capping FPS. Individual connections can still introduce input delay.

## Build once for the lobby

Install Visual Studio 2022 Build Tools with Desktop development with C++ and the Windows SDK. Run from the repository root in an interactive Command Prompt.

```bat
cmd /c mod\build.bat
cmd /c "set LOCALAPPDATA=%CD%\mod\build&& mod\build\selftest.exe mod\build\WTSAPI32.dll"
```

Share the resulting `mod\build\WTSAPI32.dll` with every player.

## Installation on every PC

**Recommended for 3–4 players** — [Halo 2 3/4 Player Co-Op Fixes](https://steamcommunity.com/sharedfiles/filedetails/?id=3730810482) on Steam Workshop. We tested multiplayer with this campaign. Compatibility with the unmodified Halo 2 campaign has not been verified. The host should select the Co-Op Fixes campaign in MCC.

1. Close MCC. Back up the files you are about to change.
2. Copy the DLL to `<MCC>\mcc\binaries\Win64\` beside the game executable. Leave Windows system files alone.
3. In `<MCC>\Data\careerdb\careerdb.xml`, set `MaxPlayers="4"` on the `Campaign` element named `$CAMPAIGN_H2_HEADER`. Install the Halo 2 multiplayer component.
4. Install the same campaign and map versions on all PCs. Apply the settings below, then launch MCC from Steam with Easy Anti-Cheat disabled.
5. The host creates a campaign lobby, invites the other players and selects the mission.

## Settings

Edit `%LOCALAPPDATA%\HaloQuad\haloquad.ini` under `[haloquad]`. Restart MCC after editing.

The INI is optional. Leave `h2_retry_ms=16` on the host and `h2_action_ms=8` on clients at their defaults for the tested behavior.

The host can set `h2_no_player_collision=1` to let players pass through each other. Collisions are enabled by default.

## Troubleshooting and removal

Check for `v0.14-h2.6-retry` at the top of `%LOCALAPPDATA%\HaloQuad\haloquad.log`. Press F9 during a problem and save each player's log before restarting MCC. Each launch replaces the log unless `LogAlways=1` is set.

To uninstall, close MCC, remove the mod DLL, restore the backed-up files and re-enable Easy Anti-Cheat.

HaloQuad is an unofficial project unaffiliated with Microsoft, 343 Industries or Saber Interactive.
