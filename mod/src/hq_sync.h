// hq_sync.h - what the engine's records of the synchronous updates cannot carry (Halo Quad v0.13)
//
// How one tick of a Halo 2 campaign game travels between the machines (halo2.dll 1.3528):
//   host  FUN_1806A72A0 (one tick) builds the "snapshot" of the tick, FUN_18088A710: for every
//         player of the session a block of 0x60 bytes with his control state. All 16 players have
//         their place in the snapshot, at +0x100 + 0x60 * index; u32 player-flags at +8 says whose
//         are there.
//   host  FUN_18088BA00 calls FUN_1808AA420 for every guest: the guest's "record" of the tick,
//         0x108 bytes = number, the first 0x100 bytes of the snapshot, and inside them room for
//         exactly TWO player blocks (the snapshot's blocks 0 and 1 are moved to +0x10 for that)
//         and the event queue (+0xD8, a header of 0x28 bytes with a list of entries).
//   host  FUN_1808AB680 encodes records into message 0x2B (0x1450 bytes): the record's 0x100 bytes
//         at +8, its two blocks at +0x108. player-flags still names a third player: what is
//         encoded as his block is the event queue and the beginning of block 0.
//   guest FUN_1808ACA80 decodes the message and checks every block (FUN_18069A7E0: flags < 2^33,
//         finite values in range, weapon indices...): one bad block and the whole update is
//         dropped. The guest never acknowledges a tick; the host stops 257 ticks ahead and closes
//         the link 16 s later. (The test of v0.12: every update with three players was dropped.)
//   guest The records that decode (FUN_1808AACC0) keep the same two blocks; FUN_18088E160 copies
//         such a record into the list the ticks of this machine are made from, so a third player
//         would never get his control state on the guests.
//   host  The event queue of a snapshot is handed to the FIRST guest only: FUN_1808AA420 clears its
//         "valid" byte in the snapshot, and the record of the next guest keeps the queue's count
//         with it: its message says "N entries" and carries none. Stock coop has one guest, so
//         nobody noticed.
// The wire message (0x1450 bytes) = i32 record number @0, i32 pad @4, the snapshot's first 0x1448
// bytes @8 (its own number is the first field) and then two blocks @0x108 - verified bit by bit
// against the dumps of the refused updates in the v0.13 test logs (tools/_upd_dump.py).
// This carries what the records cannot:
//   host  when a record is made, the blocks of players 3..4 of the snapshot are saved under the
//         snapshot's own number (HQ_XB_ROLE_TX; one slot serves every guest's record of it) and
//         they go into every message of that number before it is encoded. The event queue is
//         copied once per snapshot (HqSyncEvents, by the same number), and the record of every
//         later guest gets a queue of its own from the copy.
//   guest the blocks are taken from the decoded message (HQ_XB_ROLE_RX, by the snapshot's number
//         too: it is what the tick's snapshot is asked for) and put back when the update enters
//         the list of the ticks.
// The slots are guarded by a sequence counter: one thread writes a slot completely before the
// record of that number exists, the readers take a slot only when its counter is even and unchanged.
#pragma once
#include <windows.h>
#include <stdint.h>
#include <string.h>

enum { HQ_XB_SLOTS = 512, HQ_XB_BLOCKS = 2, HQ_XB_BLOCK = 0x60, HQ_XB_QUEUE_MAX = 8192 };
enum { HQ_XB_ROLE_NONE = 0, HQ_XB_ROLE_TX = 1, HQ_XB_ROLE_RX = 2 };
enum { HQ_XB_MSG_NUMBER = 0x008, HQ_XB_MSG_BLOCKS = 0x108, HQ_XB_SNAP_BLOCKS = 0x100 };
                                                     // in a message 0x2B: the snapshot's number (its
                                                     // first field, the struct starts at +8), the
                                                     // blocks; in a snapshot: the blocks

