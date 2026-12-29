// hq_h1_offsets.h - every place in halo1.dll (Halo: CE Anniversary in MCC 1.3528, build tag
// 2025.08.16.178512.1) that the Halo 1 code of HaloQuad relies on: the data the log reads, the
// byte signatures that identify the build, and later the hooks. All values are RVAs from the image
// base 0x180000000. EXPERIMENTAL: this table exists on the h1-experimental branch only.
//
// How the stock online coop works (decoded 2026-12-20): the host builds one record per tick with
// the actions of players 0 and 1 and sends it to the client as the engine event MSG_DET_INPUT;
// the client answers with MSG_RAW_INPUT (its own action and the acknowledgements of the records).
// The engine itself has room for four players: the simulation gets four action slots and a mask.
#pragma once
#include <stdint.h>
#include <string.h>

// ---- data read by the log
#define H1_PLAYER_COUNT    0x01B7B910   // u16: players the engine simulates (stock online coop: 2)
#define H1_IS_CLIENT       0x01B7B4AC   // i32: -1 no coop session, 0 host, 1 client
#define H1_NET_STATE       0x02E3B460   // i32: state of the glue (0xC..0xF = markers pushed as control records)
#define H1_SESSION         0x02E3B478   // -> engine session S (0 = none); S+0x30 = POINTER to the membership M
#define H1_MCC_SESSION     0x02E3CE50   // -> +0x10 -> pointer to the same S (checked 2026-12-20 in FUN_180067ab0)
#define H1_REMOTE_PEER     0x01BE96FC   // i32: the one peer the glue talks to: host = "clientID" of the last MCC
                                        //   member (1 with two players); client = 0 (the host)
#define H1S_MEMBERS        0x120        // in S: -> array of 0x10-byte entries {+0 ?, +8 member object}
#define H1S_MEMBER_SIZE    0x10
#define H1_EV_RAW          0x01B7AA54   // i32: engine event index of MSG_RAW_INPUT
#define H1_EV_DET          0x01B7AA68   // i32: ... of MSG_DET_INPUT
#define H1_EV_SKINS        0x01B7AA6C   // i32: ... of MSG_SKINS_DATA
#define H1_JOURNAL_MODE    0x01B7B630   // u8: 1 = the input journal is used (static in this build)
#define H1_GLUE_OBJECT     0x02E3B990   // -> an object of the glue (byte +0x20 cleared when the session starts)
#define H1_MCC_IFACE       0x02E3B9A0   // -> MCC's interface object (0 = not under MCC)
#define H1_USER_GLOBALS    0x02EA2D90   // UNVERIFIED layout (the log read garbage here on 2026-12-20): player -> user
                                        //   at +4+4p, user -> player at +0xB8+4u (-1 = none)
#define H1_PLAYERS         0x01C40480   // pointer to the player array: count +0x20 (u16), index stride +0x22 (u16), data
                                        //   offset +0x34 (i32, from the array object); records of 0xC20 bytes, one
                                        //   per player: skin +0xAE (0xF bytes) - as the stock coop tick reads it
                                        //   (FUN_180056770, 2026-12-22); owner +0x1A, index +0x1B not checked
#define H1_PLAYER_SIZE     0xC20
#define H1_INPUT_FLAGS     0x02B31C10   // byte +0 input on, +1 .., +2 shared block; user states at +4+4u
#define H1_GAME_STATE      0x02B236E0   // i32
#define H1_TICK_TIMES      0x02E9FD68   // -> +0xC tick counter
#define H1_START_FLAG      0x02B2101B   // u8: the other player has started (host side)
#define H1_RAW_STATE       0x01BA3A00   // 0x58 bytes: the latest RAW input; flags +0x38, +0x39; seq +0x60
#define H1_IN_QUEUE 0x01BA39D8 // pointer to full records before pop
#define H1_IN_QUEUE_COUNT  0x01BA39E0   // i32: records ready for the simulation (client)
#define H1_OUT_QUEUE_COUNT 0x01BA39F0   // i32: records without an acknowledgement (host)
#define H1_DET_SEQ         0x01BA39F8   // i32: records built (host) / records consumed = its acknowledgement (client)
#define H1_DET_FRAME       0x01B7AA70   // i32: next record NUMBER (host) / next expected record number (client);
                                        //   a record is 0x6C bytes: two actions, +0x60 marker (0 = data, 0xC..0xF
                                        //   = control), +0x64 number, +0x68 send time (not sent)
#define H1_RAW_SEQ         0x02E3B474   // i32: RAW inputs sent (client; about 60 per second, stays 0 on the host)
#define H1_STORE_COUNT     0x02B04E40   // i32: records received out of order (client)
#define H1_FRAME_DEBT 0x02E3B46C // signed carry subtracted from the next ready count in 0x56a9d
#define H1_BUFFERED        0x02E9FDE0   // i32: frames buffered (client; steers its tick rate)
#define H1_SKINS_HAVE      0x01BE96F7   // u8: the other player's skins were received
#define H1_SKINS_SEND      0x01BE96F8   // u8: own skins are to be sent
#define H1_REC_COUNTER     0x02E3B480   // i32
#define H1_SPLITSCREEN     0x02E3B821   // u8

