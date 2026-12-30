// Loads the proxy DLL the way an executable would (by file name, from its own directory) and
// checks that the forwarded exports and the log work. No game needed.
// Also exercises the inline-hook code (src\hq_hook.h) on synthetic functions whose first
// instructions are the same as those of the halo2.dll functions the proxy hooks, among them the
// shapes of the network counters: a 5-byte prologue with a fifth (stack) argument and the 7-byte
// prologue of the packet receive wrapper.
// With a second argument (the game's halo2.dll) it also compares every entry of the offset table
// (src\hq_offsets.h: the hook signatures and the three byte patches) with that file; with a third
// one (MCC-Win64-Shipping.exe) the shell's three campaign-cap bytes and two hook signatures; with
// a fourth one (halo1.dll, experimental branch) the byte signatures of the Halo 1 table.
//   selftest.exe <path to WTSAPI32.dll> [path to halo2.dll [path to MCC-Win64-Shipping.exe [path to halo1.dll]]]
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <intrin.h>
#include "../src/hq_hook.h"
#include "../src/hq_offsets.h"
#include "../src/hq_sync.h"
#include "../src/hq_vtlog.h"
#include "../src/hq_h1_offsets.h"
#include "../src/hq_h1.h"
#include "../src/hq_h2_gfx.h"
#include "../src/hq_gfx_trial.h"
#include "../src/hq_a30.h"
#include "../src/hq_matrix.h"
#include "../src/hq_sfx.h"
#include "../src/hq_gfx_files.h"
#include "../src/hq_h1_net.h"

// ================================================================================================
// The N-player transport's hooks (hq_h1_glue.h) run in this process against a mock of the engine
// written from the decompiled stock functions. halo1.dll itself is mapped the way the loader maps
// it - at another base, with the relocations applied - so H1InstallNet runs for real: the
// signature rows that hold addresses, the three event type objects, nine hooks on the real
// prologue bytes. Needs the file as the fourth argument.
// ================================================================================================
static int g_optH1Resume = 1;
static int g_optH1Pass;
static int g_optH1Net = 1;
static unsigned g_h1RetryMs = 0; // original transport regression fixtures
static void Log(const char* fmt, ...);
#include "../src/hq_h1_glue.h"

static char g_h1Log[96][512];
static int g_h1LogCount;
static void Log(const char* fmt, ...) {
    if (g_h1LogCount >= 96) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_h1Log[g_h1LogCount++], sizeof(g_h1Log[0]), fmt, ap);
    va_end(ap);
}
static int H1Logged(const char* needle) {
    int n = 0;
    for (int i = 0; i < g_h1LogCount; ++i)
        if (strstr(g_h1Log[i], needle)) ++n;
    return n;
}

// The file as the loader maps it: sections at their virtual addresses, and every 64-bit address
// inside the image moved by the distance between the preferred and the actual base.
static uint8_t* MapImageLikeLoader(const uint8_t* d) {
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)d;
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(d + dos->e_lfanew);
    const size_t size = nt->OptionalHeader.SizeOfImage;
    uint8_t* m = (uint8_t*)VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!m) return NULL;
    memcpy(m, d, nt->OptionalHeader.SizeOfHeaders);
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        const size_t n = sec[i].SizeOfRawData < sec[i].Misc.VirtualSize ? sec[i].SizeOfRawData : sec[i].Misc.VirtualSize;
        memcpy(m + sec[i].VirtualAddress, d + sec[i].PointerToRawData, n);
    }
    const uint64_t delta = (uint64_t)(uintptr_t)m - nt->OptionalHeader.ImageBase;
    const IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    const uint8_t* p = m + dd.VirtualAddress;
    const uint8_t* end = p + dd.Size;
    while (p + 8 <= end) {
        const uint32_t page = *(const uint32_t*)p, bytes = *(const uint32_t*)(p + 4);
        if (bytes < 8) break;
        for (uint32_t i = 8; i + 2 <= bytes; i += 2) {
            const uint16_t e = *(const uint16_t*)(p + i);
            if ((e >> 12) == IMAGE_REL_BASED_DIR64) *(uint64_t*)(m + page + (e & 0xFFF)) += delta;
        }
        p += bytes;
    }
    return m;
}

// ---- the mock engine ------------------------------------------------------------------------
struct H1TBits {                          // a bit stream, as the engine's events use it
    uint8_t data[1024];
    int pos;                              // bits
    void Put(uint32_t v, int n) {
        for (int i = 0; i < n; ++i, v >>= 1, ++pos)
            if (v & 1) data[pos >> 3] |= (uint8_t)(1u << (pos & 7));
    }
    void PutBytes(const void* p, int n) {
        const uint8_t* b = (const uint8_t*)p;
        for (int i = 0; i < n; ++i) Put(b[i], 8);
    }
    uint32_t Get(int n) {
        uint32_t v = 0;
        for (int i = 0; i < n; ++i, ++pos) v |= (uint32_t)((data[pos >> 3] >> (pos & 7)) & 1) << i;
        return v;
    }
    void GetBytes(void* p, int n) {
        uint8_t* b = (uint8_t*)p;
        for (int i = 0; i < n; ++i) b[i] = (uint8_t)Get(8);
    }
    void Align() { pos = (pos + 7) & ~7; }
};
// FUN_180054140 / FUN_180054210: "count" is the number of values; the bits written are those of
// the next power of two, plus one when that power equals the count (2 -> 2 bits, 15 -> 4, 32 -> 6)
static int BitsOf(uint32_t count) {
    if (count == 0) return 8;
    uint32_t p = 1;
    int n = 0;
    while (p < count) p <<= 1;
    while ((1u << n) < p) ++n;
    return n + (p <= count ? 1 : 0);
}
struct H1TSent { uint32_t mask; int id; H1TBits bits; };
static H1TSent g_h1Sent[64];               // what the host handed to the engine (outlives the world)
static struct {
    int role;                             // 0 = host, else the local peer
    uint8_t* queue;                       // host: the out-queue of 0x6C records (the glue's own pointer)
    uint8_t* inQueue; int inCount;        // guest: records ready for the simulation
    uint8_t seenRaw[hq_h1::kRawSize];     // what the stock RAW branch was handed
    int sentCount, built, dispatched, pops, ticks, flushes, gates, gateOpen, lastGate, badToken, tickFlag;
    int gatePeers[64];                     // every peer the mock gate was asked for, in order
    int fixCalls;                         // the stock FUN_1804150f0 ran
    int matchmakes, mccEvents, accepts, squads, joins, hosts, announces;   // the launch trace's stock functions ran
    int inGame;                          // what the mock count of players in the game answers
} g_m;

static void MockErase(void* queue, int32_t index, int32_t n) {     // FUN_180058ca0(queue, index, n)
    uint8_t** data = (uint8_t**)queue;
    int32_t* count = (int32_t*)((uint8_t*)queue + 8);
    memmove(*data + (size_t)index * hq_h1::kRecord, *data + (size_t)(index + n) * hq_h1::kRecord,
            (size_t)(*count - index - n) * hq_h1::kRecord);
    *count -= n;
}

// FUN_1800554b0, RAW branch of the host: a newer input becomes "the remote's" state at sink+0x30
// and prunes the record queue at sink+0x18 of everything it acknowledges
static int64_t MockDispatch(void* sink, int64_t sender, int32_t ev, int64_t, void* holder) {
    ++g_m.dispatched;
    (void)sender;
    if (ev != 1 || g_m.role != 0) return 0;
    const hq_h1::Raw* r = (const hq_h1::Raw*)*(void**)holder;
    memcpy(g_m.seenRaw, r, sizeof(g_m.seenRaw));
    uint8_t* s = (uint8_t*)sink;
    if (*(int32_t*)(s + 0x60) < r->seq) {
        memcpy(s + 0x30, r, 0x58);
        int32_t* count = (int32_t*)(s + 0x20);
        for (int32_t i = *count - 1; i >= 0; --i)
            if (*(int32_t*)(*(uint8_t**)(s + 0x18) + (size_t)i * hq_h1::kRecord + 0x64) <= r->ack) MockErase(s + 0x18, i, 1);
    }
    return 1;
}

// FUN_180ab14e0 + FUN_1800571e0 (host): the blob's slots 0 and 1 become a record with the next
// number, the record goes into the queue, and the resender runs at once
static void MockBuild(uint8_t* slots) {
    ++g_m.built;
    if (g_m.role != 0) return;
    uint8_t rec[hq_h1::kRecord];
    memset(rec, 0, sizeof(rec));
    hq_h1::Compact(rec, slots, 0);
    hq_h1::Compact(rec + hq_h1::kAction, slots + hq_h1::kAction, 1);
    *(int32_t*)(rec + 0x64) = *(int32_t*)H1nAt(H1_DET_FRAME);
    ++*(int32_t*)H1nAt(H1_DET_FRAME);
    ++*(int32_t*)H1nAt(H1_DET_SEQ);
    int32_t* count = (int32_t*)H1nAt(H1N_OUT_QUEUE + 8);
    memcpy(g_m.queue + (size_t)*count * hq_h1::kRecord, rec, hq_h1::kRecord);
    ++*count;
    ((uint8_t (*)())H1nAt(H1N_RESEND))();                           // through the patched entry
}

// FUN_180057e00: action 0, action 1, the marker as 4 bits (count 15), the number as 32 raw bits
static void MockEncode(void*, void** storage, void* bits) {
    const uint8_t* rec = *(const uint8_t**)storage;
    g_h1n.actionEnc((void*)rec, bits, NULL);
    g_h1n.actionEnc((void*)(rec + hq_h1::kAction), bits, NULL);
    g_h1n.bitsWrite(bits, *(const uint32_t*)(rec + 0x60), 15);
    ((H1TBits*)bits)->Put(*(const uint32_t*)(rec + 0x64), 32);
}

// FUN_180057d50: the same fields back into a new storage
static void MockDecode(void*, void* bits, void** storage) {
    uint8_t* rec = (uint8_t*)calloc(1, hq_h1::kRecord);
    *storage = rec;
    g_h1n.actionDec(rec, bits);
    g_h1n.actionDec(rec + hq_h1::kAction, bits);
    g_h1n.bitsRead(bits, (uint32_t*)(rec + 0x60), 15);
    *(uint32_t*)(rec + 0x64) = ((H1TBits*)bits)->Get(32);
}

// FUN_1801cfe60 for the kind of event the glue sends: the event index, the type's encoding, then
// the padding to a byte that the receiver skips after the type's decoding
static void MockSend(void*, uint32_t peerMask, int32_t id, void* event) {
    if (g_m.sentCount >= 64) return;
    H1TSent& s = g_h1Sent[g_m.sentCount++];
    s.mask = peerMask;
    s.id = id;
    memset(&s.bits, 0, sizeof(s.bits));
    s.bits.Put((uint32_t)(id - 100), 8);
    ((void (*)(void*, void*, void*))H1nAt(H1N_ENCODE))(((void**)event)[1], event, &s.bits);
    s.bits.Align();
}

static int64_t MockPop(void* dest) {                                 // FUN_180057100 (client)
    if (!g_m.inCount) return 0;
    memcpy(dest, g_m.inQueue, 2 * hq_h1::kAction); // no metadata in the real pop result
    memmove(g_m.inQueue, g_m.inQueue + hq_h1::kRecord, (size_t)(g_m.inCount - 1) * hq_h1::kRecord);
    --g_m.inCount;
    ++g_m.pops;
    return 1;
}
static int64_t MockTick() {
    ++g_m.ticks;
    g_m.tickFlag = *H1nAt(H1_SKINS_HAVE);
    *H1nAt(H1N_FLOW_FLAG) = 0;                                       // the stock tick lets the resender run again
    return 1;
}
static uint8_t MockResend() { return 0; }
// The engine's gate (FUN_1801d15b0) answers in the low byte of the register and leaves the rest as its
// last inner call did; the mock does the same on purpose. v0.14-h1.5 read the whole register, so a
// closed gate (0x...00) looked open
static int64_t MockGate(void*, int32_t peer) {
    if (g_m.gates < 64) g_m.gatePeers[g_m.gates] = peer;
    ++g_m.gates;
    g_m.lastGate = peer;
    return 0x1234567800ll | (g_m.gateOpen ? 1 : 0);
}
static void MockSessionFix(void*) { ++g_m.fixCalls; }              // FUN_1804150f0
static void MockMatchmake(void*, void*, void*, void*, void*) { ++g_m.matchmakes; }   // FUN_180065f70
static void MockMccEvent(void*, int32_t, void*) { ++g_m.mccEvents; }                // FUN_180093ce0
static void MockAccept(void*, int32_t, void*) { ++g_m.accepts; }                    // FUN_1801d33b0
static void MockSquad(void*, void*, void*, void*, int32_t* out) {                   // FUN_180be9448
    ++g_m.squads;
    if (out) *out = g_m.inGame;
}
static void MockJoin(void*, void*, void*) { ++g_m.joins; }                          // FUN_180226be0
static void MockHost(void*, void*, void*, void*) { ++g_m.hosts; }                   // FUN_180226fd0
static void MockAnnounce(void*, void*) { ++g_m.announces; }                         // FUN_180227ed0
struct LaunchQueue { int ready, selected, sent, open, errors; };
static int MockReady(void* m) {
    LaunchQueue* q = (LaunchQueue*)m;
    if (q->open) ++q->errors;
    if (q->selected >= q->ready) return -1;
    return q->open = ++q->selected;
}
static void MockLaunchFlush(void* m) {
    LaunchQueue* q = (LaunchQueue*)m;
    if (!q->open || q->open != q->sent + 1) ++q->errors;
    ++q->sent;
    q->open = 0;
}
static void MockFlush(void*) { ++g_m.flushes; }
static void MockBitsWrite(void* bits, uint32_t value, uint32_t count) { ((H1TBits*)bits)->Put(value, BitsOf(count)); }
static void MockBitsRead(void* bits, uint32_t* out, uint32_t count) { *out = ((H1TBits*)bits)->Get(BitsOf(count)); }
static void MockActionEnc(void* wire, void* bits, void*) {
    ((H1TBits*)bits)->Put(1, 1);                                     // a token the decoder must see
    ((H1TBits*)bits)->PutBytes(wire, hq_h1::kAction);
}
static void MockActionDec(void* wire, void* bits) {
    H1TBits* b = (H1TBits*)bits;
    if (b->Get(1) != 1) ++g_m.badToken;
    b->GetBytes(wire, hq_h1::kAction);
}
// the vtable of an event type: [0] creates a storage, [3] frees it, [7] hands out the payload
static void MockCreate(void*, void** storage) { *storage = calloc(1, hq_h1::kRecord); }
static void MockFree(void*, void** storage) { free(*storage); *storage = NULL; }

typedef int64_t (*FnH1Dispatch)(void*, int64_t, int32_t, int64_t, void*);
typedef void (*FnH1Build)(uint8_t*);
typedef void (*FnH1Decode)(void*, void*, void**);
typedef int64_t (*FnH1Pop)(void*);
typedef int64_t (*FnH1Tick)();
typedef uint8_t (*FnH1Resend)();

static uint8_t g_wS[0x100], g_wM[0x200], g_wMachines[5 * H1M_MACHINE_SIZE], g_wEvents[0x80];
// the transport under the membership: its tables, one record per machine
static uint8_t g_wT[0x80], g_wTCh[5 * H1M_MACHINE_SIZE], g_wConn[5 * 0x38], g_wStream[5 * 0xD0];
// The record of every peer in the membership. The engine numbers PEERS as they join (the host is 0)
// and keeps a record for each in M+0x58[peer]; the record's own index is something else: a guest's
// membership has the host's record first and its own in the next free slot whatever its peer is
// (FUN_1803f2480, then FUN_1801ce5b0), and on the host a guest that came back takes a free record.
// v0.14-h1.6 and before handed the gate the record where it wants the peer - the same number with
// two players only. Layout 0 (the stock two-player shape): record = peer. Layout 1: as the engine.
static DWORD WINAPI TestStreamClock() { return 8000; }
static int g_wMap[4];
static void H1Layout(int layout, int machines) {
    for (int p = 0; p < 4; ++p) g_wMap[p] = layout == 0 ? p : p == 0 ? 0 : p == 1 ? machines : p - 1;
}
static uint8_t g_wQueue[64 * hq_h1::kRecord], g_wIn[8 * hq_h1::kRecord];
static uint8_t* g_wImg;
static hq_h1::Raw g_wRaw[4];              // the guests' RAW inputs, as their machines would send them

// A game of `machines` players seen by `role` (0 = host); the peers sit in the records g_wMap says
alignas(8) static uint8_t testPlayers[0x40 + 4 * H1_PLAYER_SIZE];
static void H1World(int role, int machines) {
    int records = 0;
    for (int p = 0; p < machines; ++p) records = g_wMap[p] + 1 > records ? g_wMap[p] + 1 : records;
    uint8_t* img = g_wImg;
    memset(g_wS, 0, sizeof(g_wS));
    memset(g_wM, 0, sizeof(g_wM));
    memset(g_wMachines, 0, sizeof(g_wMachines));
    memset(g_wEvents, 0, sizeof(g_wEvents));
    memset(g_wQueue, 0, sizeof(g_wQueue));
    memset(g_wIn, 0, sizeof(g_wIn));
    memset(&g_m, 0, sizeof(g_m));
    g_m.role = role;
    g_m.queue = g_wQueue;
    g_m.inQueue = g_wIn;
    g_m.gateOpen = 1;
    *(void**)(img + H1_SESSION) = g_wS;
    *(void**)(g_wS + 0x30) = g_wM;
    *(int32_t*)(g_wM + H1M_LOCAL) = g_wMap[role];
    *(int32_t*)(g_wM + H1M_HOST) = 0;
    *(void**)(g_wM + H1M_MACHINES) = g_wMachines;
    *(int32_t*)(g_wM + H1M_COUNT) = records;
    for (int p = 0; p < machines; ++p) {
        const int m = g_wMap[p];
        *(uint32_t*)(g_wMachines + m * H1M_MACHINE_SIZE) = 3;        // valid and joined
        *(int32_t*)(g_wMachines + m * H1M_MACHINE_SIZE + 8) = p;     // its peer
    }
    // the engine's channel to peer p is its record, on connection and transport channel of the same
    // index; the window (packets unconfirmed) is 2 + the record index
    memset(g_wT, 0, sizeof(g_wT));
    memset(g_wTCh, 0, sizeof(g_wTCh));
    memset(g_wConn, 0, sizeof(g_wConn));
    memset(g_wStream, 0, sizeof(g_wStream));
    *(void**)(g_wM + H1M_TRANSPORT) = g_wT;
    *(void**)(g_wT + H1T_TCHANNELS) = g_wTCh;
    *(void**)(g_wT + H1T_CONNS) = g_wConn;
    *(void**)(g_wT + H1T_STREAMS) = g_wStream;
    *(int32_t*)(g_wT + 0x40) = 5;
    for (int p = 0; p < machines; ++p) {
        const int m = g_wMap[p];
        *(int32_t*)(g_wM + H1M_CHAN_OF + p * 4) = m;
        *(int32_t*)(g_wMachines + m * H1M_MACHINE_SIZE + H1C_CONN) = m;
        *(uint8_t*)(g_wConn + m * 0x38 + H1K_FLAGS) = 1;
        *(int32_t*)(g_wConn + m * 0x38 + H1K_STATE) = 2;
        *(int32_t*)(g_wConn + m * 0x38 + H1K_TCHANNEL) = m;
        *(uint8_t*)(g_wTCh + m * H1M_MACHINE_SIZE + H1X_SEQ) = (uint8_t)(12 + m);
        *(uint8_t*)(g_wTCh + m * H1M_MACHINE_SIZE + H1X_ACKED) = 10;
        *(int32_t*)(g_wTCh + m * H1M_MACHINE_SIZE + H1X_STREAM) = m;
    }
    *(int32_t*)(img + H1_IS_CLIENT) = role;
    *(int16_t*)(img + H1_PLAYER_COUNT) = (int16_t)machines;
    *(int32_t*)(g_wS + H1MCC_MEMBER_COUNT) = machines;                // MCC's members: one per player
    *(int32_t*)(img + H1_REMOTE_PEER) = role == 0 ? machines - 1 : 0; // stock: the last member's id / the host
    *(void**)(img + H1_USER_GLOBALS) = NULL;                          // the engine table: set by the test that reads it
    *(int32_t*)(img + H1_EV_RAW) = 1;
    *(int32_t*)(img + H1_EV_DET) = 2;
    *(int32_t*)(img + H1_EV_SKINS) = 3;
    *(void**)(img + H1N_EVENT_TABLE) = g_wEvents;
    for (int ev = 0; ev < 4; ++ev) *(int32_t*)(g_wEvents + 8 + ev * 0x10) = 100 + ev;
    *(void**)(g_wS + 0x88) = (void*)(uintptr_t)0x11223344;          // the channel
    // the glue's state. The sink is 0x18 bytes before its out-queue (in the engine: 181ba39d0)
    memset(img + H1N_OUT_QUEUE - 0x18, 0, 0x18);
    *(uint8_t**)(img + H1N_OUT_QUEUE) = g_wQueue;
    *(int32_t*)(img + H1N_OUT_QUEUE + 8) = 0;
    *(int32_t*)(img + H1N_OUT_QUEUE + 12) = 64;
    *(int32_t*)(img + H1N_OUT_BASE) = 0;
    *(int32_t*)(img + H1_DET_FRAME) = 0;
    *(int32_t*)(img + H1_DET_SEQ) = 0;
    *(uint8_t*)(img + H1N_FLOW_FLAG) = 0;
    *(int32_t*)(img + H1N_FLOW_OK) = 0;
    *(int32_t*)(img + H1N_FLUSHED) = 0;
    *(uint8_t*)(img + H1_SKINS_HAVE) = 0;
    // the player array: four records right behind the array object
    uint8_t* players = testPlayers;
    *(uint8_t**)(img + H1_PLAYERS) = players;
    memset(players, 0, 0x40 + 4 * H1_PLAYER_SIZE);
    *(int16_t*)(players + 0x20) = 4;
    *(int16_t*)(players + 0x22) = H1_PLAYER_SIZE;
    *(int32_t*)(players + 0x34) = 0x40;
    for (int i = 0; i < machines; ++i) players[0x40 + i * H1_PLAYER_SIZE] = 1;
    g_h1n.net.active = 0;                                           // a new session begins
    g_h1n.failed = 0;
}

static void H1CraftRaw(hq_h1::Raw& r, int p, uint8_t pause, uint8_t started, int32_t ack) {
    memset(&r, 0, sizeof(r));
    for (int i = 0; i < hq_h1::kAction; ++i) r.action[i] = (uint8_t)(0x10 * p + i);
    r.seq = 100 + p;
    r.pause = pause;
    r.started = started;
    r.ack = ack;
    r.x34 = ack - 1;                          // FUN_180056420: its consumed counter, less one
}

// What a guest makes of a record the host sent: through the patched decode entry
static void H1ReadSent(const FnH1Decode decode, int index, uint8_t* rec) {
    H1TBits bits = g_h1Sent[index].bits;
    bits.pos = 8;                                                    // behind the event index
    void* holder[2] = {NULL, g_wImg + H1N_TYPE_REC};
    decode(holder[1], &bits, holder);
    if (!holder[0]) {
        memset(rec, 0, hq_h1::kRecord);
        return;
    }
    memcpy(rec, holder[0], hq_h1::kRecord);
    free(holder[0]);
}

