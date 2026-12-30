# Changelog

## v1.0-rc1

- Combine Halo CE h1.21-retry and Halo 2 h2.6-retry in one DLL for MCC 1.3528.0.0.
- Enable the Halo CE transport by default. Existing explicit INI overrides still apply.
- Set both campaign limits to four in careerdb.xml. Add a bilingual guide and a complete INI sample.
- Skip high-frequency CE state polling unless h1_log is enabled. Exclude the standalone graphics experiment from the build.
- Multiplayer verification of the combined DLL is pending.

## v0.14-h2.6-retry · Halo 2

- Pace repeated host requests and unchanged client actions without limiting rendering FPS. Defaults are 16 ms and 8 ms respectively.
- Tested four-player co-op and optional player collision disabling. The Armory can still disband the lobby. Start at Cairo Station.


## v0.14-h1.21-retry · Halo: Combat Evolved

- Space out host retries for unchanged records in three- and four-player sessions. The default interval is 50 ms.
- The modified campaign passed testing. Cursed Halo reused a spawn successfully, but one client stalled on the next map.


## v0.14-h1.15 - 2026-12-26 (experimental)

- Both guests reached tick 2304 in h1.14 but merged zero action extensions.
  Read the record number from the queue before pop. The stock output contains
  only the first two actions. Correct the mock and log sampled action masks.
  Live synchronization test pending.

## v0.14-h1.14 - 2026-12-26 (experimental)

- Keep records until all joined guests have reported their first input. Use the
  slowest consumer for the host's 64-record flow window. Activate guest decoding
  at game entry before the first simulation tick. In h1.13 the last guest
  sent controls but its simulation remained at tick 1. Log per-peer acknowledgements.
  Live test pending. The exit hang has not been isolated.

## v0.14-h1.13 - 2026-12-26 (experimental)

- All h1.12 machines submitted MatchmakeGameStart with three players but never
  entered LoadLevelCoop. The network campaign script selects co-op only at 2.
  Return 2 for the first two matching PlayersCount reads during campaign Init
  on the matchmaking thread. Keep the actual session roster. Online test pending.

## v0.14-h1.12 - 2026-12-26 (experimental diagnostics)

- h1.11 registered all three players on all three machines, but no game tick ran.
  Trace both script event submissions, matchmaking return, game and level entry
  and return. Keep h1.11 scheduling and registration. Online test pending.

## v0.14-h1.11 - 2026-12-26 (experimental)

- Both guests accepted the host in h1.10, but all machines counted two players.
  In 3/4-player matchmaking, look up the first player of each peer by the key
  used at registration (2 * peer). Peer 2 previously collided with peer 1.
  Applies only to the verified session implementation. Online test pending.

## v0.14-h1.10 - 2026-12-26 (experimental)

- During three- and four-player matchmaking, let the periodic membership pump
  serve up to one ready packet per remote player. In both h1.9 runs the host
  queued sync and accept for machine 2 but only prepared packets for machine 1.
  Keep the original scheduler, readiness checks and timeout. Online test pending.

## v0.14-h1.9 - 2026-12-26 (experimental, diagnostic only)

- Trace membership sequence initialization and join acceptance during matchmaking.
  Compare enqueue, pre-serialization and incoming queues by local machine and sequence.
  The h1.8 timeout and player threshold are unchanged. Three-player play remains unverified.

## Unreleased - experimental Halo 1 branch (h1-experimental)

Not part of the Halo 2 beta: this branch is where Halo 1 support is being built. It is off by
default, and the Halo 2 behaviour is that of v0.14 beta.

- Build v0.14-h1.3: the first step of 4-player support, behind `h1_net4=1` (off by default; every
  player needs the same setting). The co-op glue's transport is replaced by an N-player one
  (`hq_h1_net.h`, `hq_h1_glue.h`): the host keeps every guest's input and shows the stock code one
  remote with the guests' combined flags; the record carries the actions of players 2 and 3 after
  the stock fields; the host sends every guest from the record that guest has not been sent yet;
  skins go to every other peer. With two players the new transport already does the work (the record
  then says that players 2 and 3 are absent), so two players can check it before three are let in.
  Nothing in the simulation is touched yet: the player count, the local player index and MCC's lobby
  cap still allow two players for Halo 1 (next step). A hook that fails to install, or an exception
  inside one, leaves the stock transport. Nine hooks in halo1.dll, each guarded by a byte signature;
  the self-test checks the logic on the stock formats (wire form of an action, side table, combined
  flags, what a guest is sent, who takes part) and the signatures against the game's halo1.dll.
  Also: the session block of the log is no longer repeated when a volatile membership field flips.
