// hq_h1_glue.h - the hooks that let Halo 1's coop glue carry four players (EXPERIMENTAL, branch
// h1-experimental). Included by haloquad.cpp after the log, the options, the engine table and
// hq_hook.h. Off by default (h1_net4=1 switches it on) and installed only when every signature in
// kH1Sigs matches the LOADED image (H1SigDiff: three rows hold addresses the loader moves). With
// two players it already replaces the stock transport with the N-player one
// (the record then says that players 2 and 3 are absent), so two players can check it; nothing in
// the simulation is touched. The logic on the stock formats is in hq_h1_net.h.
//
// What it changes:
//   host  dispatcher: every guest's RAW input is kept; the stock code sees one remote whose pause
//         flag is the OR and whose start flag is the AND of the guests, and whose acknowledgement
//         is the smallest; the record queue is pruned by that
//         record build: the blob's slots 1..3 get the guests' actions, and actions 2 and 3 go
//         into the side table under the record's number
//         encode: after the stock fields, 2 bits (players 2 and 3 present) and their actions
//         resender: replaced - every guest gets up to three records from the one it has not been
//         sent yet
//         engine send: the skins go to every other peer (stock: to the one client)
//   guest decode: the 2 bits and the actions go into the side table
//         after the stock merge: slots 2 and 3 of the blob come from the side table
//         engine send: everything goes to the host (stock: 1 - own peer)
//   both  tick: when the stock code would apply skins, every known player's skins go into that
//         player's record (stock: the last received skins go into player 1 - is_client)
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
    int32_t peers[hq_h1::kPlayers];   // host: the guests' peer indices
    int peerCount;
    hq_h1::Net net;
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
    int64_t (*gate)(void*, int32_t);
    void (*flush)(void*);
    void (*erase)(void*, int32_t, int32_t);
};
static H1Net g_h1n;

static inline uint8_t* H1nAt(uint32_t rva) { return g_h1n.base + rva; }
static inline int32_t H1nI32(uint32_t rva) { return *(int32_t*)(g_h1n.base + rva); }
static inline uint64_t H1nU64(uint32_t rva) { return *(uint64_t*)(g_h1n.base + rva); }

static void H1nStop(const char* why) {
    const hq_h1::Net& n = g_h1n.net;
    Log("halo1 net4: off (%s); raw inputs %u/%u/%u, records sent %u/%u/%u, extended %u, decoded %u,"
        " merged %u, pruned %u, skins %u",
        why, n.stRaw[1], n.stRaw[2], n.stRaw[3], n.stSent[1], n.stSent[2], n.stSent[3], n.stEnc, n.stDec,
        n.stMerged, n.stPruned, n.stSkins);
    g_h1n.net.active = 0;
}

static void H1nFail(const char* what, uint32_t code) {
    if (!g_h1n.net.active) return;
    H1nStop("exception");
    g_h1n.failed = g_h1n.session;
    Log("halo1 net4: exception %08lX in the %s - the stock transport is used for the rest of this session;"
        " the other players need the same setting",
        (unsigned long)code, what);
}

// M = *(S+0x30): the membership, 0 without a session
static inline uint64_t H1nM() {
    const uint64_t S = H1nU64(H1_SESSION);
    return S ? *(uint64_t*)(S + 0x30) : 0;
}

// The peer index of a machine; -1 when there is no such machine. The host is peer 0, a guest is
// peer 1, 2 or 3.
static inline int32_t H1nPeerOf(int64_t machine) {
    const uint64_t M = H1nM();
    if (!M || machine < 0) return -1;
    const int32_t count = *(int32_t*)(M + H1M_COUNT);
    if (machine >= count) return -1;
    const uint64_t rec = *(uint64_t*)(M + H1M_MACHINES);
    if (!rec) return -1;
    return *(int32_t*)(rec + (uint64_t)machine * H1M_MACHINE_SIZE + 8);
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
        if (g_h1n.net.role == 0 && g_h1n.peerCount < hq_h1::kPlayers) g_h1n.peers[g_h1n.peerCount++] = p;
    }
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

// A new storage block for an event of the type: vtable[0] (type, &storage)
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

// The guest a message came from. The dispatcher's second argument should be the sender's machine
// (the engine passes +0x20 of the delivery record there; "sender machines" in the log shows what
// really arrives) - with one guest it can only be that guest whatever the value says, and on a
// guest every skins message is the host's. -1 when it cannot be told.
static inline int32_t H1nGuestOf(int32_t machine) {
    int32_t peer = H1nPeerOf(machine);
    if (peer >= 0 && peer < hq_h1::kPlayers) return peer;
    if (g_h1n.peerCount == 1) return g_h1n.peers[0];
    return g_h1n.net.role != 0 ? 0 : -1;
}