static int TestH1Glue(const wchar_t* path) {
    int fails = 0;
    FILE* f = _wfopen(path, L"rb");
    if (!f) {
        printf("cannot open %ws (error %lu)\n", path, GetLastError());
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* d = (uint8_t*)malloc((size_t)size);
    if (!d || fread(d, 1, (size_t)size, f) != (size_t)size) {
        printf("cannot read %ws\n", path);
        free(d);
        fclose(f);
        return 1;
    }
    fclose(f);
    uint8_t* img = MapImageLikeLoader(d);
    free(d);
    if (!img) {
        printf("halo1 transport self-test: no memory for the image\n");
        return 1;
    }
    g_wImg = img;
    const uint64_t base = (uint64_t)(uintptr_t)img;
    printf("halo1 transport self-test: halo1.dll mapped at %llx (%s)\n", (unsigned long long)base,
           base == 0x180000000ull ? "THE PREFERRED BASE: the address rows are not tested here"
                                  : "another base, relocated as the loader does it");

    // 1. the build check against the loaded image: every row matches; with an address row left as
    //    the file has it (v0.14-h1.3 compared them like that) it refuses - that cost a test round
    const H1Sig* diff = H1SigDiff(img);
    if (diff) {
        printf("FAIL signature check: \"%s\" differs in the relocated image\n", diff->what);
        ++fails;
    }
    // 1b. the calls the send wrapper and the gate hook are told apart by: where the constants say,
    //     and a changed byte is seen (v0.14-h1.6 keyed on the wrong three without anyone noticing)
    const H1Call* call = H1CallDiff(img);
    if (call) {
        printf("FAIL call check: \"%s\" is not a call to halo1+%x at halo1+%x\n", call->what, (unsigned)call->target,
               (unsigned)call->call);
        ++fails;
    }
    for (size_t i = 0; i < H1_CALL_COUNT; ++i) {
        uint8_t* const at = img + kH1Calls[i].call + 4;
        const uint8_t saved = *at;
        *at = (uint8_t)(saved ^ 0x40);
        const H1Call* seen = H1CallDiff(img);
        *at = saved;
        if (seen != &kH1Calls[i]) {
            printf("FAIL call check: \"%s\" with a changed byte is %s\n", kH1Calls[i].what,
                   seen ? "reported as another row" : "not reported");
            ++fails;
        }
    }
    if (base != 0x180000000ull) {
        int moved = 0;
        for (size_t i = 0; i < H1_SIG_COUNT; ++i) {
            const H1Sig& s = kH1Sigs[i];
            if (!s.va) continue;
            uint8_t was[8];
            memcpy(was, img + s.rva, 8);
            *(uint64_t*)was -= base - 0x180000000ull;               // what the file has there
            memcpy(img + s.rva, was, 8);
            const H1Sig* again = H1SigDiff(img);
            if (!again || strcmp(again->what, s.what) != 0) {
                printf("FAIL signature check: address row \"%s\" unmoved is not reported\n", s.what);
                ++fails;
            }
            *(uint64_t*)was += base - 0x180000000ull;
            memcpy(img + s.rva, was, 8);
            ++moved;
        }
        if (moved != 3) {
            printf("FAIL signature check: %d address rows, expected 3\n", moved);
            ++fails;
        }
    }

    // 2. the installer, for real: every signature row, the three type objects, twelve hooks and the
    //    six of the launch trace
    void (*savedHookLog)(const char*, ...) = HqHookLog;
    HqHookLog = Log;
    g_h1LogCount = 0;
    g_optH1Net = 0;
    H1InstallNet(img);
    if (g_h1n.installed || g_h1LogCount != 0 || *(uint8_t*)(img + H1N_DISPATCH) != 0x4C) {
        printf("FAIL installer: h1_net4=0 must leave halo1.dll alone\n");
        ++fails;
    }
    g_optH1Net = 1;
    H1InstallNet(img);
    const int installed = H1Logged("installed at");
    const int wantHooks = (int)H1N_HOOK_COUNT + (int)H1N_TRACE_COUNT + 4;
    if (!g_h1n.installed || g_h1n.traced != (int)H1N_TRACE_COUNT || installed != wantHooks || g_h1LogCount != wantHooks) {
        printf("FAIL installer: installed = %d, %d of %d trace hooks, %d hook lines of %d, %d lines in all\n",
               g_h1n.installed, g_h1n.traced, (int)H1N_TRACE_COUNT, installed, wantHooks, g_h1LogCount);
        for (int i = 0; i < g_h1LogCount; ++i) printf("   %s\n", g_h1Log[i]);
        ++fails;
    }
    for (size_t i = 0; i < H1N_HOOK_COUNT; ++i) {
        if (*(uint8_t*)(img + kH1nHooks[i].rva) != 0xE9) {
            printf("FAIL installer: %s has no jump\n", kH1nHooks[i].what);
            ++fails;
        }
    }
    for (size_t i = 0; i < H1N_TRACE_COUNT; ++i) {
        if (*(uint8_t*)(img + kH1nTrace[i].rva) != 0xE9) {
            printf("FAIL installer: %s has no jump\n", kH1nTrace[i].what);
            ++fails;
        }
    }
    HqHookLog = savedHookLog;
    if (fails) {
        printf("halo1 transport self-test: FAILED (the hooks are not in)\n");
        VirtualFree(img, 0, MEM_RELEASE);
        return fails;
    }

    // Test the actual campaign gate and selector with a single available start.
    {
        const auto saved = g_h1n.base;
        const auto stock = H1StockStart;
        auto mock = (uint8_t*)VirtualAlloc(NULL, H1_TICK_TIMES + 8, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!mock) return 1;
        g_h1n.base = mock;
        int ticks[4] = {};
        *(int**)H1nAt(H1_TICK_TIMES) = ticks;
        *(uint64_t*)H1nAt(H1_SCENARIO) = 1;
        H1StockStart = [](uint32_t id) { return (id & 0xffff) == 0 ? 7 : -1; };
        for (int role = 0; role <= 1; ++role) {
            *(int*)H1nAt(H1_IS_CLIENT) = role;
            *(uint64_t*)H1nAt(H1_SESSION) = 10 + role;
            *(int*)H1nAt(H1_PLAYER_COUNT) = 2;
            bool ok = H1ChooseStart(0x10000) == 7 && H1ChooseStart(0x20001) == 7;
            H1ChooseStart(0);
            ++ticks[3];
            ok &= H1ChooseStart(1) == -1;
            H1ChooseStart(0);
            ++*(uint64_t*)H1nAt(H1_SESSION);
            ok &= H1ChooseStart(1) == -1;
            *(int*)H1nAt(H1_PLAYER_COUNT) = 1;
            H1ChooseStart(0);
            ok &= H1ChooseStart(1) == -1;
            printf("%s CE single start, two players, role %d\n", ok ? "ok" : "FAIL", role);
            if (!ok) ++fails;
        }
        g_h1Starts = {};
        g_h1StartSession = 0;
        g_h1n.base = saved;
        H1StockStart = stock;
        VirtualFree(mock, 0, MEM_RELEASE);
    }

    // Call the mapped collector via the hook. An ordinary query must preserve
    // both XMM arguments, the unit datum and all five stack arguments.
    {
        float pos[] = {1, 2, 4};
        alignas(8) uint8_t list[0x12000] = {};
        ((H1PillFn)(img + H1_ADD_PILL))(pos, 2.0f, 0.75f, 123, 456, 7, 8, 9, list);
        if (*(short*)list != 2 || *(short*)(list+2) != 1 || *(int*)(list+8) != 123 ||
            *(int*)(list+12) != 456 || list[16] != 7 || list[17] != 8 || *(short*)(list+18) != 9 ||
            *(float*)(list+32) != 0.75f || *(float*)(list+56) != 2.0f) {
            printf("FAIL CE collision collector forwarding\n");
            ++fails;
        }
    }

    // Exercise the real binary search through its trampoline with a synthetic
    // session. Keys 0 and 2 exist before peer 2 arrives. Then add 4 and 6.
    if (g_h1n.installed && g_h1n.hasPlayer) {
        const uint8_t lookupCall[] = {0x8b,0xd6,0x48,0x8b,0xcf,0xe8,0x7e,0xcd,0x38,0};
        const void* site = img + H1N_LOOKUP_RET;
        uint64_t sessionData[40] = {};
        uint64_t entries[] = {0,1,2,1,4,1,6,1};
        sessionData[0x120/8] = (uint64_t)entries;
        bool valid = !memcmp(img + H1N_LOOKUP_RET - sizeof(lookupCall), lookupCall, sizeof(lookupCall));
        g_h1n.tracing = 1;
        const int tables[] = {0x180c4f0, 0x17fb3c8};
        for (int v : tables) {
            sessionData[0] = (uint64_t)(img + v);
            sessionData[0x128/8] = 2;
            g_h1n.threshold = 3;
            valid = valid && H1nMatchLookup(sessionData, 1, site) && !H1nMatchLookup(sessionData, 2, site)
                && H1nMatchLookup(sessionData, 2, nullptr);
            g_h1n.threshold = 2;
            valid = valid && H1nMatchLookup(sessionData, 2, site);
            g_h1n.threshold = 4;
            sessionData[0x128/8] = 3;
            valid = valid && H1nMatchLookup(sessionData, 2, site) && !H1nMatchLookup(sessionData, 3, site);
            sessionData[0x128/8] = 4;
            valid = valid && H1nMatchLookup(sessionData, 3, site);
        }
        if (!valid) {
            printf("FAIL matchmaking: player key collision or unexpected registration table\n");
            ++fails;
        }
        g_h1n.threshold = g_h1n.tracing = 0;
        g_h1LogCount = 0;
    }
    if (g_h1n.installed) {
        const uint8_t wrapCall[] = {0xe8,0x7e,0x49,0x00,0x00};
        const void* initSite = img + H1N_INIT_WRAP_RET;
        bool valid = !memcmp(img + H1N_INIT_WRAP_RET - 5, wrapCall, sizeof(wrapCall));
        auto countPlayers = (decltype(g_h1n.scriptCount))(img + 0x64fc0);
        int session[80] = {}, other[80] = {};
        g_h1n.tracing = 1;
        for (int n = 2; n <= 4; ++n) {
            g_h1n.threshold = n;
            session[0x128/4] = other[0x128/4] = n;
            H1nBeginMode(session, nullptr);
            valid = valid && countPlayers(session) == n;
            H1nBeginMode(session, initSite);
            valid = valid && countPlayers(other) == n && countPlayers(session) == 2 &&
                    countPlayers(session) == 2 && countPlayers(session) == n && session[0x128/4] == n;
            H1nEndMode();
            H1nBeginMode(session, initSite);
            H1nEndMode();
            valid = valid && countPlayers(session) == n;
        }
        g_h1n.threshold = g_h1n.tracing = 0;
        if (!valid) {
            printf("FAIL campaign mode count or session isolation\n");
            ++fails;
        }
        g_h1LogCount = 0;
    }
    // 3. the hooks' bodies with the mock engine behind the trampolines and the engine functions
    g_h1n.dispatch = MockDispatch;
    g_h1n.build = MockBuild;
    g_h1n.encode = MockEncode;
    g_h1n.decode = MockDecode;
    g_h1n.pop = MockPop;
    g_h1n.tick = MockTick;
    g_h1n.send = MockSend;
    g_h1n.resend = MockResend;
    g_h1n.actionEnc = MockActionEnc;
    g_h1n.actionDec = MockActionDec;
    g_h1n.bitsWrite = MockBitsWrite;
    g_h1n.bitsRead = MockBitsRead;
    // installed through the byte-returning pointer: the hook must look at the low byte only
    g_h1n.gate = (uint8_t (*)(void*, int32_t))MockGate;
    {
        const uint8_t pumpCall[] = {0xe8,0xf7,0xe9,0xdd,0xff,0x3b,0xc6,0x74,0x0f};
        if (memcmp(img + H1N_READY_RET - 5, pumpCall, sizeof(pumpCall))) {
            printf("FAIL launch pump call site\n");
            ++fails;
        }
        g_h1n.nextReady = MockReady;
        g_h1n.flush = MockLaunchFlush;
        struct Case { int players, ready, active, pump, expected; };
        const Case cases[] = {{3,2,1,1,2},{4,3,1,1,3},{4,1,1,1,1},{4,0,1,1,0},
                              {2,3,1,1,1},{3,3,0,1,1},{4,3,1,0,1},{3,3,1,1,2}};
        for (auto c : cases) {
            LaunchQueue q = {c.ready,0,0,0,0};
            g_h1n.threshold = c.players;
            g_h1n.tracing = c.active;
            int peer = H1nLaunchPass(&q, c.pump ? img + H1N_READY_RET : nullptr);
            if (peer >= 0) MockLaunchFlush(&q);
            if (q.sent != c.expected || q.open || q.errors) {
                printf("FAIL launch pump for %d players: sent %d expected %d errors %d\n",
                       c.players, q.sent, c.expected, q.errors);
                ++fails;
            }
        }
        g_h1n.threshold = g_h1n.tracing = 0;
        g_h1LogCount = 0;
    }
    g_h1n.flush = MockFlush;
    g_h1n.erase = MockErase;
    g_h1n.sessionFix = MockSessionFix;
    g_h1n.matchmake = MockMatchmake;
    g_h1n.mccEvent = MockMccEvent;
    g_h1n.accept = MockAccept;
    g_h1n.squad = MockSquad;
    g_h1n.join = MockJoin;
    g_h1n.host = MockHost;
    g_h1n.announce = MockAnnounce;
    if (g_h1n.installed && g_h1n.traced == (int)H1N_TRACE_COUNT) {
        // Verify both return addresses label calls to the event dispatcher in this build.
        const int sites[] = {0x66905, 0x669cd};
        for (int site : sites) {
            if (img[site-5] != 0xe8 || site + *(int32_t*)(img + site - 4) != 0x189120) {
                printf("FAIL script event call at %x\n", site);
                ++fails;
            }
        }
        int forwarded = 0;
        g_h1n.gameEntry = [](void* s, void* map, uint32_t mode, uintptr_t option, uintptr_t net) {
            if (s == map && mode == 2 && option == 3 && net == 1) ++*(int*)s;
        };
        g_h1n.levelEntry = [](void* s, void* map, void* path, uint32_t mode, uintptr_t option) {
            if (s == map && s == path && mode == 3 && option == 1) ++*(int*)s;
        };
        g_h1LogCount = 0;
        ((decltype(g_h1n.gameEntry))(img + 0x67ab0))(&forwarded, &forwarded, 2, 3, 1);
        ((decltype(g_h1n.levelEntry))(img + 0x66df0))(&forwarded, &forwarded, &forwarded, 3, 1);
        if (forwarded != 2 || H1Logged("game entry returned") != 1 || H1Logged("level entry returned") != 1) {
            printf("FAIL launch trace forwarding or return markers\n");
            ++fails;
        }
        g_h1LogCount = 0;
    }
    {
        uint8_t m[0x190] = {}, records[0x118 * 3] = {}, events[0x50 * 2] = {};
        int* sync = (int*)(img + 0x2D603A4);
        int* accept = (int*)(img + 0x2D603A0);
        const int oldSync = *sync, oldAccept = *accept;
        *sync = 91; *accept = 92;
        *(int*)(m + 0x50) = 3;
        *(uint8_t**)(m + 0x48) = records;
        uint8_t* r = records + 2 * 0x118;
        *(uint8_t**)(r + 0xb0) = events;
        *(int*)(r + 0xb8) = *(int*)(r + 0xbc) = 2;
        *(int*)events = 91;
        *(uint16_t*)(events + 4) = 65535;
        *(int*)(events + 0x50) = 92;
        *(uint64_t*)(events + 0x50 + 24) = 4;
        g_h1LogCount = 0;
        g_h1n.tracing = 1;
        H1nInspectQueue(m, 3, 1);
        H1nInspectQueue(m, 2, 1);
        H1nInspectQueue(m, 2, 1);
        g_h1n.tracing = 0;
        H1nInspectQueue(m, 2, 1);
        *sync = oldSync; *accept = oldAccept;
        if (g_h1LogCount != 2 || H1Logged("sync id 91 seq 65535") != 1 ||
            H1Logged("accept id 92 seq 0 pending 0 target 4") != 1) {
            printf("FAIL handshake: wrong machine, sequence or destination\n");
            ++fails;
        }
        g_h1LogCount = 0;
    }
    // Execute the installed hook AND the mapped stock state-5 branch.
    // Replace only the imported clock. No live session or socket is needed.
    {
        auto clock = (DWORD (WINAPI **)())(img + H1_STREAM_CLOCK);
        auto savedClock = *clock;
        *clock = TestStreamClock;
        auto poll = (decltype(g_h1n.streamPoll))(img + H1_STREAM_POLL);
        uint8_t packet[256] = {};
        int checks = 0, bad = 0;
        for (int layout = 0; layout <= 1; ++layout) for (int role = 0; role < 4; ++role) {
            H1Layout(layout, 4);
            H1World(role, 4);
            H1LoadBegin(H1nU64(H1_SESSION));
            for (int p = role ? 0 : 1; p < (role ? 1 : 4); ++p) {
                uint8_t* c = g_wStream + g_wMap[p] * 0xd0 + 0x60;
                auto check = [&](unsigned elapsed, unsigned age, bool alive) {
                    memset(c, 0, 0x70);
                    *(int*)c = 5;
                    *(uint16_t*)(c+0x18) = 7000;
                    const uint16_t rx = (uint16_t)(8000 - age);
                    *(uint16_t*)(c+0x1a) = rx;
                    g_h1n.loadStart = GetTickCount() - elapsed;
                    const int bytes = poll(c, packet);
                    ++checks;
                    if (*(uint16_t*)(c+0x1a) != rx ||
                        (alive ? (*(int*)c != 5 || bytes != 33 || *(uint16_t*)(c+0x18) != 8000)
                               : (*(int*)c != 0 || bytes != -1 || *(int*)(c+0x1c) != 5))) {
                        ++bad;
                        printf("FAIL timeout role %d peer %d age %u state %d bytes %d\n",
                               role, p, age, *(int*)c, bytes);
                    }
                };
                check(19188, 19188, true);
                check(41000, 41000, true);
                check(59000, 59000, true);
                check(60010, 60010, false);
                check(60010, 500, true);
                H1LoadEnd("test play");
                check(20000, 19188, false);
                H1LoadBegin(H1nU64(H1_SESSION));
                ++*(uint64_t*)(img + H1_SESSION);
                check(20000, 19188, false);
                --*(uint64_t*)(img + H1_SESSION);
            }
            H1LoadEnd("test reset");
        }
        *clock = savedClock;
        g_h1LogCount = 0;
        printf("CE loading timeout: %d checks, %d failed\n", checks, bad);
        fails += bad;
    }
    {
        H1World(2, 4);
        auto& h = g_h1n;
        h.net.role=2; h.net.active=1; h.transition=true;
        h.loadActive=1; h.loadStart=100; h.loadSession=H1nU64(H1_SESSION);
        int times[4]={1}, record[27]={};
        record[25]=20341;
        auto oldTimes=H1nU64(H1_TICK_TIMES),oldQueue=H1nU64(H1_IN_QUEUE);
        *(int**)H1nAt(H1_TICK_TIMES)=times;
        *(int**)H1nAt(H1_IN_QUEUE)=record;
        *(int*)H1nAt(H1_IN_QUEUE_COUNT)=1064;
        *(int*)H1nAt(H1_REC_COUNTER)=20340;
        *(int*)H1nAt(H1_BUFFERED)=0;
        *(int*)H1nAt(H1_FRAME_DEBT)=3000;
        *H1nAt(H1_START_FLAG)=1;
        H1TransitionPoll(110);
        H1TransitionPoll(1800);
        int bad=H1nI32(H1_FRAME_DEBT)!=3000;
        auto e=hq_h1::ExtAt(h.net.ext,20341);
        e->valid=1; e->number=20341;
        record[24]=13; H1TransitionPoll(1810);
        bad+=H1nI32(H1_FRAME_DEBT)!=3000;
        record[24]=0; H1TransitionPoll(1820);
        bad+=H1nI32(H1_FRAME_DEBT)!=3000;
        H1TransitionPoll(3390);
        bad+=H1nI32(H1_FRAME_DEBT)!=0 || H1nI32(H1_IN_QUEUE_COUNT)!=1064 || H1nI32(H1_REC_COUNTER)!=20340;
        printf("CE transition replay: %d failed\n",bad);
        fails+=bad;
        *(uint64_t*)H1nAt(H1_TICK_TIMES)=oldTimes;
        *(uint64_t*)H1nAt(H1_IN_QUEUE)=oldQueue;
        *(int*)H1nAt(H1_IN_QUEUE_COUNT)=0;
        *(int*)H1nAt(H1_REC_COUNTER)=0;
        h.loadActive=0; h.transition=false; h.net.active=0;
    }
    // the record type's storage comes from the mock (the engine's allocator is not running)
    void** recVtable = *(void***)(img + H1N_TYPE_REC);
    recVtable[0] = (void*)MockCreate;
    recVtable[3] = (void*)MockFree;
    uint8_t* const sink = img + H1N_OUT_QUEUE - 0x18;               // the dispatcher's first argument
    void* holder[2];
    const FnH1Dispatch dispatch = (FnH1Dispatch)(void*)H1nAt(H1N_DISPATCH);
    const FnH1Build build = (FnH1Build)(void*)H1nAt(H1N_BUILD);
    const FnH1Decode decode = (FnH1Decode)(void*)H1nAt(H1N_DECODE);
    const FnH1Pop pop = (FnH1Pop)(void*)H1nAt(H1N_POP);
    const FnH1Tick tick = (FnH1Tick)(void*)H1nAt(H1N_TICK);
    const FnH1Resend resend = (FnH1Resend)(void*)H1nAt(H1N_RESEND);
    int32_t* const queued = (int32_t*)(img + H1N_OUT_QUEUE + 8);
    uint8_t* const players = testPlayers + 0x40;
    const int kFirst = 1000;                                        // the first record the host builds
    const int kOld = 11;                                            // unacknowledged records already in the queue

    for (int layout = 0; layout < 2; ++layout) {
        for (int machines = 2; machines <= 4; ++machines) {
            g_optH1Pass = layout;
            H1Layout(layout, machines);
            // ---- the host gets every guest's input, builds records, sends them
            H1World(0, machines);
            tick();
            if (!g_h1n.net.active || g_h1n.net.role != 0 || g_h1n.net.guests != (uint8_t)((1 << machines) - 2) ||
                g_h1n.peerCount != machines - 1) {
                printf("  FAIL %d players, host start: active %d, role %d, guests %x, peers %d\n", machines, g_h1n.net.active,
                       g_h1n.net.role, (unsigned)g_h1n.net.guests, g_h1n.peerCount);
                ++fails;
            }
            const int32_t sinkBefore = *(const int32_t*)(sink + 0x60);      // what the stock branch last took
            // kOld records without an acknowledgement; the guests acknowledge different numbers and the
            // smallest one counts, so the queue keeps what the slowest guest may still ask for
            for (int i = 0; i < kOld; ++i) {
                memset(g_wQueue + (size_t)i * hq_h1::kRecord, 0, hq_h1::kRecord);
                *(int32_t*)(g_wQueue + (size_t)i * hq_h1::kRecord + 0x64) = kFirst - kOld + i;
            }
            *queued = kOld;
            *(int32_t*)H1nAt(H1_DET_FRAME) = kFirst;
            *(int32_t*)H1nAt(H1_DET_SEQ) = kFirst;
            *(int32_t*)H1nAt(H1N_OUT_BASE) = kFirst - 10;
            H1LoadBegin(H1nU64(H1_SESSION));
            // guest 2 pauses, guest 3 has not started; the acknowledgements differ (the smallest counts).
            // The inputs arrive from the last guest to the first, so the pruning of guests 2 and 3 is seen
            for (int p = machines - 1; p >= 1; --p) {
                H1CraftRaw(g_wRaw[p], p, p == 2, p != 3, kFirst - 4 * p);
                holder[0] = &g_wRaw[p];
                holder[1] = img + H1N_TYPE_RAW;
                // the engine passes an int: whatever is in the upper half must not matter
                dispatch(sink, p | (p == 1 ? 0x5A5A000000000000ll : 0), 1, 0, holder);
                if (!!g_h1n.loadActive != (p > 1 || machines == 4)) {
                    printf("FAIL host loading guard after peer %d of %d\n", p, machines);
                    ++fails;
                }
                if (p > 1 && (*queued != kOld || sink[0x69] || *(int32_t*)(sink + 0x64) != -1)) {
                    printf("FAIL records retired before guest 1 loaded\n");
                    ++fails;
                }
                if (!g_h1n.net.have[p] || g_h1n.net.stRaw[p] != 1 || memcmp(g_h1n.net.raw[p], &g_wRaw[p], hq_h1::kRawSize) != 0) {
                    printf("  FAIL %d players: the RAW input of guest %d is not kept\n", machines, p);
                    ++fails;
                }
            }
            // the queue keeps what the slowest guest may still ask for: two players - the stock branch
            // prunes with the minimum only once guest 1 arrives last.
            const uint8_t wantPause = machines > 2 ? 1 : 0, wantStarted = machines > 3 ? 0 : 1;
            const int wantQueued = kFirst - (machines == 2 ? 997 : machines == 3 ? 993 : 989);
            // Guest 1 arrives last. Until then no record can be retired.
            const uint32_t wantPruned = 0;
            if (g_m.dispatched != 1 || sink[0x68] != wantPause || sink[0x69] != wantStarted || *queued != wantQueued ||
                g_h1n.net.stPruned != wantPruned) {
                printf("  FAIL %d players, combined state: stock branch ran %d times, pause %u, started %u, %d records left,"
                       " %u pruned (want 1, %u, %u, %d, %u)\n", machines, g_m.dispatched, sink[0x68], sink[0x69], *queued,
                       g_h1n.net.stPruned, (unsigned)wantPause, (unsigned)wantStarted, wantQueued, wantPruned);
                ++fails;
            }
            const int first = kFirst - wantQueued;                        // the oldest record still queued
                const hq_h1::Raw* seen = (const hq_h1::Raw*)g_m.seenRaw;     // what the stock branch of guest 1 got
                // its number: above the guest's own (101) and above what the branch kept from the worlds before
                // (the glue's static at sink+0x60 outlives a session; the mod's counter starts anew with each)
                const int32_t wantSeq = (sinkBefore > 101 ? sinkBefore : 101) + 1;
                if (seen->x34 != kFirst - 4 * (machines - 1) - 1 || seen->ack != kFirst - 4 * (machines - 1) || seen->mask != 0 || seen->seq != wantSeq ||
                    memcmp(seen->action, g_wRaw[1].action, hq_h1::kAction) != 0 || seen->pause != 0 || seen->started != 1) {
                    printf("  FAIL %d players: the stock branch got ack %d, mask %llx, seq %d, pause %u, started %u (want %d, 0,"
                           " %d, 0, 1)\n", machines, seen->ack, (unsigned long long)seen->mask, seen->seq, (unsigned)seen->pause,
                           (unsigned)seen->started, kFirst - 4 * (machines - 1), wantSeq);
                    ++fails;
                }
            if (g_h1n.net.stSender[1] != 1 || g_h1n.net.stSender[2] != (machines > 2 ? 1u : 0u) ||
                g_h1n.net.stSender[3] != (machines > 3 ? 1u : 0u) || g_h1n.net.stSender[0] != 0) {
                printf("  FAIL %d players: sender counters %u %u %u %u\n", machines, g_h1n.net.stSender[0],
                       g_h1n.net.stSender[1], g_h1n.net.stSender[2], g_h1n.net.stSender[3]);
                ++fails;
            }
            // three simulation steps: the blob holds the host's action in slot 0; the stock merge would
            // have put guest 1's action into slot 1 and set mask bits 0 and 1
            uint8_t blob[0xC + 4 * hq_h1::kAction];
            memset(blob, 0, sizeof(blob));
            for (int i = 0; i < hq_h1::kAction; ++i) blob[0xC + i] = (uint8_t)(0xA0 + i);
            for (int step = 0; step < 3; ++step) {
                tick();
                *(uint32_t*)(blob + 8) = 3;
                build(blob + 0xC);
            }
            if (g_m.built != 3 || *queued != kOld + 3 - (kOld - wantQueued) || *(int32_t*)H1nAt(H1_DET_FRAME) != kFirst + 3) {
                printf("  FAIL %d players: built %d, queued %d, next number %d (want 3, %d, %d)\n", machines, g_m.built, *queued,
                       *(int32_t*)H1nAt(H1_DET_FRAME), wantQueued + 3, kFirst + 3);
                ++fails;
            }
            const uint8_t wantMask = (uint8_t)((1 << machines) - 1);
            uint8_t wantSlot[hq_h1::kAction];
            memset(wantSlot, 0, sizeof(wantSlot));
            hq_h1::SlotFrom(wantSlot, g_wRaw[1].action);
            if (*(uint8_t*)(blob + 8) != wantMask || memcmp(blob + 0xC + hq_h1::kAction, wantSlot, hq_h1::kAction) != 0 ||
                (machines > 2 && memcmp(blob + 0xC + 2 * hq_h1::kAction, g_wRaw[2].action, 0x18) != 0)) {
                printf("  FAIL %d players: the blob after the build: mask %x (want %x), slot 1 %s\n", machines,
                       (unsigned)*(uint8_t*)(blob + 8), (unsigned)wantMask,
                       memcmp(blob + 0xC + hq_h1::kAction, wantSlot, hq_h1::kAction) == 0 ? "ok" : "wrong");
                ++fails;
            }
            // one pass more without a new record: up to three of the oldest records again
            tick();
            resend();
            const int guests = machines - 1;
            if (g_m.sentCount != 12 * guests || g_m.flushes != 4 * guests || *(int32_t*)H1nAt(H1N_FLUSHED) != -1 ||
                *(int32_t*)H1nAt(H1N_FLOW_OK) != 1 || *(uint8_t*)H1nAt(H1N_FLOW_FLAG) != 1 || g_m.gates != 4 * guests ||
                g_m.lastGate != guests) {
                printf("  FAIL %d players, resender: sent %d, flushes %d, gates %d (last %d), flushed flag %d, flow ok %d,"
                       " guard %u\n", machines, g_m.sentCount, g_m.flushes, g_m.gates, g_m.lastGate,
                       *(int32_t*)H1nAt(H1N_FLUSHED), *(int32_t*)H1nAt(H1N_FLOW_OK), (unsigned)*(uint8_t*)H1nAt(H1N_FLOW_FLAG));
                ++fails;
            }
            const int hostSent = g_m.sentCount;
            // every record the passes sent carries the resender's stamp in the stock field (+0x68): the
            // 12 sends went to as many different records as there are (never-sent ones first)
            int stamped = 0;
            for (int i = 0; i < *queued; ++i)
                stamped += *(int32_t*)(g_wQueue + (size_t)i * hq_h1::kRecord + hq_h1::kRecordSent) != 0;
            // the gate was asked for PEERS 1..n, one pass after the other, whatever their records are
            bool asked = g_m.gates == 4 * guests;
            for (int i = 0; asked && i < g_m.gates; ++i) asked = g_m.gatePeers[i] == i % guests + 1;
            if (!asked || g_h1n.peerCount != guests) {
                printf("  FAIL %d players (layout %d): the gate was asked for", machines, layout);
                for (int i = 0; i < g_m.gates && i < 16; ++i) printf(" %d", g_m.gatePeers[i]);
                printf(" (want 1..%d four times over)\n", guests);
                ++fails;
            }
            if (g_h1n.net.stGateOk != (uint32_t)(4 * guests) || g_h1n.net.stGateConn || g_h1n.net.stGateWin ||
                g_h1n.net.stGateNo || stamped != *queued) {
                printf("  FAIL %d players, resender: gates ok %u (refused %u/%u/%u), %d of %d records stamped\n", machines,
                       g_h1n.net.stGateOk, g_h1n.net.stGateConn, g_h1n.net.stGateWin, g_h1n.net.stGateNo, stamped, *queued);
                ++fails;
            }
            // a closed gate ends the guest's pass: nothing is sent and nothing flushed, and the records the
            // plan had as never sent stay so. The engine's gate answers in the low byte only (0x...00 when
            // closed); v0.14-h1.5 read the whole register and sent on - in the test of 2026-12-24 that put
            // 2700 copies of two records into the engine's queue while a guest was still loading
            {
                const int sentBefore = g_m.sentCount, flushesBefore = g_m.flushes;
                int32_t nextBefore[hq_h1::kPlayers];
                memcpy(nextBefore, g_h1n.net.nextSend, sizeof(nextBefore));
                const uint32_t okBefore = g_h1n.net.stGateOk, winBefore = g_h1n.net.stGateWin;
                g_m.gateOpen = 0;
                for (int p = 1; p < machines; ++p)                                   // the record's channel: full
                    *(uint8_t*)(g_wTCh + g_wMap[p] * H1M_MACHINE_SIZE + H1X_ACKED) = (uint8_t)(12 + g_wMap[p] - 0x20);
                *(uint8_t*)H1nAt(H1N_FLOW_FLAG) = 0;
                resend();
                g_m.gateOpen = 1;
                for (int p = 1; p < machines; ++p) *(uint8_t*)(g_wTCh + g_wMap[p] * H1M_MACHINE_SIZE + H1X_ACKED) = 10;
                if (g_m.sentCount != sentBefore || g_m.flushes != flushesBefore || g_h1n.net.stGateOk != okBefore ||
                    g_h1n.net.stGateWin != winBefore + (uint32_t)guests || g_h1n.net.stGateConn || g_h1n.net.stGateNo ||
                    memcmp(nextBefore, g_h1n.net.nextSend, sizeof(nextBefore)) != 0) {
                    printf("  FAIL %d players: a closed gate: sent %d more, flushed %d more, gates ok +%u, refused window +%u,"
                           " connection %u, other %u, next %d/%d/%d (want 0, 0, 0, %d, 0, 0, %d/%d/%d)\n", machines,
                           g_m.sentCount - sentBefore, g_m.flushes - flushesBefore, (unsigned)(g_h1n.net.stGateOk - okBefore),
                           (unsigned)(g_h1n.net.stGateWin - winBefore), (unsigned)g_h1n.net.stGateConn,
                           (unsigned)g_h1n.net.stGateNo, g_h1n.net.nextSend[1], g_h1n.net.nextSend[2], g_h1n.net.nextSend[3],
                           guests, nextBefore[1], nextBefore[2], nextBefore[3]);
                    ++fails;
                }
            }
            g_h1LogCount = 0;
            // the link in the line comes from the stream of the guest's transport channel: its times are
            // low words of the tick count (a signed 16-bit age: up to 32 s)
            const uint32_t nowMs = GetTickCount();
            *(uint16_t*)(g_wStream + g_wMap[1] * 0xD0 + H1S_LAST_TX) = (uint16_t)(nowMs - 30000);
            *(uint16_t*)(g_wStream + g_wMap[1] * 0xD0 + H1S_LAST_RX) = (uint16_t)(nowMs - 20000);
            H1NetLog(1000 * machines);                      // the worker thread's call: once, then every 100 ms
            H1NetLog(1000 * machines + 50);
            char wantGates[80];
            sprintf_s(wantGates, "gates ok %d (refused: connection 0, window %d, other 0)", 4 * guests, guests);
            // the link of PEER 1: found through M+0x58[1] whatever its record is (2 + the record: its window)
            char wantLink[96];
            sprintf_s(wantLink, "link to peer 1: known, state 2, window %d, last packet sent ", 2 + g_wMap[1]);
            const char* link = g_h1LogCount ? strstr(g_h1Log[0], wantLink) : NULL;
            int txAge = -1, rxAge = -1;
            if (link)
                sscanf(link, "link to peer 1: known, state 2, window %*d, last packet sent %d ms ago, received %d ms ago",
                       &txAge, &rxAge);
            if (g_h1LogCount != (machines > 2 ? 2 : 1) ||
                H1Logged("halo1 progress:") != (machines > 2 ? 1 : 0) || !strstr(g_h1Log[0], "net4: host") || !strstr(g_h1Log[0], "records sent 12/") ||
                !strstr(g_h1Log[0], wantGates) || !link ||
                txAge < 30000 || txAge > 30100 || rxAge < 20000 || rxAge > 20100) {
                printf("  FAIL %d players: %d log lines, first \"%s\"\n", machines, g_h1LogCount, g_h1LogCount ? g_h1Log[0] : "");
                ++fails;
            }
            if (machines == 2) {
                // a fault inside the resender is caught: the transport switches itself off for the session
                // and the log says where it happened and doing what
                uint8_t* const savedData = *(uint8_t**)H1nAt(H1N_OUT_QUEUE);
                *(uint8_t**)H1nAt(H1N_OUT_QUEUE) = (uint8_t*)(uintptr_t)0x1000;   // unmapped: the first record cannot be read
                *(uint8_t*)H1nAt(H1N_FLOW_FLAG) = 0;
                g_h1LogCount = 0;
                const uint8_t faulted = resend();
                *(uint8_t**)H1nAt(H1N_OUT_QUEUE) = savedData;
                const int lines = H1Logged("halo1 net4:");
                if (faulted != 0 || g_h1n.net.active || g_h1n.failed != g_h1n.session ||
                    H1Logged("exception C0000005 in the resender") != 1 || H1Logged("fault at WTSAPI32.dll+") != 1 ||
                    H1Logged("reading the record queue") != 1 || H1Logged("read address 1064") != 1 || lines != 3) {
                    printf("  FAIL %d players: a fault in the resender: returned %u, active %d, %d lines\n", machines,
                           (unsigned)faulted, g_h1n.net.active, lines);
                    for (int i = 0; i < g_h1LogCount; ++i) printf("   %s\n", g_h1Log[i]);
                    ++fails;
                }
            }
            H1LoadEnd("mock host done");
            // ---- every guest reads what it was sent, pops the records, merges them into its blob
            for (int p = 1; p < machines; ++p) {
                g_optH1Pass = !layout; // guest INI must be ignored
                H1World(p, machines);
                if (machines > 2) {
                    g_h1n.threshold = machines;
                    H1nSessionFix(nullptr);
                    if (!g_h1n.net.active || g_h1n.net.role != p) {
                        printf("FAIL guest %d decoder inactive before first tick\n", p);
                        ++fails;
                    }
                    g_h1n.threshold = 0;
                }
                tick();
                const uint8_t wantGuests = (uint8_t)(((1 << machines) - 2) & ~(1 << p));
                if (!g_h1n.net.active || g_h1n.net.role != p || g_h1n.net.guests != wantGuests) {
                    printf("  FAIL %d players, guest %d start: active %d, role %d, guests %x\n", machines, p, g_h1n.net.active,
                           g_h1n.net.role, (unsigned)g_h1n.net.guests);
                    ++fails;
                }
                // the worker thread's line on a guest finds the link to the host: through the index the stock
                // RAW sender hands the gate (v0.14-h1.5 looked up "the host machine" and said "unknown" all
                // through the test of 2026-12-24)
                g_h1LogCount = 0;
                H1NetLog(1000 * machines + 500 + 100 * p);
                char wantHost[96];
                sprintf_s(wantHost, "link to the host (peer 0): known, state 2, window 2");
                if (g_h1LogCount != 1 || !strstr(g_h1Log[0], "net4: guest") || !strstr(g_h1Log[0], wantHost)) {
                    printf("  FAIL %d players, guest %d: %d log lines, first \"%s\"\n", machines, p, g_h1LogCount,
                           g_h1LogCount ? g_h1Log[0] : "");
                    ++fails;
                }
                uint8_t rec[hq_h1::kRecord];
                bool seenNumber[16] = {false};
                for (int index = 0; index < hostSent; ++index) {
                    if (g_h1Sent[index].mask != (1u << p)) continue;
                    if (g_h1Sent[index].id != 102) {
                        printf("  FAIL %d players: send %d went with id %d (want 102)\n", machines, index, g_h1Sent[index].id);
                        ++fails;
                    }
                    H1ReadSent(decode, index, rec);
                    const int number = *(int32_t*)(rec + 0x64);
                    if (number < first || number > kFirst + 2 || g_m.badToken) {
                        printf("  FAIL %d players, guest %d: send %d carries record %d (want %d..%d), bad tokens %d\n", machines, p,
                               index, number, first, kFirst + 2, g_m.badToken);
                        ++fails;
                        continue;
                    }
                    if (number >= kFirst - 3) seenNumber[number - (kFirst - 3)] = true;
                    // the stock fields: the host's action and the guest's own, as the host recorded them
                    // (the records the test queued by hand carry nothing)
                    uint8_t want[hq_h1::kAction] = {0}, slot1[hq_h1::kAction] = {0}, want1[hq_h1::kAction] = {0};
                    if (number >= kFirst) {
                        hq_h1::Compact(want, blob + 0xC, 0);
                        hq_h1::SlotFrom(slot1, g_wRaw[1].action);       // the stock record carries guest 1's action
                        hq_h1::Compact(want1, slot1, 1);
                    }
                    if (memcmp(rec, want, hq_h1::kAction) != 0 || memcmp(rec + hq_h1::kAction, want1, hq_h1::kAction) != 0) {
                        printf("  FAIL %d players, guest %d: the stock actions of record %d differ\n", machines, p, number);
                        ++fails;
                    }
                    // the simulation: the record is taken, the stock merge fills slots 0 and 1, then the mod's part
                    memcpy(g_m.inQueue, rec, hq_h1::kRecord);
                    // A second record replaces the first during pop.
                    g_m.inCount = 2;
                    *(int32_t*)(g_m.inQueue + hq_h1::kRecord + 0x64) = number + 1;
                    *(uint8_t**)(img + H1_IN_QUEUE) = g_m.inQueue;
                    *(int32_t*)(img + H1_IN_QUEUE_COUNT) = g_m.inCount;
                    uint8_t mine[0xC + 4 * hq_h1::kAction];
                    memset(mine, 0, sizeof(mine));
                    *(int32_t*)(mine + 0x64) = -123;
                    pop(mine);
                    if (g_h1n.lastPopped != number || *(int32_t*)(mine + 0x64) != -123) {
                        printf("FAIL guest pop: expected head %d, got %d\n", number, g_h1n.lastPopped);
                        ++fails;
                    }
                    *(int32_t*)(mine + 0x64) = 0;
                    *(uint32_t*)(mine + 8) = 3;
                    memcpy(mine + 0xC, rec, hq_h1::kAction);
                    memcpy(mine + 0xC + hq_h1::kAction, rec + hq_h1::kAction, hq_h1::kAction);
                    H1nPostMerge(mine, (uint32_t*)(mine + 8));
                    if (machines > 2 && !!g_h1n.loadActive != (g_h1n.net.stMerged < 2)) {
                        printf("FAIL guest loading guard after %u merges\n", g_h1n.net.stMerged);
                        ++fails;
                    }
                    if (g_h1n.net.passPlayers != (unsigned)layout) {
                        printf("FAIL collision setting record %d\n", number);
                        ++fails;
                    }
                    for (int q = 2; q < 4; ++q) {
                        const bool present = q < machines && number >= kFirst;
                        memset(want, 0, sizeof(want));
                        if (present) {
                            hq_h1::SlotFrom(want, g_wRaw[q].action);      // the host's slot q ...
                            uint8_t wire[hq_h1::kAction];
                            hq_h1::Compact(wire, want, q);                // ... as the record carries it
                            memset(want, 0, sizeof(want));
                            hq_h1::SlotFrom(want, wire);
                        }
                        if (memcmp(mine + 0xC + q * hq_h1::kAction, want, hq_h1::kAction) != 0) {
                            printf("  FAIL %d players, guest %d: slot %d of record %d after the merge (%s)\n", machines, p, q,
                                   number, present ? "the action is wrong" : "an absent player was written");
                            ++fails;
                        }
                    }
                    const uint32_t wantMerged = 3 | (number >= kFirst ? ((uint32_t)wantMask & 0xCu) : 0u);
                    if (*(uint32_t*)(mine + 8) != wantMerged) {
                        printf("  FAIL %d players, guest %d: mask after the merge of %d is %x (want %x)\n", machines, p, number,
                               *(uint32_t*)(mine + 8), (unsigned)wantMerged);
                        ++fails;
                    }
                }
                // guest 1 has acknowledged 996: in four passes it must have got every record from 997 on
                if (p == 1) {
                    for (int n = kFirst - 3; n <= kFirst + 2; ++n) {
                        if (seenNumber[n - (kFirst - 3)]) continue;
                        printf("  FAIL %d players: guest 1 was not sent record %d in four passes\n", machines, n);
                        ++fails;
                    }
                }
                if (g_h1n.net.stDec != 12 || g_h1n.net.stMerged != 12 || g_m.pops != 12 || g_m.badToken) {
                    printf("  FAIL %d players, guest %d: decoded %u, merged %u, popped %d, bad tokens %d (want 12, 12, 12, 0)\n",
                           machines, p, g_h1n.net.stDec, g_h1n.net.stMerged, g_m.pops, g_m.badToken);
                    ++fails;
                }
            }
            // ---- skins: the host keeps every guest's and writes each into that player's record
            H1World(0, machines);
            tick();
            for (int p = 1; p < machines; ++p) {
                uint8_t skins[hq_h1::kSkins];
                for (int i = 0; i < hq_h1::kSkins; ++i) skins[i] = (uint8_t)(0x30 * p + i);
                holder[0] = skins;
                holder[1] = img + H1N_TYPE_SKINS;
                dispatch(sink, 0x7FFF000000000000ll | (unsigned)p, 3, 0, holder);
                if (!(g_h1n.net.skinsHave & (1u << p)) || memcmp(g_h1n.net.skins[p], skins, hq_h1::kSkins) != 0) {
                    printf("  FAIL %d players: the skins of guest %d are not kept\n", machines, p);
                    ++fails;
                }
            }
            *(uint8_t*)H1nAt(H1_SKINS_HAVE) = 1;
            tick();
            for (int q = 0; q < 4; ++q) {
                const bool want = q >= 1 && q < machines;
                bool has = false;
                for (int i = 0; i < hq_h1::kSkins; ++i) has |= players[q * H1_PLAYER_SIZE + 0xAE + i] != 0;
                if (has != want) {
                    printf("  FAIL %d players: player %d's record has skins: %d (want %d)\n", machines, q, has, want);
                    ++fails;
                }
            }
            if (g_m.tickFlag != 0) {
                printf("  FAIL %d players: the stock tick would apply skins again (flag %d)\n", machines, g_m.tickFlag);
                ++fails;
            }
            // a guest: the host's skins (whatever the sender argument says) go into player 0's record
            H1World(machines - 1, machines);
            tick();
            uint8_t skins[hq_h1::kSkins];
            for (int i = 0; i < hq_h1::kSkins; ++i) skins[i] = (uint8_t)(0x90 + i);
            holder[0] = skins;
            holder[1] = img + H1N_TYPE_SKINS;
            dispatch(sink, 0x1234000000000000ll, 3, 0, holder);
            *(uint8_t*)H1nAt(H1_SKINS_HAVE) = 1;
            tick();
            if (memcmp(players + 0xAE, skins, hq_h1::kSkins) != 0 ||
                memcmp(players + H1_PLAYER_SIZE * (machines - 1) + 0xAE, skins, hq_h1::kSkins) == 0) {
                printf("  FAIL %d players: on a guest the host's skins must land in player 0's record only\n", machines);
                ++fails;
            }
            // Map change: no player array, then a different array in the same session.
            *(uint8_t**)(img + H1_PLAYERS) = nullptr;
            *H1nAt(H1_SKINS_HAVE) = 1;
            tick();
            if (!g_h1n.net.active || g_m.tickFlag) {
                printf("  FAIL missing player array interrupted transport\n");
                ++fails;
            }
            alignas(8) static uint8_t nextPlayers[sizeof(testPlayers)];
            memcpy(nextPlayers, testPlayers, sizeof(testPlayers));
            memset(nextPlayers + 0x40 + 0xAE, 0, hq_h1::kSkins);
            *(uint8_t**)(img + H1_PLAYERS) = nextPlayers;
            *H1nAt(H1_SKINS_HAVE) = 1;
            tick();
            if (!g_h1n.net.active || memcmp(nextPlayers + 0x40 + 0xAE, skins, hq_h1::kSkins)) {
                printf("  FAIL replacement player array not used\n");
                ++fails;
            }
            // an input from a machine that is not in the game: with one guest it can only be that guest,
            // with more the sender has to say it - here it says "7", which is nobody's
            H1World(0, machines);
            tick();
            H1CraftRaw(g_wRaw[0], 7, 0, 1, 5);
            holder[0] = &g_wRaw[0];
            holder[1] = img + H1N_TYPE_RAW;
            dispatch(sink, 7, 1, 0, holder);
            const int haveAny = g_h1n.net.have[1] + g_h1n.net.have[2] + g_h1n.net.have[3];
            if (haveAny != (machines == 2 ? 1 : 0)) {
                printf("  FAIL %d players: an input from peer 7: kept for %d guests (want %d)\n", machines, haveAny,
                       machines == 2 ? 1 : 0);
                ++fails;
            }
        }
    }

    // ---- the gate hook. The stock RAW sender asks the gate for "1 - the peer of the local record":
    // the host (peer 0) for the stock game's one guest, but -1 for a guest of peer 2 and -2 for one
    // of peer 3. Called from anywhere else the gate sees the index it was given
    struct { int role; int32_t peer; bool fromRaw; int32_t want; } gates[] = {
        {1, 0, true, 0},          // the stock guest: as stock
        {2, -1, true, 0},         // guest 2: the host, not what M+0x58[-1] holds
        {3, -2, true, 0},         // guest 3
        {2, -1, false, -1},       // another caller: nothing is changed
        {0, 1, true, 1},          // the host: nothing is changed
        {1, 0, false, 0},
    };
    const void* rawRet = H1nAt(H1N_GATE_RET_RAW);
    for (const auto& t : gates) {
        const int32_t got = H1nGatePeer(t.role, t.peer, t.fromRaw ? rawRet : (const void*)&g_m, rawRet);
        if (got != t.want) {
            printf("  FAIL the gate hook: role %d, index %d, from the RAW sender %d -> %d (want %d)\n", t.role, t.peer,
                   t.fromRaw ? 1 : 0, got, t.want);
            ++fails;
        }
    }
    // through the hook itself, called from here: the gate gets what it was given. (The RAW sender's
    // own call cannot be made from the test: its return address lies inside the engine's code.)
    g_h1n.net.active = 1;
    g_h1n.net.role = 2;
    g_m.gates = 0;
    ((uint8_t (*)(void*, int32_t))H1nAt(H1N_GATE))(g_wM, -1);
    if (g_m.gates != 1 || g_m.lastGate != -1) {
        printf("  FAIL the gate hook: asked %d times, last index %d (want 1, -1)\n", g_m.gates, g_m.lastGate);
        ++fails;
    }
    g_h1n.net.active = 0;


    // ---- the engine's session: as many players as MCC brought, and the role is the local machine's
    // own peer - the engine gives the user to the player whose index is the role
    H1Layout(0, 4);                                                   // a record per peer, as with two players
    {
        struct { int32_t stock, own, members, role, players; bool want; } starts[] = {
            {0, 0, 3, 0, 3, true},        // the host of three
            {0, -1, 4, 0, 4, true},       // the host is peer 0 whatever its record says
            {1, 1, 3, 1, 3, true},        // the stock guest among three
            {1, 2, 3, 2, 3, true},        // the second guest: player 2
            {1, 3, 4, 3, 4, true},        // the third
            {1, 3, 3, 3, 4, true},        // a peer above the member count still gets its player
            {1, 2, 9, 2, 4, true},        // never more than the engine's four slots
            {1, -1, 3, 0, 0, false},      // the guest's own peer is not known yet: nothing is changed
            {1, 0, 3, 0, 0, false},       // a guest is never peer 0
            {-1, 1, 3, 0, 0, false},      // no networked session
            {1, 1, 1, 0, 0, false},       // nobody came
            {1, 4, 3, 0, 0, false},       // outside the engine's slots
        };
        for (const auto& t : starts) {
            H1nStart got = {-9, -9};
            const bool ok = H1nStartValues(t.stock, t.own, t.members, &got) == t.want &&
                            (!t.want || (got.role == t.role && got.players == t.players));
            if (!ok) {
                printf("  FAIL session start: stock role %d, own peer %d, members %d -> told %d, role %d, players %d"
                       " (want %d, %d, %d)\n", t.stock, t.own, t.members, t.want ? 1 : 0, got.role, got.players, t.want ? 1 : 0,
                       t.role, t.players);
                ++fails;
            }
        }
        // through the hook at FUN_1804150f0, as the stock session setup calls it: a guest of peer 2
        // that the stock code just made "the client" of two players
        g_h1n.startedSession = 0; // new test, same session storage as the early-load test
        const void (*sessionFix)(void*) = (const void (*)(void*))H1nAt(H1N_SESSION_FIX);
        H1World(2, 3);
        *(int32_t*)(img + H1_IS_CLIENT) = 1;                          // what FUN_180067ab0 stored
        *(int16_t*)(img + H1_PLAYER_COUNT) = 2;
        g_h1LogCount = 0;
        g_m.fixCalls = 0;
        sessionFix((void*)(uintptr_t)0x1234);
        if (g_m.fixCalls != 1 || H1nI32(H1_IS_CLIENT) != 2 || *(uint16_t*)H1nAt(H1_PLAYER_COUNT) != 3 ||
            H1Logged("session start: role 1 -> 2, players 2 -> 3 (mcc members 3, own peer 2)") != 1 || g_h1LogCount != 3 ||
            H1Logged("halo1 load: waiting up to 60000 ms, role 2 players 3") != 1 ||
            H1Logged("the game starts: stock role 1, players 2, players the session knows 3, own peer 2, mcc players 0, start at 0") != 1) {
            printf("  FAIL session start hook: stock function ran %d times, role %d, players %d, %d lines (want 3)\n", g_m.fixCalls,
                   H1nI32(H1_IS_CLIENT), *(uint16_t*)H1nAt(H1_PLAYER_COUNT), g_h1LogCount);
            for (int i = 0; i < g_h1LogCount; ++i) printf("   %s\n", g_h1Log[i]);
            ++fails;
        }
        sessionFix(NULL);                                             // the tick repeats it: nothing is left
        if (g_m.fixCalls != 2 || g_h1LogCount != 3 || H1nI32(H1_IS_CLIENT) != 2) {
            printf("  FAIL session start hook: the second call changed something (%d lines)\n", g_h1LogCount);
            ++fails;
        }
        // the own peer not known yet (the host's membership may come after the session start): the
        // stock values stay, and the first tick that knows the peer sets them - before the transport
        // reads the role
        H1World(2, 3);
        *(int32_t*)(img + H1_IS_CLIENT) = 1;
        *(int16_t*)(img + H1_PLAYER_COUNT) = 2;
        *(int32_t*)(g_wMachines + 2 * H1M_MACHINE_SIZE + 8) = -1;     // the local record: no peer yet
        g_h1LogCount = 0;
        sessionFix(NULL);
        if (H1nI32(H1_IS_CLIENT) != 1 || *(uint16_t*)H1nAt(H1_PLAYER_COUNT) != 2 || g_h1LogCount != 0) {
            printf("  FAIL session start hook: without the own peer the role is %d, players %d, %d lines (want 1, 2, 0)\n",
                   H1nI32(H1_IS_CLIENT), *(uint16_t*)H1nAt(H1_PLAYER_COUNT), g_h1LogCount);
            ++fails;
        }
        *(int32_t*)(g_wMachines + 2 * H1M_MACHINE_SIZE + 8) = 2;
        tick();
        if (H1nI32(H1_IS_CLIENT) != 2 || *(uint16_t*)H1nAt(H1_PLAYER_COUNT) != 3 || !g_h1n.net.active ||
            g_h1n.net.role != 2) {
            printf("  FAIL session start by the tick: role %d, players %d, active %d, transport role %d (want 2, 3, 1, 2)\n",
                   H1nI32(H1_IS_CLIENT), *(uint16_t*)H1nAt(H1_PLAYER_COUNT), g_h1n.net.active, g_h1n.net.role);
            ++fails;
        }
        // the host: the stock builder and merge run only when the peer DAT_181be96fc is joined. The
        // stock game keeps "the one client" there; when it is nobody, it becomes the first guest -
        // a joined guest is left alone, and a guest never touches it
        H1World(0, 4);
        *(int32_t*)(img + H1_REMOTE_PEER) = 7;
        tick();
        const int32_t nobody = H1nI32(H1_REMOTE_PEER);
        H1World(0, 4);
        *(int32_t*)(img + H1_REMOTE_PEER) = 3;
        tick();
        const int32_t third = H1nI32(H1_REMOTE_PEER);
        H1World(2, 4);
        *(int32_t*)(img + H1_REMOTE_PEER) = 5;
        tick();
        if (nobody != 1 || third != 3 || H1nI32(H1_REMOTE_PEER) != 5) {
            printf("  FAIL the stock peer: nobody -> %d, guest 3 -> %d, on a guest stays %d (want 1, 3, 5)\n", nobody, third,
                   H1nI32(H1_REMOTE_PEER));
            ++fails;
        }
        // the engine's table of players and users: one line when it changes, none while it stays
        static int32_t users[0xB8 / 4 + 4];
        memset(users, 0xFF, sizeof(users));
        users[H1_USER_PLAYER / 4 + 2] = 0;                            // player 2 has user 0
        users[H1_PLAYER_OF_USER / 4] = 2;                             // user 0 is player 2
        H1World(2, 3);
        tick();
        *(void**)(img + H1_USER_GLOBALS) = users;
        g_h1LogCount = 0;
        H1NetLog(9000);
        const int lines = g_h1LogCount;
        H1NetLog(9500);
        // (the second call is half a second later: its state line comes, the table's does not)
        if (lines != 2 || g_h1LogCount != 3 ||
            H1Logged("engine table: player -> user -1/-1/0/-1, user -> player 2/-1/-1/-1") != 1) {
            printf("  FAIL the engine table line: %d lines, then %d (want 2, 3)\n", lines, g_h1LogCount);
            for (int i = 0; i < g_h1LogCount; ++i) printf("   %s\n", g_h1Log[i]);
            ++fails;
        }
        *(void**)(img + H1_USER_GLOBALS) = NULL;
    }

    // ---- v0.14-h1.8: the game waits for every player MCC put in it, and the launch trace. The first
    // test with three (2026-12-25): the host started with the one guest that had connected while the
    // second was still joining - FUN_180065f70 starts the game at two players known to the session
    {
        struct { int32_t mcc, want; } thresholds[] = {
            {-1, 2}, {0, 2}, {1, 2},                 // nothing usable from MCC: the stock rule
            {2, 2},                                  // two players: as the stock game
            {3, 3}, {4, 4},                          // three, four
            {5, 4}, {16, 4},                         // never more than the engine's slots
        };
        for (const auto& t : thresholds) {
            const int32_t got = H1nStartThreshold(t.mcc);
            if (got != t.want) {
                printf("  FAIL start threshold: mcc players %d -> %d (want %d)\n", t.mcc, got, t.want);
                ++fails;
            }
        }
        // the compare the hook writes into is where the constants say, with the stock 2
        uint8_t* const cmp = img + H1N_START_COUNT - 6;
        static const uint8_t stockCmp[13] = {0x83, 0xBF, 0x28, 0x01, 0x00, 0x00, 0x02, 0x0F, 0x8D, 0x24, 0x01, 0x00, 0x00};
        if (memcmp(cmp, stockCmp, sizeof(stockCmp)) != 0) {
            printf("  FAIL the start compare at halo1+%x does not read `cmp dword [rdi+128h],2; jge`\n", (unsigned)(H1N_START_COUNT - 6));
            ++fails;
        }
        // a guest of peer 2 before its game starts: FUN_180067ab0 has not published the session, the
        // MCC binding knows it; the membership has the host and the two guests (layout 1)
        H1Layout(1, 3);
        H1World(2, 3);
        *(void**)(img + H1_SESSION) = NULL;
        static uint64_t sessions[1], binding[4];
        sessions[0] = (uint64_t)(uintptr_t)g_wS;
        binding[2] = (uint64_t)(uintptr_t)sessions;
        binding[3] = 1;
        *(void**)(img + H1_MCC_SESSION) = binding;
        *(int32_t*)(g_wS + H1MCC_MEMBER_COUNT) = 2;                    // the host and itself so far
        *(uint32_t*)(img + H1_PARAMS) = 8;                             // a game with other machines
        *(int32_t*)(img + H1_PARAMS + H1P_PLAYERS) = 3;
        *(int32_t*)(img + H1_PARAMS + H1P_ENTRY_COUNT) = 3;
        *(int32_t*)(img + H1_PARAMS + H1P_LOCAL_ID) = 2;
        *(int32_t*)(img + H1_LAUNCH_STATE) = 8;
        *(int32_t*)(img + H1_LAUNCH_TIMER) = (int32_t)(GetTickCount() - 4500);
        g_h1n.threshold = 0;
        g_h1n.matchmakes = 0;
        g_h1n.established = -1;
        g_m.inGame = 0;
        g_h1LogCount = 0;
        typedef void (*FnMatchmake)(void*, void*, void*, void*, void*);
        const FnMatchmake matchmake = (FnMatchmake)(void*)H1nAt(H1N_MATCHMAKE);
        matchmake(NULL, NULL, NULL, NULL, NULL);
        static const uint8_t threeCmp[13] = {0x83, 0xBF, 0x28, 0x01, 0x00, 0x00, 0x03, 0x0F, 0x8D, 0x24, 0x01, 0x00, 0x00};
        if (H1Logged("matchmake returned") != 1 || g_m.matchmakes != 1 || g_h1n.threshold != 3 || memcmp(cmp, threeCmp, sizeof(threeCmp)) != 0 ||
            H1Logged("the game starts when the session knows 3 players (mcc put 3 in; the stock game: 2)") != 1 ||
            H1Logged("the script starts the match: launch state 8 for 4 s, mcc players 3 (entries 3, own id 2, with other machines), the session before the start") != 1) {
            printf("  FAIL the matchmake hook: stock function ran %d times, threshold %d, compare %u, %d lines\n",
                   g_m.matchmakes, g_h1n.threshold, cmp[6], g_h1LogCount);
            for (int i = 0; i < g_h1LogCount; ++i) printf("   %s\n", g_h1Log[i]);
            ++fails;
        }
        // the byte gone - fresh engine code, the same count remembered - is written again
        H1nWriteCode(cmp + 6, 2);
        g_h1LogCount = 0;
        matchmake(NULL, NULL, NULL, NULL, NULL);
        if (g_m.matchmakes != 2 || memcmp(cmp, threeCmp, sizeof(threeCmp)) != 0 ||
            H1Logged("the game starts when the session knows 3 players (mcc put 3 in; the stock game: 2)") != 1) {
            printf("  FAIL the matchmake hook with the stock byte back: ran %d times, compare %u, %d lines\n", g_m.matchmakes, cmp[6],
                   g_h1LogCount);
            ++fails;
        }
        // MCC's parameters without a usable count (a game alone, or none yet): the stock rule again
        *(int32_t*)(img + H1_PARAMS + H1P_PLAYERS) = 1;
        matchmake(NULL, NULL, NULL, NULL, NULL);
        if (g_m.matchmakes != 3 || g_h1n.threshold != 2 || memcmp(cmp, stockCmp, sizeof(stockCmp)) != 0) {
            printf("  FAIL the matchmake hook with one player: threshold %d, compare %u (want 2, 2)\n", g_h1n.threshold, cmp[6]);
            ++fails;
        }
        // the launch line of the worker thread: once a second while there is no transport, with the
        // session the binding knows and what it knows about the machines (the first call without a
        // transport also says that the hooks are installed)
        H1nLaunch L;
        H1nLaunchRead(&L);
        g_h1LogCount = 0;
        H1NetLog(20000);
        const int launchLines = g_h1LogCount;
        H1NetLog(20500);
        const int launchLines2 = g_h1LogCount;
        H1NetLog(21100);
        g_h1n.reported = 1;
        if (!L.pre || L.known != 2 || L.mccPlayers != 1 || L.entries != 3 || L.ownId != 2 || !L.network || L.state != 8 ||
            // layout 1: the host's record 0 is peer 0, record 1 is peer 2, record 2 is free, record 3 is peer 1
            L.ageMs < 4400 || L.ageMs > 7000 || L.machines != 4 || L.local != 1 || L.host != 0 ||
            L.flags[0] != 3 || L.flags[1] != 3 || L.flags[2] != 0 || L.flags[3] != 3 ||
            L.peer[0] != 0 || L.peer[1] != 2 || L.peer[2] != 0 || L.peer[3] != 1 ||
            launchLines != 2 || launchLines2 != 2 || g_h1LogCount != 3 ||
            H1Logged("halo1 net4: hooks installed, waiting for a coop session") != 1 ||
            H1Logged("halo1 launch: launch state 8 for") != 2 ||
            strstr(g_h1Log[1], "peers 0/2/0/1") == NULL) {
            printf("  FAIL the launch line: pre %d, known %d, mcc %d, entries %d, own %d, net %d, state %d, age %d, machines %d,"
                   " local %d, host %d, peers %d/%d/%d/%d, flags %x/%x/%x/%x; %d, %d, %d lines (want 2, 2, 3)\n",
                   L.pre, L.known, L.mccPlayers, L.entries, L.ownId, L.network, L.state, L.ageMs, L.machines, L.local, L.host,
                   L.peer[0], L.peer[1], L.peer[2], L.peer[3], (unsigned)L.flags[0], (unsigned)L.flags[1],
                   (unsigned)L.flags[2], (unsigned)L.flags[3], launchLines, launchLines2, g_h1LogCount);
            for (int i = 0; i < g_h1LogCount; ++i) printf("   %s\n", g_h1Log[i]);
            ++fails;
        }
        // once the game has published the session it is the session, not "before the start"
        *(void**)(img + H1_SESSION) = g_wS;
        H1nLaunchRead(&L);
        if (L.pre || L.session != (uint64_t)(uintptr_t)g_wS || L.known != 2) {
            printf("  FAIL the launch line after the start: pre %d, session %llx, known %d\n", L.pre, (unsigned long long)L.session, L.known);
            ++fails;
        }
        *(void**)(img + H1_MCC_SESSION) = NULL;
        *(int32_t*)(img + H1_LAUNCH_STATE) = 0;
        *(int32_t*)(img + H1_LAUNCH_TIMER) = 0;
        memset(img + H1_PARAMS, 0, 0x10);
        *(int32_t*)(img + H1_PARAMS + H1P_PLAYERS) = 0;
        *(int32_t*)(img + H1_PARAMS + H1P_ENTRY_COUNT) = 0;
        *(int32_t*)(img + H1_PARAMS + H1P_LOCAL_ID) = 0;
        // the trace hooks: a line each when something changes, the stock code always
        typedef void (*FnMccEvent)(void*, int32_t, void*);
        typedef void (*FnAccept)(void*, int32_t, void*);
        typedef void (*FnSquad)(void*, void*, void*, void*, int32_t*);
        typedef void (*FnJoin)(void*, void*, void*);
        typedef void (*FnHost)(void*, void*, void*, void*);
        typedef void (*FnAnnounce)(void*, void*);
        const FnMccEvent mccEvent = (FnMccEvent)(void*)H1nAt(H1N_MCC_EVENT);
        const FnAccept accept = (FnAccept)(void*)H1nAt(H1N_ACCEPT);
        const FnSquad squad = (FnSquad)(void*)H1nAt(H1N_SQUAD);
        const FnJoin join = (FnJoin)(void*)H1nAt(H1N_JOIN);
        const FnHost host = (FnHost)(void*)H1nAt(H1N_HOST);
        const FnAnnounce announce = (FnAnnounce)(void*)H1nAt(H1N_ANNOUNCE);
        static int32_t entries[6] = {4, 0, 0, 1, 1, 2};                // records 4, 0, 1 are peers 0, 1, 2
        static int64_t list[3];
        list[0] = (int64_t)(uintptr_t)entries;
        list[1] = 3;
        list[2] = 2;
        int32_t inGame = 3;
        int32_t counter[32];
        memset(counter, 0, sizeof(counter));
        *(int32_t*)(g_wS + H1MCC_MEMBER_COUNT) = 3;
        g_h1n.established = -1;
        g_h1n.announced = -1;
        g_h1LogCount = 0;
        mccEvent(NULL, 5, NULL);
        mccEvent(NULL, 5, NULL);                                        // the same code again at once: no line
        mccEvent(NULL, 0xE, (void*)(uintptr_t)1);
        accept(g_wM, 0, list);
        accept(NULL, 1, NULL);                                          // without a list
        squad(NULL, NULL, NULL, NULL, &inGame);
        g_m.inGame = 3;
        squad(NULL, NULL, NULL, NULL, &inGame);
        squad(NULL, (void*)counter, NULL, NULL, &inGame);               // a question with filters: not the launch's
        join(NULL, NULL, counter);
        host(NULL, NULL, counter, NULL);
        announce(NULL, g_wS);
        announce(NULL, g_wS);                                           // the same count: no line
        *(int32_t*)(g_wS + H1MCC_MEMBER_COUNT) = 2;
        announce(NULL, g_wS);
        if (g_m.mccEvents != 3 || g_m.accepts != 2 || g_m.squads != 3 || g_m.joins != 1 || g_m.hosts != 1 || g_m.announces != 3 ||
            inGame != 3 ||
            H1Logged("mcc event 5") != 1 || H1Logged("mcc event 14, with an argument") != 1 ||
            H1Logged("a machine is in: host machine 0, the joiner is peer 2, a list of 3 (record/peer): 4/0 0/1 1/2") != 1 ||
            H1Logged("a machine is in: host machine 1, the joiner is peer -1, a list of -1 (record/peer): ") != 1 ||
            H1Logged("players in the game: 0") != 1 || H1Logged("players in the game: 3") != 1 ||
            H1Logged("the session joins a server here (0 entries from mcc)") != 1 ||
            H1Logged("the session is made here, the host (0 entries from mcc)") != 1 ||
            H1Logged("the session announces itself: players known 3") != 1 ||
            H1Logged("the session announces itself: players known 2") != 1 || g_h1LogCount != 10) {
            printf("  FAIL the launch trace: stock functions ran %d, %d, %d, %d, %d, %d; %d lines\n", g_m.mccEvents,
                   g_m.accepts, g_m.squads, g_m.joins, g_m.hosts, g_m.announces, g_h1LogCount);
            for (int i = 0; i < g_h1LogCount; ++i) printf("   %s\n", g_h1Log[i]);
            ++fails;
        }
        g_h1n.established = -1;
        g_h1n.announced = -1;
        H1Layout(0, 4);
        H1World(0, 4);
    }

    // ---- the peers the glue's sends go to
    struct { int role; uint8_t guests; uint32_t stock; bool raw, skins; uint32_t want; } masks[] = {
        {0, 0x2, 2, true, false, 2},            // host RAW: as stock
        {0, 0xE, 2, false, true, 0xE},          // host skins: every guest
        {0, 0x2, 2, false, false, 2},           // anything else: as stock
        {1, 0x0, 1, true, false, 1},            // guest RAW: the host
        {3, 0x4, 0x40000000u, true, false, 1},  // (stock: 1 << (1 - 3) = bit 31)
        {2, 0x4, 0x80000000u, false, true, 1},  // guest skins: the host (stock: 1 << 30)
        {2, 0x4, 0x80000000u, false, false, 0x80000000u},
    };
    for (const auto& t : masks) {
        const uint32_t got = H1nSendMask(t.role, t.guests, t.stock, t.raw, t.skins);
        if (got != t.want) {
            printf("FAIL send mask: role %d guests %x stock %x raw %d skins %d -> %x (want %x)\n", t.role, (unsigned)t.guests,
                   (unsigned)t.stock, t.raw, t.skins, (unsigned)got, (unsigned)t.want);
            ++fails;
        }
    }

    VirtualFree(img, 0, MEM_RELEASE);
    printf("halo1 transport self-test: %s (%d failures)\n", fails ? "FAILED" : "passed", fails);
    return fails;
}


typedef BOOL(__stdcall* FnRegister)(HWND, DWORD);
typedef BOOL(__stdcall* FnQueryToken)(ULONG, PHANDLE);
typedef void(__stdcall* FnFree)(PVOID);

// Like FUN_1806D10E0: the user index comes in rcx, the optional byte pointer in rdx.
typedef uint64_t(*FnT1)(int, uint8_t*);
typedef uint64_t(*FnT2)();
typedef uint64_t(*FnT4)(uint8_t*, uint8_t*);
// Like FUN_18085F9F0: the copied prologue is 7 bytes (sub rsp,38h ; mov r8d,ecx), so the 8-byte
// patch overwrites the first byte of the NEXT instruction, which must come back untouched.
typedef uint64_t(*FnT5)(int, uint64_t*);
// Like FUN_1808B2460 / FUN_1808B2540 (message decode / encode): "mov [rsp+10h],rbx", then five
// arguments, the fifth one on the stack at [rsp+28h] on entry.
typedef uint64_t(*FnT6)(uint64_t, void*, int, uint32_t, void*);
// Like FUN_1808B1CF0 (packet receive): "mov r11,rsp ; mov [r11+8],rbx" = 7 bytes.
typedef int(*FnT7)(void*, void*, int, void*);
// Like FUN_1808ABB60 (link monitor): "push rbp ; push rdi ; sub rsp,28h" = three instructions, 7 bytes.
typedef uint64_t(*FnT8)(int);
// Like FUN_180053FF0 (events from MCC): "mov r11,r10 ; mov r10d,edx" = 6 bytes; the 8-byte patch
// overwrites the first two bytes of the NEXT instruction, which must come back untouched.
typedef uint64_t(*FnT9)(int, int);
// Like FUN_1808A7B00 (fragment receive): "mov rax,rsp ; mov [rax+20h],r9" = 7 bytes: the fourth
// argument is spilled into the last home slot, which the call from the hook provides too.
typedef uint64_t(*FnT10)(int, int, int, uint64_t);

static FnT1 g_t1Orig;
static FnT2 g_t2Orig;
static FnT4 g_t4Orig;
static FnT5 g_t5Orig;
static FnT6 g_t6Orig;
static FnT7 g_t7Orig;
static FnT8 g_t8Orig;
static FnT9 g_t9Orig;
static FnT10 g_t10Orig;
static int g_t6Calls, g_t7Positive, g_t8Calls, g_t9Calls;

static uint64_t T1Hook(int idx, uint8_t* out) { return g_t1Orig(idx, out) + 1; }
static uint64_t T2Hook() { return g_t2Orig() + 10; }
static uint64_t T3Hook(int, uint8_t*) { return 99; }
static uint64_t T4Hook(uint8_t* a, uint8_t* b) { return g_t4Orig(a, b) + 1; }
static uint64_t T5Hook(int idx, uint64_t* out) { uint64_t r = g_t5Orig(idx, out); if (out) *out += 1; return r; }
static uint64_t T6Hook(uint64_t a, void* b, int type, uint32_t size, void* data) {
    ++g_t6Calls;
    return g_t6Orig(a, b, type, size, data) + 10;
}
static int T7Hook(void* sock, void* buf, int max, void* addr) {
    int r = g_t7Orig(sock, buf, max, addr);
    if (r > 0) ++g_t7Positive;
    return r;
}
static uint64_t T8Hook(int a) {
    ++g_t8Calls;
    return g_t8Orig(a) + 4;
}
static uint64_t T9Hook(int a, int b) {
    ++g_t9Calls;
    return g_t9Orig(a, b) + 4;
}
static uint64_t T10Hook(int a, int b, int c, uint64_t d) {
    // d is read again after the call: a spill that landed in this hook's own frame instead of the
    // shadow space of the call would show there
    uint64_t r = g_t10Orig(a, b, c, d);
    return r + (d == 0x5A5A5A5A5AULL ? 1 : 0);
}

// The offset table against the real engine file: every hook signature and byte patch must be there.
#include <initializer_list>
#include "../src/hq_h2_contact.h"
#include "contact_test.h"
static int CheckOffsets(const wchar_t* path) {
    FILE* f = _wfopen(path, L"rb");
    if (!f) {
        printf("cannot open %ws (error %lu)\n", path, GetLastError());
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* d = (uint8_t*)malloc((size_t)size);
    if (!d || fread(d, 1, (size_t)size, f) != (size_t)size) {
        printf("cannot read %ws\n", path);
        return 1;
    }
    fclose(f);
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)d;
    if (size < (long)sizeof(IMAGE_DOS_HEADER) || dos->e_magic != IMAGE_DOS_SIGNATURE ||
        dos->e_lfanew <= 0 || dos->e_lfanew + (long)sizeof(IMAGE_NT_HEADERS) > size) {
        printf("%ws is not a PE file\n", path);
        free(d);
        return 1;
    }
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(d + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        printf("%ws is not a PE file\n", path);
        free(d);
        return 1;
    }
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    printf("%ws: image base %llx, %d sections\n", path,
           (unsigned long long)nt->OptionalHeader.ImageBase, (int)nt->FileHeader.NumberOfSections);

    struct At {   // the file bytes of an RVA (0 when it is outside every section)
        const uint8_t* d;
        const IMAGE_SECTION_HEADER* sec;
        int n;
        const uint8_t* operator()(uint32_t rva, int len) const {
            for (int i = 0; i < n; ++i) {
                uint32_t va = sec[i].VirtualAddress;
                uint32_t span = sec[i].Misc.VirtualSize > sec[i].SizeOfRawData ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
                if (va <= rva && rva + (uint32_t)len <= va + span && rva - va < sec[i].SizeOfRawData) {
                    return d + sec[i].PointerToRawData + (rva - va);
                }
            }
            return NULL;
        }
    };
    At at = {d, sec, (int)nt->FileHeader.NumberOfSections};
    int bad = 0;
    for (auto& sig : h2contact::checks) {
        auto actual=at(sig.rva,8);
        if (!actual || memcmp(actual,sig.bytes,8)) {
            ++bad;
            printf("FAIL H2 contact layout %x\n",sig.rva);
        }
    }
    for (int i = 0; i < H2H_COUNT; ++i) {
        const H2HookBytes& b = kH2HookBytes[i];
        const uint8_t* have = at(b.rva, 8);
        const char* why = "";
        // all eight bytes as the table says, and what a trampoline copies must be whole instructions
        // (v0.13's record creator was cut inside `sub rsp,20h`: the host crashed at the first call)
        bool ok = have && memcmp(have, b.bytes, 8) == 0 && (b.rva & 7) == 0 && b.n >= 5 && b.n <= 8;
        if (ok && !b.repl && !HqHookCopyOk(have, b.n, &why)) ok = false;
        printf("%-4s %-24s rva %08x n=%d%s%s\n", ok ? "ok" : "BAD", b.what, b.rva, b.n, ok ? "" : ": ", why);
        bad += !ok;
    }
    if (!bad) bad+=contact_test::Native(d);
    struct Patch { const char* what; uint32_t rva; const uint8_t* bytes; int n; };
    const Patch patches[] = {
        {"h2 player count 2 -> 4", H2_PLAYER_COUNT_IMM, H2_OLD_PLAYER_COUNT, sizeof(H2_OLD_PLAYER_COUNT)},
        {"h2 validity 1|2 -> any", H2_VALIDITY_JNE, H2_OLD_VALIDITY, sizeof(H2_OLD_VALIDITY)},
        {"h2 save and quit -> MCC", H2_QUIT_TO_LOBBY, H2_OLD_QUIT, sizeof(H2_OLD_QUIT)},
    };
    for (const Patch& p : patches) {
        const uint8_t* have = at(p.rva, p.n);
        bool ok = have && memcmp(have, p.bytes, p.n) == 0;
        printf("%-4s %-24s rva %08x n=%d\n", ok ? "ok" : "BAD", p.what, p.rva, p.n);
        bad += !ok;
    }
    // The engine's two interface vtables: the entries the log relies on must hold these functions,
    // and every logged slot a function of this file.
    const uint64_t imageBase = nt->OptionalHeader.ImageBase;
    uint32_t textSize = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (memcmp(sec[i].Name, ".text", 6) == 0) textSize = sec[i].Misc.VirtualSize;
    }
    auto qword = [&](uint32_t rva, uint64_t& out) -> bool {
        const uint8_t* p = at(rva, 8);
        if (!p) return false;
        memcpy(&out, p, 8);
        return true;
    };
    for (const H2VtableEntry& e : kH2Vtable) {
        uint64_t fn = 0;
        bool ok = qword(e.vtable + 8u * e.index, fn) && fn == imageBase + e.func;
        printf("%-4s vtable %06x [%2d] = %llx\n", ok ? "ok" : "BAD", e.vtable, (int)e.index, (unsigned long long)fn);
        bad += !ok;
    }
    for (const H2VtSlot& s : kH2VtSlots) {
        if (s.table == VT_MCC) continue;          // MCC's object is only there at run time
        uint64_t fn = 0;
        uint32_t vtable = s.table == VT_INNER ? H2_VT_INNER : H2_VT_TOP;
        bool ok = qword(vtable + 8u * s.index, fn) && fn >= imageBase + 0x1000 && fn < imageBase + textSize;
        if (!ok) printf("BAD  logged slot vtable %06x [%d] = %llx\n", vtable, (int)s.index, (unsigned long long)fn);
        bad += !ok;
    }
    printf("%-4s logged slots of the engine vtables hold code (%d checked)\n", bad ? "?" : "ok",
           (int)(H2_VT_SLOT_COUNT - H2_VT_MCC_SLOTS));
    printf("offset table: %s (%d mismatches)\n", bad ? "WRONG BUILD OR TABLE" : "matches the file", bad);
    free(d);
    return bad ? 1 : 0;
}