// membership M = *(S+0x30), a pointer
#define H1M_LOCAL          0x30         // i32: local machine
#define H1M_HOST           0x34         // i32: host machine
#define H1M_MACHINES       0x48         // -> machine records of 0x118 bytes: flags +0 (bit0 valid,
                                        //    bit1 joined), peer index +8
#define H1M_MACHINE_SIZE   0x118
#define H1M_COUNT          0x50         // i32
#define H1M_PEER_MACHINE   0x58         // i32[32]: machine (record) index of a PEER, by the peer's index (-1 = none).
                                        //   The host gives the peers their indices when they join (FUN_1801d33b0:
                                        //   the first free slot, the host is 0), so a peer's record is not always
                                        //   its own index: with two players it is, on a guest the host's record is 0
                                        //   and its own is 1 whatever its peer is
#define H1M_JOINER         0x138        // i32: machine being joined (-1)
#define H1MCC_MEMBER_COUNT 0x128       // in S: i32 count of the member array at S+0x120 - the players the session
                                        //   KNOWS: FUN_180065f70 (below) puts one in for every peer whose record
                                        //   is joined, and starts the game as soon as there are two of them
#define H1_PARAMS         0x02B406C0   // MCC's launch parameters as the engine keeps them (FUN_1800939d0 copies the
                                        //   whole block of 0x2BF30 bytes there when MCC starts a game; the layout
                                        //   is Halo 2's, see hq_offsets.h): +0 flags (bit 3 = a game with other
                                        //   machines), +0xC start kind
#define H1P_PLAYERS       0xE8         //   i32: players MCC put in the game (1 = alone; FUN_180b26d3c and
                                        //   FUN_180b26b6c: "more than one" is what makes the launch wait, state 8)
#define H1P_ENTRY_COUNT   0x2F0        //   i32: entries at +0xF0 (16 of 0x20 bytes, an id at +0)
#define H1P_LOCAL_ID      0x2F4        //   i32: this machine's entry (-1)
#define H1_LAUNCH_STATE   0x02EA32F0   // i32: the engine's launch state machine (FUN_180b27184, every frame):
                                        //   0 -> 1 (squad start mode) -> 2 -> host 4 / joiner 6 -> 8 = wait until
                                        //   the game has as many players as MCC said (45 s) -> 0xB = wait until
                                        //   in the game -> 0xC; 9 = alone. MCC is told at every step
                                        //   (halo1+0xB8 of its interface: codes 1..4)
#define H1_LAUNCH_TIMER   0x01B7D6DC   // i32: timeGetTime of the last change of that state

// ---- the engine's channel to one machine, read-only (for the log; decoded 2026-12-23 from the
// resender's gate FUN_1801d15b0 and the network update FUN_1803f2740). The machine records above are
// the engine's channels; M+0x58[peer] is the index of a peer's channel there. The transport
// T keeps the connections, and every connection one transport channel with a send window.
// T's own "channels" (array at *T, 0x58 bytes each, count at T+8) are endpoints of one address: the
// local machine opens one for its own address when the session starts (FUN_1801cd430 -> M+0x120), a
// guest one for the host's (FUN_1801cd710). On the host every guest's connection lives in the host's
// own channel (FUN_1801ce8f0 / FUN_1801d2e20 create it there), so the receive pump FUN_1801cde20, the
// FUN_1801d13f0 selects one ready peer per call. The launch pump needs extra calls for 3+ players.
#define H1M_CHANNELS       0x48         // -> the channel records (the same array as H1M_MACHINES)
#define H1M_CHAN_OF        0x58         // i32[32]: channel (record) index of a peer, by peer (-1 = none)
#define H1M_TRANSPORT      0x118        // -> T
#define H1M_CURRENT        0x120        // i32: T's channel the session works with (see above)
#define H1C_CONN           0x4C         // in a channel record: i32 connection index in T
#define H1T_TCHANNELS      0x10         // T: -> transport channel records of 0x118 bytes
#define H1T_CONNS          0x20         // T: -> connection records of 0x38 bytes
#define H1K_CHAN           0x08         // in a connection record: i32 index of its channel in T
#define H1T_STREAMS        0x38         // T: -> stream records of 0xD0 bytes (count at T+0x40)
#define H1K_FLAGS          0x00         // in a connection record: byte, bit 0 = valid
#define H1K_STATE          0x04         // i32: 2 = established (the gate insists on it)
#define H1K_TCHANNEL       0x0C         // i32: its transport channel index
#define H1X_SEQ            0x74         // in a transport channel record: u8 next packet number
#define H1X_ACKED          0x88         // u8 last packet number the peer confirmed; the gate lets a
                                        //   packet through while (i8)(seq - acked) < 0x20
