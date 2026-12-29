// hq_offsets.h - every place in halo2.dll (MCC 1.3528.0.0, build tag 2025.08.16.178512.1) that
// HaloQuad patches or hooks, with the bytes that must be there. One table for the proxy and the
// self-test: the self-test compares each entry with the real file, so a wrong signature is caught
// before a build reaches the game (v0.9 shipped one and silently lost its traffic summary).
#pragma once
#include <stdint.h>

// ---- byte patches --------------------------------------------------------------------------
#define H2_PLAYER_COUNT_IMM 0x894127   /* 02 -> 04: cmp eax,2 ; jg fail in FUN_180893ED0        */
#define H2_VALIDITY_JNE    0x6A6F7F   /* 75 -> EB: skips "exactly 1 or 2 players" FUN_1806A6C80  */
#define H2_QUIT_TO_LOBBY   0x679EE0   /* E8 3B C4 02 00 -> 31 C0 90 90 90: Save & Quit to MCC    */

static const uint8_t H2_OLD_PLAYER_COUNT[1] = {0x02};
static const uint8_t H2_NEW_PLAYER_COUNT[1] = {0x04};
static const uint8_t H2_OLD_VALIDITY[1] = {0x75};
static const uint8_t H2_NEW_VALIDITY[1] = {0xEB};
static const uint8_t H2_OLD_QUIT[5] = {0xE8, 0x3B, 0xC4, 0x02, 0x00};
static const uint8_t H2_NEW_QUIT[5] = {0x31, 0xC0, 0x90, 0x90, 0x90};

// ---- data ----------------------------------------------------------------------------------
#define H2_MCC_IFACE         0x01E8CE68   // qword: MCC's interface object (the engine calls its vtable)
#define H2_MCC_PLAYER_COUNT  0x01A84188   // launch parameters + 0xE8 (host: the players MCC expects)
#define H2_START_KIND        0x01A840AC   // launch parameters + 0xC (0 in the menu, 1 = campaign launch)
#define H2_PARAMS_FLAGS      0x01A840A0   // launch parameters + 0: bit 3 = this machine hosts
#define H2_NET_SESSION       0x018A4338   // qword -> network session: i32 state @0x10, i32 @0x24, i32 sent @0x34,
                                           //    i32 link count @0x50, link pointers [16] @0x58
#define H2_LOST_CALLBACK_PTR 0x0187C2B0   // qword: "network session lost" callback (int reason)
#define H2_LOST_CALLBACK_BODY 0x00399D0   // the engine's callback (sets launch_error 8 for reason 0xB)
#define H2_VT_INNER          0x00BE3300   // vtable of the engine's inner interface object (11 slots, MCC calls it)
#define H2_VT_TOP            0x00BE3480   // vtable of the engine's top-level interface object (16 slots; MCC
                                          //   asks it for the inner one)

#define H2_MSG_CHANNEL_PTR 0x018A8E10   // qword -> the session's message channel (socket 3): its dispatcher context is @+0x20
#define H2_CONN_RECORDS_PTR 0x01884080   // qword -> connection records, 0x148 bytes each, one per observer: i32 state
                                         //   @0x90 (5 = established), i32 fragment channel @0x24, the peer's address @0xB0
#define H2_FRAG_CHANNELS_PTR 0x01884090  // qword -> fragment channels, 0x5078 bytes each (send queue @0x20, receive @0x3048)
#define H2_FN_MSG_DISPATCH  0x008814D0   // void (context, addr, int type, u32 size, data): the message channel's dispatcher
#define H2_FN_FRAG_SEND     0x008A8230   // void (fragment channel, int type, u32 size, data): one message in 32-byte pieces
#define H2_OBSERVER_SIZE    0x738        // size of the observer sub-records of the session object (i32 connection @0xAC)
#define H2_SYNCHRONOUS_UPDATE 0x2B       // message types that only the message channel's dispatcher accepts
#define H2_SYNCHRONOUS_ACTIONS 0x2C