// The shell's table against the real MCC-Win64-Shipping.exe: the signatures around the three bytes
// and the two hook prologues.
static int CheckMcc(const wchar_t* path) {
    FILE* f = _wfopen(path, L"rb");
    if (!f) {
        printf("cannot open %ws (error %lu)\n", path, GetLastError());
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* d = (uint8_t*)malloc((size_t)size);
    if (!d || fread(d, 1, (size_t)size, f) != (size_t)size) {
        printf("cannot read %ws\n", path);
        free(d);
        return 1;
    }
    fclose(f);
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)d;
    if (size < (long)sizeof(IMAGE_DOS_HEADER) || dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 ||
        dos->e_lfanew + (long)sizeof(IMAGE_NT_HEADERS) > size) {
        printf("%ws is not a PE file\n", path);
        free(d);
        return 1;
    }
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(d + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        printf("%ws is not a 64-bit PE file\n", path);
        free(d);
        return 1;
    }
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    int nsec = (int)nt->FileHeader.NumberOfSections;
    auto at = [&](uint32_t rva, int len) -> const uint8_t* {
        for (int i = 0; i < nsec; ++i) {
            uint32_t va = sec[i].VirtualAddress;
            uint32_t span = sec[i].Misc.VirtualSize > sec[i].SizeOfRawData ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
            if (va <= rva && rva + (uint32_t)len <= va + span && rva - va < sec[i].SizeOfRawData) {
                return d + sec[i].PointerToRawData + (rva - va);
            }
        }
        return NULL;
    };
    printf("%ws: image base %llx, %d sections\n", path, (unsigned long long)nt->OptionalHeader.ImageBase, nsec);
    int bad = 0;
    for (int i = 0; i < MCCP_COUNT; ++i) {
        const MccPatch& p = kMccPatches[i];
        const uint8_t* have = at(p.rva, p.n);
        bool ok = have && memcmp(have, p.sig, p.n) == 0 && have[p.at] == p.from && p.sig[p.at] == p.from &&
                  p.at < p.n && p.n <= 24;
        printf("%-4s %-24s rva %08x n=%d (byte %d)\n", ok ? "ok" : "BAD", p.what, p.rva, (int)p.n, (int)p.at);
        bad += !ok;
    }
    for (int i = 0; i < (int)H1_MCC_PATCH_COUNT; ++i) {
        const H1MccPatch& p = kH1MccPatches[i];
        const MccPatch& m = kMccPatches[i];       // the compare this jump is read after
        uint8_t want[16];
        memcpy(want, p.sig, p.n);
        want[m.at] = m.from;                      // the file: that compare is not patched yet
        const uint8_t* have = at(p.rva - p.at, p.n);
        const bool ok = have && p.n <= 16 && memcmp(have, want, p.n) == 0 && have[p.at] == p.from && p.to == 0x7C &&
                        m.rva + m.at == p.rva - p.at + m.at;
        printf("%-4s %-24s rva %08x n=%d (byte %d)\n", ok ? "ok" : "BAD", p.what, p.rva, (int)p.n, (int)p.at);
        bad += !ok;
    }
    for (int i = 0; i < MCCH_COUNT; ++i) {
        const H2HookBytes& b = kMccHookBytes[i];
        const uint8_t* have = at(b.rva, 8);
        const char* why = "";
        bool ok = have && memcmp(have, b.bytes, 8) == 0 && (b.rva & 7) == 0 && b.n >= 5 && b.n <= 8;
        if (ok && !b.repl && !HqHookCopyOk(have, b.n, &why)) ok = false;
        printf("%-4s %-24s rva %08x n=%d%s%s\n", ok ? "ok" : "BAD", b.what, b.rva, (int)b.n, ok ? "" : ": ", why);
        bad += !ok;
    }
    printf("mcc table: %s (%d mismatches)\n", bad ? "WRONG BUILD OR TABLE" : "matches the file", bad);
    free(d);
    return bad ? 1 : 0;
}

