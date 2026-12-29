// hq_h1_glue.h - the hooks that let Halo 1's coop glue carry four players (EXPERIMENTAL, branch
// h1-experimental). Included by haloquad.cpp after the log, the options, the engine table and
// hq_hook.h. Off by default (h1_net4=1 switches it on) and installed only when every signature in
// kH1Sigs matches the LOADED image (H1SigDiff: three rows hold addresses the loader moves). With
// two players it already replaces the stock transport with the N-player one
// (the record then says that players 2 and 3 are absent), so two players can check it. The player
// count of the engine and MCC's lobby cap open together with the transport (H1LobbyInstall in
// haloquad.cpp). The logic on the stock formats is in hq_h1_net.h.
//
// What it changes:
//   host  dispatcher: every guest's RAW input is kept; the stock code sees one remote whose pause
//         flag is the OR and whose start flag is the AND of the guests, and whose acknowledgement
//         is the smallest; the record queue is pruned by that
//         record build: the blob's slots 1..3 get the guests' actions, and actions 2 and 3 go
//         into the side table under the record's number
//         encode: after the stock fields, 2 presence bits, extra actions, then the host collision bit
//         resender: replaced - every guest gets up to three records from the one it has not been
//         sent yet, then the ones sent longest ago
//         engine send: the skins go to every other peer (stock: to the one client)
//   guest decode: the 2 bits and the actions go into the side table
//         after the stock merge: slots 2 and 3 of the blob come from the side table
//         engine send: everything goes to the host (stock: 1 - own peer)
//         engine send gate: called by the stock RAW sender, it is asked for the host (stock: 1 - own
//         peer, which is not the host for guests 2 and 3)
//   both  tick: when the stock code would apply skins, every known player's skins go into that
//         player's record (stock: the last received skins go into player 1 - is_client)
//   engine session start: after the stock setup the engine simulates as many players as MCC brought
//         (stock: 2) and the role is the local machine's own peer (stock: a boolean) - which is
//         what makes the local user player p = peer p (H1nStartValues)
//   engine matchmake: the game starts when the session knows every player MCC put in it (stock: as
//         soon as two), with the stock 20 s limit; six more hooks only write the launch into the log
//         (kH1nTrace): what MCC tells the engine, when a machine is in, the session before the start
//
// Indices: the engine's gate, its table M+0x58 and the dispatcher's sender argument all speak of
// PEERS (the host is 0, guests 1..3 as the host numbered them at join), not of the membership's
// record indices. The two agree with two players only (v0.14-h1.6 and before mixed them up).
//
// The log: while the transport works, ten lines a second say what the engine's channel to the other
// player looks like - the connection's state, the send window the gate insists on, and how long ago
// the last packet left and arrived (2026-12-24: on a guest too; v0.14-h1.5 said "unknown" there).
// When a hook faults, the line says where and doing what.
#pragma once
#include <intrin.h>
#include "hq_h1_net.h"

struct H1Net {
    uint8_t* base;
    int installed;              // every hook is in place
    int reported;               // "hooks installed" was logged for this load of halo1.dll
    uint64_t failed;            // the session in which a hook raised an exception: stay stock in it
    uint64_t session;           // the session the transport works for
    int32_t synthSeq;           // host: rising sequence numbers for the RAW inputs the stock code sees
    int32_t lastPopped;         // guest: the record the stock merge has just taken
    int popped;
    int32_t peers[hq_h1::kPlayers];      // host: the guests' peer indices - the index the gate and the
                                          //   link lookup take (bits of a packet mask as well). NOT the
                                          //   guests' record indices: those are the same with two players only
    int peerCount;
    HMODULE self;               // this module: to name the module a fault was in
    int stage, stageIndex;      // host: what the resender is doing, and with which record
    hq_h1::Net net;
    // the exception a hook caught (filled in by the filter, logged by H1nFail)
    uint32_t excCode, excKind;  // kind: 0 read, 1 write, 8 execute, other = -1
    uint64_t excAddr, excAccess;
    int excStage, excIndex;
    // the engine's functions (orig = the entry that was replaced, through its trampoline)
    int64_t (*dispatch)(void*, int64_t, int32_t, int64_t, void*);
    void (*build)(uint8_t*);
    void (*encode)(void*, void**, void*);
    void (*decode)(void*, void*, void**);
    int64_t (*pop)(void*);
    int64_t (*tick)();
    void (*send)(void*, uint32_t, int32_t, void*);
    uint8_t (*resend)();
    void (*actionEnc)(void*, void*, void*);
    void (*actionDec)(void*, void*);
    void (*bitsWrite)(void*, uint32_t, uint32_t);
    void (*bitsRead)(void*, uint32_t*, uint32_t);
    // FUN_1801d15b0 answers in the LOW BYTE only (mov al,1 / xor al,al): what the register holds above it
    // is left over from the last call inside. v0.14-h1.5 read the whole register, took a closed gate for
    // an open one and queued 2700 copies of two records while a guest was loading (2026-12-24)
    uint8_t (*gate)(void*, int32_t);
    void (*flush)(void*);
    void (*erase)(void*, int32_t, int32_t);
    void (*sessionFix)(void*);
    bool (*hasPlayer)(void*, int);
    unsigned checkedPeers;
    void* (*wrapSession)(void*, void*, uint32_t);
    int (*scriptCount)(void*);
    volatile LONG initThread;
    void* initSession;
    int modeReads;
    int (*nextReady)(void*);
    LONG extraLaunchPackets;
    void (*matchmake)(void*, void*, void*, void*, void*);   // FUN_180065f70: ExternalPerformMatchmake
    // the launch trace (kH1nTrace): traced = how many of its hooks are in
    int traced;
    void (*mccEvent)(void*, int32_t, void*);
    void (*accept)(void*, int32_t, void*);
    void (*squad)(void*, void*, void*, void*, int32_t*);
    void (*join)(void*, void*, void*);
    void (*host)(void*, void*, void*, void*);
    uint16_t (*enqueue)(void*, uint64_t*, int, void*, int);
    void (*inbox)(void*, int);
    void (*pack)(void*, int);
    volatile LONG tracing;
    volatile LONG samples[3][4];
    volatile LONG lastSample[3][4][3];
    void (*scriptEvent)(uintptr_t, int, void*);
    void (*gameEntry)(void*, void*, uint32_t, uintptr_t, uintptr_t);
    void (*levelEntry)(void*, void*, void*, uint32_t, uintptr_t);
    void (*announce)(void*, void*);
    // what the trace last wrote down (the engine thread writes it, the worker thread only reads)
    int32_t threshold;          // the "at least N players" of the game start (0 = the hook has not run)
    int32_t established;        // the last count of players in the game (-1 = none)
    int32_t announced;          // ... and of players the session knew when it last announced (-1 = none)
    int matchmakes;             // calls of FUN_180065f70 since halo1.dll was loaded
    int lastEvent;              // the last MCC event code (-1 = none)
    uint32_t lastEventMs;       // GetTickCount of the last event line
    uint32_t eventSeen[8];      // engine thread only: a bit per MCC event code that was logged
    int (*streamPoll)(uint8_t*, void*);
    volatile LONG loadActive, loadLogged;
    uint64_t loadSession;
    uint32_t loadStart, loadMerged;
    bool transition;
    uint32_t stalledSince, lastReport;
    int32_t stalledRec;
    uint64_t startedSession;    // the session whose game start was logged
};
static H1Net g_h1n;

static inline uint8_t* H1nAt(uint32_t rva) { return g_h1n.base + rva; }
static inline int32_t H1nI32(uint32_t rva) { return *(int32_t*)(g_h1n.base + rva); }
static inline uint64_t H1nU64(uint32_t rva) { return *(uint64_t*)(g_h1n.base + rva); }

#include "hq_h1_physics.h"

// The resender's steps, for the log when it faults
static const char* const kH1nStages[] = {
    "", "reading the record queue", "creating the record storage", "asking the gate", "copying a record",
    "sending a record", "flushing", "freeing the record storage",
};

static void H1LoadEnd(const char* why) {
    if (InterlockedExchange(&g_h1n.loadActive, 0))
        Log("halo1 load: %s after %u ms, stock timeout restored", why,
            (unsigned)((uint32_t)GetTickCount() - g_h1n.loadStart));
}
static void H1LoadBegin(uint64_t session) {
    const int count = H1nI32(H1_PLAYER_COUNT) & 0xffff;
    const int role = H1nI32(H1_IS_CLIENT);
    if (!session || count < 2 || count > 4 || role < 0 || role >= count) return;
    if (g_h1n.loadSession == session && g_h1n.loadActive) return;
    InterlockedExchange(&g_h1n.loadActive, 0);
    g_h1n.loadSession = session;
    g_h1n.loadStart = GetTickCount();
    g_h1n.loadMerged = g_h1n.net.stMerged;
    g_h1n.loadLogged = 0;
    InterlockedExchange(&g_h1n.loadActive, 1);
    Log("halo1 load: waiting up to 60000 ms, role %d players %d", role, count);
}
static void H1nStop(const char* why) {
    g_h1n.transition = false;
    if (g_h1n.loadSession == g_h1n.session) H1LoadEnd(why);
    const hq_h1::Net& n = g_h1n.net;
    Log("halo1 net4: off (%s); raw inputs %u/%u/%u, records sent %u/%u/%u, extended %u, decoded %u,"
        " merged %u, pruned %u, skins %u",
        why, n.stRaw[1], n.stRaw[2], n.stRaw[3], n.stSent[1], n.stSent[2], n.stSent[3], n.stEnc, n.stDec,
        n.stMerged, n.stPruned, n.stSkins);
    g_h1n.net.active = 0;
}

// Where a faulting address is
static const char* H1nModuleOf(uint64_t addr, uint32_t* offset) {
    HMODULE m = NULL;
    const uint64_t base = (uint64_t)(uintptr_t)g_h1n.base;
    if (addr >= base && addr < base + 0x10000000ull) {
        *offset = (uint32_t)(addr - base);
        return "halo1.dll";
    }
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)addr, &m) && m) {
        *offset = (uint32_t)(addr - (uint64_t)(uintptr_t)m);
        return m == g_h1n.self ? "WTSAPI32.dll" : "another module";
    }
    *offset = 0;
    return "no module";
}