// ---- the records of the synchronous updates (v0.13) -------------------------------------------
// Message 0x2B (0x1450 bytes): i32 number @0, then the update struct: u16 flags @4, u32 player-flags
// @8 (relative to the message), and the blocks of the 16 players (0x60 bytes each) @0x108.
#define H2_FN_RECORD_CREATE 0x008AA420   // void (observer, snapshot): the observer's record of a snapshot
#define H2_FN_SNAPSHOT_PUSH 0x0088E160   // u8 (session, snapshot): a snapshot enters the list the ticks come from
#define H2_FN_ENGINE_ALLOC  0x008645E0   // void* (size) and
#define H2_FN_ENGINE_FREE   0x00864620   //   void (void*): the engine's heap (its queues allocate with it)
#define H2_OBS_RECORDS      0x00D8       // observer: pointer to the record array (kind 1 and 2 links)
#define H2_OBS_STATE        0x0038       // observer: i32 state (5 = exchanges updates)
#define H2_REC_COUNT        0x0000       // record array: i32 records, i32 @+4, i32 next number @+8, records @+0x18
#define H2_REC_NEXT_NUMBER  0x0008
#define H2_RECORD_SIZE      0x108        // one record: i32 @0, i32 number @+4, the snapshot's bytes 0..0x100 @+8
#define H2_RECORD_QUEUE     0x0E0        // the event queue header (0x28 bytes) inside a record
#define H2_SNAP_FLAGS       0x0008       // snapshot (the update struct, 0x1448 bytes): u32 player-flags
#define H2_SNAP_QUEUE       0x00D8       // snapshot: the event queue header (valid u8 @0, counts @+4/+8/+0xC/+0x10,
                                          //   head @+0x18, tail @+0x20; entry: type @0, size @4, data @8, next @+0x10)

// Entries of the two engine vtables that must hold these functions (the functions are known from
// their code: [3] takes the events, [5]/[6] run and stop a script function).
struct H2VtableEntry {
    uint32_t vtable;
    uint8_t index;
    uint32_t func;
};
static const H2VtableEntry kH2Vtable[] = {
    {H2_VT_INNER, 3, 0x0053FF0}, {H2_VT_INNER, 5, 0x0054350}, {H2_VT_INNER, 6, 0x0054460}, {H2_VT_INNER, 9, 0x003AE20},
    {H2_VT_TOP, 6, 0x0054700}, {H2_VT_TOP, 9, 0x0054710}, {H2_VT_TOP, 15, 0x004BE10},
};

// ---- interface log: the vtable slots whose calls are logged ----------------------------------
//   VT_MCC: slots of MCC's interface object (by vtable displacement: 0x18 report, 0x20 report,
//   0x60 and 0xF0 session information, 0xB8 launch state notification, 0x110 properties,
//   0x190 player id -> name, 0x298 after the engine's init, 0x2C0 player id -> profile);
//   VT_INNER / VT_TOP: the engine's two objects. Not logged: 0x148/0x158, the packet transport.
enum { VT_MCC = 0, VT_INNER = 1, VT_TOP = 2, VT_TABLES = 3 };
struct H2VtSlot {
    uint8_t table;
    uint8_t index;
};
static const H2VtSlot kH2VtSlots[] = {
    {VT_MCC, 0x18 / 8}, {VT_MCC, 0x20 / 8}, {VT_MCC, 0x60 / 8}, {VT_MCC, 0xB8 / 8}, {VT_MCC, 0xF0 / 8},
    {VT_MCC, 0x110 / 8}, {VT_MCC, 0x190 / 8}, {VT_MCC, 0x298 / 8}, {VT_MCC, 0x2C0 / 8},
    {VT_INNER, 1}, {VT_INNER, 2}, {VT_INNER, 4}, {VT_INNER, 5}, {VT_INNER, 6}, {VT_INNER, 9}, {VT_INNER, 10},
    {VT_TOP, 0}, {VT_TOP, 1}, {VT_TOP, 2}, {VT_TOP, 3}, {VT_TOP, 4}, {VT_TOP, 5}, {VT_TOP, 6}, {VT_TOP, 9},
    {VT_TOP, 11}, {VT_TOP, 14}, {VT_TOP, 15},
};
static const int H2_VT_SLOT_COUNT = (int)(sizeof(kH2VtSlots) / sizeof(kH2VtSlots[0]));
static const int H2_VT_MCC_SLOTS = 9;