// ---- dispatcher (both roles)
static int64_t H1nDispatchBody(void* sink, int64_t sender, int32_t ev, int64_t p4, void* holder) {
    hq_h1::Net& n = g_h1n.net;
    const int32_t machine = (int32_t)sender;        // an int in the engine: the upper half is not its
    if (ev == H1nI32(H1_EV_RAW) || ev == H1nI32(H1_EV_SKINS)) {
        ++n.stSender[machine < 0 || machine > 2 ? 3 : machine];
    }
    if (ev == H1nI32(H1_EV_SKINS)) {
        void* p = H1nPayload(holder);
        const int32_t peer = H1nGuestOf(machine);
        if (p && peer >= 0 && peer < hq_h1::kPlayers && peer != n.role) {
            memcpy(n.skins[peer], p, hq_h1::kSkins);
            n.skinsHave |= (uint8_t)(1u << peer);
            n.skinsApplied &= (uint8_t)~(1u << peer);
            ++n.stSkins;
        }
        return g_h1n.dispatch(sink, sender, ev, p4, holder);
    }
    if (ev != H1nI32(H1_EV_RAW) || n.role != 0) return g_h1n.dispatch(sink, sender, ev, p4, holder);
    hq_h1::Raw* p = (hq_h1::Raw*)H1nPayload(holder);
    const int32_t peer = H1nGuestOf(machine);
    if (!p || peer < 1 || peer >= hq_h1::kPlayers) return g_h1n.dispatch(sink, sender, ev, p4, holder);
    memcpy(n.raw[peer], p, hq_h1::kRawSize);
    n.have[peer] = 1;
    ++n.stRaw[peer];
    hq_h1::Unified u;
    hq_h1::Unify(n, u);
    uint8_t* s = (uint8_t*)sink;
    if (peer != 1) {
        // the stock code keeps the state of "the" remote (peer 1) only: give it the combined
        // flags here and prune the queue here
        s[0x68] = u.pause;
        s[0x69] = u.started;
        H1nPrune(sink, u.ack);
        return 0;
    }
    // peer 1: let the stock branch copy its action and prune, with the combined acknowledgement
    const hq_h1::Raw saved = *p;
    if (g_h1n.synthSeq < saved.seq) g_h1n.synthSeq = saved.seq;
    p->seq = ++g_h1n.synthSeq;              // newer than any the stock branch has seen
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
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        H1nFail("event dispatcher", GetExceptionCode());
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
        hq_h1::Compact(e->a2, slots + 2 * hq_h1::kAction, 2);
        hq_h1::Compact(e->a3, slots + 3 * hq_h1::kAction, 3);
        e->valid = 1;
        g_h1n.build(slots);
        if (H1nI32(H1_DET_FRAME) == number) e->valid = 0;   // nothing was built (no guest joined)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        H1nFail("record build", GetExceptionCode());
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
        ++n.stEnc;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        H1nFail("record encode", GetExceptionCode());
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
        e->mask = (uint8_t)(present << 2);
        e->valid = 1;
        ++n.stDec;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        H1nFail("record decode", GetExceptionCode());
    }
}

// ---- guest: remember which record the stock merge takes
static int64_t H1nPop(void* dest) {
    const int64_t taken = g_h1n.pop(dest);
    if (taken && g_h1n.net.active) {
        g_h1n.lastPopped = *(int32_t*)((uint8_t*)dest + 0x64);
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
        *mask |= e->mask;
        ++n.stMerged;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        H1nFail("merge", GetExceptionCode());
    }
}

// ---- both: the skins of every known player go into that player's record
static void H1nSkins() {
    uint8_t* flag = H1nAt(H1_SKINS_HAVE);
    if (!*flag) return;
    uint8_t* players = H1nAt(H1_PLAYERS);
    const int count = *(int16_t*)(players + 0x20);
    uint8_t* const records = players + *(int32_t*)(players + 0x34);
    hq_h1::Net& n = g_h1n.net;
    for (int p = 0; p < hq_h1::kPlayers; ++p) {
        if (p == n.role || p >= count || !(n.skinsHave & (1u << p))) continue;
        memcpy(records + (size_t)p * H1_PLAYER_SIZE + 0xAE, n.skins[p], hq_h1::kSkins);
        n.skinsApplied |= (uint8_t)(1u << p);
    }
    *flag = 0;                                // the stock code would write the last skins into one player
}

static int64_t H1nTick() {
    if (!g_h1n.installed || !g_optH1Net) return g_h1n.tick();
    __try {
        H1nRefresh();
        if (g_h1n.net.active) H1nSkins();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        H1nFail("coop tick", GetExceptionCode());
    }
    return g_h1n.tick();
}