#define H1X_STREAM         0x30         // i32 stream index (-1 = none)
#define H1S_FLAGS          0x00         // in a stream record: byte
#define H1S_LAST_TX        0x78         // u16 low word of GetTickCount: the last packet handed to
#define H1S_LAST_RX        0x7A         //   the platform / received from it. H1's own "connection
                                        //   interrupted" warning comes up a second after the latter

// ---- graphics (decoded 2026-12-20 from the per-frame function around halo1+0x8A461..0x8AC41):
// every frame the engine asks the script function CONFIG.LegacyMode for the target mode, then forces
// classic when ANY of gfxObject != 0, gfxForceByte != 0, gfxMapValue == 0x261 or bit 2 of gfxMapFlags;
// when the target differs from gfxShown it stores the new mode in gfxWanted and halo1+0x87160 applies it.
#define H1_GFX_SHOWN       0x01B7AA84   // i32: Anniversary graphics are on screen (0 = classic)
#define H1_GFX_WANTED      0x01B7AAB4   // i32: mode to switch to (1 = Anniversary)
#define H1_GFX_OBJECT      0x02E9F820   // pointer: non-zero forces classic
#define H1_GFX_FORCE_BYTE  0x02B22732   // u8: non-zero forces classic
#define H1_GFX_MAP_VALUE   0x02B22748   // i32: 0x261 forces classic
#define H1_GFX_MAP_FLAGS   0x02B227AC   // i32: bit 2 forces classic

// ---- the N-player transport (hq_h1_net.h, hq_h1_glue.h). What the stock functions are:
//   dispatcher FUN_1800554b0(sink, arg2, event index, -, holder): host: a RAW input becomes "the
//     remote's" state at sink+0x30 and prunes the record queue at sink+0x18; client: MSG_DET_INPUT
//     goes into the in-order store. holder = {+0 storage, +8 type object}. The stock code never reads
//     arg2; its low int is the +0x20 of the delivery record (FUN_1803e92e0), which FUN_1801cf2f0
//     fills with the sender channel's +8 - the SENDER'S PEER (the log of 2026-12-24: 1 for every RAW
//     input of the one guest; the 2026-12-23 note that it is never 0..2 was wrong)
//   record build FUN_180ab14e0(blob+0xC): two wire-form actions from the blob's slots 0 and 1 ->
//     FUN_1800571e0: a 0x6C record {number = DAT_181b7aa70++} into the queue at 0x01BA39E8
//   encode FUN_180057e00 / decode FUN_180057d50 (type, {storage}, bits): action 0, action 1,
//     15-bit marker, 32-bit number; an action is a fixed 328-bit field list (FUN_180054510 /
//     FUN_180054790); the engine's bit streams grow on their own
//   resender FUN_180055f60: once between two calls of the tick (DAT_182e3b45c; the tick runs once a
//     FRAME - 225 a second on the test machine of 2026-12-24 while the host waited for a guest - so
//     the guard, not a timer, is what limits it): up to three records sent longest ago (by +0x68),
//     each in its own event, to the one client; before them FUN_1801d15b0(membership, PEER index)
//     opens a packet and FUN_1801d1b90 sends it. The gate is asked ONCE per pass and answers in the
//     low byte of its register only (mov al,1 / xor al,al; the rest is left over from its last call):
//     0 - a closed gate (no connection, or 0x20 packets unconfirmed, when it sends an ack alone) -
//     ends the pass and nothing goes out. The gate takes a PEER: the record M+0x58[peer], its
//     connection and the connection's stream (v0.14-h1.6 and earlier handed it a record index, which
//     is the same number with two players only). M+0x120 it uses for one field of its own channel,
//     where on a host every guest's connection lives. A packet only takes an event at once when the
//     open packet is for a channel the event's mask names; otherwise the event goes into the reliable
//     queue (FUN_1801d03a0) and leaves with the next packet built for that channel
//   RAW sender FUN_180056420 (a guest only): hands the gate 1 - the peer of the record M+0x30 (the
//     local machine's), i.e. peer 0 = the host for the stock game's one guest, but -1 for a guest of
//     peer 2 and -2 for peer 3 - the hook at the gate's entry puts 0 there. The link to a guest's
//     host is peer 0 too
//   tick FUN_180056770: clears the resender's guard, copies the remote state into the remote action,
//     pushes control records, sends the skins once (1 << (1 - own peer)), applies received skins to
//     player 1 - is_client
//   engine send FUN_1801cfe60(channel = *(S+0x88), peer mask, event id, {storage, type}); a mask
//     bit is a channel's +8, i.e. a peer index
#define H1N_DISPATCH      0x0554B0
#define H1N_BUILD          0x0AB14E0
#define H1N_ENCODE         0x057E00
#define H1N_DECODE         0x057D50
#define H1N_POP            0x057100   // FUN_180057100(dest): takes the head record of the in-queue
#define H1N_RESEND         0x055F60
#define H1N_TICK           0x056770
#define H1N_SEND           0x01CFE60
#define H1N_MERGE          0x0AB1324   // FUN_180ab1324(blob+0xC, &mask): fills slots 0..1
#define H1N_MERGE_CALL     0x0C86018   // `lea rcx,[rsi+0Ch]; call FUN_180ab1324` in the simulation
#define H1N_MERGE_AFTER    0x0C86021   // the instruction after that call
#define H1N_ACTION_ENC     0x054510   // (wire action, bits)
#define H1N_ACTION_DEC     0x054790   // (wire action, bits)
#define H1N_BITS_WRITE     0x054140   // (bits, value, count)
#define H1N_BITS_READ      0x054210   // (bits, u32* out, count)
#define H1N_GATE           0x01D15B0
#define H1N_FLUSH          0x01D1B90
#define H1N_ERASE          0x058CA0   // (queue {data, count}, index, how many)
#define H1N_TYPE_REC       0x01BA39B8   // type objects: +0 vtable; vtable[0] = new storage,
#define H1N_TYPE_RAW       0x01BA3A58   //   [3] = free (type, &storage), [7] = storage (type, holder)
#define H1N_TYPE_SKINS     0x01BA3A68
#define H1N_PAYLOAD_GET    0x0577B0   // `mov rax,[rdx]; ret`: what all three vtables keep in slot 7
#define H1N_OUT_QUEUE      0x01BA39E8   // host: {+0 data, +8 count, +0xC capacity} of 0x6C records
#define H1N_OUT_BASE       0x01BA3A34   // i32: +0x34 of the remote's last RAW input = the records it consumed,
                                        //   less one (sink+0x64): FLOW_OK = own built - this < 0x40