// The Halo 1 table (experimental branch) against the real halo1.dll: the byte signatures of the
// code and data the Halo 1 code relies on.
static int CheckH1(const wchar_t* path) {
    FILE* f = _wfopen(path, L"rb");
    if (!f) {
        printf("cannot open %ws (error %lu)\n", path, GetLastError());
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* d = (uint8_t*)malloc((size_t)size);
    if (!d || fread(d, 1, (size_t)size, f) != (size_t)size) {
        printf("cannot read %ws\n", path);
        free(d);
        return 1;
    }
    fclose(f);
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)d;
    if (size < (long)sizeof(IMAGE_DOS_HEADER) || dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 ||
        dos->e_lfanew + (long)sizeof(IMAGE_NT_HEADERS) > size) {
        printf("%ws is not a PE file\n", path);
        free(d);
        return 1;
    }
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(d + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt->OptionalHeader.ImageBase != 0x180000000ull) {
        printf("%ws is not the 64-bit engine with image base 180000000\n", path);
        free(d);
        return 1;
    }
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    int nsec = (int)nt->FileHeader.NumberOfSections;
    auto at = [&](uint32_t rva, int len) -> const uint8_t* {
        for (int i = 0; i < nsec; ++i) {
            uint32_t va = sec[i].VirtualAddress;
            uint32_t span = sec[i].Misc.VirtualSize > sec[i].SizeOfRawData ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
            if (va <= rva && rva + (uint32_t)len <= va + span && rva - va < sec[i].SizeOfRawData) {
                return d + sec[i].PointerToRawData + (rva - va);
            }
        }
        return NULL;
    };
    printf("%ws: image base %llx, %d sections\n", path, (unsigned long long)nt->OptionalHeader.ImageBase, nsec);
    int bad = 0;
    for (size_t i = 0; i < H1_SIG_COUNT; ++i) {
        const H1Sig& s = kH1Sigs[i];
        const uint8_t* have = at(s.rva, 8);
        bool ok = have && memcmp(have, s.bytes, 8) == 0;
        printf("%-4s %-22s rva %08x\n", ok ? "ok" : "BAD", s.what, s.rva);
        bad += !ok;
    }
    const auto trial = at(hq_trial::rva, sizeof(hq_trial::stock));
    if (!trial || memcmp(trial, hq_trial::stock, sizeof(hq_trial::stock))) ++bad;
    for (auto& site : hq_trial::sites) {
        const auto p = at(site.offset, sizeof(site.bytes));
        if (!p || memcmp(p, site.bytes, sizeof(site.bytes))) ++bad;
    }
    printf("halo1 table: %s (%d mismatches)\n", bad ? "WRONG BUILD OR TABLE" : "matches the file", bad);
    free(d);
    return bad ? 1 : 0;
}