// Engine thread, in the handler of a hook's __except: the transport is off for this session
static void H1nFail(const char* what) {
    if (!g_h1n.net.active) return;
    H1nStop("exception");
    g_h1n.failed = g_h1n.session;
    Log("halo1 net4: exception %08lX in the %s - the stock transport is used for the rest of this session;"
        " the other players need the same setting",
        (unsigned long)g_h1n.excCode, what);
    uint32_t offset = 0;
    const char* module = H1nModuleOf(g_h1n.excAddr, &offset);
    static const char* const kinds[] = {"read", "write", "execute"};
    const char* kind = g_h1n.excKind < 3 ? kinds[g_h1n.excKind] : "access";
    if (g_h1n.excStage > 0 && g_h1n.excStage < (int)(sizeof(kH1nStages) / sizeof(kH1nStages[0]))) {
        Log("halo1 net4:   fault at %s+%x (%s record %d), %s address %llx; %d records queued",
            module, (unsigned)offset, kH1nStages[g_h1n.excStage], g_h1n.excIndex, kind,
            (unsigned long long)g_h1n.excAccess, H1nI32(H1N_OUT_QUEUE + 8));
    } else {
        Log("halo1 net4:   fault at %s+%x, %s address %llx", module, (unsigned)offset, kind,
            (unsigned long long)g_h1n.excAccess);
    }
}

// The filter of every hook's __except: keeps what happened, lets the handler run
static int H1nFilter(LPEXCEPTION_POINTERS ep) noexcept {
    const EXCEPTION_RECORD* r = ep->ExceptionRecord;
    g_h1n.excCode = r->ExceptionCode;
    g_h1n.excAddr = (uint64_t)(uintptr_t)r->ExceptionAddress;
    g_h1n.excAccess = r->NumberParameters >= 2 ? (uint64_t)r->ExceptionInformation[1] : 0;
    g_h1n.excKind = (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 1)
                        ? (uint32_t)r->ExceptionInformation[0] : (uint32_t)-1;
    g_h1n.excStage = g_h1n.stage;
    g_h1n.excIndex = g_h1n.stageIndex;
    return EXCEPTION_EXECUTE_HANDLER;
}

// M = *(S+0x30): the membership, 0 without a session
static inline uint64_t H1nM() {
    const uint64_t S = H1nU64(H1_SESSION);
    return S ? *(uint64_t*)(S + 0x30) : 0;
}

// Who else takes part: bit p of net.guests is set for every other joined peer.
static void H1nOthers() {
    g_h1n.peerCount = 0;
    g_h1n.net.guests = 0;
    const uint64_t M = H1nM();
    if (!M) return;
    const int32_t local = *(int32_t*)(M + H1M_LOCAL), count = *(int32_t*)(M + H1M_COUNT);
    const uint64_t recs = *(uint64_t*)(M + H1M_MACHINES);
    if (count < 0 || count > 64 || !recs) return;
    uint32_t flags[64];
    int32_t peer[64];
    for (int32_t i = 0; i < count; ++i) {
        const uint8_t* r = (const uint8_t*)recs + (uint64_t)i * H1M_MACHINE_SIZE;
        flags[i] = *(const uint32_t*)r;
        peer[i] = *(const int32_t*)(r + 8);
    }
    uint32_t mask = 0;
    hq_h1::Peers(flags, peer, count, local, &mask);
    for (int p = 1; p < hq_h1::kPlayers; ++p) {
        if (!(mask & (1u << p))) {
            g_h1n.net.have[p] = 0;            // a guest that left must not hold the host back
            continue;
        }
        g_h1n.net.guests |= (uint8_t)(1u << p);
        // the gate takes the peer itself: M+0x58[peer] is where the engine keeps that peer's record
        if (g_h1n.net.role == 0 && g_h1n.peerCount < hq_h1::kPlayers) {
            g_h1n.peers[g_h1n.peerCount] = p;
            ++g_h1n.peerCount;
        }
    }
    if (g_h1n.net.role == 0 && g_h1n.peerCount > 0) {
        // The stock builder (FUN_180ab14e0), the merge and the record queue build nothing unless the
        // peer DAT_181be96fc names is joined (FUN_180055e70). The stock game keeps "the one client"
        // there; FUN_180067ab0 fills it with the clientID of the LAST MCC member, which need not be
        // a peer of this session's join order - point it at a guest that is in
        const int32_t stock = H1nI32(H1_REMOTE_PEER);
        const int32_t chan = stock >= 0 && stock < 32 ? *(const int32_t*)(M + H1M_CHAN_OF + (size_t)stock * 4) : -1;
        if (chan < 0 || chan >= count || peer[chan] != stock || !(flags[chan] & H1M_REMOTE_JOINED))
            *(int32_t*)H1nAt(H1_REMOTE_PEER) = g_h1n.peers[0];
    }
}

// ---- the engine's idea of the session. FUN_180067ab0 stores the role as a boolean (0 host, 1
// client) and "2 players". The players are made afterwards (FUN_180ac3484): one per count, and the
// slot whose index is the ROLE is the one the local user gets - on a networked machine every other
// slot has no user and is driven by the record. The record's action slot p is what peer p sent
// (the host fills 1..3 from the guests' inputs by peer, each guest reads its own from slot p), so
// player p has to be peer p: with N players the role must be the local machine's own peer and the
// count N. What the stock code does with the role agrees: it asks "host?", "client?" or "networked?"
// everywhere else. The decision alone, for the self-test: false when it cannot be told yet.
struct H1nStart { int32_t role, players; };
static inline bool H1nStartValues(int32_t stockRole, int32_t ownPeer, int32_t members, H1nStart* out) {
    if (stockRole < 0 || members < 2) return false;                 // no networked game, or nobody came
    int32_t n = members > hq_h1::kPlayers ? hq_h1::kPlayers : members;
    if (stockRole == 0) {                                            // the host is peer 0, whatever it says
        out->role = 0;
        out->players = n;
        return true;
    }
    if (ownPeer < 1 || ownPeer >= hq_h1::kPlayers) return false;     // a guest is never peer 0
    if (n < ownPeer + 1) n = ownPeer + 1;                            // its player has to exist
    out->role = ownPeer;
    out->players = n;
    return true;
}

// The peer in the local machine's record; -1 when there is none to read
static int32_t H1nOwnPeer(uint64_t M) {
    if (!M) return -1;
    const int32_t local = *(const int32_t*)(M + H1M_LOCAL), count = *(const int32_t*)(M + H1M_COUNT);
    const uint8_t* const recs = *(const uint8_t* const*)(M + H1M_MACHINES);
    if (!recs || local < 0 || local >= count || count > 64) return -1;
    return *(const int32_t*)(recs + (size_t)local * H1M_MACHINE_SIZE + 8);
}

static bool H1nFixStartBody() {
    const int32_t stock = H1nI32(H1_IS_CLIENT);
    const uint64_t S = H1nU64(H1_SESSION);
    if (!S || stock < 0) return false;
    const int32_t members = *(const int32_t*)(S + H1MCC_MEMBER_COUNT);
    const int32_t own = H1nOwnPeer(*(uint64_t*)(S + 0x30));
    H1nStart want;
    if (!H1nStartValues(stock, own, members, &want)) return false;
    if (H1nI32(H1_IS_CLIENT) == want.role && (H1nI32(H1_PLAYER_COUNT) & 0xFFFF) == (int32_t)(uint16_t)want.players)
        return false;
    Log("halo1 net4: session start: role %d -> %d, players %d -> %d (mcc members %d, own peer %d)", stock, want.role,
        *(const uint16_t*)H1nAt(H1_PLAYER_COUNT), want.players, members, own);
    *(int32_t*)H1nAt(H1_IS_CLIENT) = want.role;
    *(uint16_t*)H1nAt(H1_PLAYER_COUNT) = (uint16_t)want.players;
    return true;
}