#define H1N_FLOW_FLAG      0x02E3B45C   // u8: the resender ran since the tick cleared it
#define H1N_FLOW_OK        0x02E3B468   // i32: the one client is less than 0x40 records behind (see OUT_BASE)
#define H1N_FLUSHED        0x01B7AC4C   // i32: the resender stores -1 after every flush
#define H1N_EVENT_TABLE    0x02ED9988   // -> table; event id of index e at +8 + e*0x10
#define H1N_SEND_RET_RAW   0x05671D   // where FUN_180056420 (the RAW sender) returns to after FUN_1801cfe60
#define H1N_SEND_RET_SKINS 0x056ECA   // ... the tick's skins send (in FUN_180056770's code)
#define H1N_GATE_RET_RAW   0x0566E1   // where FUN_180056420 returns to after FUN_1801d15b0
#define H1N_SKINS_DATA     0x01BE96E8   // 0xF bytes: the skins of MSG_SKINS_DATA (stock: the other player's)
#define H1N_SESSION_FIX    0x04150F0   // FUN_1804150f0: the first call after FUN_180067ab0 stored the role as a
                                      //   boolean (0 host, 1 client) and "2 players" (halo1+0x67ECD, +0x67FDD);
                                      //   its only caller. The hook lets the stock branches run with the boolean
                                      //   and changes the two values in front of it
#define H1_USER_PLAYER     0x04        // in the table at H1_USER_GLOBALS (DAT_182ea2d90): player -> user, -1 = none
                                      //   (FUN_180a997b8 reads it for players 0..3 every frame)
#define H1_PLAYER_OF_USER  0xB8        //   ... and user -> player, -1 = none (FUN_1800683e0, FUN_180ad0720)
#define H1M_REMOTE_JOINED  0x02        // bit 1 of a record's flags: the machine has joined (FUN_180055e70)
#define H1N_INIT_WRAP_RET 0x66662  // ExternalPerformMatchmake prepares the session argument for Init
#define H1N_LOOKUP_RET    0x66512  // ExternalPerformMatchmake, immediately after the player check
#define H1N_REGISTER      0x3F31B0 // session vtable +0xb0 forwards the peer to +0x110
#define H1N_REGISTER_PAIR 0x3F3750 // stores the first local player under peer * 2
#define H1N_READY_RET 0x3F29F9  // periodic membership pump, immediately after call to 1d13f0
#define H1N_MATCHMAKE      0x065F70   // FUN_180065f70 = the script's ExternalPerformMatchmake(map): every 30 ms
                                      //   for at most 20 s it pumps the network and puts a player into the
                                      //   session (S+0x120, count S+0x128 - the host is 0) for every peer whose
                                      //   record is joined; the game starts as soon as the count is at least 2 -
                                      //   the stock game has nobody else to wait for. After 20 s it starts anyway.
                                      //   The hook sets the threshold to MCC's player count before the stock code
                                      //   runs (the first test with three players, 2026-12-25: the host started
                                      //   with the one guest that had connected, the second joined 2.4 s later
                                      //   to a game that was running, and never started its own)
#define H1N_START_COUNT    0x0664C2   // the "2" of `cmp dword ptr [rdi+128h],2; jge` in FUN_180065f70