// ---- host: the resender, one guest at a time
static uint8_t H1nResendBody() {
    hq_h1::Net& n = g_h1n.net;
    uint8_t* const guard = H1nAt(H1N_FLOW_FLAG);
    if (*guard != 0) return 0;                // once between two ticks, as the stock one
    *guard = 1;
    *(int32_t*)H1nAt(H1N_FLOW_OK) = 0;
    const uint64_t M = H1nM();
    if (!H1nU64(H1_SESSION) || !M || n.role != 0 || g_h1n.peerCount == 0) return 0;
    *(int32_t*)H1nAt(H1N_FLOW_OK) = H1nI32(H1_DET_SEQ) - H1nI32(H1N_OUT_BASE) < 0x40;
    const uint8_t* const records = *(const uint8_t* const*)H1nAt(H1N_OUT_QUEUE);
    const int32_t count = H1nI32(H1N_OUT_QUEUE + 8);
    if (!records || count <= 0) return 0;
    const int32_t first = *(const int32_t*)(records + 0x64);
    const int32_t last = *(const int32_t*)(records + (size_t)(count - 1) * hq_h1::kRecord + 0x64);
    void* storage = H1nCreate(H1N_TYPE_REC);       // one storage for the whole pass, as the stock one
    if (!storage) return 0;
    int sent = 0;
    for (int i = 0; i < g_h1n.peerCount; ++i) {
        const int32_t p = g_h1n.peers[i];
        const int32_t ack = n.have[p] ? ((const hq_h1::Raw*)n.raw[p])->ack : -1;
        int32_t plan[hq_h1::kPerGuest], next = n.nextSend[p];
        const int k = hq_h1::PlanSend(first, last, next, ack, plan, &next);
        n.nextSend[p] = next;
        if (k <= 0) continue;
        if (!g_h1n.gate((void*)M, p)) continue;
        for (int j = 0; j < k; ++j) {
            const int32_t index = plan[j] - first;
            if (index < 0 || index >= count) continue;
            memcpy(storage, records + (size_t)index * hq_h1::kRecord, hq_h1::kRecord);
            H1nSendStorage(H1N_TYPE_REC, storage, 1u << p, H1nI32(H1_EV_DET));
            ++n.stSent[p];
            ++sent;
        }
        g_h1n.flush((void*)M);                    // one packet per guest and pass
        *(int32_t*)H1nAt(H1N_FLUSHED) = -1;
    }
    H1nFree(H1N_TYPE_REC, storage);
    return sent ? 1 : 0;
}

static uint8_t H1nResend() {
    if (!g_h1n.net.active || g_h1n.net.role != 0) return g_h1n.resend();
    __try {
        return H1nResendBody();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        H1nFail("resender", GetExceptionCode());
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
    g_h1n.gate = (int64_t (*)(void*, int32_t))(base + H1N_GATE);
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
    bool ok = true;
    for (size_t i = 0; i < H1N_HOOK_COUNT; ++i) {
        const H1nHook& h = kH1nHooks[i];
        ok = HqHookInstall(base + h.rva, h.n, h.bytes, hooks[i], h.repl ? NULL : origs[i], h.what) && ok;
    }
    g_h1n.installed = ok;
    if (!ok) {
        g_h1n.net.active = 0;
        Log("halo1 net4: NOT installed - one of the hooks did not go in; halo1.dll is not touched further");
    }
}

// The worker thread, for the log.
static void H1NetLog() {
    const hq_h1::Net& n = g_h1n.net;
    if (!g_h1n.installed) return;
    if (!n.active) {
        if (g_h1n.reported) return;
        g_h1n.reported = 1;
        Log("halo1 net4: hooks installed, waiting for a coop session");
        return;
    }
    Log("halo1 net4: %s, others %x | raw inputs %u/%u/%u, records sent %u/%u/%u, next %d/%d/%d | extended %u,"
        " decoded %u, merged %u, pruned %u | skins have %x, applied %x | sender machines %u/%u/%u/%u",
        n.role == 0 ? "host" : "guest", (unsigned)n.guests, n.stRaw[1], n.stRaw[2], n.stRaw[3], n.stSent[1],
        n.stSent[2], n.stSent[3], n.nextSend[1], n.nextSend[2], n.nextSend[3], n.stEnc, n.stDec, n.stMerged,
        n.stPruned, (unsigned)n.skinsHave, (unsigned)n.skinsApplied, n.stSender[0], n.stSender[1], n.stSender[2],
        n.stSender[3]);
}