// The Halo 1 reader on a made-up image of the engine's globals (a host with one client), laid out
// the way the decompiled code reads it: the log must show exactly what was put in.
static const uint8_t* g_h1Img;
static uint64_t g_h1ImgSize;
static int gfxLines;
static char gfxLine[512];
static void CaptureGfx(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(gfxLine, sizeof(gfxLine), fmt, ap);
    va_end(ap);
    ++gfxLines;
}

static bool H1TestRead(const void* addr, void* out, size_t n) {
    uint64_t a = (uint64_t)(uintptr_t)addr;
    if (a < (uint64_t)(uintptr_t)g_h1Img || a + n > (uint64_t)(uintptr_t)g_h1Img + g_h1ImgSize) return false;
    memcpy(out, addr, n);
    return true;
}

static int TestH1(const wchar_t* original, const wchar_t* modded) {
    const uint64_t kSize = 0x2F00000;
    g_h1ImgSize = kSize;
    uint8_t* img = (uint8_t*)calloc(1, (size_t)kSize);
    g_h1Img = img;
    if (!img) {
        printf("halo1 self-test: no memory\n");
        return 1;
    }
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        printf("%-4s halo1 %s\n", ok ? "ok" : "BAD", what);
        fails += !ok;
    };
    const uint64_t base = (uint64_t)(uintptr_t)img;
    auto w8 = [&](uint32_t off, uint8_t v) { img[off] = v; };
    auto w16 = [&](uint32_t off, uint16_t v) { memcpy(img + off, &v, 2); };
    auto w32 = [&](uint32_t off, int32_t v) { memcpy(img + off, &v, 4); };
    auto w64 = [&](uint32_t off, uint64_t v) { memcpy(img + off, &v, 8); };
    // Populate the mock runtime with the actual cache header and scenario data.
    auto replay = [&](const wchar_t* path, const char* expected) {
        FILE* file = _wfopen(path, L"rb");
        if (!file) return false;
        uint8_t* header = img + hq_a30::header;
        uint8_t* tags = img + 0x100000;
        uint32_t offset = 0, sc = 0;
        bool ok = fread(header, 1, 2048, file) == 2048;
        memcpy(&offset, header + 16, 4);
        ok = ok && offset < 0x7fffffff && !fseek(file, (long)offset, SEEK_SET) &&
            fread(tags, 1, 0x100000, file) == 0x100000;
          if(ok && !strcmp(expected,"workshop"))
              ok=!fseek(file,(long)offset+0x9b7eac,SEEK_SET) && fread(tags+0x9b7eac,1,1280,file)==1280 &&
                 !fseek(file,(long)offset+0x1e0d74,SEEK_SET) && fread(tags+0x1e0d74,1,64,file)==64;
        fclose(file);
        if (!ok) return false;
        memcpy(&sc, tags + 60, 4);
        if (sc < 0x50000000 || sc > 0x500ff000) return false;
        w64(hq_a30::scenario, (uintptr_t)tags + sc - 0x50000000);
        w64(hq_a30::tagBase, (uintptr_t)tags);
        w64(hq_a30::tagOrigin, 0x50000000);
        hq_a30::Sample sample;
        sample.Read(H1TestRead, base);
        printf("a30 replay header=%s bytes=%u starts=%u layout=%s\n",
               sample.Header(), sample.bytes, sample.count, sample.Starts());
        if (strcmp(sample.Header(), expected) || strcmp(sample.Starts(), expected)) return false;
        auto rifle=hq_sfx::Rifle(H1TestRead,base);
        if(!strcmp(expected,"workshop") && !sample.Rebuilt()){
            if(rifle!=(uintptr_t)tags+0x1e0d74+40 || !hq_sfx::Adjust(rifle,true) ||
               hq_sfx::Adjust(rifle,true) || !hq_sfx::Adjust(rifle,false) ||
               hq_sfx::Adjust(rifle,false)) return false;
            tags[10280]^=1;
            if(hq_sfx::Rifle(H1TestRead,base)) return false;
            tags[10280]^=1;
            printf("gfx15 rifle gain swap, restore and mismatch guard passed\n");
        }else if(rifle) return false;
        hq_h1::State meterState={};
        meterState.ok=meterState.gfxValid=true;
        meterState.tick=500;
        meterState.playerCount=1;
        meterState.isClient=-1;
        for(int mode=0;mode<2;++mode){
            meterState.gfxShown=meterState.gfxWanted=mode;
            if(!hq_sfx::CanMeasure(meterState,sample)) return false;
        }
        meterState.playerCount=2;
        if(hq_sfx::CanMeasure(meterState,sample)) return false;
        meterState.playerCount=1;
        auto stale=sample;
        stale.valid=false;
        if(hq_sfx::CanMeasure(meterState,stale)) return false;
        printf("gfx14.1 meter %s Classic+Anniversary without F3, coop and unload guards: passed\n",expected);
        uint64_t valid=0,ones=0;
          uint8_t test[64]={0,1,2};
          test[63]=1;
          memcpy(tags,test,sizeof(test));
          hq_matrix::Bits(H1TestRead,(uint64_t)tags,valid,ones);
          if(valid!=~4ULL || ones!=((1ULL<<63)|2)) return false;
          hq_matrix::Bits(H1TestRead,0,valid,ones);
          if(valid || ones) return false;
          w64(hq_a30::tagBase, 0);
        sample.Read(H1TestRead, base);
        return !sample.valid && !strcmp(sample.Header(), expected);
    };
    if (original) check(replay(original, "stock"), "a30 stock identity");
    if (modded) check(replay(modded, "workshop"), "a30 workshop identity");
    memset(img, 0, (size_t)kSize);
    hq_h2_gfx::Trace h2 = {};
    gfxLines = 0;
    w64(0xe70db0, 0xffffffffULL);
    w8(0xe21288, 1);
    h2.Poll(H1TestRead, CaptureGfx, base, 0, false);
    check(strstr(gfxLine, "check=0 gate=1") != nullptr, "H2 sentinel requires 64 bits");
    w64(0xe70db0, UINT64_MAX);
    h2.Poll(H1TestRead, CaptureGfx, base, 1, false);
    check(strstr(gfxLine, "bit10=0 check=1") != nullptr, "H2 sentinel");
    w64(0xe70db0, 0);
    w8(0xe70dd4, 0x10);
    w8(0xe21288, 0);
    h2.Poll(H1TestRead, CaptureGfx, base, 2, true);
    h2.Poll(H1TestRead, CaptureGfx, base, 3, true);
    check(gfxLines == 3 && strstr(gfxLine, "tab=1") && strstr(gfxLine, "bit10=1 check=1 gate=0"), "H2 gate and Tab");
    h2.Poll(H1TestRead, CaptureGfx, base, 1502, false);
    check(gfxLines == 4 && strstr(gfxLine, "after=1"), "H2 unchanged follow-up");
    w32(0xe21278, 1);
    h2.Poll(H1TestRead, CaptureGfx, base, 1503, false);
    check(strstr(gfxLine, "target=1 applied=0") != nullptr, "H2 pending");
    w32(0xe21280, 1);
    h2.Poll(H1TestRead, CaptureGfx, base, 1504, false);
    check(strstr(gfxLine, "target=1 applied=1") != nullptr, "H2 applied");
    w64(0x1e8ce68, 0x1234);
    w8(0x1e8cf58, 1);
    h2.Poll(H1TestRead, CaptureGfx, base, 1505, false);
    check(strstr(gfxLine, "iface=1 cf58=1") != nullptr, "H2 interface transition");
    w64(0x1e8cf88, 123);
    w64(0x1e91218, 1234);
    w32(0x1a7ca44, 2);
    w8(0x1a7cc52, 1);
    h2.Poll(H1TestRead, CaptureGfx, base, 1506, false);
    check(strstr(gfxLine, "cf88=1 obj1218=1 phase=2 wait=1") != nullptr, "H2 init markers");
    h2.Poll(H1TestRead, CaptureGfx, 0, 1506, false);
    check(strstr(gfxLine, "unavailable") != nullptr, "H2 read failure");
    uint8_t code[sizeof(hq_trial::stock)];
    memcpy(code, hq_trial::stock, sizeof(code));
    int writes = 0, failAt = 0;
    auto edit = [&](uint8_t* addr, uint8_t from, uint8_t to, const char*) {
        if (++writes == failAt || *addr != from) return false;
        *addr = to;
        return true;
    };
    check(hq_trial::Switch(code, true, edit) && !code[hq_trial::branch] && !code[hq_trial::mask], "trial on");
    check(hq_trial::Switch(code, false, edit) && !memcmp(code, hq_trial::stock, sizeof(code)), "trial restored");
    failAt = writes + 2;
    check(!hq_trial::Switch(code, true, edit) && !memcmp(code, hq_trial::stock, sizeof(code)), "trial rollback");
    code[0] ^= 1;
    check(!hq_trial::Switch(code, true, edit), "trial rejects unknown code");
    memcpy(img + hq_trial::rva, hq_trial::stock, sizeof(hq_trial::stock));
    for (auto& site : hq_trial::sites) memcpy(img + site.offset, site.bytes, sizeof(site.bytes));
    auto restored = [&]() {
        for (auto& site : hq_trial::sites)
            if (memcmp(img + site.offset, site.bytes, sizeof(site.bytes))) return false;
        return memcmp(img + hq_trial::rva, hq_trial::stock, sizeof(hq_trial::stock)) == 0;
    };
    for (int step = 1; step <= 6; ++step) {
        failAt = writes + step;
        check(!hq_trial::SwitchAll(img, true, true, edit) && restored(), "gfx8 rollback");
    }
    failAt = 0;
    check(hq_trial::SwitchAll(img, true, true, edit) && img[0x76342] == 0x82 &&
          img[0x7acc5] == 0 && hq_trial::SwitchAll(img, false, true, edit) && restored(), "gfx8 toggle");
    for(int step=1;step<=3;++step){
        failAt=writes+step;
        check(!hq_trial::SwitchAll(img,true,true,edit,true) && restored(),"gfx16 rollback");
    }
    failAt=0;
    check(hq_trial::SwitchAll(img,true,true,edit,true) && img[0x76342]==0x82 &&
        img[0x7aca6]==0x82 && img[0x76361]==1 && img[0x7acc5]==1 && img[hq_trial::rva+hq_trial::branch]==0 && img[hq_trial::rva+hq_trial::mask]==1 &&
        hq_trial::SwitchAll(img,false,true,edit,true) && restored(),"gfx16 byte only");
    const auto priorWrites=writes;
    check(hq_trial::SwitchAll(img,true,false,edit,true) && writes==priorWrites+1 &&
          img[hq_trial::rva+hq_trial::branch]==0 && img[hq_trial::rva+hq_trial::mask]==1 &&
          img[0x76342]==0x85 && img[0x7aca6]==0x85 &&
          hq_trial::SwitchAll(img,false,false,edit,true) && restored(),"gfx16.1 frame only restore");
    img[0x7ac9e] ^= 1;
    check(!hq_trial::SwitchAll(img, true, true, edit) && img[0x76342] == 0x85, "gfx8 mismatch");
    hq_h1::State solo = {};
    solo.ok = solo.gfxValid = true;
    solo.isClient = -1;
    solo.tick = solo.playerCount = solo.gfxForceByte = 1;
    solo.gfxMapValue = 13;
    solo.gfxMapFlags = 7;
    check(hq_trial::Eligible(solo), "trial solo");
    {
        uint32_t id[]={0x28f390f5,0x49b9668a,0xed01ac8e,0x02761c3b};
        check(hq_trial::LocalA30(id),"gfx17 local guid");
        id[3]^=1;
        check(!hq_trial::LocalA30(id),"gfx17 other guid rejected");
        auto frame=solo;
        frame.gfxMapFlags=0;
        auto introState=frame;
        introState.tick=0;
        introState.gfxShown=introState.gfxWanted=1;
        hq_trial::Early intro={};
        check(!hq_trial::IntroStart(introState,false,true) && !hq_trial::IntroStart(introState,true,false)
              && !hq_trial::IntroStart(frame,true,true),"gfx18 reject missing packages, identity or late start");
        check(intro.Start(true,hq_trial::IntroStart(introState,true,true),false) &&
              !intro.Start(true,true,false),"gfx18 intro only once");
        introState.playerCount=2;
        check(!hq_trial::IntroStart(introState,true,true),"gfx18 reject coop");
        introState.playerCount=1;
        introState.gfxMapFlags=7;
        check(!hq_trial::IntroStart(introState,true,true),"gfx18 reject old flags");
        check(!hq_trial::FrameStart(frame,false,true) && !hq_trial::FrameStart(frame,true,false) &&
              !hq_trial::FrameStart(solo,true,true) && hq_trial::FrameStart(frame,true,true),"gfx16.1 package and map guards");
        frame.playerCount=2;
        check(!hq_trial::FrameStart(frame,true,true),"gfx16.1 reject coop");
    }
    {
        auto late=solo;
        late.gfxShown=late.gfxWanted=0;
        late.tick=900;
        check(!hq_trial::LateStart(late,true,true,false),"gfx14 F3 alone stays locked");
        check(!hq_trial::LateStart(late,false,true,true),"gfx14 missing packages");
        check(!hq_trial::LateStart(late,true,false,true),"gfx14 wrong map");
        check(hq_trial::LateStart(late,true,true,true),"gfx14 F8 classic");
        late.playerCount=2;
        check(!hq_trial::LateStart(late,true,true,true),"gfx14 coop refused");
        late.playerCount=1;
        late.tick=0;
        check(!hq_trial::LateStart(late,true,true,true),"gfx14 load refused");
        late.tick=900; late.gfxWanted=1;
        check(!hq_trial::LateStart(late,true,true,true),"gfx14 transition refused");
    }
    solo.tick = 0;
    hq_trial::Early early = {};
    check(!early.Start(true, false, false) && early.Start(true, hq_trial::Eligible(solo), false),
          "trial at map detection before first tick");
    check(!early.Start(true, true, false), "trial stays off after manual reset");
    early = {};
    check(!early.Start(true, true, true) && !early.Start(true, true, false), "F8 precedes automatic start");
    early = {};
    check(!early.Start(false, true, false), "trial early opt out");
    solo.gfxMapFlags = 0;
    check(!hq_trial::Eligible(solo), "trial refuses stock flags");
    early = {};
    check(!early.Start(true, hq_trial::Eligible(solo, false), false) &&
          early.Start(true, hq_trial::Eligible(solo, true), false), "gfx5 replay: a30 ready, flags 0, byte 1");
    solo.gfxForceByte = 0;
    check(!hq_trial::Eligible(solo, true), "a30 ignores unforced vanilla");
    solo.gfxForceByte = 1;
    solo.session = 1;
    check(!hq_trial::Eligible(solo, true), "a30 ignores network session");
    solo.session = 0;
    solo.gfxMapFlags = 3;
    check(!hq_trial::Eligible(solo, true), "a30 rejects unknown flags");
    solo.gfxMapFlags = 7;
    solo.session = 1;
    check(!hq_trial::Eligible(solo), "trial rejects network");
    memset(img, 0, (size_t)kSize);
    // S is reached through H1_SESSION; S+0x30 POINTS at the membership; S+0x120 points at the
    // members. Membership: local machine 0 = host = peer 0, machine 1 = peer 1 (the client).
    const uint32_t session = 0x100000, machines = 0x101000, members = 0x102000, member0 = 0x102100,
                   member1 = 0x102200, glue = 0x103000, member = 0x104000;
    w64(H1_SESSION, base + session);
    w64(session + 0x30, base + member);              // a pointer: reading it inline gives garbage
    w64(session + H1S_MEMBERS, base + members);
    w32(session + H1MCC_MEMBER_COUNT, 2);
    w64(members + 8, base + member0);
    w64(members + H1S_MEMBER_SIZE + 8, base + member1);
    img[member0 + 0x18] = 0x5a;
    img[member1 + 0x18] = 0xa5;
    w32(member + H1M_LOCAL, 0);
    w32(member + H1M_HOST, 0);
    w64(member + H1M_MACHINES, base + machines);
    w32(member + H1M_COUNT, 2);
    w8(machines, 3);
    w32(machines + 8, 0);
    w8(machines + H1M_MACHINE_SIZE, 3);
    w32(machines + H1M_MACHINE_SIZE + 8, 1);
    w16(H1_PLAYER_COUNT, 2);
    w32(H1_IS_CLIENT, 0);
    w32(H1_REMOTE_PEER, 1);
    // unused entries hold -1 in the engine (nothing assigned); the test image starts zeroed
    for (int i = 0; i < 8; ++i) w32(member + H1M_PEER_MACHINE + 4 * i, -1);
    w32(member + H1M_PEER_MACHINE, 0);
    w32(member + H1M_PEER_MACHINE + 4, 1);
    w64(H1_GLUE_OBJECT, base + glue);
    w32(H1_DET_SEQ, 700);
    w32(H1_DET_FRAME, 701);
    w32(H1_OUT_QUEUE_COUNT, 4);
    w32(H1_EV_DET, 5);
    w32(H1_GFX_SHOWN, 1);
    w32(H1_GFX_WANTED, 1);
    w32(H1_GFX_MAP_FLAGS, 0x11);   // bits 0 and 4: neither takes part in the classic decision

    hq_h1::State s;
    check(hq_h1::Read(H1TestRead, base, s) && s.ok, "globals are read");
    check(s.playerCount == 2 && s.isClient == 0 && s.remotePeer == 1, "player count 2, host, remote peer 1");
    check(s.localMachine == 0 && s.hostMachine == 0 && s.machineCount == 2, "membership: local 0, host 0, 2 machines");
    check(s.peerMachine[0] == 0 && s.peerMachine[1] == 1 && s.peerMachine[2] == -1, "peer -> machine table");
    check(s.machineFlags[1] == 3 && s.machinePeer[1] == 1 && s.machineFlags[0] == 3, "machine records: flags and peer");
    check(s.mccMembers == 2 && s.memberObject[0] == base + member0 && s.memberObject[1] == base + member1,
          "MCC session members");
    check(s.memberBytes[0][0x18] == 0x5a && s.memberBytes[1][0x18] == 0xa5, "member objects are dumped");
    check(s.gfxShown == 1 && s.gfxWanted == 1 && !hq_h1::ClassicForced(s), "graphics: Anniversary on screen, not forced");
    hq_h1::GfxTrace trace = {};
    gfxLines = 0;
    trace.Poll(s, CaptureGfx, 0, false);
    trace.Poll(s, CaptureGfx, 1, false);
    check(gfxLines == 1 && strstr(gfxLine, "initial"), "gfx baseline only once");
    trace.Poll(s, CaptureGfx, 10, true);
    trace.Poll(s, CaptureGfx, 100, true);
    check(gfxLines == 2 && strstr(gfxLine, "tab=1"), "one marker per press");
    trace.Poll(s, CaptureGfx, 1509, false);
    trace.Poll(s, CaptureGfx, 1510, false);
    check(gfxLines == 3 && strstr(gfxLine, "after=1"), "unchanged mode still reported");
    auto sample = s;
    sample.gfxWanted = 0;
    trace.Poll(sample, CaptureGfx, 1520, false);
    check(gfxLines == 4 && strstr(gfxLine, "shown=1 want=0"), "pending switch");
    sample.gfxShown = 0;
    trace.Poll(sample, CaptureGfx, 1530, false);
    check(gfxLines == 5 && strstr(gfxLine, "shown=0 want=0"), "applied switch");
    sample.gfxMapFlags |= 4;
    trace.Poll(sample, CaptureGfx, 1540, false);
    check(gfxLines == 6 && strstr(gfxLine, "forced=1"), "force changed without mode change");
    sample.gfxValid = false;
    trace.Poll(sample, CaptureGfx, 1550, false);
    check(gfxLines == 7 && strstr(gfxLine, "unavailable"), "invalid sample is not Classic");
    check(s.detSeq == 700 && s.detFrame == 701 && s.outQueue == 4 && s.evDet == 5, "counters");
    char line[640];
    hq_h1::FormatLine(s, line, sizeof(line));
    printf("  %s\n", line);
    check(strstr(line, "role host") && strstr(line, "players 2") && strstr(line, "det seq 700 frame 701") &&
              strstr(line, "gfx shown 1 want 1 classic forced 0"),
          "log line");
    uint64_t layout = hq_h1::Layout(s);
    w32(member + H1M_COUNT, 3);
    hq_h1::State s2;
    hq_h1::Read(H1TestRead, base, s2);
    check(s2.machineCount == 3 && hq_h1::Layout(s2) != layout, "a third machine changes the layout signature");
    w32(member + H1M_COUNT, 2);
    w32(H1_DET_SEQ, 701);
    hq_h1::State s3;
    hq_h1::Read(H1TestRead, base, s3);
    check(s3.detSeq == 701 && hq_h1::Layout(s3) == layout, "a counter change keeps the layout signature");
    w32(H1_GFX_MAP_VALUE, 0x261);
    hq_h1::State s4;
    hq_h1::Read(H1TestRead, base, s4);
    check(hq_h1::ClassicForced(s4) && hq_h1::Layout(s4) != layout, "map value 0x261 forces classic and changes the layout");
    w32(H1_GFX_MAP_VALUE, 0);
    w32(H1_GFX_MAP_FLAGS, 0x04);
    hq_h1::State s5;
    hq_h1::Read(H1TestRead, base, s5);
    check(hq_h1::ClassicForced(s5), "map flags bit 2 forces classic");
    w32(H1_GFX_MAP_FLAGS, 0);
    w64(H1_GFX_OBJECT, 0x1234);
    hq_h1::State s6;
    hq_h1::Read(H1TestRead, base, s6);
    check(hq_h1::ClassicForced(s6), "a non-zero graphics object forces classic");
    w64(H1_GFX_OBJECT, 0);
    w64(H1_SESSION, 0);
    hq_h1::State s7;
    hq_h1::Read(H1TestRead, base, s7);
    check(s7.ok && s7.session == 0 && s7.machineCount == -1 && s7.localMachine == -1 && s7.peerMachine[1] == -1 &&
              s7.mccMembers == -1,
          "without a session the membership stays unknown");
    hq_h1::State s8;
    check(!hq_h1::Read(H1TestRead, 0, s8), "no module base: nothing is read");
    free(img);
    g_h1Img = NULL;
    printf("halo1 self-test: %s (%d failed)\n", fails ? "FAILED" : "passed", fails);
    return fails;
}