// ---- code and data signatures: the first eight bytes at the address. Any mismatch means another
// build: the Halo 1 code of the mod must then stay off. Code rows are the functions the N-player
// glue will hook (names in braces = what they do in the stock game).
// A row that holds an ADDRESS inside the image (va = 1) does not read the same in the running game:
// the loader moves such values with the image, and halo1.dll never loads at 180000000 (ASLR - the
// log shows bases like 00007FFF3F2D0000). The check against the running game therefore has to move
// them too (H1SigDiff); against the file on disk they stay as they are (the self-test).
struct H1Sig {
    const char* what;
    uint32_t rva;
    uint8_t bytes[8];
    uint8_t va;                 // 1 = the bytes are an address inside the image
};
#define H1_STREAM_POLL 0x23b2f0   // state 5: stock keepalive and 15 second inactivity check
#define H1_STREAM_CLOCK 0x1751a88 // timeGetTime import used by that check
#define H1_START_CALL 0xad436c
#define H1_START_PICK 0xad39ac
#define H1_MOVE 0xbb5d88
#define H1_ADD_PILL 0xbb8210
#define H1_BIPED_PILL_RET 0xb923f9
#define H1_PLAYER_FOR_UNIT 0xad2078
#define H1_MULTIPLAYER_ENGINE 0x2e9f820
#define H1_SCENARIO 0x1c55c78
static const H1Sig kH1Sigs[] = {
    {"start selection", H1_START_PICK, {0x48,0x8b,0xc4,0x48,0x89,0x58,0x08,0x48}},
    {"biped movement", H1_MOVE, {0x48,0x8b,0xc4,0x48,0x89,0x58,0x10,0x48}},
    {"add pill", H1_ADD_PILL, {0x48,0x8b,0xc4,0x48,0x89,0x58,0x08,0x48}},
    {"stream poll", H1_STREAM_POLL, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74}},
    {"stream clock", 0x23b310, {0xff,0x15,0x72,0x67,0x51,0x01,0xb9,0xf4}},
    {"stream RX limit", 0x23b337, {0x41,0xb9,0x98,0x3a,0,0,0x66,0x2b}},
    {"stream RX check", 0x23b33f, {0x43,0x1a,0x66,0x41,0x3b,0xc1,0x7e,0x25}},
    {"stream control", 0x237715, {0x48,0x8d,0x4b,0x60,0x48,0x8d,0x95,0x40}},
    {"unit owner", H1_PLAYER_FOR_UNIT, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74}},
    {"biped pill call", H1_BIPED_PILL_RET-5, {0xe8,0x17,0x5e,0x02,0,0x44,0x8b,0x4d}},
    {"choose start call", H1_START_CALL, {0xe8,0x3b,0xf6,0xff,0xff,0x45,0x33,0xdb}},
    {"player count = 2",   0x067FD2, {0xb8, 0x02, 0x00, 0x00, 0x00, 0x88, 0x15, 0x44}},   // mov eax,2
    {"is_client store",    0x067ECD, {0x44, 0x89, 0x3d, 0xd8, 0x35, 0xb1, 0x01, 0xc6}},
    {"event dispatcher",   0x0554B0, {0x4c, 0x8b, 0xdc, 0x55, 0x48, 0x81, 0xec, 0xa0}},   // FUN_1800554b0
    {"record build",       0x0571E0, {0x40, 0x53, 0x48, 0x81, 0xec, 0x90, 0x00, 0x00}},   // FUN_1800571e0
    {"merge actions",      0x0AB1324, {0x48, 0x89, 0x5c, 0x24, 0x18, 0x55, 0x56, 0x57}},   // FUN_180ab1324
    {"send wrapper",       0x0AB14E0, {0x40, 0x53, 0x48, 0x81, 0xec, 0x90, 0x00, 0x00}},   // FUN_180ab14e0
    {"record encode",      0x057E00, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83}},   // FUN_180057e00
    {"record decode",      0x057D50, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83}},   // FUN_180057d50
    {"resender",           0x055F60, {0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55}},   // FUN_180055f60
    {"raw input sender",   0x056420, {0x4c, 0x8b, 0xdc, 0x57, 0x48, 0x83, 0xec, 0x40}},   // FUN_180056420
    {"coop tick",          0x056770, {0x48, 0x8b, 0xc4, 0x57, 0x41, 0x54, 0x41, 0x55}},   // FUN_180056770
    {"host send",          0x0B7D510, {0x80, 0x3d, 0x19, 0xe1, 0xff, 0x00, 0x00, 0x74}},   // FUN_180b7d510
    {"action encode",      0x054510, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x7c}},   // FUN_180054510
    {"engine event send",  0x01CFE60, {0x48, 0x8b, 0xc4, 0x55, 0x57, 0x41, 0x55, 0x41}},   // FUN_1801cfe60
    {"payload pointer",    0x0577B0, {0x48, 0x8b, 0x02, 0xc3, 0xcc, 0xcc, 0xcc, 0xcc}},   // FUN_1800577b0
    {"record factory",     0x1BA39B8, {0x00, 0xe9, 0x7e, 0x81, 0x01, 0x00, 0x00, 0x00}, 1},   // -> vtable 0x1817EE900
    {"event name RAW",     0x17EE718, {0x4d, 0x53, 0x47, 0x5f, 0x52, 0x41, 0x57, 0x5f}},   // "MSG_RAW_"
    {"event name DET",     0x17EE728, {0x4d, 0x53, 0x47, 0x5f, 0x44, 0x45, 0x54, 0x5f}},   // "MSG_DET_"
    {"journal mode = 1",   0x1B7B630, {0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00}},
    // the N-player transport
    {"action decode",      0x054790, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74}},   // FUN_180054790
    {"bits write",         0x054140, {0x48, 0x83, 0xec, 0x28, 0x45, 0x8b, 0xd0, 0x4c}},   // FUN_180054140
    {"bits read",          0x054210, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74}},   // FUN_180054210
    {"record pop",         0x057100, {0x40, 0x53, 0x48, 0x81, 0xec, 0xa0, 0x00, 0x00}},   // FUN_180057100
    {"queue erase",        0x058CA0, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83}},   // FUN_180058ca0
    {"send gate",          0x01D15B0, {0x48, 0x89, 0x5c, 0x24, 0x18, 0x48, 0x89, 0x6c}},   // FUN_1801d15b0
    {"flush",              0x01D1B90, {0x48, 0x8b, 0xc4, 0x56, 0x57, 0x41, 0x54, 0x41}},   // FUN_1801d1b90
    {"session start",      0x04150F0, {0x40, 0x53, 0x48, 0x83, 0xec, 0x30, 0x48, 0xc7}},   // FUN_1804150f0
    {"raw type vtable",    0x1BA3A58, {0x18, 0xe8, 0x7e, 0x81, 0x01, 0x00, 0x00, 0x00}, 1},   // -> vtable 0x1817EE818
    {"skins type vtable",  0x1BA3A68, {0x08, 0xea, 0x7e, 0x81, 0x01, 0x00, 0x00, 0x00}, 1},   // -> vtable 0x1817eea08
    // the start of the game and the launch tracing
    {"matchmake",          0x065F70, {0x48, 0x8b, 0xc4, 0x55, 0x41, 0x54, 0x41, 0x55}},   // FUN_180065f70
    {"start at two",       0x0664BC, {0x83, 0xbf, 0x28, 0x01, 0x00, 0x00, 0x02, 0x0f}},   // cmp [rdi+128h],2; jge
    {"mcc events",         0x093CE0, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74}},   // FUN_180093ce0
    {"join accepted",      0x01D33B0, {0x4c, 0x89, 0x44, 0x24, 0x18, 0x55, 0x56, 0x57}},   // FUN_1801d33b0
    {"players in game",    0x0BE9448, {0x4c, 0x8b, 0xdc, 0x48, 0x83, 0xec, 0x68, 0x33}},   // FUN_180be9448
    {"session join",       0x226BE0, {0x48, 0x8b, 0xc4, 0x55, 0x57, 0x41, 0x54, 0x41}},   // FUN_180226be0
    {"session host",       0x226FD0, {0x40, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0xc7}},   // FUN_180226fd0
    {"session announce",   0x227ED0, {0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41}},   // FUN_180227ed0
    {"frame debt", 0x056A9D, {0x2b,0x0d,0xc9,0x49,0xde,0x02,0x89,0x0d}},
};
#define H1_SIG_COUNT (sizeof(kH1Sigs) / sizeof(kH1Sigs[0]))