enum {
    HQ_XB_SAVE,                                  // host: snapshots saved
    HQ_XB_TX, HQ_XB_TX_MISS,                     // host: messages that got the saved blocks / had no copy
    HQ_XB_QSAVE, HQ_XB_QBIG, HQ_XB_QBAD,         // host: event queues copied / too large to keep / malformed
    HQ_XB_QREBUILD, HQ_XB_QLOST, HQ_XB_QALLOC,   // host: queues made for a later guest / nothing to make it from / no memory
    HQ_XB_RX,                                    // guest: decoded messages whose blocks were saved
    HQ_XB_PUSH, HQ_XB_PUSH_MISS,                 // guest: snapshots that got the blocks / had no copy
    HQ_XB_COUNTERS
};

struct HqSyncSlot {
    volatile long ver;           // odd while the slot is written
    int32_t number;
    uint8_t role;
    uint8_t flags;               // players whose block is in "block": bits 2..3
    uint8_t pad[2];
    uint8_t block[HQ_XB_BLOCKS][HQ_XB_BLOCK];
};

// The events of one snapshot, as "u32 type, u32 size, size bytes" per entry.
enum { HQ_XB_EV_NONE = 0, HQ_XB_EV_OK = 1, HQ_XB_EV_BIG = 2, HQ_XB_EV_BAD = 3 };
struct HqSyncEvents {
    int32_t snapshot;            // the snapshot's own number (+0), the same for every guest's record of it
    int32_t state;
    uint32_t count, used, size;  // entries, bytes of buf, bytes the engine counts (0x18 with every entry)
    uint8_t buf[HQ_XB_QUEUE_MAX];
};

struct HqSync {
    HqSyncSlot slot[HQ_XB_SLOTS];
    volatile long c[HQ_XB_COUNTERS];
    void* (*alloc)(size_t);      // the engine's heap, so that the engine's own disposal frees the entries
    void (*free)(void*);
};