// ---- inline hooks: rva, number of prologue bytes, those bytes (whole instructions) ---------
// (The slots of the two engine vtables are logged through the vtables, see kH2VtSlots; only the
// event function is hooked in place as well, to get its argument.)
enum H2HookId {
    H2H_USER_ACTIVE,     // 0x006D10E0  u8 (int user, u8* isKeyboardMouse)
    H2H_USER_STATE,      // 0x006D0C90  void* (int user)  - replaced, no trampoline
    H2H_USER_XUID,       // 0x0085F9F0  u8 (int user, u64* xuid)
    H2H_PROFILE,         // 0x003B4F0   int (int user, void* out0x12DC)
    H2H_SYNC_FRAME,      // 0x00860A40  void (), once per frame
    H2H_MSG_DECODE,      // 0x008B2460  u8 (table, reader, u32* type, i32* size, data)
    H2H_MSG_ENCODE,      // 0x008B2540  void (table, writer, int type, u32 size, data)
    H2H_PKT_SEND,        // 0x008B2030  int (sock, data, int size, addr): bytes or < 0
    H2H_PKT_RECV,        // 0x008B1CF0  int (sock, buf, int max, addr): bytes or <= 0
    H2H_LINK_MONITOR,    // 0x008ABB60  void (link): per frame; reports a dropped link
    H2H_LINK_CLOSE,      // 0x008AB1F0  void (link, int reason)
    H2H_GAME_START_STOP, // 0x0035030   u8 (void* simulation definition; 0 = stop)
    H2H_SESSION_LEAVE,   // 0x00875220  (session, int): leave the network session
    H2H_MCC_EVENT,       // 0x0053FF0   engine interface [3]: (self, int code, void*) from MCC
    H2H_PKT_PROCESS,     // 0x0087F4B0  void (manager, packet): one received datagram enters the engine
    H2H_LINK_LOOKUP,     // 0x0087F100  int (manager, int socket, addr): link a datagram came from, -1 = none
    H2H_CHAN_PROCESS,    // 0x008A1070  u8 (connection, reader, reader2, int size, int flag): the payload
    H2H_CHAN_MSGS,       // 0x0089FE90  u8 (channel, ?, reader): the messages of one channel
    H2H_CHAN_HEADER,     // 0x0089FE00  u8 (reader): the channel's signature check
    H2H_LINK_REGISTER,   // 0x008A9DF0  void (link, session): a new link is added to the session
    H2H_LINK_CREATE,     // 0x00865830  void (int kind, addr, int machine, void*)
    H2H_GENERIC_SEND,    // 0x0089C220  void (session, int channel, int observer, int guaranteed, int type, u32 size, data)
    H2H_MSG_SEND,        // 0x008A0090  u8 (message channel, addr, int type, u32 size, data): 1 = written, 0 = too big
    H2H_FRAG_RECV,       // 0x008A7B00  int (fragment channel, int* frame, reader, reader2): 0, or 2/3 = refused
    H2H_REASSEMBLE,      // 0x008A7FC0  u8 (fragment channel, u32* type, i32* size, int max, data): one whole message
    H2H_FRAME_RESULT,    // 0x008A79D0  void (fragment channel, int frame, int received)
    H2H_FRAG_DISPATCH,   // 0x00880850  void (handler, int connection, u32 type, u32 size, data): a message from fragments
    H2H_RECORD_CREATE,   // 0x008AA420  void (observer, snapshot): the record of a snapshot for one guest (v0.13)
    H2H_SNAPSHOT_PUSH,   // 0x0088E160  u8 (session, snapshot): a snapshot enters the list of the ticks (v0.13)
    H2H_CONTACT_ADDED, H2H_UPDATE_WRITE, H2H_UPDATE_READ,
    H2H_COUNT
};

// n = bytes the hook replaces = what a trampoline must copy again: WHOLE INSTRUCTIONS, ending
// where one ends (HqHookInstall checks it, the self-test too - v0.13 copied five bytes of
// `push rbx; sub rsp,20h` and the host crashed at the first call). bytes = the eight the file
// has there (the self-test compares all eight; the hook the first n).
struct H2HookBytes {
    uint32_t rva;
    uint8_t n;
    uint8_t bytes[8];
    const char* what;
    bool repl = false;          // replaced without calling the original: no trampoline is made
};