// The N-player transport's logic on the stock formats (hq_h1_net.h)
static int TestH1Net() {
    using namespace hq_h1;
    int fails = 0;
    auto check = [&](bool ok, const char* what) {
        printf("%-4s halo1 net4 %s" "\n", ok ? "ok" : "BAD", what);
        fails += !ok;
    };
    // the RAW input has the engine's layout
    check(sizeof(Raw) == kRawSize && offsetof(Raw, seq) == 0x30 && offsetof(Raw, pause) == 0x38 &&
              offsetof(Raw, started) == 0x39 && offsetof(Raw, ack) == 0x3C && offsetof(Raw, mask) == 0x40 &&
              kRawSize == 0x58,
          "RAW input layout: 0x58 bytes, as the engine allocates and copies");
    check(kRecord == 0x6C && kAction == 0x30 && (kExtSlots & (kExtSlots - 1)) == 0, "record, action and table sizes");

    // an action survives the wire form
    uint8_t slot[kAction], wire[kAction], back[kAction];
    for (int i = 0; i < kAction; ++i) slot[i] = (uint8_t)(0x11 * i + 3);
    memset(wire, 0xEE, kAction);
    memset(back, 0xEE, kAction);
    Compact(wire, slot, 2);
    check(wire[0x1E] == 2 && wire[0x1F] == 0 && wire[0x18] == slot[0x19] && wire[0x1B] == slot[0x1B],
          "wire action: player index at +0x1E, the byte of +0x19 at +0x18");
    SlotFrom(back, wire);
    // +0x1E is the player index the sender writes; +0x18 of the slot does not travel
    bool same = memcmp(back, slot, 0x18) == 0 && back[0x19] == slot[0x19] && memcmp(back + 0x1A, slot + 0x1A, 4) == 0 &&
                memcmp(back + 0x20, slot + 0x20, 0x10) == 0 && *(int16_t*)(back + 0x1E) == 2 && back[0x18] == 0xEE;
    check(same, "action -> wire -> action keeps every carried field");
    slot[0x19] = 0x80;
    Compact(wire, slot, 3);
    check(*(int16_t*)(wire + 0x18) == -128, "a negative byte at +0x19 is sign-extended at +0x18");

    // the side table
    static Net net;
    NetClear(net);
    Ext* e = ExtAt(net.ext, 7);
    e->number = 7;
    e->valid = 1;
    check(ExtFind(net.ext, 7) == e && ExtFind(net.ext, 8) == NULL && ExtFind(net.ext, 7 + kExtSlots) == NULL,
          "a record is found by its number only");
    e->number = 7 + kExtSlots;
    check(ExtFind(net.ext, 7) == NULL && ExtFind(net.ext, 7 + kExtSlots) == e, "a new record replaces the old one in its slot");

    // the guests combined
    memset(net.have, 0, sizeof(net.have));
    Raw* r1 = (Raw*)net.raw[1];
    Raw* r2 = (Raw*)net.raw[2];
    Raw* r3 = (Raw*)net.raw[3];
    net.have[1] = net.have[2] = net.have[3] = 1;
    r1->pause = 0; r1->started = 1; r1->ack = 100;
    r2->pause = 1; r2->started = 1; r2->ack = 90;
    r3->pause = 0; r3->started = 0; r3->ack = 150;
    Unified u;
    Unify(net, u);
    check(u.guests == 3 && u.pause == 1 && u.started == 0 && u.ack == 90,
          "pause OR, started AND, smallest acknowledgement");
    net.guests = 0x0e;
    net.have[2] = 0;
    r3->started = 1;
    Unify(net, u);
    check(u.ack == -1 && u.started == 0 && u.consumed == -1, "late guest protects the first record");
    net.have[2] = 1;
    r2->ack = 1; r2->x34 = 0; r1->x34 = 99; r3->x34 = 149;
    Unify(net, u);
    check(u.ack == 1 && u.started == 1 && u.consumed == 0, "late guest advances from its own first input");
    net.guests = 0;
    net.have[2] = 0;      // guest 2 left
    Unify(net, u);
    check(u.guests == 2 && u.pause == 0 && u.ack == 100, "a guest that left does not count");
    memset(net.have, 0, sizeof(net.have));
    Unify(net, u);
    check(u.guests == 0 && u.started == 0 && u.ack == 0, "no guest: not started, nothing acknowledged");

    // what one guest is sent. A queue of records 5..19 with their times of last send
    uint8_t queue[16 * kRecord];
    int32_t plan[kPerGuest], next = 0;
    memset(queue, 0, sizeof(queue));
    {
        RetryHistory a = {}, b = {};
        auto paced = [&](RetryHistory& h, uint32_t ms, int last, int ack) {
            return PlanSend(10, last, queue, 13, ack, plan, &next, &h, ms, 50);
        };
        for (int i = 10; i <= 12; ++i) {
            a.Sent(i, 100, false);
            b.Sent(i, 120, false);
        }
        check(paced(a,149,12,9)==0 && next==13, "no early retry");
        check(paced(a,150,12,9)==3 && paced(b,150,12,9)==0, "independent peer clocks");
        a.Sent(10,150,true);
        check(paced(a,151,13,9)==1 && plan[0]==13 && next==14, "new input bypasses retry cooldown");
        check(paced(a,164,12,9)==0 && paced(a,165,12,11)==1 && plan[0]==12, "batch limit and ack");
        a.Sent(12,0xfffffff0u,false);
        a.hasBatch=false;
        check(paced(a,33,12,11)==0 && paced(a,34,12,11)==1, "wraparound retry");
        a.Sent(12+kPlanMax,34,false);
        check(paced(a,35,12,11)==1, "ring reuse");
    }
    // 30 Hz, cumulative ACKs after 40/120/240 ms. Drop every 11th first
    // transmission and hold the slow peer's gate closed for 300 ms.
    for (int lag : {40, 120, 240}) {
        RetryHistory h = {};
        int due[600] = {}, cursor = 0, ack = -1, peak = 0;
        bool valid = true;
        for (int ms = 0; ms < 22000 && ack < 599; ms += 5) {
            while (ack < 599 && due[ack+1] && due[ack+1] <= ms) ++ack;
            const int last = ms >= 20000 ? 599 : ms * 30 / 1000;
            if (last - ack > peak) peak = last - ack;
            if (lag == 240 && ms >= 3000 && ms < 3300) continue;
            int after;
            const int count = PlanSend(ack+1, last, queue, cursor, ack, plan, &after, &h, ms, 50);
            for (int j = 0; j < count; ++j) {
                const int r = plan[j];
                if (r <= ack || r > last) { valid = false; break; }
                const bool retry = r < cursor;
                h.Sent(r, ms, retry);
                if (!due[r] && (retry || r % 11 != 0)) due[r] = ms + lag;
            }
            cursor = after;
        }
        printf("retry replay lag=%d ack=%d peak=%d repeats=%u\n", lag, ack, peak, h.repeats);
        check(valid && ack == 599 && peak < 64, "paced delivery with losses and gate stalls");
    }
    for (int i = 0; i < 16; ++i) *(int32_t*)(queue + (size_t)i * kRecord + 0x64) = 5 + i;
    auto sent = [&](int number, int32_t t) { *(int32_t*)(queue + (size_t)(number - 5) * kRecord + kRecordSent) = t; };
    check(PlanSend(11, 10, queue, 11, 9, plan, &next) == 0 && next == 11, "empty queue: nothing");
    check(PlanSend(10, 12, queue, 13, 9, plan, &next) == 3 && plan[0] == 10 && plan[1] == 11 && plan[2] == 12 && next == 13,
          "nothing new, all never sent: the three lowest again");
    check(PlanSend(10, 13, queue, 13, 9, plan, &next) == 3 && plan[0] == 13 && plan[1] == 10 && plan[2] == 11 && next == 14,
          "a new record first, then the oldest");
    check(PlanSend(10, 19, queue, 11, 9, plan, &next) == 3 && plan[0] == 11 && plan[1] == 12 && plan[2] == 13 && next == 14,
          "a guest far behind: the next three in order");
    check(PlanSend(10, 12, queue, 5, 9, plan, &next) == 3 && plan[0] == 10 && plan[1] == 11 && plan[2] == 12 && next == 13,
          "behind the queue: from its first record");
    check(PlanSend(10, 12, queue, 10, 11, plan, &next) == 1 && plan[0] == 12 && next == 13,
          "behind its own acknowledgement: only the unconfirmed record, not the two confirmed ones");
    check(PlanSend(10, 12, queue, 12, 9, plan, &next) == 3 && plan[0] == 12 && plan[1] == 10 && plan[2] == 11 && next == 13,
          "one new record, two old ones");
    check(PlanSend(5, 20, queue, 21, -1, plan, &next) == 3 && plan[0] == 5 && plan[1] == 6 && plan[2] == 7,
          "no acknowledgement yet: from the first");
    uint8_t* big = (uint8_t*)calloc(kPlanMax, kRecord);                   // a queue longer than one pass may look at
    for (int i = 0; i < kPlanMax; ++i) *(int32_t*)(big + (size_t)i * kRecord + 0x64) = i;
    check(big && PlanSend(0, kPlanMax + 488, big, kPlanMax, -1, plan, &next) == 3 && plan[0] == 0 && plan[1] == 1 &&
              plan[2] == 2 && next == kPlanMax,
          "a queue of more than kPlanMax records: only the first kPlanMax are looked at");
    free(big);
    // 10..15 were all sent to this guest; the stamp says how long ago: the oldest go first, equal
    // stamps by number, and what the resender just sent is the last to go again
    uint8_t six[6 * kRecord];
    memset(six, 0, sizeof(six));
    for (int i = 0; i < 6; ++i) *(int32_t*)(six + (size_t)i * kRecord + 0x64) = 10 + i;
    auto stamp = [&](int number, int32_t t) { *(int32_t*)(six + (size_t)(number - 10) * kRecord + kRecordSent) = t; };
    stamp(10, 50); stamp(11, 10); stamp(12, 40); stamp(13, 10); stamp(14, 30); stamp(15, 20);
    check(PlanSend(10, 15, six, 16, 9, plan, &next) == 3 && plan[0] == 11 && plan[1] == 13 && plan[2] == 15 && next == 16,
          "retransmits: sent longest ago first");
    stamp(11, 60); stamp(13, 60); stamp(15, 60);                                   // the resender stamps what it sent
    check(PlanSend(10, 15, six, 16, 9, plan, &next) == 3 && plan[0] == 14 && plan[1] == 12 && plan[2] == 10 && next == 16,
          "retransmits: the next pass takes the next oldest, as the stock resender");
    stamp(12, 0);                                                                 // never sent to this guest (a hole)
    check(PlanSend(10, 15, six, 16, 9, plan, &next) == 3 && plan[0] == 12 && plan[1] == 14 && plan[2] == 10 && next == 16,
          "a record without a stamp goes before every other");

    // who takes part
    uint32_t flags[8] = {3, 0, 3, 1, 3, 0, 0, 0};
    int32_t peer[8] = {0, 1, 2, 3, 1, 0, 0, 0};
    uint32_t mask = 0;
    check(Peers(flags, peer, 5, 0, &mask) == 2 && mask == 0x6, "joined machines only, the local one not");
    check(Peers(flags, peer, 5, 2, &mask) == 2 && mask == 0x3, "seen from a guest: the host and the other guest");
    peer[4] = 9;
    check(Peers(flags, peer, 5, 0, &mask) == 2 && mask == ((1u << 2) | (1u << 9)), "a peer index is not limited to four");

    // host -> guest: the action of player 2 in the side table comes out as the blob's slot 2
    NetClear(net);
    uint8_t blob[4 * kAction];
    memset(blob, 0, sizeof(blob));
    for (int i = 0; i < kAction; ++i) blob[2 * kAction + i] = (uint8_t)(0x37 + i);
    Ext* x = ExtAt(net.ext, 1000);
    x->number = 1000;
    x->mask = 4;
    Compact(x->a2, blob + 2 * kAction, 2);
    x->valid = 1;
    uint8_t guestBlob[4 * kAction];
    memset(guestBlob, 0, sizeof(guestBlob));
    uint32_t guestMask = 3;
    const Ext* got = ExtFind(net.ext, 1000);
    if (got && (got->mask & 4)) SlotFrom(guestBlob + 2 * kAction, got->a2);
    if (got) guestMask |= got->mask;
    check(got != NULL && guestMask == 7 && memcmp(guestBlob + 2 * kAction, blob + 2 * kAction, 0x18) == 0 &&
              guestBlob[2 * kAction + 0x19] == blob[2 * kAction + 0x19] &&
              memcmp(guestBlob + 2 * kAction + 0x1A, blob + 2 * kAction + 0x1A, 4) == 0 &&
              memcmp(guestBlob + 2 * kAction + 0x20, blob + 2 * kAction + 0x20, 0x10) == 0,
          "the guest rebuilds player 2's slot and the mask from the record's number");
    Ext absent;
    memset(&absent, 0, sizeof(absent));
    absent.number = 1001;
    absent.valid = 1;
    *ExtAt(net.ext, 1001) = absent;
    check(ExtFind(net.ext, 1001) != NULL && ExtFind(net.ext, 1001)->mask == 0, "a record of two players carries no mask bits");
    printf("halo1 net4 self-test: %s (%d failed)" "\n", fails ? "FAILED" : "passed", fails);
    return fails;
}