- Build v0.14-h1.4: fixes of v0.14-h1.3, which never ran in the game (three test rounds went to
  the stock transport). Its build check compared three signature rows that hold addresses with the
  bytes of the file; the loader moves such addresses with the image, so the check refused on every
  machine (`halo1 net4: NOT installed - "record factory" differs`). The rows are marked now and
  the check against the running game moves them too. Two more faults found by reading the hooks
  against the decompiled stock code: the host wrote the side table entry of a record after the
  stock builder had already handed the record to the resender and so to the encoding (the first
  transmission of every record went out without the actions of players 2 and 3), and a guest sent
  its skins to the other guests instead of the host. Also: the guest a message came from is read
  as the int the engine passes, and with one guest it is that guest whatever the argument says.
  The self-test now maps the real halo1.dll at another base with the relocations applied, runs
  the installer on it (nine hooks on the real prologue bytes) and drives the hooks' bodies with a
  mock of the stock functions for two, three and four players; it fails with either of the two
  faults put back.
- Build v0.14-h1.5: after the first two-player test in which the transport ran (v0.14-h1.4). The
  game showed no fault, but the log did: the host's resender raised an access violation 2.3 s
  into the session and the safety net kept the host on the stock transport for the rest of it,
  and for three seconds after the first input from the guest arrived no packet of the host
  reached the guest (H1's own "connection interrupted" warning came up; then the stock resender
  delivered the backlog at once). Found by reading the hooks against the decompiled engine
  again: the dispatcher copied a guest's input back after the stock code had read it, but as
  0x5C bytes - the engine allocates 0x58 for it, so four bytes of the next heap block were
  overwritten each time (twice in that session, right before both symptoms). Fixed. Not found:
  why the packets stopped; the mechanics of the resender match the stock one for two players
  (same gate, same flush, same packet per pass), so the build now writes what the engine's
  channel to the other player looks like ten times a second (connection state, send window, the
  time since the last packet left and arrived, how often the gate refused and why) and, when a
  hook faults, where it happened and at which step. The log line is no longer written at every
  poll (~500 a second in that test). Also: retransmissions go to the records sent longest ago
  first, with the stamp in the stock field (+0x68), as the stock resender does; the gate gets the
  guest's machine index and the packet mask its peer index (the same with two players).
  The self-test checks the retransmission order, the stamps, the gate counters, the log line and
  a fault raised inside the resender (caught, named, transport off for the session).