// ---- the three calls the transport keys on (_ReturnAddress() inside a hook tells them apart): at
// `call` lies `call rel32` to `target`, and `call + 5` is what the hook sees. Read off the callers
// of FUN_1801cfe60 and FUN_1801d15b0 on 2026-12-24. v0.14-h1.3 .. h1.6 had two of them wrong: the
// "RAW send" was the STOCK resender's send (1800562BA), the "skins send" the RAW sender's - with two
// players both masks came out right by accident, but the host's skins never reached guests 2 and 3.
struct H1Call {
    uint32_t call, target;
    const char* what;
};
static const H1Call kH1Calls[] = {
    {H1N_SEND_RET_RAW - 5,     H1N_SEND, "the RAW sender's send"},
    {H1N_SEND_RET_SKINS - 5,   H1N_SEND, "the tick's skins send"},
    {H1N_GATE_RET_RAW - 5,     H1N_GATE, "the RAW sender's call of the gate"},
};
#define H1_CALL_COUNT (sizeof(kH1Calls) / sizeof(kH1Calls[0]))

// The first row that is not such a call in the image loaded at `base` (NULL = every row is)
static inline const H1Call* H1CallDiff(const uint8_t* base) {
    for (size_t i = 0; i < H1_CALL_COUNT; ++i) {
        const H1Call& c = kH1Calls[i];
        if (base[c.call] != 0xE8) return &c;
        int32_t rel;
        memcpy(&rel, base + c.call + 1, 4);
        if ((int64_t)c.call + 5 + rel != (int64_t)c.target) return &c;
    }
    return NULL;
}

