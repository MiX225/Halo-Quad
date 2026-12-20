# Changelog

## Unreleased - experimental Halo 1 branch (h1-experimental)

Not part of the Halo 2 beta: this branch is where Halo 1 support is being built. It is off by
default, and the Halo 2 behaviour is that of v0.14 beta.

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