static const H2HookBytes kH2HookBytes[H2H_COUNT] = {
    {0x006D10E0, 8, {0x48, 0x85, 0xD2, 0x74, 0x03, 0xC6, 0x02, 0x00}, "h2 user active"},
    {0x006D0C90, 8, {0x4C, 0x0F, 0xBF, 0xC1, 0x4C, 0x8D, 0x15, 0xE5}, "h2 user state", true},
    {0x0085F9F0, 7, {0x48, 0x83, 0xEC, 0x38, 0x44, 0x8B, 0xC1, 0x48}, "h2 user id"},
    {0x003B4F0,  5, {0x48, 0x89, 0x54, 0x24, 0x10, 0x89, 0x4C, 0x24}, "h2 profile provider"},
    {0x00860A40, 6, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x35}, "h2 player sync frame"},
    {0x008B2460, 5, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C}, "h2 net message decode"},
    {0x008B2540, 5, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C}, "h2 net message encode"},
    {0x008B2030, 5, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C}, "h2 net packet send"},
    {0x008B1CF0, 7, {0x4C, 0x8B, 0xDC, 0x49, 0x89, 0x5B, 0x08, 0x49}, "h2 net packet receive"},
    {0x008ABB60, 7, {0x40, 0x55, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48}, "h2 link monitor"},
    {0x008AB1F0, 5, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83}, "h2 link close"},
    {0x0035030,  5, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74}, "h2 game start/stop"},
    {0x00875220, 5, {0x48, 0x89, 0x5C, 0x24, 0x20, 0x55, 0x48, 0x8D}, "h2 session leave"},
    {0x0053FF0,  6, {0x4D, 0x8B, 0xD8, 0x44, 0x8B, 0xD2, 0x83, 0xFA}, "h2 mcc event"},
    {0x0087F4B0, 5, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C}, "h2 packet process"},
    {0x0087F100, 5, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C}, "h2 link lookup"},
    {0x008A1070, 5, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C}, "h2 channel process"},
    {0x0089FE90, 5, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C}, "h2 channel messages"},
    {0x0089FE00, 5, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74}, "h2 channel header"},
    {0x008A9DF0, 5, {0x48, 0x89, 0x5C, 0x24, 0x18, 0x57, 0x48, 0x83}, "h2 link register"},
    {0x00865830, 5, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C}, "h2 link create"},
    {0x0089C220, 5, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C}, "h2 message send"},
    {0x008A0090, 5, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C}, "h2 message channel send"},
    {0x008A7B00, 7, {0x48, 0x8B, 0xC4, 0x4C, 0x89, 0x48, 0x20, 0x4C}, "h2 fragment receive"},
    {0x008A7FC0, 5, {0x4C, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x54}, "h2 fragment reassemble"},
    {0x008A79D0, 5, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74}, "h2 frame result"},
    {0x00880850, 5, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74}, "h2 fragment dispatch"},
    {0x008AA420, 6, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x83}, "h2 update record create"},
    {0x0088E160, 5, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83}, "h2 snapshot push"},
    {0x00795ec0,7,{0x40,0x55,0x56,0x48,0x83,0xec,0x68,0x83},"h2 contact added"},
    {0x008b9890,5,{0x48,0x89,0x5c,0x24,0x08,0x57,0x48,0x83},"h2 update write"},
    {0x008b96e0,5,{0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c},"h2 update read"},
};

// ---- MCC-Win64-Shipping.exe: the shell's own cap for campaigns (v0.12) -----------------------
// Before a campaign starts the shell asks three functions, and they do not read careerdb.xml: the
// campaigns of Halo CE (game 0) and Halo 2 (game 1) may have at most 2 players, every other game
// 4. All three begin with "game <= 1?"; with 0 only Halo CE takes that path and the Halo 2
// campaign gets the 4-player one (still at most 2 players on one screen).
struct MccPatch {
    uint32_t rva;        // of the compared game id
    uint8_t n;           // length of the signature around it
    uint8_t at;          // position of that byte inside the signature
    const uint8_t* sig;  // the bytes of this build, unpatched
    uint8_t from, to;
    const char* what;
};
static const uint8_t kMccSigMission[17] = {0x41, 0x83, 0xFF, 0x01, 0x76, 0x1F, 0x45, 0x84, 0xE4, 0x75, 0x1A, 0x41,
                                           0x83, 0xFD, 0x02, 0x77, 0x20};
static const uint8_t kMccSigStart[10] = {0x83, 0xFD, 0x01, 0x76, 0x1E, 0x83, 0xFE, 0x02, 0x76, 0x10};
static const uint8_t kMccSigLobby[20] = {0x83, 0xBB, 0x04, 0x02, 0x00, 0x00, 0x01, 0x89, 0x83, 0x84, 0x25, 0x00,
                                         0x00, 0x76, 0x1A, 0x83, 0xFF, 0x02, 0x76, 0x10};
enum MccPatchId { MCCP_MISSION_DIALOG, MCCP_START_CHECK, MCCP_LOBBY_SCREEN, MCCP_COUNT };
static const MccPatch kMccPatches[MCCP_COUNT] = {
    {0x4BAE13, sizeof(kMccSigMission), 3, kMccSigMission, 0x01, 0x00, "mcc mission dialog cap"},
    {0x4B27BF, sizeof(kMccSigStart), 2, kMccSigStart, 0x01, 0x00, "mcc campaign start cap"},
    {0x513814, sizeof(kMccSigLobby), 6, kMccSigLobby, 0x01, 0x00, "mcc campaign lobby cap"},
};

// The shell's message box and its "launch flow stopped with an error" function, for the log.
enum MccHookId { MCCH_FLOW_STOP, MCCH_DIALOG, MCCH_COUNT };
static const H2HookBytes kMccHookBytes[MCCH_COUNT] = {
    {0x295430, 5, {0x48, 0x89, 0x5C, 0x24, 0x10, 0x55, 0x56, 0x57}, "mcc launch flow stop"},
    {0x36F680, 6, {0x4C, 0x8B, 0xDC, 0x55, 0x56, 0x57, 0x48, 0x81}, "mcc dialog"},
};
