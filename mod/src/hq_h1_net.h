// hq_h1_net.h - the N-player transport of Halo 1's coop glue (EXPERIMENTAL, branch h1-experimental).
// Pure data and logic on the stock formats: no engine calls, no Windows, so the self-test can check
// it. The hooks that drive it from the engine thread are in hq_h1_glue.h.
//
// What the stock game does with two players (decoded 2026-12-20..22):
//   host    one record per tick = the actions of players 0 and 1 (+ marker, number); the resender
//           sends the three oldest unacknowledged records to "the" client every tick
//   client  one RAW input per tick to the host = its own action, its pause/start flags and which
//           records it has consumed; the dispatcher turns them into "the remote's" state and prunes
//           the host's queue; the client runs one simulation tick per record it receives
// What this file adds so that three guests work the same way:
//   - the record carries the actions of players 2 and 3 after the stock fields (a side table
//     keyed by the record number keeps them next to the stock 0x6C-byte records)
//   - the host keeps every guest's RAW input and shows the stock code one remote whose flags are
//     the guests combined (pause = OR, started = AND, acknowledgement = the smallest)
//   - the host sends every guest from the record that guest has not been sent yet
#pragma once
#include <stdint.h>
#include <string.h>

namespace hq_h1 {

enum {
    kPlayers = 4,        // actions a record carries (players 0..3)
    kAction = 0x30,      // bytes of one action
    kRecord = 0x6C,      // bytes of one record: action 0 (+0), action 1 (+0x30), marker (+0x60:
                         //   0 = data, 0xC..0xF = control), number (+0x64), send time (+0x68, not sent)
    kRecordSent = 0x68,  // in a queued record: when it was last put into a packet (0 = never). The
                         //   stock resender writes the engine's millisecond clock there; the mod
                         //   writes its own counter - both only ever compare these values
    kRawSize = 0x58,     // bytes of one RAW input (see Raw): the storage the engine allocates, and
                         //   what its dispatcher copies (v0.14-h1.4 read 0x5C: four bytes past it)
    kSkins = 0xF,        // bytes of one player's appearance (MSG_SKINS_DATA)
    kExtSlots = 4096,     // side table entries: actions 2 and 3 of a record, by record number
    kPerGuest = 3,       // records the host may send one guest in one pass (as the stock resender)
    kPlanMax = 512,      // records one pass may look at (the flow limit keeps the queue near 64)
};

#pragma pack(push, 1)
struct Raw {             // MSG_RAW_INPUT, what a guest sends to the host
    uint8_t action[kAction];
    int32_t seq;         // +0x30: RAW inputs sent so far
    int32_t x34;         // +0x34: records consumed, less one
    uint8_t pause;       // +0x38
    uint8_t started;     // +0x39: the guest has started the mission
    uint8_t pad[2];
    int32_t ack;         // +0x3C: next record number it waits for, less one (the stock branch prunes by it)
    uint64_t mask;       // +0x40: bit i = record (ack + 1 + i) is held out of order
    int32_t x48, x4C, x50, x54;
};
#pragma pack(pop)

static inline int ExtSlot(int32_t number) { return (int)(((uint32_t)number) & (kExtSlots - 1)); }

// Actions 2 and 3 of one data record. The stock record and event stay 0x6C bytes; the encode and
// decode hooks put them after the stock fields: 2 bits saying which of players 2 and 3 are in the
// record (mask bits 2 and 3), then those actions and the host's player collision switch.
struct Ext {
    int32_t number;
    uint8_t valid, mask, passPlayers;
    uint8_t a2[kAction], a3[kAction];
};

static inline Ext* ExtAt(Ext* table, int32_t number) { return &table[ExtSlot(number)]; }

static inline Ext* ExtFind(Ext* table, int32_t number) {
    Ext* e = ExtAt(table, number);
    return e->valid && e->number == number ? e : NULL;
}

// The wire form of an action carries only these fields (the stock record builder and the RAW sender
// copy exactly these).
static inline void Compact(uint8_t* dst, const uint8_t* slot, int player) {
    memcpy(dst, slot, 0x18);
    *(int16_t*)(dst + 0x18) = (int8_t)slot[0x19];
    memcpy(dst + 0x1A, slot + 0x1A, 4);
    *(int16_t*)(dst + 0x1E) = (int16_t)player;
    memcpy(dst + 0x20, slot + 0x20, 0x10);
}

// ... and back into the form the simulation reads (the stock host tick and client merge do this).
static inline void SlotFrom(uint8_t* slot, const uint8_t* src) {
    memcpy(slot, src, 0x18);
    slot[0x19] = src[0x18];
    memcpy(slot + 0x1A, src + 0x1A, 6);
    memcpy(slot + 0x20, src + 0x20, 0x10);
}

// Host-local only. Record tags prevent a reused slot from inheriting a deadline.
struct RetryHistory {
    struct Stamp { int32_t number; uint32_t ms; bool valid; } stamps[kPlanMax];
    uint32_t lastBatch, repeats;
    bool hasBatch;
    void Sent(int32_t number, uint32_t now, bool repeat) {
        stamps[(uint32_t)number % kPlanMax] = {number, now, true};
        if (repeat) { ++repeats; lastBatch = now; hasBatch = true; }
    }
};

struct Net {
    RetryHistory retries[kPlayers];
    uint32_t passPlayers, skippedPills;
    int active, role;                 // role: 0 = host, otherwise the local peer (= player) index
    uint8_t guests;                   // bit p: peer p is a guest of this host
    uint8_t have[kPlayers];           // a RAW input was received from guest p
    uint8_t raw[kPlayers][kRawSize];
    int32_t nextSend[kPlayers];       // host: next record number guest p has not been sent
    uint8_t skins[kPlayers][kSkins], skinsHave, skinsApplied;
    Ext ext[kExtSlots];
    int32_t clock;                   // host: counts the resender's passes; stamps the records it sends
    // counters for the log (plain ints: the worker thread reads them)
    uint32_t stRaw[kPlayers], stSent[kPlayers], stEnc, stDec, stMerged, stSkins, stPruned;
    uint32_t stSender[4];            // sender peers the dispatcher saw: 0, 1, 2, other
    uint32_t stGateOk, stGateConn, stGateWin, stGateNo;   // host: the gate let a pass through; refused
                                                     //   because the connection is not up, its send
                                                     //   window is full, for another reason
};

static inline void NetClear(Net& n) { memset(&n, 0, sizeof(n)); }

// What the stock host code may believe about "the remote" when the remote is several guests.
struct Unified {
    int guests;
    uint8_t pause, started;
    int32_t ack, consumed;
};

static inline void Unify(const Net& n, Unified& u) {
    u.guests = 0;
    u.pause = 0;
    u.started = 1;
    u.ack = u.consumed = 0x7FFFFFFF;
    for (int p = 1; p < kPlayers; ++p) {
        // A joined guest may spend seconds loading before sending its first RAW.
        // It has acknowledged nothing, including record zero.
        if (!n.have[p]) {
            if (n.guests & (1u << p)) {
                u.started = 0;
                u.ack = u.consumed = -1;
            }
            continue;
        }
        const Raw* r = (const Raw*)n.raw[p];
        ++u.guests;
        u.pause |= r->pause;
        u.started &= r->started;
        if (r->x34 < u.consumed) u.consumed = r->x34;
        if (r->ack < u.ack) u.ack = r->ack;
    }
    if (u.guests == 0) {
        u.started = 0;
        u.ack = u.consumed = n.guests ? -1 : 0;
    }
}

// The records the host sends one guest in one pass (kPerGuest at most, as the stock resender for
// its one client): first the ones the guest has not been sent yet, then the room left goes to the
// records that were last sent longest ago - `records` is the queue, one kRecord-byte entry for
// every number first..last, and kRecordSent in each says when it was last sent (0 = never, so a
// record the stock resender has not touched goes first; equal times: the lower number). The queue
// holds the numbers first..last; `next` is where this guest is, `ack` what it has confirmed
// (records up to it are not sent again). `nextOut` is where it is afterwards.
static inline int PlanSend(int32_t first, int32_t last, const uint8_t* records, int32_t next, int32_t ack,
                           int32_t out[kPerGuest], int32_t* nextOut,
                           const RetryHistory* history = nullptr, uint32_t now = 0, uint32_t delay = 0) {
    *nextOut = next;
    if (last < first || !records) return 0;
    if (last - first >= kPlanMax) last = first + kPlanMax - 1;
    const int span = (int)(last - first) + 1;
    if (next <= ack) next = ack + 1;
    if (next < first) next = first;
    const int32_t sentUpTo = next;             // records below it went to this guest before
    uint8_t chosen[kPlanMax];
    memset(chosen, 0, sizeof(chosen));
    int n = 0;
    for (; n < kPerGuest && next <= last; ++next) {
        out[n++] = next;
        chosen[next - first] = 1;
    }
    *nextOut = next;
    // At most one batch of repeats per 15 ms per peer. Fresh records always pass.
    if (history && history->hasBatch && now - history->lastBatch < 15u) return n;
    for (; n < kPerGuest; ++n) {
        int best = -1;
        uint32_t oldest = 0;
        int32_t bestSent = 0;
        for (int i = 0; i < span; ++i) {
            if (chosen[i]) continue;
            const int32_t number = first + i;
            if (number >= sentUpTo || number <= ack) continue;    // never sent to it / acknowledged
            if (history) {
                const auto& s = history->stamps[(uint32_t)number % kPlanMax];
                const uint32_t age = s.valid && s.number == number ? now - s.ms : UINT32_MAX;
                if (age >= delay && (best < 0 || age > oldest)) {
                    oldest = age;
                    best = i;
                }
                continue;
            }
            const int32_t sent = *(const int32_t*)(records + (size_t)i * kRecord + kRecordSent);
            if (best < 0 || sent < bestSent) {                   // scanning upwards, ties keep the lower number
                best = i;
                bestSent = sent;
            }
        }
        if (best < 0) break;
        out[n] = first + best;
        chosen[best] = 1;
    }
    return n;
}

// Peers of the machines that take part in the game (valid and joined), except the local machine.
// Returns their count; bit p of *mask is set for peer p.
static inline int Peers(const uint32_t flags[], const int32_t peer[], int count, int local, uint32_t* mask) {
    *mask = 0;
    int n = 0;
    for (int i = 0; i < count; ++i) {
        if (i == local || (flags[i] & 3) != 3) continue;
        const int32_t p = peer[i];
        if (p < 0 || p >= 32) continue;
        *mask |= 1u << p;
        ++n;
    }
    return n;
}

}   // namespace hq_h1