static void TestLog(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

static int TestHooks() {
    HqHookLog = TestLog;
    uint8_t* mem = (uint8_t*)VirtualAlloc(NULL, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!mem) {
        printf("VirtualAlloc failed: %lu\n", GetLastError());
        return 1;
    }
    // test rdx,rdx ; jz +3 ; mov byte [rdx],0 ; mov eax,42 ; ret
    static const uint8_t kT1[] = {0x48, 0x85, 0xD2, 0x74, 0x03, 0xC6, 0x02, 0x00, 0xB8, 0x2A, 0x00, 0x00, 0x00, 0xC3};
    // push rbx ; sub rsp,20h ; mov eax,7 ; add rsp,20h ; pop rbx ; ret
    static const uint8_t kT2[] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0xB8, 0x07, 0x00, 0x00, 0x00, 0x48, 0x83, 0xC4, 0x20, 0x5B, 0xC3};
    // mov [rsp+10h],rdx ; mov rax,[rdx+8] ; ret
    static const uint8_t kT4[] = {0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x8B, 0x42, 0x08, 0xC3};
    // sub rsp,38h ; mov r8d,ecx ; shl rcx,1 ; mov [rdx],rcx ; mov eax,r8d ; add rsp,38h ; ret
    static const uint8_t kT5[] = {0x48, 0x83, 0xEC, 0x38, 0x44, 0x8B, 0xC1, 0x48, 0xD1, 0xE1, 0x48, 0x89, 0x0A,
                                  0x44, 0x89, 0xC0, 0x48, 0x83, 0xC4, 0x38, 0xC3};
    // mov [rsp+10h],rbx ; push rbx ; sub rsp,20h ; lea eax,[r9+1] ; movsxd rax,eax ; mov rdx,[rsp+50h] ;
    // add qword ptr [rdx],2 ; add rax,[rdx] ; add rsp,20h ; pop rbx ; ret      = size + 1 + data[0]
    static const uint8_t kT6[] = {0x48, 0x89, 0x5C, 0x24, 0x10, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x41, 0x8D, 0x41, 0x01,
                                  0x48, 0x63, 0xC0, 0x48, 0x8B, 0x54, 0x24, 0x50, 0x48, 0x83, 0x02, 0x02, 0x48, 0x03, 0x02,
                                  0x48, 0x83, 0xC4, 0x20, 0x5B, 0xC3};
    // mov r11,rsp ; mov [r11+8],rbx ; push rbx ; sub rsp,20h ; mov eax,r8d ; lea eax,[rax+5] ;
    // mov [r9],eax ; add rsp,20h ; pop rbx ; ret                          = max + 5, *addr = max + 5
    static const uint8_t kT7[] = {0x4C, 0x8B, 0xDC, 0x49, 0x89, 0x5B, 0x08, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x41, 0x8B, 0xC0,
                                  0x8D, 0x40, 0x05, 0x41, 0x89, 0x01, 0x48, 0x83, 0xC4, 0x20, 0x5B, 0xC3};
    // push rbp ; push rdi ; sub rsp,28h ; lea eax,[rcx+3] ; add rsp,28h ; pop rdi ; pop rbp ; ret     = a + 3
    static const uint8_t kT8[] = {0x40, 0x55, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x8D, 0x41, 0x03, 0x48, 0x83, 0xC4, 0x28,
                                  0x5F, 0x5D, 0xC3};
    // mov r11,r10 ; mov r10d,edx ; mov eax,r10d ; add eax,2 ; ret      = b + 2   (a comes in ecx)
    static const uint8_t kT9[] = {0x4D, 0x8B, 0xD8, 0x44, 0x8B, 0xD2, 0x44, 0x89, 0xD0, 0x83, 0xC0, 0x02, 0xC3};
    // mov rax,rsp ; mov [rax+20h],r9 ; mov rax,rcx ; add rax,rdx ; ret        = a + b   (d lands in the last home slot)
    static const uint8_t kT10[] = {0x48, 0x8B, 0xC4, 0x4C, 0x89, 0x48, 0x20, 0x48, 0x8B, 0xC1, 0x48, 0x01, 0xD0, 0xC3};
    uint8_t* t1 = mem;
    uint8_t* t2 = mem + 0x20;
    uint8_t* t3 = mem + 0x40;
    uint8_t* t4 = mem + 0x60;
    uint8_t* t5 = mem + 0x80;
    uint8_t* t6 = mem + 0xC0;
    uint8_t* t7 = mem + 0x100;
    uint8_t* t8 = mem + 0x140;
    uint8_t* t9 = mem + 0x160;
    uint8_t* t10 = mem + 0x180;
    memcpy(t1, kT1, sizeof(kT1));
    memcpy(t2, kT2, sizeof(kT2));
    memcpy(t3, kT1, sizeof(kT1));
    memcpy(t4, kT4, sizeof(kT4));
    memcpy(t5, kT5, sizeof(kT5));
    memcpy(t6, kT6, sizeof(kT6));
    memcpy(t7, kT7, sizeof(kT7));
    memcpy(t8, kT8, sizeof(kT8));
    memcpy(t9, kT9, sizeof(kT9));
    memcpy(t10, kT10, sizeof(kT10));

    int fails = 0;
    uint8_t out = 0x7F;
    uint64_t v5 = 0;
    uint64_t payload[2] = {0x1111111111111111ULL, 0x2222222222222222ULL};
    if (((FnT1)t1)(1, &out) != 42 || out != 0) { printf("FAIL baseline t1\n"); ++fails; }
    if (((FnT2)t2)() != 7) { printf("FAIL baseline t2\n"); ++fails; }
    if (((FnT4)t4)((uint8_t*)payload, (uint8_t*)payload) != payload[1]) { printf("FAIL baseline t4\n"); ++fails; }
    if (((FnT5)t5)(5, &v5) != 5 || v5 != 10) { printf("FAIL baseline t5\n"); ++fails; }
    uint64_t data6 = 100;
    int addr7 = 0;
    if (((FnT6)t6)(7, NULL, 0x29, 8, &data6) != 111 || data6 != 102) { printf("FAIL baseline t6\n"); ++fails; }
    if (((FnT7)t7)(NULL, NULL, 1500, &addr7) != 1505 || addr7 != 1505) { printf("FAIL baseline t7\n"); ++fails; }
    if (((FnT8)t8)(5) != 8) { printf("FAIL baseline t8\n"); ++fails; }
    if (((FnT9)t9)(1, 5) != 7) { printf("FAIL baseline t9\n"); ++fails; }
    if (((FnT10)t10)(3, 4, 0, 0) != 7) { printf("FAIL baseline t10\n"); ++fails; }

    // A wrong expectation must be refused and must leave the function alone.
    static const uint8_t kWrong[6] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x21};
    if (HqHookInstall(t2, sizeof(kWrong), kWrong, (void*)T2Hook, (void**)&g_t2Orig, "wrong expectation")) {
        printf("FAIL wrong expectation accepted\n");
        ++fails;
    }
    if (((FnT2)t2)() != 7) { printf("FAIL t2 damaged by a refused hook\n"); ++fails; }

    if (!HqHookInstall(t1, 8, kT1, (void*)T1Hook, (void**)&g_t1Orig, "test trampoline 8")) ++fails;
    if (!HqHookInstall(t2, 6, kT2, (void*)T2Hook, (void**)&g_t2Orig, "test trampoline 6")) ++fails;
    if (!HqHookInstall(t3, 8, kT1, (void*)T3Hook, NULL, "test replacement")) ++fails;
    if (!HqHookInstall(t4, 5, kT4, (void*)T4Hook, (void**)&g_t4Orig, "test trampoline 5")) ++fails;
    if (!HqHookInstall(t5, 7, kT5, (void*)T5Hook, (void**)&g_t5Orig, "test trampoline 7")) ++fails;
    if (!HqHookInstall(t6, 5, kT6, (void*)T6Hook, (void**)&g_t6Orig, "test stack argument")) ++fails;
    if (!HqHookInstall(t7, 7, kT7, (void*)T7Hook, (void**)&g_t7Orig, "test mov r11,rsp")) ++fails;
    if (!HqHookInstall(t8, 7, kT8, (void*)T8Hook, (void**)&g_t8Orig, "test three pushes")) ++fails;
    if (!HqHookInstall(t9, 6, kT9, (void*)T9Hook, (void**)&g_t9Orig, "test six-byte prologue")) ++fails;
    if (!HqHookInstall(t10, 7, kT10, (void*)T10Hook, (void**)&g_t10Orig, "test spill into home slot")) ++fails;

    out = 0x7F;
    v5 = 0;
    if (((FnT1)t1)(1, &out) != 43 || out != 0) { printf("FAIL hooked t1\n"); ++fails; }
    if (((FnT1)t1)(1, NULL) != 43) { printf("FAIL hooked t1 null\n"); ++fails; }
    if (((FnT2)t2)() != 17) { printf("FAIL hooked t2\n"); ++fails; }
    if (((FnT1)t3)(1, &out) != 99) { printf("FAIL replaced t3\n"); ++fails; }
    if (((FnT4)t4)((uint8_t*)payload, (uint8_t*)payload) != payload[1] + 1) { printf("FAIL hooked t4\n"); ++fails; }
    if (((FnT5)t5)(5, &v5) != 5 || v5 != 11) { printf("FAIL hooked t5 (7-byte prologue)\n"); ++fails; }
    data6 = 100;
    addr7 = 0;
    if (((FnT6)t6)(7, NULL, 0x29, 8, &data6) != 121 || data6 != 102 || g_t6Calls != 1) { printf("FAIL hooked t6 (stack argument)\n"); ++fails; }
    if (((FnT7)t7)(NULL, NULL, 1500, &addr7) != 1505 || addr7 != 1505 || g_t7Positive != 1) { printf("FAIL hooked t7 (mov r11,rsp)\n"); ++fails; }
    addr7 = 0;
    if (((FnT7)t7)(NULL, NULL, -9, &addr7) != -4 || addr7 != -4 || g_t7Positive != 1) { printf("FAIL hooked t7 negative\n"); ++fails; }
    if (((FnT8)t8)(5) != 12 || ((FnT8)t8)(-3) != 4 || g_t8Calls != 2) { printf("FAIL hooked t8 (three instructions)\n"); ++fails; }
    if (((FnT9)t9)(1, 5) != 11 || ((FnT9)t9)(9, -2) != 4 || g_t9Calls != 2) { printf("FAIL hooked t9 (six-byte prologue)\n"); ++fails; }
    // The original's spill must land in the shadow space of the call the hook makes; one that hit
    // the hook's own frame would change d there (read again after the call).
    if (((FnT10)t10)(3, 4, 0, 0x5A5A5A5A5AULL) != 8) { printf("FAIL hooked t10 (spill into home slot)\n"); ++fails; }

    // The decoder the copy check is made with: the shapes prologues consist of, its two marks
    // (1 = RIP-relative, 2 = a branch relative to itself), and what it must refuse.
    struct KnownInst { const uint8_t* b; int len; int flags; };
    static const uint8_t
        kIPushRbx[] = {0x40, 0x53}, kISubRsp[] = {0x48, 0x83, 0xEC, 0x20}, kIMovSp8[] = {0x48, 0x89, 0x5C, 0x24, 0x08},
        kIMovR11Rsp[] = {0x4C, 0x8B, 0xDC}, kILeaRip[] = {0x48, 0x8D, 0x15, 0x08, 0x00, 0x00, 0x00},
        kICall[] = {0xE8, 0x10, 0x00, 0x00, 0x00}, kICmpD8[] = {0x48, 0x83, 0xB9, 0xD8, 0x00, 0x00, 0x00, 0x00},
        kIJz[] = {0x74, 0x03}, kIMovByte[] = {0xC6, 0x02, 0x00}, kIMovsx[] = {0x4C, 0x0F, 0xBF, 0xC1},
        kIMovRaxSp50[] = {0x48, 0x8B, 0x44, 0x24, 0x50}, kINop[] = {0x0F, 0x1F, 0x44, 0x00, 0x00},
        kIMovsxd[] = {0x48, 0x63, 0xC0}, kIVex[] = {0xC5, 0xF8, 0x77, 0xC1}, kILeaR9[] = {0x41, 0x8D, 0x41, 0x01},
        kIMovSpD8[] = {0x48, 0x89, 0x84, 0x24, 0xD8, 0x00, 0x00, 0x00}, kIMovssRip[] = {0xF3, 0x0F, 0x10, 0x05, 0, 0, 0, 0},
        kIMovEax[] = {0xB8, 0x2A, 0x00, 0x00, 0x00}, kIMovabs[] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0},
        kIMovR11Disp[] = {0x4D, 0x8B, 0x98, 0x18, 0x01, 0x00, 0x00}, kIAddRaxRdx[] = {0x48, 0x03, 0x02},
        kIJcc32[] = {0x0F, 0x84, 0x10, 0x00, 0x00, 0x00}, kIAndAl[] = {0x24, 0x05}, kIAndEax[] = {0x25, 0x11, 0x22, 0x33, 0x44},
        kIMovR13[] = {0x49, 0x8B, 0x45, 0x00}, kIJmp[] = {0xE9, 0x10, 0x00, 0x00, 0x00}, kITest[] = {0x48, 0x85, 0xD2},
        kINop8[] = {0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00};
    static const KnownInst known[] = {
        {kIPushRbx, 2, 0}, {kISubRsp, 4, 0}, {kIMovSp8, 5, 0}, {kIMovR11Rsp, 3, 0}, {kILeaRip, 7, 1}, {kICall, 5, 2},
        {kICmpD8, 8, 0}, {kIJz, 2, 2}, {kIMovByte, 3, 0}, {kIMovsx, 4, 0}, {kIMovRaxSp50, 5, 0}, {kINop, 5, 0},
        {kIMovsxd, 3, 0}, {kIVex, 0, 0}, {kILeaR9, 4, 0}, {kIMovSpD8, 8, 0}, {kIMovssRip, 8, 1}, {kIMovEax, 5, 0},
        {kIMovabs, 10, 0}, {kIMovR11Disp, 7, 0}, {kIAddRaxRdx, 3, 0}, {kIJcc32, 6, 2}, {kIAndAl, 2, 0}, {kIAndEax, 5, 0},
        {kIMovR13, 4, 0}, {kIJmp, 5, 2}, {kITest, 3, 0}, {kINop8, 8, 0},
    };
    for (const KnownInst& k : known) {
        int flags = 0;
        int32_t rel = 0;
        int len = HqInstLen(k.b, &flags, &rel);
        if (len != k.len || flags != k.flags) {
            printf("FAIL instruction decoder: first byte %02x: len %d (want %d), flags %d (want %d)\n", k.b[0], len, k.len,
                   flags, k.flags);
            ++fails;
        }
        if (k.flags & 2) {
            int32_t want = k.b[0] == 0x74 ? 3 : 0x10;
            if (rel != want) {
                printf("FAIL instruction decoder: branch distance %d (want %d)\n", rel, want);
                ++fails;
            }
        }
    }
    // Whole instructions: the six bytes of `push rbx; sub rsp,20h` are, five and seven are not; a
    // branch may only lead inside the copy or to its end (where the trampoline jumps back); what
    // addresses memory through RIP is refused.
    const char* why = "";
    if (!HqHookCopyOk(kT2, 6, &why) || why[0]) { printf("FAIL copy check: six whole bytes refused (%s)\n", why); ++fails; }
    if (HqHookCopyOk(kT2, 5, &why) || !strstr(why, "cuts")) { printf("FAIL copy check: half an instruction taken (%s)\n", why); ++fails; }
    if (HqHookCopyOk(kT2, 7, &why) || !strstr(why, "cuts")) { printf("FAIL copy check: a byte into the third instruction taken (%s)\n", why); ++fails; }
    if (!HqHookCopyOk(kT1, 8, &why) || why[0]) { printf("FAIL copy check: a branch to the end of the copy refused (%s)\n", why); ++fails; }
    static const uint8_t kOut[] = {0x74, 0x10, 0xC6, 0x02, 0x00, 0xC3};      // jz past five bytes
    if (HqHookCopyOk(kOut, 5, &why) || !strstr(why, "branch")) { printf("FAIL copy check: a branch out of the copy taken (%s)\n", why); ++fails; }
    if (HqHookCopyOk(kILeaRip, 7, &why) || !strstr(why, "RIP")) { printf("FAIL copy check: RIP-relative taken (%s)\n", why); ++fails; }
    if (HqHookCopyOk(kIVex, 4, &why) || !strstr(why, "know")) { printf("FAIL copy check: an unknown opcode taken (%s)\n", why); ++fails; }
    uint8_t* t11 = mem + 0x1C0;
    memcpy(t11, kT2, sizeof(kT2));
    if (HqHookInstall(t11, 5, kT2, (void*)T2Hook, (void**)&g_t2Orig, "test cut instruction") || ((FnT2)t11)() != 7) {
        printf("FAIL a hook that cuts an instruction in two was installed\n");
        ++fails;
    }

    printf("hook self-test: %s\n", fails ? "FAILED" : "passed");
    return fails;
}

// The vtable log (src\hq_vtlog.h): an interface whose methods have the shapes that make a
// transparent forwarder hard - register arguments, stack arguments, float arguments (xmm), a
// pointer argument, no arguments at all.
struct VtIface {
    virtual uint64_t Three(uint64_t a, uint64_t b, uint64_t c) = 0;                                   // slot 0
    virtual uint64_t Seven(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f) = 0;  // slot 1: d, e, f on the stack
    virtual double Mix(uint64_t a, double x, uint64_t b, double y, double z, uint64_t c) = 0;            // slot 2: floats in xmm, z and c on the stack
    virtual uint64_t NoArgs() = 0;                                                                      // slot 3
    virtual uint64_t Ptr(const uint64_t* p, uint64_t v) = 0;                                            // slot 4
};

struct VtImpl : VtIface {
    uint64_t seed;
    explicit VtImpl(uint64_t s) : seed(s) {}
    uint64_t Three(uint64_t a, uint64_t b, uint64_t c) override { return seed + a * 3 + b * 5 + c * 7; }
    uint64_t Seven(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f) override {
        return seed + a + b * 2 + c * 3 + d * 4 + e * 5 + f * 6;
    }
    double Mix(uint64_t a, double x, uint64_t b, double y, double z, uint64_t c) override {
        return (double)(seed + a + b + c) + x * 2 + y * 3 + z * 4;
    }
    uint64_t NoArgs() override { return seed ^ 0x55; }
    uint64_t Ptr(const uint64_t* p, uint64_t v) override { return seed + (p ? *p : 0) + v; }
};

static int g_vtCalls[5];
static uint64_t g_vtRegs[5][14];

static void TestVtLogger(int id, const uint64_t* regs) {
    if (id < 0 || id >= 5) return;
    ++g_vtCalls[id];
    memcpy(g_vtRegs[id], regs, sizeof(g_vtRegs[id]));
}

// The calls below must really go through the vtable, so the pointer comes from another function.
__declspec(noinline) static VtIface* Opaque(VtImpl* p) { return p; }

static int VtFault(EXCEPTION_POINTERS* info) {
    printf("exception %08lx at %p (rsp %llx)\n", info->ExceptionRecord->ExceptionCode,
           info->ExceptionRecord->ExceptionAddress, (unsigned long long)info->ContextRecord->Rsp);
    return EXCEPTION_EXECUTE_HANDLER;
}

// The calls through the thunks; a call that raises is a failed test, not a dead test program.
static int VtCalls(VtIface* p, const uint64_t* data, double* out) {
    int raised = 0;
    __try {
        out[0] = (double)p->Three(1, 2, 3);
        out[1] = (double)p->Seven(1, 2, 3, 4, 5, 6);
        out[2] = p->Mix(1, 1.5, 2, 2.5, 3.25, 4);
        out[3] = (double)p->NoArgs();
        out[4] = (double)p->Ptr(data, 5);
    } __except (VtFault(GetExceptionInformation())) {
        raised = 1;
    }
    return raised;
}

static int TestVtLog() {
    uint8_t* code = (uint8_t*)VirtualAlloc(NULL, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!code) {
        printf("VirtualAlloc failed: %lu\n", GetLastError());
        return 1;
    }
    int fails = 0;
    VtImpl impl(1000);
    VtIface* p = Opaque(&impl);
    uint64_t data = 77;
    double want[5];
    want[0] = (double)impl.Three(1, 2, 3);
    want[1] = (double)impl.Seven(1, 2, 3, 4, 5, 6);
    want[2] = impl.Mix(1, 1.5, 2, 2.5, 3.25, 4);
    want[3] = (double)impl.NoArgs();
    want[4] = (double)impl.Ptr(&data, 5);
    void** vtbl = *(void***)p;
    for (int slot = 0; slot < 5; ++slot) {
        uint8_t* thunk = code + slot * HQ_VT_THUNK_SIZE;
        size_t used = (size_t)(HqVtEmit(thunk, slot, TestVtLogger, vtbl[slot]) - thunk);
        if (used != HQ_VT_THUNK_USED || used > HQ_VT_THUNK_SIZE) {
            printf("FAIL vtable thunk %d is %u bytes (%u expected)\n", slot, (unsigned)used, (unsigned)HQ_VT_THUNK_USED);
            ++fails;
        }
        if (!HqVtPatch(&vtbl[slot], thunk)) {
            printf("FAIL vtable slot %d could not be patched (%lu)\n", slot, GetLastError());
            ++fails;
        }
    }
    double got[5] = {0, 0, 0, 0, 0};
    if (VtCalls(p, &data, got)) {
        printf("FAIL vtable log: a call through a thunk raised an exception\n");
        ++fails;
    }
    for (int i = 0; i < 5; ++i) {
        if (got[i] != want[i]) {
            printf("FAIL vtable log changed result %d: %f (expected %f)\n", i, got[i], want[i]);
            ++fails;
        }
    }
    // What the logger saw: rcx = the object, rdx/r8/r9 = arguments 1..3; regs[7] = the return
    // address of the call, regs[8..11] the shadow space, regs[12..] the stack arguments.
    bool seen = true;
    for (int slot = 0; slot < 5; ++slot) seen = seen && g_vtCalls[slot] == 1;
    uint64_t self = (uint64_t)(uintptr_t)&impl;
    seen = seen && g_vtRegs[0][1] == self && g_vtRegs[0][2] == 1 && g_vtRegs[0][3] == 2 && g_vtRegs[0][4] == 3;
    seen = seen && g_vtRegs[1][12] == 4 && g_vtRegs[1][13] == 5;                                  // d and e (f is one further)
    // Mix(this, a, x, b, ...): a in rdx, x in xmm2 (its position), b in r9, the floats y and z on the stack
    uint64_t y = 0, z = 0;
    double dy = 2.5, dz = 3.25;
    memcpy(&y, &dy, 8);
    memcpy(&z, &dz, 8);
    seen = seen && g_vtRegs[2][2] == 1 && g_vtRegs[2][4] == 2 && g_vtRegs[2][12] == y && g_vtRegs[2][13] == z;
    seen = seen && g_vtRegs[4][2] == (uint64_t)(uintptr_t)&data && g_vtRegs[4][3] == 5;
    if (!seen) {
        printf("FAIL vtable log: the logger did not see the calls as expected\n");
        for (int slot = 0; slot < 5; ++slot) {
            printf("  slot %d: calls %d regs", slot, g_vtCalls[slot]);
            for (int i = 0; i < 14; ++i) printf(" %llx", (unsigned long long)g_vtRegs[slot][i]);
            printf("\n");
        }
        ++fails;
    }
    printf("vtable log self-test: %s\n", fails ? "FAILED" : "passed");
    return fails;
}

// ---- hq_sync.h: the carrier of the blocks of players 3..4 and of the events of a tick ---------------
// An event queue is built as the engine builds it (header of 0x28 bytes, a list of entries) and an
// update and a snapshot as the engine hands them around; the carrier must move exactly that.
static int g_tsAllocs, g_tsFrees, g_tsNoMemory;

static void* TsAlloc(size_t n) {
    if (g_tsNoMemory) return NULL;
    ++g_tsAllocs;
    return malloc(n);
}

static void TsFree(void* p) {
    if (p) ++g_tsFrees;
    free(p);
}

static bool TsBlockIs(const uint8_t* p, uint8_t v) {
    for (int i = 0; i < HQ_XB_BLOCK; ++i) {
        if (p[i] != v) return false;
    }
    return true;
}

struct TsEntry { uint32_t type, size; const void* data; const void* next; };   // 0x18 bytes, as the engine's

