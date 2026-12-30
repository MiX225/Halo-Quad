# HaloQuad v1.0-rc1

[Русский](README.ru.md) · [Installation](#installation) · [Settings](#settings) · [Troubleshooting](#reports-and-diagnostic-keys) · [Changelog](CHANGELOG.md) · [License](LICENSE.txt)

Play the **Halo CE and Halo 2 campaigns with 3–4 players** in Halo: The Master Chief Collection on Steam (Windows x64, MCC **1.3528.0.0**). Both campaigns use the same `WTSAPI32.dll`. Switch games from the MCC menu without replacing files.

| Halo CE · Two Warthogs | Halo 2 · Cairo Station |
|:---:|:---:|
| [![Two Warthogs side by side in co-op](docs/screenshots/ce-warthogs.jpg)](docs/screenshots/ce-warthogs.jpg) | [![Three teammates marked in green on Cairo Station](docs/screenshots/h2-cairo.jpg)](docs/screenshots/h2-cairo.jpg) |

**Release candidate.** The individual builds `h1.21-retry` and `h2.6-retry` were tested in multiplayer. The combined DLL has passed offline checks. A group playtest of RC1 is still pending.

## Installation

**Recommended campaigns for 3–4 players.** We tested multiplayer with the Workshop campaigns below. Compatibility with the unmodified campaigns has not been verified.

- **Halo CE** — [Halo CE 3/4 Player Co-Op Fixes](https://steamcommunity.com/sharedfiles/filedetails/?id=3686670451)
- **Halo 2** — [Halo 2 3/4 Player Co-Op Fixes](https://steamcommunity.com/sharedfiles/filedetails/?id=3730810482). Also install the Halo 2 multiplayer component.

Everyone should use the same HaloQuad build and campaign version. The host should select the corresponding Co-Op Fixes campaign in MCC.

1. Close MCC. Extract the RC1 archive or use the files in `mod/dist` from the RC1 source tree. Back up the current DLL, if present, and the XML below.
2. Copy `WTSAPI32.dll` next to `MCC-Win64-Shipping.exe` in `<MCC>\mcc\binaries\Win64\`. Leave Windows system files untouched.
3. Copy `careerdb.xml` to `<MCC>\Data\careerdb\`. If you already have a customized XML, preserve it and set `MaxPlayers="4"` on the `Campaign` element under **both** `Halo1` and `Halo2`.
4. The INI is optional. When upgrading, check any existing overrides. In particular, remove `h1_net4=0` or change it to `1` on every PC.
5. Launch MCC from Steam with **Easy Anti-Cheat disabled**. Check for `HaloQuad v1.0-rc1` in `%LOCALAPPDATA%\HaloQuad\haloquad.log`. The host opens the campaign lobby, selects the same campaign everyone installed and invites up to three friends.

## Campaign behavior and limitations

- **Halo CE.** When the game runs out of starts in the same spawn wave, HaloQuad cycles through points already chosen. Two available points can serve four players in the order 1 → 2 → 1 → 2. This happens automatically. Player collisions are a separate host option.
- **Custom campaigns.** Compatibility varies. In a three-player Cursed Halo test, spawn reuse worked, but one client stayed on a blue screen after a level change while input still reached the host. Save the logs and try starting the next mission directly with a new lobby.
- **Halo 2.** Start at **Cairo Station**. The Armory can still disband a lobby during training. The lobby may also close after the final cutscenes.
- **Network.** Both games limit redundant sends without capping FPS. These intervals do not guarantee low latency. RC1 does not include experimental Anniversary support for custom maps.

[![Cursed Halo · Three-player co-op](docs/screenshots/ce-cursed-halo.jpg)](docs/screenshots/ce-cursed-halo.jpg)

*Cursed Halo · Three-player co-op*

## Settings

Edit `%LOCALAPPDATA%\HaloQuad\haloquad.ini` under `[haloquad]`, then restart MCC. Missing keys use the defaults below. For switches, `1` enables the option and `0` disables it. **All** means use matching settings across the lobby. **Host** and **Client** refer to the current session role. **Local** affects only this PC.

To let players pass through each other in both games, the host can use this minimal file. If the section already exists, edit its keys in place. Clients need no changes.

```ini
[haloquad]
h1_no_player_collision=1
h2_no_player_collision=1
```

The example above is optional. Both collision switches default to `0`, so players normally collide. Keep the network defaults for the first playtest.

### MCC

| Key | Default | Who | Effect |
|---|---:|---|---|
| `mcc_campaign_cap` | `1` | All | Allows up to four players in the campaign lobby and launch checks. CE also needs `h1_net4`. Both games need the XML change. |
| `LogAlways` | `0` | Local | `0` starts a fresh log at launch. `1` appends sessions to the same file, which can grow large. |
| `mcc_log` | `1` | Local | Records MCC dialogs and campaign launch errors. |
| `poll_ms` | `1` | Local | Worker polling interval in ms, minimum 1. Raising it can delay engine detection. It does not set the simulation rate. |

### Halo CE

| Key | Default | Who | Effect |
|---|---:|---|---|
| `h1_net4` | `1` | All | Enables the extended CE co-op protocol, including for two players. `0` keeps the original transport and disables the CE features below except logging. |
| `h1_no_player_collision` | `0` | Host | `1` lets players walk through each other. The host sends this choice to clients. Useful for shared spawns. |
| `h1_retry_ms` | `50` | Host | With 3–4 players, waits 15–150 ms before resending the same record to a peer. New records pass immediately. `0` disables pacing. Other values revert to 50. |
| `h1_resume` | `1` | Client | During a level change, attempts to clear leftover frame debt if simulation stays at tick zero for at least 1.5 s with a valid queue. Does not fix every loading stall. |
| `h1_log` | `0` | Local | Adds CE tick, input, queue and per-peer retry details. Enable on all PCs when investigating a stuck level change. |

### Halo 2

| Key | Default | Who | Effect |
|---|---:|---|---|
| `h2_patch` | `1` | All | Raises the engine player limit and enables Armory and transition handling. `0` alone does not disable separate network hooks. |
| `h2_sync_blocks` | `1` | All | Carries controls for players 3–4 and tick events to clients. Required for expanded co-op and the collision option. |
| `h2_big_sync` | `1` | All | Splits oversized synchronization messages into fragments and reassembles them on receipt. |
| `h2_no_player_collision` | `0` | Host | `1` disables contacts between players. Clients receive the setting through synchronized updates. Requires `h2_sync_blocks=1`. |
| `h2_retry_ms` | `16` | Host | Minimum interval for repeating the same update and tick to a client, 1–50 ms. `0` disables pacing. Out of range resets to 16. |
| `h2_action_ms` | `8` | Client | Spaces out consecutive identical actions, 1–16 ms. Changed inputs and acknowledgements pass immediately. `0` disables pacing. Out of range resets to 8. |
| `h2_transition` | `1` | Host | During a 3–4 player campaign reload, filters a stale view reset that can break the session. Requires `h2_patch=1`. |
| `h2_quit_to_mcc` | `-1` | Local | Save & Quit return to MCC. `-1` forces the return only with extra test players configured, `0` keeps normal behavior, `1` always forces the return. |
| `h2_armory_auto` | `1` | All | Applies automatic calibration in memory to recognized Workshop Armory scripts with 2–4 players. Requires `h2_patch=1`. Unknown scripts are skipped. |
| `h2_armory_timed` | `1` | All | With `h2_armory_auto=1`, uses fixed delays for selected tutorial steps to avoid localization timing differences. `0` uses Auto alone. |
| `h2_netlog` | `1` | Local | Tracks network traffic, retransmissions, connection state and session shutdown. `0` reduces logging and disables interface tracing and the one-link test. |
| `h2_ifacelog` | `1` | Local | Logs calls between MCC and Halo 2. Requires `h2_netlog=1`. Turn off first to reduce log volume. |

### Halo 2 development tests

Leave these settings at their defaults in a normal lobby.

| Key | Default | Who | Effect |
|---|---:|---|---|
| `h2_one_link` | `0` | Client | With `h2_netlog=1`, refuses a second link to a machine already connected. May disrupt joining. |
| `h2_fake_players` | `0` | Local | Adds 0–3 idle local test players. Values are clamped to this range. Keep at 0 for normal play. |
| `h2_fake_mode` | `2` | Local | With test players enabled, `1` adds membership entries only, `2` also registers users with the engine. Other values select 2. |
| `h2_fake_network` | `0` | Local | `1` keeps test players when other PCs join. Leave at 0 for online play. |

## Reports and diagnostic keys

With MCC in focus, press **F9** when the issue occurs. Save `%LOCALAPPDATA%\HaloQuad\haloquad.log` on each PC **before restarting MCC**. For CE, enable `h1_log=1` before reproducing the issue. For Halo 2, keep `h2_netlog=1` and `h2_ifacelog=1`. Label files by host and client number. Include the campaign, mission, player count, FPS, time of the issue and any INI overrides in the [report](https://github.com/MiX225/Halo-Quad/issues).

- **F6 / F7 / F8** mark Halo 2 network tests at 60 / 120 / uncapped FPS in the log. They do not change the frame limit.
- **Ctrl+F10** in active Halo 2 co-op temporarily bypasses repeat filtering on this PC. Press again to restore the configured intervals. The bypass can persist across missions until MCC restarts.

## Build from source

Use Visual Studio 2022 Build Tools with Desktop development with C++ and the Windows SDK. Run these commands in Command Prompt from the repository root. The test uses an isolated log directory.

```bat
cmd /c mod\build.bat
cmd /c "set LOCALAPPDATA=%CD%\mod\build&& mod\build\selftest.exe mod\build\WTSAPI32.dll"
```

The output is `mod\build\WTSAPI32.dll`. The self-test also accepts paths to `halo2.dll`, `MCC-Win64-Shipping.exe` and `halo1.dll` in that order after the mod DLL for offline compatibility checks.

After building, run `.\mod\tools\check_rc.ps1` in PowerShell to check the INI defaults, both guides, the campaign limits and three configuration profiles. Add `-MccRoot "D:\path\to\Halo The Master Chief Collection"` to check the installed game files as well.

## Removal

Close MCC, remove the mod DLL, restore your backups and re-enable Easy Anti-Cheat. HaloQuad is an unofficial project unaffiliated with Microsoft, 343 Industries or Saber Interactive.