// Engine thread. Idempotent: the session-start hook runs it first, the tick repeats it in case a
// guest's own peer was not known at that moment (the host's membership message may come later)
static bool H1nFixStart() {
    __try {
        return H1nFixStartBody();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// At FUN_1804150f0, right after FUN_180067ab0's stores: the stock host/client branches above them
// have run with the boolean (a guest of any peer got the client's path and its profile)
static void H1nRefresh();
static void H1nSessionFix(void* p) {
    if (g_h1n.installed && g_optH1Net) {
        g_h1n.stage = 0;
        __try {
            const uint64_t S = H1nU64(H1_SESSION);
            g_h1n.transition = S && S == g_h1n.startedSession && g_h1n.net.active &&
                g_h1n.session == S && g_h1n.net.role > 0 && g_h1n.net.stMerged > 0;
            g_h1n.stalledSince = g_h1n.lastReport = 0;
            if (g_h1n.transition) H1LoadEnd("next level");
            if (S && S != g_h1n.startedSession) {
                g_h1n.startedSession = S;
                Log("halo1 launch: the game starts: stock role %d, players %d, players the session knows %d, own"
                    " peer %d, mcc players %d, start at %d",
                    H1nI32(H1_IS_CLIENT), H1nI32(H1_PLAYER_COUNT) & 0xFFFF,
                    *(const int32_t*)(S + H1MCC_MEMBER_COUNT), H1nOwnPeer(*(uint64_t*)(S + 0x30)),
                    H1nI32(H1_PARAMS + H1P_PLAYERS), g_h1n.threshold);
            }
            H1nFixStart();
            // The first records can arrive well before a slow guest's first tick.
            if (S && g_h1n.threshold >= 3 && H1nI32(H1_IS_CLIENT) > 0) H1nRefresh();
            H1LoadBegin(S);
        } __except (H1nFilter(GetExceptionInformation())) {
            H1nFail("session start");
        }
    }
    g_h1n.sessionFix(p);
}

// ---- the start of the game (v0.14-h1.8). FUN_180065f70 - the script's ExternalPerformMatchmake -
// polls the session for at most 20 s and starts the game as soon as the session knows two players
// (S+0x128): one entry goes in for every peer whose record is joined. The stock game has nobody
// else to wait for. The first test with three (2026-12-25) had the host start with the one guest
// that had connected while the second was still joining, and the third machine's engine never
// started its own game. The hook at FUN_180065f70 puts MCC's player count in place of the 2 before
// the stock code runs; after the stock 20 s the game starts anyway, with whoever is in.
// The threshold alone, for the self-test.
static inline int32_t H1nStartThreshold(int32_t mccPlayers) {
    if (mccPlayers < 2) return 2;                       // MCC said nothing usable: the stock rule
    return mccPlayers > hq_h1::kPlayers ? hq_h1::kPlayers : mccPlayers;
}

// Engine thread. One byte of the engine's code: its pages are executable only.
static bool H1nWriteCode(uint8_t* at, uint8_t value) {
    DWORD old;
    if (!VirtualProtect(at, 1, PAGE_EXECUTE_READWRITE, &old)) return false;
    *at = value;
    FlushInstructionCache(GetCurrentProcess(), at, 1);
    VirtualProtect(at, 1, old, &old);
    return true;
}

static void H1nSetThreshold() {
    const int32_t mcc = H1nI32(H1_PARAMS + H1P_PLAYERS);
    const int32_t want = H1nStartThreshold(mcc);
    uint8_t* const at = H1nAt(H1N_START_COUNT);
    if (g_h1n.threshold == want && *at == (uint8_t)want) return;
    if (!H1nWriteCode(at, (uint8_t)want)) {
        if (g_h1n.threshold != -1)
            Log("halo1 net4: the start threshold could not be written (error %lu) - the stock rule stays: the game"
                " starts at two players", GetLastError());
        g_h1n.threshold = -1;
        return;
    }
    g_h1n.threshold = want;
    Log("halo1 net4: the game starts when the session knows %d players (mcc put %d in; the stock game: 2)", want, mcc);
}

// What the engine has where in the launch. Read-only, any thread.
struct H1nLaunch {
    int32_t state, ageMs;      // the launch state machine and how long it is in that state
    int32_t mccPlayers, entries, ownId, network;
    uint64_t session;
    int pre;                   // the session was found through the MCC binding: FUN_180067ab0 has not
                               //   published it yet, i.e. the game has not started
    int32_t known;             // players the session knows (S+0x128), -1 without a session
    int32_t machines, local, host, gameState, started;
    uint32_t flags[4];         // the first four machine records of the membership
    int32_t peer[4];
};

static int H1nLaunchBody(H1nLaunch* o) {
    memset(o, 0, sizeof(*o));
    for (int i = 0; i < 4; ++i) o->peer[i] = -1;
    o->known = -1;
    o->state = H1nI32(H1_LAUNCH_STATE);
    o->ageMs = (int32_t)(GetTickCount() - (uint32_t)H1nI32(H1_LAUNCH_TIMER));
    o->mccPlayers = H1nI32(H1_PARAMS + H1P_PLAYERS);
    o->entries = H1nI32(H1_PARAMS + H1P_ENTRY_COUNT);
    o->ownId = H1nI32(H1_PARAMS + H1P_LOCAL_ID);
    o->network = (H1nI32(H1_PARAMS) & 8) != 0;
    o->gameState = H1nI32(H1_GAME_STATE);
    o->started = *H1nAt(H1_START_FLAG);
    uint64_t S = H1nU64(H1_SESSION);
    if (!S) {
        // DAT_182e3ce50: +0x10 an array of sessions, +0x18 their count; the first is the one the
        // game uses (checked in FUN_180067ab0)
        const uint64_t A = H1nU64(H1_MCC_SESSION);
        if (A && *(const int32_t*)(A + 0x18) > 0) {
            const uint64_t list = *(const uint64_t*)(A + 0x10);
            if (list) {
                S = *(const uint64_t*)list;
                o->pre = S != 0;
            }
        }
    }
    o->session = S;
    if (!S) return 1;
    o->known = *(const int32_t*)(S + H1MCC_MEMBER_COUNT);
    const uint64_t M = *(const uint64_t*)(S + 0x30);
    if (!M) return 1;
    o->local = *(const int32_t*)(M + H1M_LOCAL);
    o->host = *(const int32_t*)(M + H1M_HOST);
    const int32_t count = *(const int32_t*)(M + H1M_COUNT);
    const uint64_t recs = *(const uint64_t*)(M + H1M_MACHINES);
    if (!recs || count < 0 || count > 64) return 1;
    o->machines = count;
    for (int i = 0; i < count && i < 4; ++i) {
        const uint8_t* const r = (const uint8_t*)recs + (uint64_t)i * H1M_MACHINE_SIZE;
        o->flags[i] = *(const uint32_t*)r;
        o->peer[i] = *(const int32_t*)(r + 8);
    }
    return 1;
}

// Any thread: 0 when the engine's state cannot be read
static int H1nLaunchRead(H1nLaunch* o) {
    __try {
        return H1nLaunchBody(o);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        memset(o, 0, sizeof(*o));
        o->known = -1;
        return 0;
    }
}

static void H1nLaunchText(const H1nLaunch* L, char* out, size_t cch) {
    char session[224] = "no session";
    if (L->session) {
        _snprintf_s(session, sizeof(session), _TRUNCATE,
                    "%s %llx: players known %d, machines %d (flags %x/%x/%x/%x, peers %d/%d/%d/%d), local %d,"
                    " host %d",
                    L->pre ? "the session before the start" : "session", (unsigned long long)L->session, L->known,
                    L->machines, (unsigned)L->flags[0], (unsigned)L->flags[1], (unsigned)L->flags[2],
                    (unsigned)L->flags[3], L->peer[0], L->peer[1], L->peer[2], L->peer[3], L->local, L->host);
    }
    _snprintf_s(out, cch, _TRUNCATE,
                "launch state %d for %d s, mcc players %d (entries %d, own id %d, %s), %s, game state %d, started"
                " %d; matchmake called %d times, start at %d players, players in the game %d",
                L->state, L->ageMs > 0 ? L->ageMs / 1000 : L->ageMs, L->mccPlayers, L->entries, L->ownId,
                L->network ? "with other machines" : "alone", session, L->gameState, L->started,
                g_h1n.matchmakes, g_h1n.threshold, g_h1n.established);
}

// Engine thread, from the trace hooks: one line about the launch after `what`
static void H1nTraceLine(const char* what) {
    H1nLaunch L;
    char text[512];
    if (!H1nLaunchRead(&L)) {
        Log("halo1 launch: %s - the engine's state could not be read", what);
        return;
    }
    H1nLaunchText(&L, text, sizeof(text));
    Log("halo1 launch: %s: %s", what, text);
}

// FUN_180065f70(this, the map's holder, ?, ?, ?) - five arguments, the fifth on the stack
// The periodic caller flushes exactly one selected packet. The selector stamps
// the channel before returning, so calling it again within this pass lets the
// next eligible channel run. Never select again with an unflushed packet.
static int H1nLaunchPass(void* m, const void* ret) {
    int peer = g_h1n.nextReady(m);
    const int players = g_h1n.threshold;
    if (peer < 0 || !g_h1n.installed || !g_h1n.tracing || players < 3 || players > 4 ||
        ret != H1nAt(H1N_READY_RET)) return peer;
    for (int pass = 1; pass < players - 1; ++pass) {
        g_h1n.flush(m);
        *(int32_t*)H1nAt(H1N_FLUSHED) = -1;
        const int previous = peer;
        peer = g_h1n.nextReady(m);
        if (peer < 0) break; // caller has nothing left to flush
        if (InterlockedIncrement(&g_h1n.extraLaunchPackets) <= 8)
            Log("halo1 handshake: extra launch packet peer %d after peer %d", peer, previous);
        if (peer == previous) break;
    }
    return peer; // caller owns the last open packet
}
// Registration takes a peer, but the sorted session table stores player IDs.
// Keep the original argument for every other caller and session implementation.
static bool H1nMatchLookup(void* session, int peer, const void* ret) {
    int key = peer;
    if (g_h1n.installed && g_h1n.tracing && g_h1n.threshold >= 3 && g_h1n.threshold <= 4 &&
        ret == H1nAt(H1N_LOOKUP_RET) && peer > 0 && peer < 4) {
        void** table = *(void***)session;
        if (table && table[0xb0 / 8] == H1nAt(H1N_REGISTER) &&
            table[0x110 / 8] == H1nAt(H1N_REGISTER_PAIR)) key = peer * 2;
        if (!(g_h1n.checkedPeers & (1u << peer))) {
            g_h1n.checkedPeers |= 1u << peer;
            Log("halo1 launch: checking peer %d with player key %d", peer, key);
        }
    }
    return g_h1n.hasPlayer(session, key);
}
static bool H1nHasPlayer(void* session, int peer) {
    return H1nMatchLookup(session, peer, _ReturnAddress());
}

static int H1nNextReady(void* m) {
    return H1nLaunchPass(m, _ReturnAddress());
}

// MatchMake_campaign_net.Init calls ApplyChangeMode. Its two PlayersCount
// comparisons recognize 1 and 2 only. Scope the compatibility value to the
// session passed to Init on this thread. Never change the session's table.
static void H1nBeginMode(void* session, const void* ret) {
    if (ret != H1nAt(H1N_INIT_WRAP_RET) || !session || !g_h1n.installed ||
        !g_h1n.tracing || g_h1n.threshold < 3 || g_h1n.threshold > 4) return;
    g_h1n.initSession = session;
    g_h1n.modeReads = 0;
    InterlockedExchange(&g_h1n.initThread, (LONG)GetCurrentThreadId());
}
static void H1nEndMode() {
    if (g_h1n.initThread != (LONG)GetCurrentThreadId()) return;
    InterlockedExchange(&g_h1n.initThread, 0);
    g_h1n.initSession = nullptr;
    Log("halo1 launch: campaign mode count reads %d", g_h1n.modeReads);
}
static void* H1nWrapSession(void* out, void* session, uint32_t flags) {
    void* result = g_h1n.wrapSession(out, session, flags);
    H1nBeginMode(session, _ReturnAddress());
    return result;
}
static int H1nScriptCount(void* session) {
    const int count = g_h1n.scriptCount(session);
    if (g_h1n.initThread == (LONG)GetCurrentThreadId() && session == g_h1n.initSession &&
        count == g_h1n.threshold && g_h1n.modeReads < 2) {
        ++g_h1n.modeReads;
        Log("halo1 launch: campaign mode reads 2 for %d registered players", count);
        return 2;
    }
    return count;
}

static void H1nMatchmake(void* self, void* a, void* b, void* c, void* d) {
    if (g_h1n.installed && g_optH1Net) {
        ++g_h1n.matchmakes;
        g_h1n.checkedPeers = 0;
        g_h1n.extraLaunchPackets = 0;
        for (auto& row : g_h1n.samples)
            for (auto& count : row) InterlockedExchange(&count, 0);
        for (auto& row : g_h1n.lastSample)
            for (auto& machine : row)
                for (auto& key : machine) InterlockedExchange(&key, 0);
        InterlockedExchange(&g_h1n.tracing, 1);
        __try {
            H1nSetThreshold();
            H1nTraceLine("the script starts the match");
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    g_h1n.matchmake(self, a, b, c, d);
    H1nEndMode(); // fallback if the event trace is unavailable
    if (g_h1n.tracing) H1nTraceLine("matchmake returned");
    InterlockedExchange(&g_h1n.tracing, 0);
}

// Only label the two event submissions in ExternalPerformMatchmake.
// A successful submission is not proof the script handled the event.
static void H1nScriptEvent(uintptr_t self, int id, void* args) {
    const void* ret = _ReturnAddress();
    const char* name = ret == H1nAt(0x66905) ? "MatchmakeSetDifficulty" :
                       ret == H1nAt(0x669cd) ? "MatchmakeGameStart" : nullptr;
    if (name) H1nEndMode();
    if (name) Log("halo1 launch: submitting %s id %d", name, id);
    g_h1n.scriptEvent(self, id, args);
    if (name) Log("halo1 launch: submitted %s id %d", name, id);
}
static void H1nGameEntry(void* self, void* map, uint32_t mode, uintptr_t option, uintptr_t network) {
    if (g_h1n.installed)
        Log("halo1 launch: game entry mode %u network %u enabled %d", mode, (unsigned)(network & 255),
            H1nI32(0x1B7AA80));
    g_h1n.gameEntry(self, map, mode, option, network);
    if (g_h1n.installed) H1nTraceLine("game entry returned");
}
static void H1nLevelEntry(void* self, void* map, void* path, uint32_t mode, uintptr_t option) {
    if (g_h1n.installed) Log("halo1 launch: level entry mode %u option %u", mode, (unsigned)(option & 255));
    g_h1n.levelEntry(self, map, path, mode, option);
    if (g_h1n.installed) H1nTraceLine("level entry returned");
}

// Only during matchmaking. Machine indices are local to M, not lobby or peer IDs.
// pack is a queue snapshot before serialization, not proof of wire delivery.
static void H1nInspectQueue(void* membership, int machine, int stage) {
    if (!g_h1n.tracing || (unsigned)machine >= 4) return;
    __try {
        uint8_t* m = (uint8_t*)membership;
        int local = *(int*)(m + 0x30);
        int src = stage == 1 ? machine : local;
        int count = *(int*)(m + 0x50);
        if (src < 0 || src >= count || machine >= count || count > 32) return;
        uint8_t* records = *(uint8_t**)(m + 0x48);
        if (!records) return;
        uint8_t* r = records + src * 0x118;
        uint8_t* q = *(uint8_t**)(r + 0xb0);
        int n = *(int*)(r + 0xb8);
        if (!q || n <= 0 || n > *(int*)(r + 0xbc)) return;
        volatile LONG* budget = &g_h1n.samples[stage][machine];
        if (*budget >= 12) return;
        int sync = *(int*)H1nAt(0x2D603A4), accept = *(int*)H1nAt(0x2D603A0);
        for (int i = stage == 0 ? n - 1 : 0; i < n && (stage == 0 || i < 64); ++i) {
            uint8_t* e = q + i * 0x50;
            int id = *(int*)e;
            if (id != sync && id != accept && (stage != 1 || i || *budget >= 2)) continue;
            // Suppress repeated polls of the same queue head.
            int kind = id == sync ? 0 : id == accept ? 1 : 2;
            LONG key = 1 + *(uint16_t*)(e + 4);
            if (InterlockedExchange(&g_h1n.lastSample[stage][machine][kind], key) == key) continue;
            if (InterlockedIncrement(budget) > 12) break;
            Log("halo1 handshake: %s local %d machine %d flags %x host %d last %u slot %d/%d %s id %d seq %u pending %llx target %llx ack %llx",
                stage == 0 ? "queued" : stage == 1 ? "inbox" : "pack", local, machine,
                *(unsigned*)(records + machine * 0x118), *(int*)(m + 0x34), (unsigned)*(uint16_t*)(r + 0x98),
                i, n, id == sync ? "sync" : id == accept ? "accept" : "head", id,
                (unsigned)*(uint16_t*)(e + 4), *(uint64_t*)(e + 16), *(uint64_t*)(e + 24), *(uint64_t*)(e + 40));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
static uint16_t H1nEnqueue(void* m, uint64_t* mask, int id, void* data, int arg) {
    uint16_t result = g_h1n.enqueue(m, mask, id, data, arg);
    if (g_h1n.tracing) {
        __try { H1nInspectQueue(m, *(int*)((uint8_t*)m + 0x30), 0); }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return result;
}
static void H1nInbox(void* m, int machine) {
    H1nInspectQueue(m, machine, 1);
    g_h1n.inbox(m, machine);
}
static void H1nPack(void* m, int machine) {
    H1nInspectQueue(m, machine, 2);
    g_h1n.pack(m, machine);
}

// ---- the launch trace: hooks that write lines and always call the stock code (kH1nTrace)
static void H1nMccEvent(void* self, int32_t code, void* arg) {
    if (g_h1n.installed && code >= 0 && code < 256) {
        const uint32_t now = GetTickCount();
        const uint32_t bit = 1u << (code & 31);
        // the first time a code comes in this load of halo1.dll, then at most a line a second
        if (!(g_h1n.eventSeen[code >> 5] & bit) || now - g_h1n.lastEventMs >= 1000) {
            g_h1n.eventSeen[code >> 5] |= bit;
            g_h1n.lastEventMs = now;
            g_h1n.lastEvent = code;
            Log("halo1 launch: mcc event %d%s", code, arg ? ", with an argument" : "");
        }
    }
    g_h1n.mccEvent(self, code, arg);
}

// {+0 int* entries of {record, peer}, +8 count, +0x10 the joiner's peer}
static void H1nAccept(void* M, int32_t hostMachine, void* list) {
    if (g_h1n.installed) {
        __try {
            const uint8_t* const l = (const uint8_t*)list;
            const int32_t count = l ? *(const int32_t*)(l + 8) : -1;
            const int32_t peer = l ? *(const int32_t*)(l + 0x10) : -1;
            const int32_t* const e = l ? (const int32_t*)*(const uint64_t*)l : NULL;
            char pairs[112] = "";
            size_t used = 0;
            for (int i = 0; e && count > 0 && i < count && i < 4; ++i) {
                const int n = _snprintf_s(pairs + used, sizeof(pairs) - used, _TRUNCATE, "%s%d/%d", i ? " " : "",
                                          e[2 * i], e[2 * i + 1]);
                if (n > 0) used += (size_t)n;
            }
            Log("halo1 launch: a machine is in: host machine %d, the joiner is peer %d, a list of %d (record/peer): %s",
                hostMachine, peer, count, pairs);
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    g_h1n.accept(M, hostMachine, list);
}

static void H1nSquad(void* a, void* b, void* c, void* d, int32_t* out) {
    g_h1n.squad(a, b, c, d, out);
    if (!g_h1n.installed || a || b || c || d || !out) return;       // only the launch state's question
    int32_t value;
    __try {
        value = *out;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    if (value == g_h1n.established) return;
    g_h1n.established = value;
    Log("halo1 launch: players in the game: %d", value);
}

static int32_t H1nListCount(void* list) {          // {int count; ...}: -1 when it cannot be read
    __try {
        return list ? *(const int32_t*)list : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

static void H1nJoin(void* self, void* a, void* list) {
    if (g_h1n.installed)
        Log("halo1 launch: the session joins a server here (%d entries from mcc)", H1nListCount(list));
    g_h1n.join(self, a, list);
}

static void H1nHost(void* self, void* name, void* list, void* d) {
    if (g_h1n.installed)
        Log("halo1 launch: the session is made here, the host (%d entries from mcc)", H1nListCount(list));
    g_h1n.host(self, name, list, d);
}

static void H1nAnnounce(void* self, void* session) {
    if (g_h1n.installed) {
        int32_t known = -1;
        __try {
            known = session ? *(const int32_t*)((const uint8_t*)session + H1MCC_MEMBER_COUNT) : -1;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            known = -1;
        }
        if (known != g_h1n.announced) {
            g_h1n.announced = known;
            Log("halo1 launch: the session announces itself: players known %d", known);
        }
    }
    g_h1n.announce(self, session);
}

// The worker thread, for the log: once a second from the moment MCC's parameters say a game is
// coming until the transport takes over - on a machine whose game never starts, until the end
static void H1nLaunchLog(uint32_t nowMs) {
    static uint32_t lastMs;                   // this thread only
    if (nowMs - lastMs < 1000) return;
    lastMs = nowMs;
    H1nLaunch L;
    if (!H1nLaunchRead(&L) || L.mccPlayers <= 0) return;
    char text[512];
    H1nLaunchText(&L, text, sizeof(text));
    Log("halo1 launch: %s", text);
}

// Engine thread, from the coop tick: starts the transport with the session, follows the guests.
static void H1nRefresh() {
    const int32_t role = H1nI32(H1_IS_CLIENT);
    const uint64_t session = H1nU64(H1_SESSION);
    if (g_h1n.net.active) {
        if (session == g_h1n.session && role == g_h1n.net.role) {
            H1nOthers();
            return;
        }
        H1nStop("session changed");
    }
    if (!session) {
        g_h1n.failed = 0;                     // between two sessions: a failure is forgotten
        return;
    }
    if (role < 0 || g_h1n.failed == session) return;
    hq_h1::NetClear(g_h1n.net);
    g_h1n.net.active = 1;
    g_h1n.net.role = role;
    g_h1n.session = session;
    g_h1n.synthSeq = 0;
    g_h1n.popped = 0;
    H1nOthers();
    Log("halo1 net4: on, %s (session %llx, players %d, others %x)", role == 0 ? "host" : "guest",
        (unsigned long long)session, H1nI32(H1_PLAYER_COUNT) & 0xFFFF, (unsigned)g_h1n.net.guests);
}

// holder = {+0 storage, +8 type object}; the storage is what the type's vtable keeps in slot 7
static inline void* H1nPayload(void* holder) {
    if (!holder) return NULL;
    void* type = *(void**)((uint8_t*)holder + 8);
    if (!type) return NULL;
    void* (*get)(void*, void*) = *(void* (**)(void*, void*))(*(uint8_t**)type + 0x38);
    return get(type, holder);
}

// A new storage block for an event of the type: vtable[0] (type, &storage). The constructor only
// writes the storage pointer (FUN_180058050 -> FUN_180059ca0), so one pointer is the whole holder
static inline void* H1nCreate(uint32_t typeRva) {
    void* type = H1nAt(typeRva);
    void* storage = NULL;
    (*(void* (**)(void*, void**))(*(void***)type))(type, &storage);
    return storage;
}

// ... and vtable[3] gives it back (type, &storage)
static inline void H1nFree(uint32_t typeRva, void* storage) {
    void* type = H1nAt(typeRva);
    (*(void (**)(void*, void**))(*(void***)type + 0x18))(type, &storage);
}

static inline int32_t H1nEventId(int32_t ev) {
    const uint8_t* table = *(const uint8_t**)H1nAt(H1N_EVENT_TABLE);
    return table ? *(const int32_t*)(table + 8 + (size_t)ev * 0x10) : -1;
}

// FUN_1801cfe60(channel = *(S+0x88), peer mask, event id, {storage, type})
static void H1nSendStorage(uint32_t typeRva, void* storage, uint32_t peerMask, int32_t ev) {
    const uint64_t S = H1nU64(H1_SESSION);
    const int32_t id = H1nEventId(ev);
    if (!S || id < 0) return;
    struct { void* storage; void* type; } event = { storage, H1nAt(typeRva) };
    g_h1n.send(*(void**)(S + 0x88), peerMask, id, &event);
}

// Host: the records every guest has consumed leave the queue (the stock dispatcher does this for
// its one client inside its RAW branch).
static void H1nPrune(void* sink, int32_t ack) {
    uint8_t** data = (uint8_t**)((uint8_t*)sink + 0x18);
    const int32_t count = *(int32_t*)((uint8_t*)sink + 0x20);
    if (!*data) return;
    for (int32_t i = count - 1; i >= 0; --i) {
        if (*(int32_t*)(*data + (size_t)i * hq_h1::kRecord + 0x64) <= ack) {
            g_h1n.erase(data, i, 1);
            ++g_h1n.net.stPruned;
        }
    }
}

// The guest a message came from: the dispatcher's second argument, an int in the engine. The stock
// code never reads it; it is the +0x20 of the delivery record, which the engine fills with the sender
// channel's +8 - the sender's PEER (the test of 2026-12-24: 1 for every RAW input of the one guest).
// So it is taken as the peer. With one guest it can only be that guest whatever the value says, and
// on a guest every skins message is the host's. -1 when it cannot be told.
static inline int32_t H1nGuestOf(int32_t sender) {
    if (sender >= 0 && sender < hq_h1::kPlayers) return sender;
    if (g_h1n.peerCount == 1) return g_h1n.peers[0];
    return g_h1n.net.role != 0 ? 0 : -1;
}

// ---- guest: the stock RAW sender (FUN_180056420) asks the gate for "1 - the peer of the local
// record": peer 0 = the host for the stock game's one guest (peer 1), but -1 for a guest of peer 2
// and -2 for one of peer 3 - the gate would look the host up under M+0x58[-1] and the stock code
// would address the packet as 1 << 31. The hook at the gate's entry hands it peer 0 instead. The
// decision on its own, for the self-test: `ret` is where the gate was called from.
static inline int32_t H1nGatePeer(int role, int32_t peer, const void* ret, const void* rawRet) {
    if (role != 0 && peer != 0 && ret == rawRet) return 0;
    return peer;
}

static uint8_t H1nGate(void* M, int32_t peer) {
    if (g_h1n.net.active) {
        peer = H1nGatePeer(g_h1n.net.role, peer, (const void*)_ReturnAddress(), (const void*)H1nAt(H1N_GATE_RET_RAW));
    }
    return g_h1n.gate(M, peer);
}

// ---- dispatcher (both roles)
static int64_t H1nDispatchBody(void* sink, int64_t sender, int32_t ev, int64_t p4, void* holder) {
    hq_h1::Net& n = g_h1n.net;
    const int32_t peer = (int32_t)sender;         // an int in the engine - the upper half is not its
    if (ev == H1nI32(H1_EV_RAW) || ev == H1nI32(H1_EV_SKINS)) {
        ++n.stSender[peer < 0 || peer > 2 ? 3 : peer];       // 0, 1, 2, other (see H1nGuestOf)
    }
    if (ev == H1nI32(H1_EV_SKINS)) {
        void* p = H1nPayload(holder);
        const int32_t from = H1nGuestOf(peer);
        if (p && from >= 0 && from < hq_h1::kPlayers && from != n.role) {
            memcpy(n.skins[from], p, hq_h1::kSkins);
            n.skinsHave |= (uint8_t)(1u << from);
            n.skinsApplied &= (uint8_t)~(1u << from);
            ++n.stSkins;
        }
        return g_h1n.dispatch(sink, sender, ev, p4, holder);
    }
    if (ev != H1nI32(H1_EV_RAW) || n.role != 0) return g_h1n.dispatch(sink, sender, ev, p4, holder);
    hq_h1::Raw* p = (hq_h1::Raw*)H1nPayload(holder);
    const int32_t from = H1nGuestOf(peer);
    if (!p || from < 1 || from >= hq_h1::kPlayers) return g_h1n.dispatch(sink, sender, ev, p4, holder);
    memcpy(n.raw[from], p, hq_h1::kRawSize);
    n.have[from] = 1;
    ++n.stRaw[from];
    hq_h1::Unified u;
    hq_h1::Unify(n, u);
    if (u.started && g_h1n.loadActive && u.guests + 1 == (H1nI32(H1_PLAYER_COUNT) & 0xffff))
        H1LoadEnd("all guests started");
    uint8_t* s = (uint8_t*)sink;
    if (from != 1) {
        // the stock code keeps the state of "the remote" (peer 1) only: give it the combined
        // flags here and prune the queue here
        s[0x68] = u.pause;
        s[0x69] = u.started;
        *(int32_t*)(s + 0x64) = u.consumed;
        H1nPrune(sink, u.ack);
        return 0;
    }
    // peer 1: let the stock branch copy its action and prune, with the combined acknowledgement
    const hq_h1::Raw saved = *p;
    // newer than any number the stock branch has seen: the guest's own, and the one of the last input
    // it took (the glue's static at sink+0x60 outlives a session; the counter here starts anew)
    if (g_h1n.synthSeq < saved.seq) g_h1n.synthSeq = saved.seq;
    if (g_h1n.synthSeq < *(const int32_t*)(s + 0x60)) g_h1n.synthSeq = *(const int32_t*)(s + 0x60);
    p->seq = ++g_h1n.synthSeq;
    p->x34 = u.consumed; // limit the host lead by the slowest simulation
    p->ack = u.ack;
    p->mask = 0;                            // out-of-order records are dropped when all have them
    const int64_t result = g_h1n.dispatch(sink, sender, ev, p4, holder);
    *p = saved;
    s[0x68] = u.pause;
    s[0x69] = u.started;
    return result;
}

static int64_t H1nDispatch(void* sink, int64_t sender, int32_t ev, int64_t p4, void* holder) {
    if (!g_h1n.net.active) return g_h1n.dispatch(sink, sender, ev, p4, holder);
    __try {
        return H1nDispatchBody(sink, sender, ev, p4, holder);
    } __except (H1nFilter(GetExceptionInformation())) {
        H1nFail("event dispatcher");
        return g_h1n.dispatch(sink, sender, ev, p4, holder);
    }
}

// ---- host: record build. slots = blob+0xC: four 0x30-byte actions, the mask at slots-4.
static void H1nBuild(uint8_t* slots) {
    hq_h1::Net& n = g_h1n.net;
    if (!n.active || n.role != 0) {            // only the host builds records
        g_h1n.build(slots);
        return;
    }
    g_h1n.stage = 0;
    __try {
        uint32_t* mask = (uint32_t*)(slots - 4);
        uint32_t bits = *mask | 1;
        for (int p = 1; p < hq_h1::kPlayers; ++p) {
            if (!n.have[p]) continue;
            hq_h1::SlotFrom(slots + p * hq_h1::kAction, n.raw[p]);   // the RAW input's action is wire form
            bits |= 1u << p;
        }
        *mask = bits;
        // The stock builder numbers the record with the next number and hands it to the resender
        // at once, and the resender encodes it: the side table entry has to be there BEFORE it runs
        const int32_t number = H1nI32(H1_DET_FRAME);
        hq_h1::Ext* e = hq_h1::ExtAt(n.ext, number);
        e->number = number;
        e->mask = (uint8_t)(bits & 0xC);
        e->passPlayers = (uint8_t)g_optH1Pass;
        if ((number & 127) == 0)
            Log("halo1 actions: host record %d mask %x extra %x", number, bits, (unsigned)e->mask);
        hq_h1::Compact(e->a2, slots + 2 * hq_h1::kAction, 2);
        hq_h1::Compact(e->a3, slots + 3 * hq_h1::kAction, 3);
        e->valid = 1;
        g_h1n.build(slots);
        if (H1nI32(H1_DET_FRAME) == number) e->valid = 0;   // nothing was built (no guest joined)
        else {
            if (n.passPlayers != e->passPlayers)
                Log("halo1 collision: host record %d passPlayers=%u", number, (unsigned)e->passPlayers);
            n.passPlayers = e->passPlayers;
        }
    } __except (H1nFilter(GetExceptionInformation())) {
        H1nFail("record build");
    }
}

// ---- host: after the stock fields of a data record, players 2 and 3
static void H1nEncode(void* type, void** storage, void* bits) {
    g_h1n.encode(type, storage, bits);
    hq_h1::Net& n = g_h1n.net;
    if (!n.active || n.role != 0) return;
    __try {
        const uint8_t* rec = storage ? *(const uint8_t**)storage : NULL;
        if (!rec || *(const int32_t*)(rec + 0x60) != 0) return;      // control records stay stock
        const hq_h1::Ext* e = hq_h1::ExtFind(n.ext, *(const int32_t*)(rec + 0x64));
        const uint32_t present = e ? (uint32_t)(e->mask >> 2) : 0;
        g_h1n.bitsWrite(bits, present, 2);
        if (present & 1) g_h1n.actionEnc((void*)e->a2, bits, NULL);
        if (present & 2) g_h1n.actionEnc((void*)e->a3, bits, NULL);
        g_h1n.bitsWrite(bits, e ? e->passPlayers : g_optH1Pass, 1);
        ++n.stEnc;
    } __except (H1nFilter(GetExceptionInformation())) {
        H1nFail("record encode");
    }
}

// ---- guest: read them, under the record's number
static void H1nDecode(void* type, void* bits, void** storage) {
    g_h1n.decode(type, bits, storage);
    hq_h1::Net& n = g_h1n.net;
    if (!n.active || n.role == 0) return;
    __try {
        uint8_t* rec = storage ? *(uint8_t**)storage : NULL;
        if (!rec || *(int32_t*)(rec + 0x60) != 0) return;
        const int32_t number = *(int32_t*)(rec + 0x64);
        hq_h1::Ext* e = hq_h1::ExtAt(n.ext, number);
        e->number = number;
        e->valid = 0;
        e->mask = 0;
        memset(e->a2, 0, hq_h1::kAction);
        memset(e->a3, 0, hq_h1::kAction);
        uint32_t present = 0;
        g_h1n.bitsRead(bits, &present, 2);
        if (present & 1) g_h1n.actionDec(e->a2, bits);
        if (present & 2) g_h1n.actionDec(e->a3, bits);
        uint32_t pass = 0;
        g_h1n.bitsRead(bits, &pass, 1);
        e->passPlayers = (uint8_t)(pass & 1);
        e->mask = (uint8_t)(present << 2);
        e->valid = 1;
        ++n.stDec;
    } __except (H1nFilter(GetExceptionInformation())) {
        H1nFail("record decode");
    }
}

// ---- guest: remember which record the stock merge takes
static int64_t H1nPop(void* dest) {
    // Stock pop writes only two actions (0x60 bytes), then slides the queue.
    g_h1n.popped = 0;
    int32_t number = 0;
    bool ready = false;
    if (g_h1n.net.active && g_h1n.net.role > 0) {
        __try {
            const uint8_t* head = *(const uint8_t* const*)H1nAt(H1_IN_QUEUE);
            if (head && H1nI32(H1_IN_QUEUE_COUNT) > 0) {
                number = *(const int32_t*)(head + 0x64);
                ready = true;
            }
        } __except (H1nFilter(GetExceptionInformation())) {
            H1nFail("record queue head");
        }
    }
    const int64_t taken = g_h1n.pop(dest);
    if (taken && ready) {
        g_h1n.lastPopped = number;
        g_h1n.popped = 1;
    }
    return taken;
}

// ---- guest: right after the stock merge (called from the stub at H1N_MERGE_CALL)
static void H1nPostMerge(uint8_t* blob, uint32_t* mask) {
    hq_h1::Net& n = g_h1n.net;
    if (!n.active || n.role == 0 || !g_h1n.popped) return;
    __try {
        g_h1n.popped = 0;
        const hq_h1::Ext* e = hq_h1::ExtFind(n.ext, g_h1n.lastPopped);
        if (!e) return;
        uint8_t* slots = blob + 0xC;
        if (e->mask & 4) hq_h1::SlotFrom(slots + 2 * hq_h1::kAction, e->a2);
        if (e->mask & 8) hq_h1::SlotFrom(slots + 3 * hq_h1::kAction, e->a3);
        // Apply in simulation order, never on packet arrival.
        if (!n.stMerged || n.passPlayers != e->passPlayers)
            Log("halo1 collision: guest record %d passPlayers=%u", g_h1n.lastPopped, (unsigned)e->passPlayers);
        n.passPlayers = e->passPlayers;
        *mask |= e->mask;
        ++n.stMerged;
        // The first merge can be followed by a long stall at tick 1.
        if (g_h1n.loadActive && n.stMerged - g_h1n.loadMerged >= 2) {
            g_h1n.transition = false;
            H1LoadEnd("simulation advancing");
        }
        if ((g_h1n.lastPopped & 127) == 0)
            Log("halo1 actions: guest record %d mask %x extra %x", g_h1n.lastPopped, *mask, (unsigned)e->mask);
    } __except (H1nFilter(GetExceptionInformation())) {
        H1nFail("merge");
    }
}

// ---- both: the skins of every known player go into that player's record
static void H1nSkins() {
    uint8_t* flag = H1nAt(H1_SKINS_HAVE);
    if (!*flag) return;
    // Consume before the stock tick computes its two-player index (1 - local peer).
    *flag = 0;
    __try {
        // FUN_180056770: DAT_181c40480 holds a pointer, replaced on map changes.
        uint8_t* players = (uint8_t*)H1nU64(H1_PLAYERS);
        if (!players) return;
        const int count = *(int16_t*)(players + 0x20);
        const int stride = *(uint16_t*)(players + 0x22);
        const int offset = *(int32_t*)(players + 0x34);
        if (count <= 0 || count > 16 || stride != H1_PLAYER_SIZE ||
            offset < 0x38 || offset > 0x10000) {
            Log("halo1 skins: skipped array count %d stride %x offset %x", count, stride, offset);
            return;
        }
        hq_h1::Net& n = g_h1n.net;
        for (int p = 0; p < hq_h1::kPlayers && p < count; ++p) {
            if (p == n.role || !(n.skinsHave & (1u << p))) continue;
            uint8_t* record = players + offset + p * stride;
            if (!*(uint16_t*)record) continue; // unused datum
            memcpy(record + 0xAE, n.skins[p], hq_h1::kSkins);
            n.skinsApplied |= (uint8_t)(1u << p);
        }
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ?
                EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        Log("halo1 skins: player array unavailable, skipped cosmetic update");
    }
}

// Only on the engine thread, after the stock client has inspected control records.
// Never advance the journal, pop an action or manufacture a missing player block.
static void H1TransitionPoll(uint32_t now) {
    auto& h = g_h1n;
    if (!h.transition || !h.net.active || h.net.role <= 0 ||
        !h.loadActive || h.loadSession != H1nU64(H1_SESSION) ||
        now - h.loadStart >= 60000) return;
    const int rec = H1nI32(H1_REC_COUNTER), count = H1nI32(H1_IN_QUEUE_COUNT);
    const auto head = (const uint8_t*)H1nU64(H1_IN_QUEUE);
    const auto times = (const uint8_t*)H1nU64(H1_TICK_TIMES);
    const int buffered=H1nI32(H1_BUFFERED);
    const bool running=times && *times && *H1nAt(H1_START_FLAG);
    if (!head || count <= 0 || !times || *(const int*)(times+12) != 0) {
        h.stalledSince = 0;
        return;
    }
    const int marker = *(const int*)(head+0x60), number = *(const int*)(head+0x64);
    const int debt = H1nI32(H1_FRAME_DEBT);
    const bool ready = !marker && rec >= 0 && (uint32_t)number == (uint32_t)rec + 1u && hq_h1::ExtFind(h.net.ext, number);
    if (!running || buffered || !ready || !h.stalledSince || rec != h.stalledRec) {
        h.stalledSince = now;
        h.stalledRec = rec;
    }
    const uint32_t wait = now - h.stalledSince;
    if (!h.lastReport || now - h.lastReport >= 1000) {
        Log("halo1 transition: rec=%d queue=%d head=%d marker=%d ready=%d debt=%d wait=%u running=%d buffered=%d",
            rec,count,number,marker,(int)ready,debt,wait,(int)running,buffered);
        h.lastReport = now;
    }
    if (!g_optH1Resume || !ready || !running || buffered || wait < 1500 || count < 30 ||
        count >= hq_h1::kExtSlots || debt <= 0) return;
    // The glue normally clears this carry only when the session disappears.
    // Let the next stock tick recompute the available frame count.
    *(int*)H1nAt(H1_FRAME_DEBT) = 0;
    h.stalledSince = now;
    Log("halo1 transition: cleared stale frame debt %d at rec %d", debt,rec);
}

static int64_t H1nTick() {
    if (!g_h1n.installed || !g_optH1Net) return g_h1n.tick();
    g_h1n.stage = 0;
    __try {
        H1nFixStart();                // before the transport reads the role: a guest is peer 1, 2 or 3
        H1nRefresh();
        if (g_h1n.net.active) H1nSkins();
    } __except (H1nFilter(GetExceptionInformation())) {
        H1nFail("coop tick");
    }
    const auto result = g_h1n.tick();
    if (g_h1n.transition) {
        __try { H1TransitionPoll(GetTickCount()); }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            g_h1n.transition = false;
            Log("halo1 transition: probe unavailable");
        }
    }
    return result;
}

// ---- what the resender's gate (FUN_1801d15b0) looks at for a peer: M+0x58[peer] is its record,
// the record its connection, and the stream the packets of that connection leave and arrive on.
// Read-only.
struct H1nLink {
    int known;                 // 0 when the engine's tables do not say
    int step;                  // ... and where the lookup stopped (kH1nLinkSteps)
    uint32_t connFlags;        // bit 0 = valid
    int32_t connState;         // 2 = established: the gate returns at once without it
    int window;                // packets sent and not confirmed; 0x20 closes the gate
    int32_t stream;            // -1 = none
    uint8_t flags;
    const uint8_t* streamBase;
    uint16_t lastTx, lastRx;   // low word of GetTickCount: the last packet sent / received
};
static const char* const kH1nLinkSteps[] = {
    "", "no membership", "no record for that peer", "no connection record", "no transport channel",
    "a fault while reading",
};

static int H1nLinkBody(int32_t peer, H1nLink* out) {
    memset(out, 0, sizeof(*out));
    out->stream = -1;
    const uint64_t M = H1nM();
    if (!M || peer < 0 || peer >= 32) { out->step = 1; return 0; }
    const int32_t channel = *(const int32_t*)(M + H1M_CHAN_OF + (size_t)peer * 4);
    const uint8_t* const channels = *(const uint8_t* const*)(M + H1M_CHANNELS);
    const uint8_t* const T = *(const uint8_t* const*)(M + H1M_TRANSPORT);
    if (!channels || !T || channel < 0 || channel > 63) { out->step = 2; return 0; }
    const int32_t conn = *(const int32_t*)(channels + (size_t)channel * H1M_MACHINE_SIZE + H1C_CONN);
    const uint8_t* const conns = *(const uint8_t* const*)(T + H1T_CONNS);
    if (!conns || conn < 0 || conn > 1023) { out->step = 3; return 0; }
    const uint8_t* const k = conns + (size_t)conn * 0x38;
    const int32_t tch = *(const int32_t*)(k + H1K_TCHANNEL);
    const uint8_t* const tchannels = *(const uint8_t* const*)(T + H1T_TCHANNELS);
    if (!tchannels || tch < 0 || tch > 1023) { out->step = 4; return 0; }
    const uint8_t* const x = tchannels + (size_t)tch * H1M_MACHINE_SIZE;
    out->connFlags = *(const uint8_t*)(k + H1K_FLAGS);
    out->connState = *(const int32_t*)(k + H1K_STATE);
    out->window = (int)(int8_t)(uint8_t)(*(const uint8_t*)(x + H1X_SEQ) - *(const uint8_t*)(x + H1X_ACKED));
    out->stream = *(const int32_t*)(x + H1X_STREAM);
    out->known = 1;
    if (out->stream >= 0) {
        const uint8_t* const streams = *(const uint8_t* const*)(T + H1T_STREAMS);
        const int32_t count = *(const int32_t*)(T + 0x40);
        if (streams && out->stream < count) {
            const uint8_t* const s = streams + (size_t)out->stream * 0xD0;
            out->streamBase = s;
            out->flags = *s;
            out->lastTx = *(const uint16_t*)(s + H1S_LAST_TX);
            out->lastRx = *(const uint16_t*)(s + H1S_LAST_RX);
        }
    }
    return 1;
}

// Any thread (the worker thread reads it for the log): 0 when it cannot be told
static int H1nLinkRead(int32_t peer, H1nLink* out) {
    __try {
        return H1nLinkBody(peer, out);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        memset(out, 0, sizeof(*out));
        out->stream = -1;
        out->step = 5;
        return 0;
    }
}

#include "hq_h1_load.h"

// The peer the log line looks at the link of: the host's first guest; on a guest the host, peer 0 -
// the index the stock RAW sender (FUN_180056420) means with "1 minus the peer of the local record"
// and v0.14-h1.5 looked up through M+0x34 ("the host machine"), which made every guest line of the
// test of 2026-12-24 say "unknown"
static int H1nLinkPeer() {
    return g_h1n.net.role != 0 ? 0 : g_h1n.peerCount > 0 ? g_h1n.peers[0] : -1;
}

// ---- host: the resender, one guest at a time
static uint8_t H1nResendBody() {
    hq_h1::Net& n = g_h1n.net;
    uint8_t* const guard = H1nAt(H1N_FLOW_FLAG);
    if (*guard != 0) return 0;                // once between two ticks, as the stock one
    *guard = 1;
    g_h1n.stage = 0;
    *(int32_t*)H1nAt(H1N_FLOW_OK) = 0;
    const uint64_t S = H1nU64(H1_SESSION), M = H1nM();
    if (!S || !M || n.role != 0 || g_h1n.peerCount == 0) return 0;
    *(int32_t*)H1nAt(H1N_FLOW_OK) = H1nI32(H1_DET_SEQ) - H1nI32(H1N_OUT_BASE) < 0x40;
    g_h1n.stage = 1;
    uint8_t* const records = *(uint8_t* const*)H1nAt(H1N_OUT_QUEUE);
    const int32_t count = H1nI32(H1N_OUT_QUEUE + 8);
    if (!records || count <= 0) {
        g_h1n.stage = 0;
        return 0;
    }
    const int32_t first = *(const int32_t*)(records + 0x64);
    const int32_t last = *(const int32_t*)(records + (size_t)(count - 1) * hq_h1::kRecord + 0x64);
    g_h1n.stage = 2;
    void* storage = H1nCreate(H1N_TYPE_REC);       // one storage for the whole pass, as the stock one
    if (!storage) {
        g_h1n.stage = 0;
        return 0;
    }
    int sent = 0;
    for (int i = 0; i < g_h1n.peerCount; ++i) {
        const int32_t p = g_h1n.peers[i];
        const int32_t ack = n.have[p] ? ((const hq_h1::Raw*)n.raw[p])->ack : -1;
        int32_t plan[hq_h1::kPerGuest], next = n.nextSend[p];
        const int32_t before = next;
        const uint32_t now = GetTickCount();
        auto& history = n.retries[p];
        const bool paced = g_h1RetryMs && g_h1n.peerCount >= 2;
        const int k = hq_h1::PlanSend(first, last, records, next, ack, plan, &next,
                                      paced ? &history : nullptr, now, g_h1RetryMs);
        if (k <= 0) {
            n.nextSend[p] = next;
            continue;
        }
        // What the gate will see, for the log: it says nothing when it refuses
        H1nLink link;
        const int why = !H1nLinkRead(p, &link) ? 3
                       : !(link.connFlags & 1) || link.connState != 2 ? 1
                       : link.window >= 0x20 ? 2 : 0;
        g_h1n.stage = 3;
        g_h1n.stageIndex = p;
        // the gate takes the PEER (M+0x58[peer] is its record), and answers in the low byte alone (see
        // H1Net): a closed gate ends this guest's pass, and what the plan had as never sent stays so
        if (!g_h1n.gate((void*)M, p)) {
            if (why == 1) ++n.stGateConn;
            else if (why == 2) ++n.stGateWin;
            else ++n.stGateNo;
            continue;
        }
        n.nextSend[p] = next;
        ++n.stGateOk;
        for (int j = 0; j < k; ++j) {
            const int32_t index = plan[j] - first;
            if (index < 0 || index >= count) continue;
            g_h1n.stageIndex = plan[j];
            g_h1n.stage = 4;
            memcpy(storage, records + (size_t)index * hq_h1::kRecord, hq_h1::kRecord);
            g_h1n.stage = 5;
            H1nSendStorage(H1N_TYPE_REC, storage, 1u << p, H1nI32(H1_EV_DET));
            // as the stock resender: the record's time of last send, so the oldest go first
            *(int32_t*)(records + (size_t)index * hq_h1::kRecord + hq_h1::kRecordSent) = ++n.clock;
            history.Sent(plan[j], now, plan[j] < before);
            ++n.stSent[p];
            ++sent;
        }
        g_h1n.stage = 6;
        g_h1n.flush((void*)M);                    // one packet per guest and pass
        *(int32_t*)H1nAt(H1N_FLUSHED) = -1;
    }
    g_h1n.stage = 7;
    H1nFree(H1N_TYPE_REC, storage);
    g_h1n.stage = 0;
    return sent ? 1 : 0;
}

static uint8_t H1nResend() {
    if (!g_h1n.net.active || g_h1n.net.role != 0) return g_h1n.resend();
    __try {
        return H1nResendBody();
    } __except (H1nFilter(GetExceptionInformation())) {
        g_h1n.stage = 0;
        H1nFail("resender");
        return 0;
    }
}

// ---- both: the glue's sends address "the" other player (stock: 1 << (1 - own peer), which is
// only right for peers 0 and 1)
static inline uint32_t H1nSendMask(int role, uint8_t guests, uint32_t stock, bool raw, bool skins) {
    if (raw) return role != 0 ? 1u : stock;             // a guest's RAW inputs go to the host
    if (skins) return role == 0 ? (guests ? guests : stock) : 1u;   // the host's skins: to every guest;
    return stock;                                               //   a guest's: to the host
}

static void H1nSend(void* channel, uint32_t peerMask, int32_t ev, void* event) {
    const hq_h1::Net& n = g_h1n.net;
    if (n.active) {
        const uint8_t* const ret = (const uint8_t*)_ReturnAddress();
        peerMask = H1nSendMask(n.role, n.guests, peerMask, ret == H1nAt(H1N_SEND_RET_RAW),
                               ret == H1nAt(H1N_SEND_RET_SKINS));
    }
    g_h1n.send(channel, peerMask, ev, event);
}

// The stub that replaces `lea rcx,[rsi+0Ch]; call FUN_180ab1324` in the simulation (8 aligned
// bytes; the call's last byte stays and is never executed): the stock merge, then the mod's part.
//   lea rcx,[rsi+0Ch]; mov rax,FUN_180ab1324; call rax
//   mov rcx,rsi; lea rdx,[rsi+8]; mov rax,H1nPostMerge; call rax
//   mov rax,H1N_MERGE_AFTER; jmp rax
static uint8_t* H1nMergeStub() {
    uint8_t* c = (uint8_t*)HqCodeAlloc(48);
    if (!c) return NULL;
    uint8_t* p = c;
    *p++ = 0x48; *p++ = 0x8D; *p++ = 0x4E; *p++ = 0x0C;
    *p++ = 0x48; *p++ = 0xB8; *(uint64_t*)p = (uint64_t)H1nAt(H1N_MERGE); p += 8;
    *p++ = 0xFF; *p++ = 0xD0;
    *p++ = 0x48; *p++ = 0x8B; *p++ = 0xCE;
    *p++ = 0x48; *p++ = 0x8D; *p++ = 0x56; *p++ = 0x08;
    *p++ = 0x48; *p++ = 0xB8; *(void**)p = (void*)&H1nPostMerge; p += 8;
    *p++ = 0xFF; *p++ = 0xD0;
    *p++ = 0x48; *p++ = 0xB8; *(uint64_t*)p = (uint64_t)H1nAt(H1N_MERGE_AFTER); p += 8;
    *p++ = 0xFF; *p++ = 0xE0;
    return (size_t)(p - c) <= 48 ? c : NULL;
}

// Called once halo1.dll is loaded. All or nothing: a hook that cannot be installed leaves the
// transport off (the hooks already in place only pass through).
static void H1InstallNet(uint8_t* base) {
    memset(&g_h1n, 0, sizeof(g_h1n));
    g_h1n.base = base;
    g_h1n.self = (HMODULE)((uintptr_t)(void*)&H1InstallNet & ~(uintptr_t)0xFFFF);
    if (!g_optH1Net) return;
    // the build of the game: every signature row as it reads in the LOADED image. Three rows hold
    // addresses, which the loader moves with the image - v0.14-h1.3 compared them with the bytes
    // of the file, refused on every machine and the transport never ran
    const H1Sig* diff = H1SigDiff(base);
    if (diff) {
        Log("halo1 net4: NOT installed - \"%s\" differs at halo1+%x (another build?)", diff->what,
            (unsigned)diff->rva);
        return;
    }
    // the calls the send wrapper and the gate hook are told apart by (kH1Calls)
    const H1Call* call = H1CallDiff(base);
    if (call) {
        Log("halo1 net4: NOT installed - \"%s\" is not where this build has it (halo1+%x)", call->what,
            (unsigned)call->call);
        return;
    }
    for (int i = 0; i < 3; ++i) {
        // every glue event type must hand out its storage through the trivial getter
        const uint32_t type = i == 0 ? H1N_TYPE_REC : (i == 1 ? H1N_TYPE_RAW : H1N_TYPE_SKINS);
        const uint8_t* vtable = *(const uint8_t* const*)(base + type);
        if (!vtable || *(uint8_t* const*)(vtable + 0x38) != base + H1N_PAYLOAD_GET) {
            Log("halo1 net4: NOT installed - event type %d at halo1+%x does not use the expected payload getter",
                i, (unsigned)type);
            return;
        }
    }
    g_h1n.actionEnc = (void (*)(void*, void*, void*))(base + H1N_ACTION_ENC);
    g_h1n.actionDec = (void (*)(void*, void*))(base + H1N_ACTION_DEC);
    g_h1n.bitsWrite = (void (*)(void*, uint32_t, uint32_t))(base + H1N_BITS_WRITE);
    g_h1n.bitsRead = (void (*)(void*, uint32_t*, uint32_t))(base + H1N_BITS_READ);
    g_h1n.gate = (uint8_t (*)(void*, int32_t))(base + H1N_GATE);
    g_h1n.flush = (void (*)(void*))(base + H1N_FLUSH);
    g_h1n.erase = (void (*)(void*, int32_t, int32_t))(base + H1N_ERASE);
    uint8_t* stub = H1nMergeStub();
    if (!stub) {
        Log("halo1 net4: NOT installed - no memory for the merge stub");
        return;
    }
    void* hooks[H1N_HOOK_COUNT];
    void** origs[H1N_HOOK_COUNT];
    hooks[H1NH_DISPATCH] = (void*)H1nDispatch;   origs[H1NH_DISPATCH] = (void**)&g_h1n.dispatch;
    hooks[H1NH_BUILD] = (void*)H1nBuild;         origs[H1NH_BUILD] = (void**)&g_h1n.build;
    hooks[H1NH_ENCODE] = (void*)H1nEncode;       origs[H1NH_ENCODE] = (void**)&g_h1n.encode;
    hooks[H1NH_DECODE] = (void*)H1nDecode;       origs[H1NH_DECODE] = (void**)&g_h1n.decode;
    hooks[H1NH_POP] = (void*)H1nPop;             origs[H1NH_POP] = (void**)&g_h1n.pop;
    hooks[H1NH_TICK] = (void*)H1nTick;           origs[H1NH_TICK] = (void**)&g_h1n.tick;
    hooks[H1NH_SEND] = (void*)H1nSend;           origs[H1NH_SEND] = (void**)&g_h1n.send;
    hooks[H1NH_RESEND] = (void*)H1nResend;       origs[H1NH_RESEND] = (void**)&g_h1n.resend;
    hooks[H1NH_MERGE] = stub;                    origs[H1NH_MERGE] = NULL;     // the stub never calls it
    hooks[H1NH_GATE] = (void*)H1nGate;           origs[H1NH_GATE] = (void**)&g_h1n.gate;
    hooks[H1NH_SESSION] = (void*)H1nSessionFix;  origs[H1NH_SESSION] = (void**)&g_h1n.sessionFix;
    hooks[H1NH_WRAP_SESSION] = (void*)H1nWrapSession; origs[H1NH_WRAP_SESSION] = (void**)&g_h1n.wrapSession;
    hooks[H1NH_SCRIPT_COUNT] = (void*)H1nScriptCount; origs[H1NH_SCRIPT_COUNT] = (void**)&g_h1n.scriptCount;
    hooks[H1NH_PLAYER_LOOKUP] = (void*)H1nHasPlayer; origs[H1NH_PLAYER_LOOKUP] = (void**)&g_h1n.hasPlayer;
    hooks[H1NH_NEXT_READY] = (void*)H1nNextReady; origs[H1NH_NEXT_READY] = (void**)&g_h1n.nextReady;
    hooks[H1NH_MATCHMAKE] = (void*)H1nMatchmake; origs[H1NH_MATCHMAKE] = (void**)&g_h1n.matchmake;
    bool ok = true;
    for (size_t i = 0; i < H1N_HOOK_COUNT; ++i) {
        const H1nHook& h = kH1nHooks[i];
        ok = HqHookInstall(base + h.rva, h.n, h.bytes, hooks[i], h.repl ? NULL : origs[i], h.what) && ok;
    }
    if (ok) ok = H1InstallPhysics(base);
    if (ok) ok = HqHookInstall(base + H1_STREAM_POLL, 5, kH1Sigs[3].bytes, (void*)H1LoadPoll,
                               (void**)&g_h1n.streamPoll, "CE loading timeout");
    g_h1n.installed = ok;
    if (!ok) {
        g_h1n.net.active = 0;
        Log("halo1 net4: NOT installed - one of the hooks did not go in; halo1.dll is not touched further");
        return;
    }
    // the launch trace: each hook on its own - one that does not go in costs its lines and nothing else
    void* trace[H1N_TRACE_COUNT];
    void** traceOrig[H1N_TRACE_COUNT];
    trace[H1NH_MCC_EVENT] = (void*)H1nMccEvent;   traceOrig[H1NH_MCC_EVENT] = (void**)&g_h1n.mccEvent;
    trace[H1NH_ACCEPT] = (void*)H1nAccept;         traceOrig[H1NH_ACCEPT] = (void**)&g_h1n.accept;
    trace[H1NH_SQUAD] = (void*)H1nSquad;           traceOrig[H1NH_SQUAD] = (void**)&g_h1n.squad;
    trace[H1NH_JOIN] = (void*)H1nJoin;             traceOrig[H1NH_JOIN] = (void**)&g_h1n.join;
    trace[H1NH_HOST] = (void*)H1nHost;             traceOrig[H1NH_HOST] = (void**)&g_h1n.host;
    trace[H1NH_QUEUE] = (void*)H1nEnqueue; traceOrig[H1NH_QUEUE] = (void**)&g_h1n.enqueue;
    trace[H1NH_INBOX] = (void*)H1nInbox;   traceOrig[H1NH_INBOX] = (void**)&g_h1n.inbox;
    trace[H1NH_PACK] = (void*)H1nPack;     traceOrig[H1NH_PACK] = (void**)&g_h1n.pack;
    trace[H1NH_SCRIPT_EVENT] = (void*)H1nScriptEvent; traceOrig[H1NH_SCRIPT_EVENT] = (void**)&g_h1n.scriptEvent;
    trace[H1NH_GAME_ENTRY] = (void*)H1nGameEntry; traceOrig[H1NH_GAME_ENTRY] = (void**)&g_h1n.gameEntry;
    trace[H1NH_LEVEL_ENTRY] = (void*)H1nLevelEntry; traceOrig[H1NH_LEVEL_ENTRY] = (void**)&g_h1n.levelEntry;
    trace[H1NH_ANNOUNCE] = (void*)H1nAnnounce;     traceOrig[H1NH_ANNOUNCE] = (void**)&g_h1n.announce;
    for (size_t i = 0; i < H1N_TRACE_COUNT; ++i) {
        const H1nTrace& t = kH1nTrace[i];
        if (HqHookInstall(base + t.rva, t.n, t.bytes, trace[i], traceOrig[i], t.what)) ++g_h1n.traced;
    }
}

// Any thread: the engine's table at DAT_182ea2d90; 0 when it cannot be read
static int H1nUserTable(int32_t out[8]) {
    __try {
        const uint8_t* const u = *(uint8_t* const*)H1nAt(H1_USER_GLOBALS);
        if (!u) return 0;
        for (int p = 0; p < 4; ++p) out[p] = *(const int32_t*)(u + H1_USER_PLAYER + (size_t)p * 4);
        for (int k = 0; k < 4; ++k) out[4 + k] = *(const int32_t*)(u + H1_PLAYER_OF_USER + (size_t)k * 4);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// The worker thread, for the log: ten lines a second while the transport works (v0.14-h1.4 wrote
// one at every poll, ~500 a second), and once while it waits.
static void H1NetLog(uint32_t nowMs) {
    const hq_h1::Net& n = g_h1n.net;
    if (!g_h1n.installed) return;
    static uint32_t lastMs;                   // this thread only
    static int wasActive;
    if (!n.active) {
        wasActive = 0;
        if (!g_h1n.reported) {
            g_h1n.reported = 1;
            Log("halo1 net4: hooks installed, waiting for a coop session");
        }
        H1nLaunchLog(nowMs);                  // what the engine does up to the game (the launch trace)
        return;
    }
    if (wasActive && nowMs - lastMs < 100) return;
    wasActive = 1;
    lastMs = nowMs;
    const int32_t peer = H1nLinkPeer();
    H1nLink link;
    H1nLinkRead(peer, &link);
    const uint16_t now = (uint16_t)GetTickCount();
    const int txAge = link.known ? (int)(int16_t)(uint16_t)(now - link.lastTx) : -1;
    const int rxAge = link.known ? (int)(int16_t)(uint16_t)(now - link.lastRx) : -1;
    char linkText[128];
    if (n.role == 0) {
        sprintf_s(linkText, "link to peer %d: ", peer);
    } else {
        sprintf_s(linkText, "link to the host (peer %d): ", peer);
    }
    if (link.known) {
        strcat_s(linkText, "known");
    } else {
        strcat_s(linkText, "unknown (");
        strcat_s(linkText, link.step > 0 && link.step < (int)(sizeof(kH1nLinkSteps) / sizeof(kH1nLinkSteps[0]))
                           ? kH1nLinkSteps[link.step] : "not looked up");
        strcat_s(linkText, ")");
    }
    Log("halo1 net4: %s, others %x | raw inputs %u/%u/%u, records sent %u/%u/%u, next %d/%d/%d | extended %u,"
        " decoded %u, merged %u, pruned %u | skins have %x, applied %x | gates ok %u (refused: connection %u,"
        " window %u, other %u) | %s, state %d, window %d, last packet sent %d ms ago,"
        " received %d ms ago | sender peers %u/%u/%u/%u",
        n.role == 0 ? "host" : "guest", (unsigned)n.guests, n.stRaw[1], n.stRaw[2], n.stRaw[3], n.stSent[1],
        n.stSent[2], n.stSent[3], n.nextSend[1], n.nextSend[2], n.nextSend[3], n.stEnc, n.stDec, n.stMerged,
        n.stPruned, (unsigned)n.skinsHave, (unsigned)n.skinsApplied, n.stGateOk, n.stGateConn, n.stGateWin,
        n.stGateNo, linkText, link.connState, link.window, txAge, rxAge,
        n.stSender[0], n.stSender[1], n.stSender[2], n.stSender[3]);
    if (n.role == 0 && (n.guests & 0x0c)) {
        hq_h1::Unified progress;
        hq_h1::Unify(n, progress);
        Log("halo1 progress: inputs %d/%d/%d, ack %d/%d/%d, shared ack %d consumed %d started %d | retry_ms %u repeats %u/%u/%u",
            n.have[1], n.have[2], n.have[3],
            n.have[1] ? ((const hq_h1::Raw*)n.raw[1])->ack : -1,
            n.have[2] ? ((const hq_h1::Raw*)n.raw[2])->ack : -1,
            n.have[3] ? ((const hq_h1::Raw*)n.raw[3])->ack : -1,
            progress.ack, progress.consumed, progress.started, g_h1RetryMs,
            n.retries[1].repeats, n.retries[2].repeats, n.retries[3].repeats);
    }
    // the engine's own table of players and users, a line whenever it changes: once the level has
    // made the players, the local user has to be player p = its peer (the others have no user here)
    static int32_t table[8];                   // this thread only
    int32_t tableNow[8];
    if (H1nUserTable(tableNow) && memcmp(tableNow, table, sizeof(tableNow)) != 0) {
        memcpy(table, tableNow, sizeof(tableNow));
        Log("halo1 net4: engine table: player -> user %d/%d/%d/%d, user -> player %d/%d/%d/%d", tableNow[0],
            tableNow[1], tableNow[2], tableNow[3], tableNow[4], tableNow[5], tableNow[6], tableNow[7]);
    }
}

