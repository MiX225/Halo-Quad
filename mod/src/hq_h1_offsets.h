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
#define H1_PLAYERS         0x01C40480   // the player array: count +0x20 (u16), index stride +0x22 (u16), data
                                        //   offset +0x34 (i32, from the array object); records of 0xC20 bytes, one
                                        //   per player: skin +0xAE (0xF bytes) - as the stock coop tick reads it
                                        //   (FUN_180056770, 2026-12-22); owner +0x1A, index +0x1B not checked
#define H1_PLAYER_SIZE     0xC20
#define H1_INPUT_FLAGS     0x02B31C10   // byte +0 input on, +1 .., +2 shared block; user states at +4+4u
#define H1_GAME_STATE      0x02B236E0   // i32
#define H1_TICK_TIMES      0x02E9FD68   // -> +0xC tick counter
#define H1_START_FLAG      0x02B2101B   // u8: the other player has started (host side)
#define H1_RAW_STATE       0x01BA3A00   // 0x58 bytes: the latest RAW input; flags +0x38, +0x39; seq +0x60
#define H1_IN_QUEUE_COUNT  0x01BA39E0   // i32: records ready for the simulation (client)
#define H1_OUT_QUEUE_COUNT 0x01BA39F0   // i32: records without an acknowledgement (host)
#define H1_DET_SEQ         0x01BA39F8   // i32: records built (host) / records consumed = its acknowledgement (client)
#define H1_DET_FRAME       0x01B7AA70   // i32: next record NUMBER (host) / next expected record number (client);
                                        //   a record is 0x6C bytes: two actions, +0x60 marker (0 = data, 0xC..0xF
                                        //   = control), +0x64 number, +0x68 send time (not sent)
#define H1_RAW_SEQ         0x02E3B474   // i32: RAW inputs sent (client; about 60 per second, stays 0 on the host)
#define H1_STORE_COUNT     0x02B04E40   // i32: records received out of order (client)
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
#define H1M_PEER_MACHINE   0x58         // i32[32]: machine index of a peer (-1 = none)
#define H1M_JOINER         0x138        // i32: machine being joined (-1)
#define H1MCC_MEMBER_COUNT 0x128       // in S: i32 count of the member array at S+0x120

// ---- the engine's channel to one machine, read-only (for the log; decoded 2026-12-23 from the
// resender's gate FUN_1801d15b0 and the network update FUN_1803f2740). The machine records above are
// the engine's channels; M+0x58[machine] is the index of a machine's channel there. The transport
// T keeps the connections, and every connection one transport channel with a send window.
#define H1M_CHANNELS       0x48         // -> the channel records (the same array as H1M_MACHINES)
#define H1M_CHAN_OF        0x58         // i32[32]: channel index of a machine (-1 = none)
#define H1M_TRANSPORT      0x118        // -> T
#define H1C_CONN           0x4C         // in a channel record: i32 connection index in T
#define H1T_TCHANNELS      0x10         // T: -> transport channel records of 0x118 bytes
#define H1T_CONNS          0x20         // T: -> connection records of 0x38 bytes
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
//     goes into the in-order store. holder = {+0 storage, +8 type object}. arg2 is NOT the sender's
//     machine index (the 2026-12-23 log: never 0..2) and the stock code never reads it
//   record build FUN_180ab14e0(blob+0xC): two wire-form actions from the blob's slots 0 and 1 ->
//     FUN_1800571e0: a 0x6C record {number = DAT_181b7aa70++} into the queue at 0x01BA39E8
//   encode FUN_180057e00 / decode FUN_180057d50 (type, {storage}, bits): action 0, action 1,
//     15-bit marker, 32-bit number; an action is a fixed 328-bit field list (FUN_180054510 /
//     FUN_180054790); the engine's bit streams grow on their own
//   resender FUN_180055f60: once between two calls of the tick (DAT_182e3b45c; the tick runs once a
//     FRAME - 225 a second on the test machine of 2026-12-24 while the host waited for a guest - so
//     the guard, not a timer, is what limits it): up to three records sent longest ago (by +0x68),
//     each in its own event, to the one client; before them FUN_1801d15b0(membership, MACHINE index)
//     opens a packet and FUN_1801d1b90 sends it. The gate is asked ONCE per pass and answers in the
//     low byte of its register only (mov al,1 / xor al,al; the rest is left over from its last call):
//     0 - a closed gate (no connection, or 0x20 packets unconfirmed, when it sends an ack alone) -
//     ends the pass and nothing goes out. The gate opens the packet for the channel M+0x120 = the
//     LAST CREATED channel, which is the one client's with two players and nobody's in particular
//     with more. A packet only takes an event at once when the open packet is for a channel the
//     event's mask names; otherwise the event goes into the reliable queue (FUN_1801d03a0) and
//     leaves with the next packet built for that channel
//   RAW sender FUN_180056420 (a guest only): hands the gate 1 - the peer of the record M+0x30 (the
//     local machine's), i.e. index 0 on a guest although its host is machine 1 in M+0x58 - the
//     link to a guest's host is looked up through that index too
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
#define H1N_SEND_RET_RAW   0x0562BF   // where FUN_180056420 returns to after FUN_1801cfe60
#define H1N_SEND_RET_SKINS 0x05671D   // ... the tick's skins send
#define H1N_SKINS_DATA     0x01BE96E8   // 0xF bytes: the skins of MSG_SKINS_DATA (stock: the other player's)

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
static const H1Sig kH1Sigs[] = {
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
    {"raw type vtable",    0x1BA3A58, {0x18, 0xe8, 0x7e, 0x81, 0x01, 0x00, 0x00, 0x00}, 1},   // -> vtable 0x1817EE818
    {"skins type vtable",  0x1BA3A68, {0x08, 0xea, 0x7e, 0x81, 0x01, 0x00, 0x00, 0x00}, 1},   // -> vtable 0x1817EEA08
    {"raw send call",      0x0562BA, {0xe8, 0xa1, 0x9b, 0x17, 0x00, 0xff, 0xc5, 0x41}},   // call FUN_1801cfe60 in FUN_180056420
    {"skins send call",    0x056718, {0xe8, 0x43, 0x97, 0x17, 0x00, 0x48, 0x8b, 0x05}},   // call FUN_1801cfe60 in FUN_180056770
};
#define H1_SIG_COUNT (sizeof(kH1Sigs) / sizeof(kH1Sigs[0]))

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

// ---- the nine places the transport hooks. n = bytes replaced = what the trampoline copies again:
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
enum { H1NH_DISPATCH, H1NH_BUILD, H1NH_ENCODE, H1NH_DECODE, H1NH_POP, H1NH_TICK, H1NH_SEND, H1NH_RESEND, H1NH_MERGE };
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
};
#define H1N_HOOK_COUNT (sizeof(kH1nHooks) / sizeof(kH1nHooks[0]))