// The eight bytes a row has to show in the image loaded at `base`
static inline void H1SigExpected(const H1Sig& s, uint64_t base, uint8_t out[8]) {
    memcpy(out, s.bytes, 8);
    if (s.va) *(uint64_t*)out += base - 0x180000000ull;
}

// The first row that differs in the image loaded at `base` (NULL = every row matches)
static inline const H1Sig* H1SigDiff(const uint8_t* base) {
    for (size_t i = 0; i < H1_SIG_COUNT; ++i) {
        uint8_t want[8];
        H1SigExpected(kH1Sigs[i], (uint64_t)(uintptr_t)base, want);
        if (memcmp(base + kH1Sigs[i].rva, want, 8) != 0) return &kH1Sigs[i];
    }
    return NULL;
}

// ---- MCC-Win64-Shipping.exe: Halo CE's share of the shell's three campaign checks (see kMccPatches
// in hq_offsets.h: the byte they clear leaves "game <= 0?", so game 0 = Halo CE still takes the
// 2-player path and only Halo 2 gets the 4-player one). The jump is 0x76 (jbe: unsigned, so it is
// taken for 0); as 0x7C (jl) it is taken for a negative game id alone, which does not exist. Applied
// by H1LobbyInstall once the Halo 1 transport is in - never before: three players in a Halo CE
// campaign without it would hang at the first record. The signatures are the bytes with the game id
// compare already patched (0x00 where kMccPatches had 0x01).
struct H1MccPatch {
    uint32_t rva;        // of the jump
    uint8_t from, to;
    const uint8_t* sig;  // from rva - at: this build, the compare patched
    uint8_t n, at;
    const char* what;
};
static const uint8_t kH1MccSigDialog[6] = {0x41, 0x83, 0xFF, 0x00, 0x76, 0x1F};
static const uint8_t kH1MccSigStart[4] = {0x83, 0xFD, 0x00, 0x76};
static const uint8_t kH1MccSigLobby[14] = {0x83, 0xBB, 0x04, 0x02, 0x00, 0x00, 0x00, 0x89, 0x83,
                                           0x84, 0x25, 0x00, 0x00, 0x76};
static const H1MccPatch kH1MccPatches[] = {
    {0x4BAE17, 0x76, 0x7C, kH1MccSigDialog, sizeof(kH1MccSigDialog), 4, "mcc h1 lobby cap (dialog)"},
    {0x4B27C2, 0x76, 0x7C, kH1MccSigStart, sizeof(kH1MccSigStart), 3, "mcc h1 lobby cap (start)"},
    {0x513821, 0x76, 0x7C, kH1MccSigLobby, sizeof(kH1MccSigLobby), 13, "mcc h1 lobby cap (lobby)"},
};
#define H1_MCC_PATCH_COUNT (sizeof(kH1MccPatches) / sizeof(kH1MccPatches[0]))

// ---- the twelve places the transport hooks. n = bytes replaced = what the trampoline copies again:
// WHOLE INSTRUCTIONS ending where one ends, no RIP-relative operand (HqHookInstall checks it, the
// self-test too). bytes = the eight the file has there (the hook compares the first n).
// repl = replaced without calling the original: the merge call site, which the stub repeats itself.
struct H1nHook {
    uint32_t rva;
    uint8_t n;
    uint8_t bytes[8];
    bool repl;
    const char* what;
};
enum { H1NH_DISPATCH, H1NH_BUILD, H1NH_ENCODE, H1NH_DECODE, H1NH_POP, H1NH_TICK, H1NH_SEND, H1NH_RESEND, H1NH_MERGE,
       H1NH_GATE, H1NH_SESSION, H1NH_MATCHMAKE, H1NH_NEXT_READY, H1NH_PLAYER_LOOKUP, H1NH_WRAP_SESSION, H1NH_SCRIPT_COUNT };