// A read that does not take the game down with an exception when a pointer of the engine is bad.
inline bool HqSyncRead(const void* p, void* out, size_t n) {
    if (!p) return false;
    __try {
        memcpy(out, p, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline void HqSyncReset(HqSync& s) {
    memset(s.slot, 0, sizeof(s.slot));
    for (int i = 0; i < HQ_XB_COUNTERS; ++i) s.c[i] = 0;
}

// The bits of player-flags this carrier is for: players 3 and 4.
inline uint32_t HqSyncExtraMask() { return (1u << (2 + HQ_XB_BLOCKS)) - 1u & ~3u; }

inline HqSyncSlot* HqSyncSlotOf(HqSync& s, int32_t number) { return &s.slot[(uint32_t)number & (HQ_XB_SLOTS - 1)]; }

// Saves the blocks of players 3..4 of the snapshot "number" ("blocks" has their places in the order
// of the player index; only those named in "flags" matter).
inline void HqSyncSave(HqSync& s, int32_t number, uint8_t role, const uint8_t (*blocks)[HQ_XB_BLOCK], uint8_t flags) {
    HqSyncSlot* t = HqSyncSlotOf(s, number);
    InterlockedIncrement(&t->ver);
    t->number = number;
    t->role = role;
    t->flags = flags;
    if (blocks) memcpy(t->block, blocks, sizeof(t->block));
    else memset(t->block, 0, sizeof(t->block));
    MemoryBarrier();
    InterlockedIncrement(&t->ver);
}

// The saved blocks of update "number"; false when there are none.
inline bool HqSyncBlocks(HqSync& s, int32_t number, uint8_t role, uint8_t (*out)[HQ_XB_BLOCK], uint8_t* flags) {
    HqSyncSlot* t = HqSyncSlotOf(s, number);
    for (int i = 0; i < 64; ++i) {
        long v = InterlockedCompareExchange(&t->ver, 0, 0);
        if (v & 1) {
            YieldProcessor();
            continue;
        }
        if (t->number != number || t->role != role) return false;
        memcpy(out, t->block, HQ_XB_BLOCKS * HQ_XB_BLOCK);
        *flags = t->flags;
        MemoryBarrier();
        if (InterlockedCompareExchange(&t->ver, 0, 0) == v) return true;
    }
    return false;
}

// Copies the event queue of a snapshot (its header of 0x28 bytes) into "type, size, bytes" records.
// HQ_XB_EV_OK, HQ_XB_EV_BIG or HQ_XB_EV_BAD; the last two leave nothing to make a queue from.
inline int HqSyncEventsCopy(HqSyncEvents& e, const uint8_t* queue, int32_t snapshot) {
    e.snapshot = snapshot;
    e.state = HQ_XB_EV_BAD;
    e.count = e.used = e.size = 0;
    uint32_t declared;
    uint64_t next;
    memcpy(&declared, queue + 0xC, 4);
    memcpy(&next, queue + 0x18, 8);
    if (declared > 0x1000) return e.state;
    uint32_t n = 0, u = 0, sz = 0;
    while (next) {
        if (n >= 0x1000 || n >= declared) return e.state = HQ_XB_EV_BAD;
        uint8_t h[0x18];
        if (!HqSyncRead((const void*)(uintptr_t)next, h, sizeof(h))) return e.state = HQ_XB_EV_BAD;
        uint32_t type, esize;
        uint64_t data;
        memcpy(&type, h, 4);
        memcpy(&esize, h + 4, 4);
        memcpy(&data, h + 8, 8);
        memcpy(&next, h + 0x10, 8);
        if (esize < 1 || esize > 0x3FF) return e.state = HQ_XB_EV_BAD;   // the decoder of the engine takes no other
        if (u + 8 + esize > HQ_XB_QUEUE_MAX) return e.state = HQ_XB_EV_BIG;
        memcpy(e.buf + u, &type, 4);
        memcpy(e.buf + u + 4, &esize, 4);
        if (!HqSyncRead((const void*)(uintptr_t)data, e.buf + u + 8, esize)) return e.state = HQ_XB_EV_BAD;
        u += 8 + esize;
        sz += esize + 0x18;
        ++n;
    }
    if (n != declared) return e.state = HQ_XB_EV_BAD;     // what the encoder would count and list differs
    e.count = n;
    e.used = u;
    e.size = sz;
    return e.state = HQ_XB_EV_OK;
}

inline bool HqSyncEventsFor(const HqSyncEvents& e, int32_t snapshot) {
    return e.state == HQ_XB_EV_OK && e.snapshot == snapshot;
}

// Makes the queue of a record from a copy: new entries from the engine's heap (the engine frees
// them itself when the record is acknowledged); the header is written at the end only.
inline bool HqSyncRebuildQueue(HqSync& s, uint8_t* queue, const HqSyncEvents& e) {
    uint8_t* head = NULL;
    uint8_t* tail = NULL;
    uint32_t u = 0;
    bool ok = true;
    for (uint32_t i = 0; i < e.count && ok; ++i) {
        uint32_t type, esize;
        if (u + 8 > e.used) break;
        memcpy(&type, e.buf + u, 4);
        memcpy(&esize, e.buf + u + 4, 4);
        if (u + 8 + esize > e.used) break;
        uint8_t* n = (uint8_t*)s.alloc((size_t)esize + 0x18);
        if (!n) {
            ok = false;
            break;
        }
        memset(n, 0, 0x18);
        memcpy(n, &type, 4);
        memcpy(n + 4, &esize, 4);
        uint64_t data = (uint64_t)(n + 0x18);
        memcpy(n + 8, &data, 8);
        memcpy(n + 0x18, e.buf + u + 8, esize);
        u += 8 + esize;
        if (tail) {
            uint64_t nxt = (uint64_t)n;
            memcpy(tail + 0x10, &nxt, 8);
        } else {
            head = n;
        }
        tail = n;
    }
    if (!ok || u != e.used) {
        while (head) {
            uint64_t nxt;
            memcpy(&nxt, head + 0x10, 8);
            s.free(head);
            head = (uint8_t*)(uintptr_t)nxt;
        }
        return false;
    }
    uint8_t h[0x28];
    memset(h, 0, sizeof(h));
    memcpy(h + 4, &e.count, 4);
    memcpy(h + 8, &e.size, 4);
    memcpy(h + 0xC, &e.count, 4);
    memcpy(h + 0x10, &e.size, 4);
    uint64_t hp = (uint64_t)head, tp = (uint64_t)tail;
    memcpy(h + 0x18, &hp, 8);
    memcpy(h + 0x20, &tp, 8);
    memcpy(queue, h, sizeof(h));
    queue[0] = 1;                     // valid: the last byte, the encoder looks at it first
    return true;
}

// host, before a message 0x2B is encoded: the blocks of players 3..4 of the snapshot it carries
// go into it (blocks at +0x108). Players beyond the second without a saved block are not
// announced, so the message decodes.
inline void HqSyncTxInject(HqSync& s, uint8_t* msg) {
    int32_t number;
    uint32_t flags;
    memcpy(&number, msg + HQ_XB_MSG_NUMBER, 4);
    memcpy(&flags, msg + 0x10, 4);
    if (!(flags & ~3u)) return;
    uint8_t blocks[HQ_XB_BLOCKS][HQ_XB_BLOCK], saved = 0;
    if (!HqSyncBlocks(s, number, HQ_XB_ROLE_TX, blocks, &saved)) {
        flags &= 3u;
        memcpy(msg + 0x10, &flags, 4);
        InterlockedIncrement(&s.c[HQ_XB_TX_MISS]);
        return;
    }
    bool any = false;
    for (int p = 2; p < 2 + HQ_XB_BLOCKS; ++p) {
        if (!(flags & (1u << p)) || !(saved & (1u << p))) continue;
        memcpy(msg + HQ_XB_MSG_BLOCKS + (size_t)p * HQ_XB_BLOCK, blocks[p - 2], HQ_XB_BLOCK);
        any = true;
    }
    flags &= 3u | (uint32_t)saved;
    memcpy(msg + 0x10, &flags, 4);
    InterlockedIncrement(&s.c[any ? HQ_XB_TX : HQ_XB_TX_MISS]);
}

// guest, after a message 0x2B decoded: keep the blocks of players 3..4 it carries, by the
// snapshot's number (not the record number @0: the ticks ask for the snapshot's).
inline void HqSyncRxSave(HqSync& s, const uint8_t* msg) {
    uint32_t flags;
    memcpy(&flags, msg + 0x10, 4);
    flags &= HqSyncExtraMask();
    if (!flags) return;
    int32_t number;
    memcpy(&number, msg + HQ_XB_MSG_NUMBER, 4);
    uint8_t blocks[HQ_XB_BLOCKS][HQ_XB_BLOCK], have = 0;
    memset(blocks, 0, sizeof(blocks));
    for (int p = 2; p < 2 + HQ_XB_BLOCKS; ++p) {
        if (!(flags & (1u << p))) continue;
        memcpy(blocks[p - 2], msg + HQ_XB_MSG_BLOCKS + (size_t)p * HQ_XB_BLOCK, HQ_XB_BLOCK);
        have |= (uint8_t)(1u << p);
    }
    HqSyncSave(s, number, HQ_XB_ROLE_RX, blocks, have);
    InterlockedIncrement(&s.c[HQ_XB_RX]);
}

// guest, before a snapshot enters the list of the ticks: the blocks of players 3..4 of that
// number go back in (blocks at +0x100).
inline void HqSyncRxInject(HqSync& s, uint8_t* snap) {
    uint32_t flags;
    memcpy(&flags, snap + 8, 4);
    if (!(flags & HqSyncExtraMask())) return;
    int32_t number;
    memcpy(&number, snap, 4);
    uint8_t blocks[HQ_XB_BLOCKS][HQ_XB_BLOCK], saved = 0;
    if (!HqSyncBlocks(s, number, HQ_XB_ROLE_RX, blocks, &saved)) {
        InterlockedIncrement(&s.c[HQ_XB_PUSH_MISS]);
        return;
    }
    for (int p = 2; p < 2 + HQ_XB_BLOCKS; ++p) {
        if ((flags & (1u << p)) && (saved & (1u << p))) {
            memcpy(snap + HQ_XB_SNAP_BLOCKS + (size_t)p * HQ_XB_BLOCK, blocks[p - 2], HQ_XB_BLOCK);
        }
    }
    InterlockedIncrement(&s.c[HQ_XB_PUSH]);
}