static int TestSync() {
    int fails = 0;
    HqSync* s = (HqSync*)calloc(1, sizeof(HqSync));
    HqSyncEvents* ev = (HqSyncEvents*)calloc(1, sizeof(HqSyncEvents));
    if (!s || !ev) {
        printf("FAIL sync: no memory for the carrier\n");
        return 1;
    }
    s->alloc = TsAlloc;
    s->free = TsFree;
    HqSyncReset(*s);
    uint8_t blocks[HQ_XB_BLOCKS][HQ_XB_BLOCK];
    memset(blocks[0], 0x22, HQ_XB_BLOCK);
    memset(blocks[1], 0x33, HQ_XB_BLOCK);

    // An event queue as the engine builds it: a header of 0x28 bytes and a list of two entries.
    static uint8_t bigPayload[0x3FF];
    uint8_t payload1[5] = {1, 2, 3, 4, 5}, payload2[40];
    memset(payload2, 0x5A, sizeof(payload2));
    TsEntry e2 = {7, 40, payload2, NULL};
    TsEntry e1 = {3, 5, payload1, &e2};
    uint8_t queue[0x28];
    memset(queue, 0, sizeof(queue));
    queue[0] = 1;
    uint32_t count = 2, size = (uint32_t)(sizeof(payload1) + 0x18 + sizeof(payload2) + 0x18);
    memcpy(queue + 4, &count, 4);
    memcpy(queue + 8, &size, 4);
    memcpy(queue + 0xC, &count, 4);
    memcpy(queue + 0x10, &size, 4);
    uint64_t h = (uint64_t)&e1, t = (uint64_t)&e2;
    memcpy(queue + 0x18, &h, 8);
    memcpy(queue + 0x20, &t, 8);
    if (HqSyncEventsCopy(*ev, queue, 100) != HQ_XB_EV_OK || ev->count != 2 || ev->used != 8 + 5 + 8 + 40 || ev->size != size) {
        printf("FAIL sync: copy of the queue: state %d count %u used %u size %u\n", ev->state, ev->count, ev->used, ev->size);
        ++fails;
    }
    uint32_t three = 3;
    memcpy(queue + 0xC, &three, 4);                       // says three, has two
    if (HqSyncEventsCopy(*ev, queue, 100) != HQ_XB_EV_BAD || HqSyncEventsFor(*ev, 100)) {
        printf("FAIL sync: a queue with a wrong count was taken\n");
        ++fails;
    }
    memcpy(queue + 0xC, &count, 4);
    e2.size = 0;                                          // the engine's decoder takes 1..1023 only
    if (HqSyncEventsCopy(*ev, queue, 100) != HQ_XB_EV_BAD) {
        printf("FAIL sync: an entry without bytes was taken\n");
        ++fails;
    }
    e2.size = 40;
    uint32_t big = 0x2000;                                // more entries than the engine's decoder takes
    memcpy(queue + 0xC, &big, 4);
    if (HqSyncEventsCopy(*ev, queue, 100) != HQ_XB_EV_BAD) {
        printf("FAIL sync: a queue with a huge count was taken\n");
        ++fails;
    }
    big = HQ_XB_QUEUE_MAX / 0x3FF + 1;                    // nine entries of 1023 bytes: the eighth one does not fit
    memcpy(queue + 0xC, &big, 4);
    e1.size = 0x3FF;
    TsEntry* many = (TsEntry*)calloc(HQ_XB_QUEUE_MAX / 0x3FF + 2, sizeof(TsEntry));
    TsEntry* cur = &e1;
    for (uint32_t i = 0; i < HQ_XB_QUEUE_MAX / 0x3FF + 1; ++i) {
        cur->next = many + i;
        many[i].type = 1;
        many[i].size = 0x3FF;
        many[i].data = bigPayload;
        cur = many + i;
    }
    int rb = HqSyncEventsCopy(*ev, queue, 100);
    if (rb != HQ_XB_EV_BIG) {
        printf("FAIL sync: a queue of %u bytes was not refused (state %d)\n", big, rb);
        ++fails;
    }
    free(many);
    e1.next = &e2;
    e1.size = 5;
    memcpy(queue + 0xC, &count, 4);
    if (HqSyncEventsCopy(*ev, queue, 100) != HQ_XB_EV_OK || !HqSyncEventsFor(*ev, 100) || HqSyncEventsFor(*ev, 101)) {
        printf("FAIL sync: the queue does not copy again, or belongs to another snapshot\n");
        ++fails;
    }

    // host: the blocks of a snapshot are saved under ITS number, and go into the record of every
    // guest; the guests number their records each his own way (the record number is what the
    // message starts with, the snapshot's number is the first field of the struct at +8)
    HqSyncSave(*s, 7, HQ_XB_ROLE_TX, blocks, 0x0C);
    uint8_t* msg = (uint8_t*)calloc(1, 0x1450);
    int32_t number = 7, record = 3;                // the first guest's record of snapshot 7
    uint32_t flags = 0x0F;
    memcpy(msg, &record, 4);
    memcpy(msg + HQ_XB_MSG_NUMBER, &number, 4);
    memcpy(msg + 0x10, &flags, 4);
    HqSyncTxInject(*s, msg);
    memcpy(&flags, msg + 0x10, 4);
    if (flags != 0x0F || !TsBlockIs(msg + HQ_XB_MSG_BLOCKS + 2 * HQ_XB_BLOCK, 0x22) ||
        !TsBlockIs(msg + HQ_XB_MSG_BLOCKS + 3 * HQ_XB_BLOCK, 0x33)) {
        printf("FAIL sync: the blocks did not go into the update (flags %x)\n", flags);
        ++fails;
    }
    record = 11;                                   // the second guest numbers his records differently
    flags = 0x0F;
    memcpy(msg, &record, 4);
    memcpy(msg + 0x10, &flags, 4);
    HqSyncTxInject(*s, msg);
    memcpy(&flags, msg + 0x10, 4);
    if (flags != 0x0F || !TsBlockIs(msg + HQ_XB_MSG_BLOCKS + 2 * HQ_XB_BLOCK, 0x22)) {
        printf("FAIL sync: the second guest's update got no blocks (flags %x)\n", flags);
        ++fails;
    }
    // snapshot 8 was never saved: players 3..4 are not announced, whatever the record's number is
    // (v0.13 looked the blocks up by it and served none)
    number = 8;
    record = 7;
    flags = 0x0F;
    memcpy(msg, &record, 4);
    memcpy(msg + HQ_XB_MSG_NUMBER, &number, 4);
    memcpy(msg + 0x10, &flags, 4);
    HqSyncTxInject(*s, msg);
    memcpy(&flags, msg + 0x10, 4);
    if (flags != 0x03) {
        printf("FAIL sync: an update without a copy still announces players (flags %x)\n", flags);
        ++fails;
    }
    // a saved copy of player 3 alone does not announce player 4
    HqSyncSave(*s, 9, HQ_XB_ROLE_TX, blocks, 0x04);
    number = 9;
    flags = 0x0F;
    memcpy(msg, &record, 4);
    memcpy(msg + HQ_XB_MSG_NUMBER, &number, 4);
    memcpy(msg + 0x10, &flags, 4);
    HqSyncTxInject(*s, msg);
    memcpy(&flags, msg + 0x10, 4);
    if (flags != 0x07 || !TsBlockIs(msg + HQ_XB_MSG_BLOCKS + 2 * HQ_XB_BLOCK, 0x22)) {
        printf("FAIL sync: a player without a block is announced (flags %x)\n", flags);
        ++fails;
    }
    // a message that names nobody but players 1 and 2 is left alone
    number = 10;
    flags = 0x03;
    memcpy(msg + HQ_XB_MSG_NUMBER, &number, 4);
    memcpy(msg + 0x10, &flags, 4);
    HqSyncTxInject(*s, msg);
    memcpy(&flags, msg + 0x10, 4);
    if (flags != 0x03 || s->c[HQ_XB_TX_MISS] != 1 || s->c[HQ_XB_TX] != 3) {
        printf("FAIL sync: a common update was touched (flags %x, served %ld, missed %ld)\n", flags, s->c[HQ_XB_TX],
               s->c[HQ_XB_TX_MISS]);
        ++fails;
    }

    // host: the queue of a later guest from the copy of the same snapshot
    uint8_t q2[0x28];
    memset(q2, 0, sizeof(q2));
    if (!HqSyncRebuildQueue(*s, q2, *ev) || g_tsAllocs != 2) {
        printf("FAIL sync: the queue was not rebuilt\n");
        ++fails;
    } else {
        uint32_t c4 = 0, s4 = 0;
        memcpy(&c4, q2 + 0xC, 4);
        memcpy(&s4, q2 + 0x10, 4);
        uint64_t head = 0, tail = 0, data = 0, next = 0;
        memcpy(&head, q2 + 0x18, 8);
        memcpy(&tail, q2 + 0x20, 8);
        TsEntry* he = (TsEntry*)(uintptr_t)head;
        TsEntry* te = (TsEntry*)(uintptr_t)tail;
        memcpy(&data, (uint8_t*)he + 8, 8);
        memcpy(&next, (uint8_t*)he + 0x10, 8);
        bool ok = q2[0] == 1 && c4 == 2 && s4 == size && he->type == 3 && he->size == 5 && te->type == 7 && te->size == 40 &&
                  data == head + 0x18 && next == tail && te->next == NULL &&
                  memcmp((uint8_t*)he + 0x18, payload1, 5) == 0 && memcmp((uint8_t*)te + 0x18, payload2, 40) == 0;
        if (!ok) {
            printf("FAIL sync: the rebuilt queue is not the engine's (valid %u count %u size %x)\n", q2[0], c4, s4);
            ++fails;
        }
        TsFree(he);
        TsFree(te);
    }
    // no memory: nothing is left behind and the header is not touched
    uint8_t q3[0x28];
    memset(q3, 0xA5, sizeof(q3));
    g_tsAllocs = g_tsFrees = 0;
    g_tsNoMemory = 1;
    if (HqSyncRebuildQueue(*s, q3, *ev)) {
        printf("FAIL sync: a queue was made without memory\n");
        ++fails;
    }
    g_tsNoMemory = 0;
    for (int i = 0; i < 0x28; ++i) {
        if (q3[i] != 0xA5) {
            printf("FAIL sync: the header was written although the queue failed\n");
            ++fails;
            break;
        }
    }
    // a truncated copy is refused as a whole
    uint8_t q4[0x28];
    memset(q4, 0xA5, sizeof(q4));
    uint32_t used = ev->used;
    ev->used -= 1;
    if (HqSyncRebuildQueue(*s, q4, *ev) || g_tsAllocs != g_tsFrees) {
        printf("FAIL sync: a truncated copy made a queue (allocs %d frees %d)\n", g_tsAllocs, g_tsFrees);
        ++fails;
    }
    ev->used = used;

    // guest: the blocks of a decoded update are kept by the number of its snapshot (not of its
    // record) and go back into the snapshot of the tick
    uint8_t* snap = (uint8_t*)calloc(1, 0x1448);
    number = 20;
    record = 45;
    flags = 0x05;                                          // players 1 and 3
    memcpy(msg, &record, 4);
    memcpy(msg + HQ_XB_MSG_NUMBER, &number, 4);
    memcpy(msg + 0x10, &flags, 4);
    memset(msg + HQ_XB_MSG_BLOCKS + 2 * HQ_XB_BLOCK, 0x44, HQ_XB_BLOCK);
    HqSyncRxSave(*s, msg);
    memcpy(snap, &number, 4);
    memcpy(snap + 8, &flags, 4);
    HqSyncRxInject(*s, snap);
    if (!TsBlockIs(snap + HQ_XB_SNAP_BLOCKS + 2 * HQ_XB_BLOCK, 0x44) || s->c[HQ_XB_RX] != 1 || s->c[HQ_XB_PUSH] != 1) {
        printf("FAIL sync: the blocks did not come back into the snapshot\n");
        ++fails;
    }
    number = 21;
    memcpy(snap, &number, 4);
    HqSyncRxInject(*s, snap);
    if (s->c[HQ_XB_PUSH_MISS] != 1) {
        printf("FAIL sync: a snapshot without a copy was not counted\n");
        ++fails;
    }
    // the roles are apart, nothing is kept under a record's number, and a number that comes round
    // again is another update
    uint8_t got[HQ_XB_BLOCKS][HQ_XB_BLOCK], have = 0;
    if (HqSyncBlocks(*s, 45, HQ_XB_ROLE_RX, got, &have) || HqSyncBlocks(*s, 7, HQ_XB_ROLE_RX, got, &have) ||
        !HqSyncBlocks(*s, 7, HQ_XB_ROLE_TX, got, &have) || have != 0x0C ||
        !TsBlockIs(got[0], 0x22) || !TsBlockIs(got[1], 0x33)) {
        printf("FAIL sync: the saved blocks are not found by number and role\n");
        ++fails;
    }
    HqSyncSave(*s, 7 + HQ_XB_SLOTS, HQ_XB_ROLE_TX, blocks, 0x04);
    if (HqSyncBlocks(*s, 7, HQ_XB_ROLE_TX, got, &have) || !HqSyncBlocks(*s, 7 + HQ_XB_SLOTS, HQ_XB_ROLE_TX, got, &have) ||
        have != 0x04) {
        printf("FAIL sync: an old update is still found, or a new one is not\n");
        ++fails;
    }
    free(msg);
    free(snap);
    free(ev);
    free(s);
    printf("sync carrier self-test: %s\n", fails ? "FAILED" : "passed");
    return fails;
}

static int TestA30(const wchar_t* halo1) {
    using namespace hq_files;
    if (Match(fromA[1], GENERIC_WRITE, OPEN_EXISTING, 0) >= 0 ||
        Match(fromA[2], GENERIC_READ, CREATE_ALWAYS, 0) >= 0 ||
        Match(fromA[0], GENERIC_READ, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE) >= 0 ||
        Match("halo1\\maps\\beavercreek.map", GENERIC_READ, OPEN_EXISTING, 0) >= 0 ||
        Match("halo2\\PREBUILD\\paks\\beavercreek.fmeta", GENERIC_READ, OPEN_EXISTING, 0) >= 0 ||
        Match(L"halo1/prebuild/paks/BEAVERCREEK.IMETA", GENERIC_READ, OPEN_EXISTING, 0) != 0) return 1;
    HMODULE base = GetModuleHandleW(nullptr);
    trial.Reset(base);
    trial.Arm(1,ImagePak,true);
    if(!trial.objects || trial.selected!=ImagePak) return 1;
    trial.Arm(1,ImagePak,true);
    if(trial.selected || trial.objects) return 1;
    trial.Reset(base);
    printf("gfx14 F3 selector replay: passed\n");
    hq_sfx::Peaks levels={};
    levels.Add(0,0); levels.Add(0.25f,0.5f); levels.Add(0.75f,0.1f);
    if(levels.samples!=3 || levels.nonzero!=2 || levels.maximum[0]!=0.75f ||
       levels.maximum[1]!=0.5f || hq_sfx::Mode(VK_F4)!=1 || hq_sfx::Mode(VK_F7)!=4 ||
       hq_sfx::Mode(VK_F8) || SfxAt(107400423) || !SfxAt(136182136) ||
       !SfxAt(136851880) || !SfxAt(141425356) || !SfxAt(139736740)) return 1;
    printf("gfx14 SFX offsets and peaks: passed\n");
    uintptr_t meta = (uintptr_t)base + 0xccb5d;
    if (Begin(0, meta, 1)) return 1;
    trial.Arm(1);
    if (Begin(0, meta + 1, 2) || Begin(0, meta, 90001)) return 1;
    trial.Arm(90002);
    trial.Arm(90003);
    if (Begin(0, meta, 90004)) return 1;
    if (!halo1) return 0;
    wchar_t cwd[MAX_PATH], root[MAX_PATH];
    if (!GetCurrentDirectoryW(MAX_PATH, cwd) || !GetFullPathNameW(halo1, MAX_PATH, root, nullptr)) return 1;
    for (int j = 0; j < 2; ++j) {
        wchar_t* slash = wcsrchr(root, L'\\');
        if (!slash) return 1;
        *slash = 0;
    }
    if (!SetCurrentDirectoryW(root)) return 1;
    bool ok = true;
    for (unsigned choice : {Meta, Pak, All, ImagePak}) {
      trial.Reset(base);
      trial.Arm(GetTickCount64(), choice == All ? Pak : All);
      trial.Arm(GetTickCount64(), choice, choice == ImagePak);
      bool extra = false;
      trial.Ready(&extra);
      if (extra != (choice == ImagePak)) ok = false;
      if (trial.Ready()) ok = false;
      unsigned expected = 0;
      for (int i = 0; i < 3; ++i) {
        wchar_t wide[128];
        MultiByteToWideChar(CP_ACP, 0, fromA[i], -1, wide, 128);
        const bool redirect = choice == All || (choice == Meta ? i < 2 : choice == ImagePak ? i != 1 : i == 2);
        if (redirect) expected |= 1u << i;
        if (i == 2) {
            // gfx5.1 also opened a30.s3dpak directly before the Beaver Creek request.
            HANDLE native = Dispatch<char, decltype(fileA), &fileA>(Target("", i), GENERIC_READ,
                FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr, (void*)((uintptr_t)base + 0xcd03d));
            if (native == INVALID_HANDLE_VALUE || strstr(gfxLine, "CreateFile-redirect") ||
                trial.Ready() != (choice == Meta)) ok = false;
            if (native != INVALID_HANDLE_VALUE) CloseHandle(native);
        }
        HANDLE f = i == 2 ?
            Dispatch<char, decltype(fileA), &fileA>(fromA[i], GENERIC_READ, FILE_SHARE_READ, nullptr,
                OPEN_EXISTING, 0, nullptr, (void*)((uintptr_t)base + 0xcd03d)) :
            Dispatch<wchar_t, decltype(fileW), &fileW>(wide, GENERIC_READ, FILE_SHARE_READ, nullptr,
                OPEN_EXISTING, 0, nullptr, (void*)meta);
        wchar_t finalPath[1024] = {};
        DWORD n = GetFinalPathNameByHandleW(f, finalPath, 1024, FILE_NAME_NORMALIZED);
        const wchar_t* name = wcsrchr(redirect ? toW[i] : wide, L'\\');
        if (!n || n >= 1024 || n < wcslen(name) || _wcsicmp(finalPath + n - wcslen(name), name) ||
            (strstr(gfxLine, "CreateFile-redirect") != nullptr) != redirect ||
            trial.Ready() != (expected == choice)) ok = false;
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        printf("a30 variant %c: %ws\n", Variant(choice), finalPath);
      }
      trial.Arm(GetTickCount64(), choice);
      if (!trial.Ready() || Begin(0, meta, GetTickCount64()) ||
          Begin(2, (uintptr_t)base + 0xcd03d, GetTickCount64())) ok = false;
    }
    HANDLE map = CreateFileW(L"halo1\\maps\\a30.map", GENERIC_READ, FILE_SHARE_READ, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (map == INVALID_HANDLE_VALUE || !strstr(gfxLine, "halo1 map handle: bytes=") ||
        !strstr(gfxLine, "a30.map")) ok = false;
    if (map != INVALID_HANDLE_VALUE) {
        WatchBank(L"sounds_music.fsb", map);
        DWORD got = 0;
        char data[4];
        if (!ReadFile(map, data, 4, &got, nullptr) || got != 4 ||
            !strstr(gfxLine, "fsb read offset=0 request=4 status=0 bank=music")) ok = false;
        CloseHandle(map);
        if (bankCount) ok = false;
        map=CreateFileW(L"halo1\\maps\\a30.map",GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        WatchBank("SOUNDS_STREAM.FSB",map);
        if (!ReadFile(map,data,4,&got,nullptr) || !strstr(gfxLine,"bank=stream")) ok=false;
        CloseHandle(map);
        if(bankCount || MapMask(165816199,2)!=0x201 || MapMask(165816200,207781)!=63 ||
           MapMask(166023981,10) || MapMask(UINT64_MAX,4) || MapMask(107400422,34740)!=0x3c00 ||
           MapMask(141425356,16560)!=0x4000 || strcmp(Overlap(StreamBank,3311263,2),"a30_insertion_music") ||
           strcmp(Overlap(MusicBank,721722720,1),"a30_insertion_music_5.1mix") ||
           strcmp(Overlap(StreamBank,4453984,4),"-") || strcmp(Overlap(MusicBank,3311264,4),"-")) ok=false;
    }
    printf("%s\n", gfxLine);
    trial.Reset(nullptr);
    if (!SetCurrentDirectoryW(cwd) || trial.Ready() || !ok) return 1;
    printf("a30 opt-in and package tests: passed\n");
    return 0;
}

static int TestFileTrace(const wchar_t* halo1) {
    if (!hq_files::Asset(L"a30.S3DPAK") || !hq_files::Asset(L"halo2/01a_tutorial.pck") ||
        hq_files::Asset(L"save.map.bak") || hq_files::Asset(L"haloquad.log")) return 1;
    if (!hq_files::Install(GetModuleHandleW(nullptr), "selftest", CaptureGfx)) return 1;
    gfxLines = 0;
    HANDLE f = CreateFileW(L"hq_missing_test_4684.imeta", GENERIC_READ, FILE_SHARE_READ,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD err = GetLastError();
    if (f != INVALID_HANDLE_VALUE) { CloseHandle(f); return 1; }
    printf("trace negative: %s\n", gfxLine);
    if (err != ERROR_FILE_NOT_FOUND || gfxLines != 1 || !strstr(gfxLine, "ok=0 err=2")) return 1;
    if (GetFileAttributesA("hq_missing_test_4684.fmeta") != INVALID_FILE_ATTRIBUTES ||
        gfxLines != 2 || !strstr(gfxLine, "api=attributes")) return 1;
#ifdef _DLL
    FILE* absent = nullptr;
    if (_wfopen_s(&absent, L"hq_missing_test_4684.ipak", L"rb") == 0 ||
        gfxLines != 3 || !strstr(gfxLine, "api=fopen_s ok=0")) return 1;
    if (fopen("hq_missing_test_4684.pck", "rb") ||
        gfxLines != 4 || !strstr(gfxLine, "api=fopen ok=0")) return 1;
    printf("dynamic CRT file trace: passed\n");
#endif
    if (halo1) {
        wchar_t file[MAX_PATH];
        if (wcslen(halo1) + 32 >= MAX_PATH) return 1;
        wcscpy_s(file, halo1);
        wchar_t* slash = wcsrchr(file, L'\\');
        if (slash) {
            slash[1] = 0;
            wcscat_s(file, L"prebuild\\paks\\a30.s3dpak");
            if (GetFileAttributesW(file) != INVALID_FILE_ATTRIBUTES) {
                gfxLines = 0;
                f = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (f == INVALID_HANDLE_VALUE) return 1;
                CloseHandle(f);
                printf("trace positive: %s\n", gfxLine);
                if (gfxLines != 1 || !strstr(gfxLine, "ok=1 err=0")) return 1;
            }
        }
    }
    printf("gfx trace self-test: passed\n");
    return TestA30(halo1);
}

int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, NULL, _IONBF, 0);             // what printed before a crash must be visible
    if (argc < 2) {
        fwprintf(stderr, L"usage: selftest.exe <path to WTSAPI32.dll> [path to halo2.dll [path to MCC-Win64-Shipping.exe [path to halo1.dll]]]\n");
        return 2;
    }
    int hookFails = TestHooks();
    H1Starts wave = {};
    if (wave.pick(1,0,0,7) != 7 || wave.pick(1,0,1,3) != 3 ||
        wave.pick(1,0,2,-1) != 7 || wave.pick(1,0,3,-1) != 3 ||
        wave.pick(1,1,0,-1) != -1 || wave.pick(1,2,0,5) != 5 ||
        wave.pick(1,2,1,-1) != 5 || wave.pick(1,2,2,6) != 6 ||
        wave.pick(2,2,3,-1) != -1 || H1SkipPill(0,2) || H1SkipPill(1,0) ||
        H1SkipPill(1,1) || !H1SkipPill(1,2)) {
        printf("FAIL CE start selection / player collision filter\n");
        ++hookFails;
    }
    hookFails += TestVtLog();
    hookFails += TestSync();
    hookFails += contact_test::Run();
    hookFails += TestH1(argc > 5 ? argv[5] : nullptr, argc > 6 ? argv[6] : nullptr);
    hookFails += TestH1Net();
    if (argc > 2) hookFails += CheckOffsets(argv[2]);
    if (argc > 3) hookFails += CheckMcc(argv[3]);
    if (argc > 4) hookFails += CheckH1(argv[4]);
    if (argc > 4) hookFails += TestH1Glue(argv[4]);
    hookFails += TestFileTrace(argc > 4 ? argv[4] : nullptr);

    if(argc>7) {
        struct Probe {const wchar_t* bank; LONG pos; const char* match;};
        Probe probes[]={{L"sounds_music.fsb",191732800,"overlap=strnglp2 "},
                        {L"sounds_stream.fsb",3311264,"overlap=a30_insertion_music "},
                        {L"sounds_music.fsb",721722720,"overlap=a30_insertion_music_5.1mix "},
                        {L"sounds_stream.fsb",112955776,"overlap=a30_insertion_foley "}};
        for(auto& q:probes) {
            wchar_t path[MAX_PATH];
            swprintf_s(path,L"%ls\\%ls",argv[7],q.bank);
            auto f=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
            if(f==INVALID_HANDLE_VALUE || SetFilePointer(f,q.pos,nullptr,FILE_BEGIN)==INVALID_SET_FILE_POINTER) return 1;
            for(int i=0;i<2;++i){
                DWORD got=0; char sample[4];
                if(!ReadFile(f,sample,4,&got,nullptr) || got!=4 || !strstr(gfxLine,q.match)) return 1;
                printf("%s\n",gfxLine);
            }
            CloseHandle(f);
            if(!strstr(gfxLine,"reads=2 overlaps=2") || hq_files::bankCount) return 1;
        }
        struct Extra { const wchar_t* path; LONG pos; const char* match; };
        wchar_t cine[MAX_PATH];
        swprintf_s(cine,L"%ls\\..\\..\\prebuild\\sounds\\pc\\cinematic.fsb",argv[7]);
        Extra cases[]={{cine,84084288,"overlap=a30_1_intro_foley.wav "},
            {argv[6],165816200,"music=01 "},{argv[6],166015184,"music=20 "},
            {argv[6],165691627,"foley=1 "},{argv[6],107400422,"rifle=1 "},{argv[6],141425356,"pistol=1"}};
        for(auto& q:cases){
            auto f=CreateFileW(q.path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
            if(f==INVALID_HANDLE_VALUE || SetFilePointer(f,q.pos,nullptr,FILE_BEGIN)==INVALID_SET_FILE_POINTER) return 1;
            DWORD got=0; char sample[4];
            if(!ReadFile(f,sample,4,&got,nullptr) || got!=4 || !strstr(gfxLine,q.match)) return 1;
            printf("%s\n",gfxLine);
            CloseHandle(f);
            if(hq_files::bankCount) return 1;
        }
        printf("gfx14 bank probes: passed\n");
    }
    HMODULE mod = LoadLibraryW(argv[1]);
    if (!mod) {
        printf("LoadLibrary failed: %lu\n", GetLastError());
        return 1;
    }
    auto reg = (FnRegister)GetProcAddress(mod, "WTSRegisterSessionNotification");
    auto tok = (FnQueryToken)GetProcAddress(mod, "WTSQueryUserToken");
    auto fre = (FnFree)GetProcAddress(mod, "WTSFreeMemory");
    printf("exports: register=%p queryToken=%p free=%p\n", reg, tok, fre);
    if (!reg || !tok || !fre) return 1;

    HANDLE token = NULL;
    BOOL r1 = tok(0xFFFFFFFF, &token);          // needs SYSTEM rights: expected to fail, but must be forwarded
    printf("WTSQueryUserToken -> %d (GetLastError %lu)\n", r1, GetLastError());
    SetLastError(0);
    BOOL r2 = reg(NULL, 0);                     // NULL window: expected to fail in the real library
    printf("WTSRegisterSessionNotification(NULL) -> %d (GetLastError %lu)\n", r2, GetLastError());
    fre(NULL);                                  // must not crash

    Sleep(2500);                                // let the worker thread run
    wchar_t path[MAX_PATH], dir[MAX_PATH];
    GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH);
    swprintf_s(path, L"%s\\HaloQuad\\haloquad.log", dir);
    FILE* f = _wfopen(path, L"rb");
    if (!f) {
        printf("no log file at %ws\n", path);
        return 1;
    }
    // Include the complete startup line even for long paths and the RC configuration summary.
    if (fseek(f, -2048L, SEEK_END) != 0) rewind(f);
    char buf[2049] = {0};
    fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    printf("---- log tail ----\n%s", buf);
    if (!strstr(buf, "HaloQuad v") || !strstr(buf, " start")) return 1;
    return hookFails;
}