- Build v0.14-h1.6: after the first clean two-player test (v0.14-h1.5, 2026-12-24: the transport
  ran the whole session on both machines - the host sent 4816 records and took 55,000 inputs of
  the guest, the guest decoded every record; no exception, no warning). Two defects found in the
  logs of the attempts before it, when the second machine took more than fifteen seconds to load
  the level. (1) The engine's gate answers in the LOW BYTE of its register; v0.14-h1.5 read the
  whole register, so a closed gate (the send window full: 32 packets unconfirmed) looked open and
  the resender went on "sending" - 2700 copies of the same two records went into the engine's
  reliable queue in twelve seconds while nothing left. The stock resender stops at a closed gate;
  so does the mod's now, and a record the pass could not send stays never sent. (2) The link line
  of a guest said "unknown" all session: the mod looked the host's channel up by "the host
  machine" of the membership, where the engine's own RAW sender hands the gate another index
  (1 minus the peer in the local machine's record). The line now also says where a lookup that
  cannot tell stopped. The self-test's mock gate leaves garbage above the byte as the engine's
  does, and its world has the transport's tables; it fails with the whole-register read put back.
- Build v0.14-h1.7: three players in the Halo CE campaign. The first build for it: nothing in it has
  run in the game with three yet. The transport, confirmed with two players on 2026-12-24, is made
  right for three and four. (1) The engine's gate, its table M+0x58 and the dispatcher's sender
  argument all speak of PEERS - the host numbers them as machines join - not of the membership's
  record indices; the two agree with two players only, and v0.14-h1.6 and before handed the gate the
  record. On a host every guest's connection lives in the host's own transport channel, so the
  stock receive pump and flush serve any number of guests as they are. (2) Two call addresses the
  send wrapper keyed on had been swapped since v0.14-h1.3: with two players every mask came out
  right by accident, but the host's skins never reached guests 2 and 3. The three calls are
  checked as calls now (kH1Calls), at install and in the self-test. (3) The stock RAW sender asks
  the gate for "1 minus own peer", which is not the host for guests 2 and 3: a hook at the gate's
  entry hands it peer 0. The engine: right after the stock session setup (a hook at FUN_1804150f0)
  the player count is the number of MCC's members (stock: 2) and the role is the local machine's
  own peer (stock: a boolean). The engine gives the local user to the player whose index is the
  role, so player p is peer p, as the record's action slots are; the stock code asks "host?",
  "client?" or "networked?" everywhere else. The tick repeats it when a guest's own peer was not
  known at that moment. On the host the peer the stock builder and merge look at (the clientID of
  the last MCC member) is pointed at a guest that is in when it names nobody. MCC's shell: the
  three campaign checks let Halo CE take the 4-player path (the jump after the patched game id
  compare, jbe to jl), applied only once the Halo 1 transport is in; the kit's careerdb.xml has
  Halo1 Campaign MaxPlayers="4". The log names the link by peer and prints the engine's
  player/user table when it changes. The self-test plays every game in two layouts of the records
  (record = peer, and as the engine does it) and fails with the record index put back, the old
  boolean role, the untouched stock peer or a moved jump.
- Build v0.14-h1.8: after the first test with three players (v0.14-h1.7, 2026-12-25: two runs, the
  user hosting). The lobby took the third player and the loading screen showed three on every
  machine, the transport ran clean between the host and guest 1 - and guest 2 never got into the
  game: its engine connected to the host (the host's membership showed the third machine joined
  1-2.4 s after the host's game began) but never started a game of its own; the screen stayed at the
  end of the loading with the menu's sounds. When the host left, every machine hung until the
  process was killed. Found in the engine: FUN_180065f70 (the script's ExternalPerformMatchmake)
  polls the session for at most 20 s, puts a player in for every peer whose record is joined, and
  starts the game as soon as the session knows two (`cmp dword [rdi+128h],2; jge`) - the stock game
  has nobody else to wait for. So the host began with the one guest that had connected, and the
  second joined a game that was running. (1) A hook at FUN_180065f70 writes MCC's player count (the
  launch parameters' +0xE8, 2..4) in place of the 2 before the stock code runs; the stock 20 s limit
  stays. (2) The log gets the launch: a line a second from the moment MCC's parameters say a game is
  coming (the engine's launch state machine, MCC's player count, the session as the MCC binding
  knows it before the game start, the machines and their peers), and six trace hooks that only write
  lines - MCC's events, a machine accepted, the count of players in the game, the session made or
  joined, its announcements. Not yet known: whether the third machine's engine starts its game once
  the host waits, and whether MCC passes three players to the Halo CE engine at all (the line says);
  the hang at leaving is assumed to follow from the third engine never starting. The self-test checks
  the threshold, the byte the hook writes (and writes again when the engine's code is fresh), the
  launch line with the session found through the binding, and every trace hook's line; it fails with
  the threshold fixed at two, the write left out, the binding lookup disabled or a trace hook muted.
- Build v0.14-h1.2: logging only, after the first two-player test. The membership of the engine
  session is now read through the pointer at session+0x30 (the first build read it inline and
  logged garbage), the members of MCC's session come from the engine session itself, and the
  guessed player and user tables are no longer logged. New in the log: the first bytes of every
  session member object (to locate its `clientID`) and the state of the graphics-mode switch
  (on screen, wanted, and the four conditions that make the engine force classic graphics). The
  watch that was called `remote_idx` was in fact the role flag; it is `role` now, and `remote_idx`
  is the real one.
- Build v0.14-h1.1: logging only. The option `h1_log=1` writes the state of Halo 1's co-op glue to
  the log (role, session membership, player and user tables, record counters). Nothing in halo1.dll
  is patched or hooked. The self-test compares the Halo 1 byte signatures with the game's
  halo1.dll (fourth argument) and runs the reader on a made-up image of the engine's globals.

## v0.14 beta — 2026-12-19

First public beta. Tested with three players through the whole Halo 2 campaign.

- Three-player online co-op works end to end: level start, gameplay, deaths and respawns,
  the all-dead checkpoint reload, vehicles, level changes, Save & Quit.
- Fix: v0.13 crashed the host right after a level loaded (an engine hook copied five bytes of a
  six-byte instruction sequence; the trampoline jumped into the middle of an instruction). The hook
  table now copies six bytes, and a hook is refused unless its copy consists of whole instructions.
- Fix: the control blocks of players 3 and 4 were stored under the record number on the guests and
  looked up by the snapshot number, so they never reached the game tick. Everything is keyed by the
  snapshot number now.
- The host's own snapshots are no longer counted as "without a copy" in the log.

Known issue: after the final cutscenes the lobby is disbanded with a "connection interrupted"
message (the engine treats the end-of-game transition as a lost link). Nothing is lost at that
point; form the lobby again.

## v0.13 — 2026-12-19 (not published)

Carries the state of players 3 and 4 and the tick's events to every guest. Never worked in a real
game because of the two defects fixed in v0.14.

## v0.12 — 2026-12-19 (not published)

The MCC shell let three players into a campaign lobby and start the level, but the game froze at
the start: every update sent to the guests failed their checks. Added the switch
`h2_big_sync` for oversized messages, which turned out not to be the cause.

## v0.11 — 2026-12-13 (not published)

Receive-path tracing to find why a joiner's engine stopped reading the host's stream with a third
player on the board.

## v0.8 – v0.10 — 2026-12-11 … 2026-12-13 (not published)

First online tests with two machines: a clean two-player session works, including Save & Quit.
The offset table with a self-test against the real game files.

## v0.1 – v0.7 — 2026-12-11 (not published)

The proxy DLL, the two engine patches, the log, and the Save & Quit fix `h2_quit_to_mcc`.