static const H1nHook kH1nHooks[] = {
    {H1N_DISPATCH, 11, {0x4c, 0x8b, 0xdc, 0x55, 0x48, 0x81, 0xec, 0xa0}, false, "h1 dispatcher"},
    {H1N_BUILD,     9, {0x40, 0x53, 0x48, 0x81, 0xec, 0x90, 0x00, 0x00}, false, "h1 record build"},
    {H1N_ENCODE,    5, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83}, false, "h1 record encode"},
    {H1N_DECODE,    5, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83}, false, "h1 record decode"},
    {H1N_POP,       9, {0x40, 0x53, 0x48, 0x81, 0xec, 0xa0, 0x00, 0x00}, false, "h1 record pop"},
    {H1N_TICK,      6, {0x48, 0x8b, 0xc4, 0x57, 0x41, 0x54, 0x41, 0x55}, false, "h1 coop tick"},
    {H1N_SEND,      5, {0x48, 0x8b, 0xc4, 0x55, 0x57, 0x41, 0x55, 0x41}, false, "h1 engine send"},
    {H1N_RESEND,    6, {0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55}, false, "h1 resender"},
    {H1N_MERGE_CALL, 8, {0x48, 0x8d, 0x4e, 0x0c, 0xe8, 0x03, 0xb3, 0xe2}, true,  "h1 merge call"},
    {H1N_GATE,      5, {0x48, 0x89, 0x5c, 0x24, 0x18, 0x48, 0x89, 0x6c}, false, "h1 send gate"},
    {H1N_SESSION_FIX, 6, {0x40, 0x53, 0x48, 0x83, 0xec, 0x30, 0x48, 0xc7}, false, "h1 session start"},
    {H1N_MATCHMAKE, 6, {0x48, 0x8b, 0xc4, 0x55, 0x41, 0x54, 0x41, 0x55}, false, "h1 matchmake"},
    {0x1D13F0, 5, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c}, false, "h1 launch scheduler"},
    {0x3F3290, 9, {0x40,0x57,0x44,0x8b,0x81,0x28,0x01,0x00}, false, "h1 match player lookup"},
    {0x06AFE0, 5, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c}, false, "h1 campaign init session"},
    {0x064FC0, 6, {0x8b,0x81,0x28,0x01,0x00,0x00,0xc3,0xcc}, false, "h1 campaign mode count"},
};
#define H1N_HOOK_COUNT (sizeof(kH1nHooks) / sizeof(kH1nHooks[0]))

// ---- the launch trace (the log of 2026-12-25 could not tell why the third machine's engine never
// started its game): six hooks that only write lines and always call the stock code. Optional: one
// that does not go in costs its lines and nothing else.
#define H1N_MCC_EVENT     0x093CE0   // FUN_180093ce0(engine, code, argument): what MCC tells the engine
#define H1N_ACCEPT        0x01D33B0   // FUN_1801d33b0(membership, host machine, {int* entries, int count, int peer}):
                                     //   a machine is in: the entries are {record, peer} pairs
#define H1N_SQUAD         0x0BE9448   // FUN_180be9448(0, 0, 0, 0, &count): players the game has; launch state 8
                                     //   waits until it is MCC's number (FUN_180af261c)
#define H1N_JOIN          0x226BE0   // FUN_180226be0(session, ?, {int count; entries of 0x18 bytes}): a guest
                                     //   makes the membership with the host's record ("server" among the entries)
#define H1N_HOST          0x226FD0   // FUN_180226fd0(session, name, {int count; entries}, ?): the host makes it
#define H1N_ANNOUNCE      0x227ED0   // FUN_180227ed0(wrapper, session): FUN_180228460 calls it while the session
                                     //   knows fewer than two players
enum { H1NH_MCC_EVENT, H1NH_ACCEPT, H1NH_SQUAD, H1NH_JOIN, H1NH_HOST, H1NH_ANNOUNCE, H1NH_QUEUE, H1NH_INBOX, H1NH_PACK, H1NH_SCRIPT_EVENT, H1NH_GAME_ENTRY, H1NH_LEVEL_ENTRY };
struct H1nTrace {
    uint32_t rva;
    uint8_t n;
    uint8_t bytes[8];
    const char* what;
};
static const H1nTrace kH1nTrace[] = {
    {H1N_MCC_EVENT, 5, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74}, "h1 trace mcc events"},
    {H1N_ACCEPT,    5, {0x4c, 0x89, 0x44, 0x24, 0x18, 0x55, 0x56, 0x57}, "h1 trace join accepted"},
    {H1N_SQUAD,     7, {0x4c, 0x8b, 0xdc, 0x48, 0x83, 0xec, 0x68, 0x33}, "h1 trace players in game"},
    {H1N_JOIN,      5, {0x48, 0x8b, 0xc4, 0x55, 0x57, 0x41, 0x54, 0x41}, "h1 trace session join"},   // mov rax,rsp; push rbp; push rdi
    {H1N_HOST,      6, {0x40, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0xc7}, "h1 trace session host"},
    {H1N_ANNOUNCE,  5, {0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41}, "h1 trace session announce"},
    {0x1D03A0, 6, {0x48,0x8b,0xc4,0x55,0x41,0x54,0x41,0x55}, "h1 trace queue"},
    {0x1CF2F0, 5, {0x40,0x53,0x55,0x56,0x57,0x41,0x54,0x41}, "h1 trace inbox"},
    {0x1D17E0, 5, {0x48,0x8b,0xc4,0x55,0x57,0x41,0x54,0x41}, "h1 trace pack"},
    {0x189120, 5, {0x4c,0x89,0x44,0x24,0x18,0x89,0x54,0x24}, "h1 trace script event"},
    {0x067AB0, 5, {0x48,0x89,0x54,0x24,0x10,0x55,0x56,0x57}, "h1 trace game entry"},
    {0x066DF0, 6, {0x40,0x55,0x56,0x57,0x41,0x54,0x41,0x55}, "h1 trace level entry"},
};
#define H1N_TRACE_COUNT (sizeof(kH1nTrace) / sizeof(kH1nTrace[0]))
