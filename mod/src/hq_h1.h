// hq_h1.h - Halo 1 (halo1.dll) in HaloQuad. EXPERIMENTAL (branch h1-experimental).
// What is here now: a read-only view of MCC's 2-player coop glue for the log (option h1_log=1).
// Nothing in halo1.dll is patched or hooked yet: with h1_log=0 the engine is not touched at all,
// and even with h1_log=1 this file only reads memory from the mod's worker thread.
// Header-only and free of Windows includes, so the self-test can check the formatter.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "hq_h1_offsets.h"

namespace hq_h1 {

typedef bool (*ReadFn)(const void* addr, void* out, size_t n);
typedef void (*LogFn)(const char* fmt, ...);

template <typename T> static inline bool Load(ReadFn rd, uint64_t addr, T& out) {
    return addr != 0 && rd((const void*)(uintptr_t)addr, &out, sizeof(out));
}

// The values of one poll. Plain data, so a test can make one up.
struct State {
    bool ok;                       // the engine globals could be read
    int32_t playerCount, isClient, netState, remotePeer;
    int32_t evRaw, evDet, evSkins, journalMode;
    int32_t started, rawA, rawB;   // the other player has started; flags of the latest RAW input
    int32_t detSeq, detFrame, rawSeq, inQueue, outQueue, store, buffered;
    int32_t skinsHave, skinsSend, recCounter;
    int32_t tick, gameState, inputFlags, splitScreen;
    int32_t userState[4];
    uint64_t session, glueObject, mccIface, mccSession;
    uint32_t glueRole;             // bytes +0x30..+0x33 of the glue object (+0x32 host, +0x33 client)
    int32_t localMachine, hostMachine, machineCount, joiner, mccMembers;
    int32_t peerMachine[8];
    uint8_t machineFlags[8];
    int32_t machinePeer[8];
    int32_t playerUser[4], userPlayer[4];
    int32_t players, playerStride, playerDataRel;
    uint8_t owner[4], index[4];
};

static inline void Clear(State& s) {
    memset(&s, 0, sizeof(s));
    s.localMachine = s.hostMachine = s.machineCount = s.joiner = s.mccMembers = -1;
    s.players = s.playerStride = s.playerDataRel = -1;
    for (int i = 0; i < 8; ++i) s.peerMachine[i] = -1;
    for (int i = 0; i < 4; ++i) s.playerUser[i] = s.userPlayer[i] = -1;
}

static inline bool Read(ReadFn rd, uint64_t base, State& s) {
    Clear(s);
    if (!base) return false;
    uint16_t players16 = 0;
    if (!Load(rd, base + H1_PLAYER_COUNT, players16)) return false;
    s.playerCount = players16;
    Load(rd, base + H1_IS_CLIENT, s.isClient);
    Load(rd, base + H1_NET_STATE, s.netState);
    Load(rd, base + H1_REMOTE_PEER, s.remotePeer);
    Load(rd, base + H1_EV_RAW, s.evRaw);
    Load(rd, base + H1_EV_DET, s.evDet);
    Load(rd, base + H1_EV_SKINS, s.evSkins);
    uint8_t journal = 0;
    if (Load(rd, base + H1_JOURNAL_MODE, journal)) s.journalMode = journal;
    uint8_t started = 0, rawA = 0, rawB = 0, skinsHave = 0, skinsSend = 0, split = 0;
    Load(rd, base + H1_START_FLAG, started);
    s.started = started;
    Load(rd, base + H1_RAW_STATE + 0x38, rawA);
    Load(rd, base + H1_RAW_STATE + 0x39, rawB);
    s.rawA = rawA;
    s.rawB = rawB;
    Load(rd, base + H1_DET_SEQ, s.detSeq);
    Load(rd, base + H1_DET_FRAME, s.detFrame);
    Load(rd, base + H1_RAW_SEQ, s.rawSeq);
    Load(rd, base + H1_IN_QUEUE_COUNT, s.inQueue);
    Load(rd, base + H1_OUT_QUEUE_COUNT, s.outQueue);
    Load(rd, base + H1_STORE_COUNT, s.store);
    Load(rd, base + H1_BUFFERED, s.buffered);
    Load(rd, base + H1_SKINS_HAVE, skinsHave);
    Load(rd, base + H1_SKINS_SEND, skinsSend);
    s.skinsHave = skinsHave;
    s.skinsSend = skinsSend;
    Load(rd, base + H1_REC_COUNTER, s.recCounter);
    Load(rd, base + H1_GAME_STATE, s.gameState);
    uint8_t inputFlags[4] = {0, 0, 0, 0};
    Load(rd, base + H1_INPUT_FLAGS, inputFlags);
    s.inputFlags = inputFlags[0] | (inputFlags[1] << 8) | (inputFlags[2] << 16) | (inputFlags[3] << 24);
    for (int i = 0; i < 4; ++i) Load(rd, base + H1_INPUT_FLAGS + 4 + 4 * i, s.userState[i]);
    Load(rd, base + H1_SPLITSCREEN, split);
    s.splitScreen = split;
    uint64_t times = 0;
    if (Load(rd, base + H1_TICK_TIMES, times) && times) Load(rd, times + 0xC, s.tick);

    Load(rd, base + H1_GLUE_OBJECT, s.glueObject);
    if (s.glueObject) Load(rd, s.glueObject + 0x30, s.glueRole);
    Load(rd, base + H1_MCC_IFACE, s.mccIface);

    // MCC's session: -> +0x10 -> object with the member count at +0x128
    uint64_t holder = 0;
    if (Load(rd, base + H1_MCC_SESSION, holder) && holder && Load(rd, holder + 0x10, s.mccSession) &&
        s.mccSession) {
        Load(rd, s.mccSession + H1MCC_MEMBER_COUNT, s.mccMembers);
    }

    // the engine session and its membership
    if (Load(rd, base + H1_SESSION, s.session) && s.session) {
        const uint64_t m = s.session + 0x30;
        Load(rd, m + H1M_LOCAL, s.localMachine);
        Load(rd, m + H1M_HOST, s.hostMachine);
        Load(rd, m + H1M_COUNT, s.machineCount);
        Load(rd, m + H1M_JOINER, s.joiner);
        for (int i = 0; i < 8; ++i) Load(rd, m + H1M_PEER_MACHINE + 4 * i, s.peerMachine[i]);
        uint64_t machines = 0;
        if (Load(rd, m + H1M_MACHINES, machines) && machines && s.machineCount > 0 && s.machineCount <= 64) {
            for (int i = 0; i < s.machineCount && i < 8; ++i) {
                const uint64_t rec = machines + (uint64_t)i * H1M_MACHINE_SIZE;
                uint8_t flags = 0;
                if (Load(rd, rec, flags)) s.machineFlags[i] = flags;
                Load(rd, rec + 8, s.machinePeer[i]);
            }
        }
    }

    // players <-> users
    for (int i = 0; i < 4; ++i) {
        Load(rd, base + H1_USER_GLOBALS + 4 + 4 * i, s.playerUser[i]);
        Load(rd, base + H1_USER_GLOBALS + 0xB8 + 4 * i, s.userPlayer[i]);
    }
    uint16_t count = 0, stride = 0;
    int32_t dataRel = 0;
    if (Load(rd, base + H1_PLAYERS + 0x20, count) && Load(rd, base + H1_PLAYERS + 0x22, stride) &&
        Load(rd, base + H1_PLAYERS + 0x34, dataRel)) {
        s.players = count;
        s.playerStride = stride;
        s.playerDataRel = dataRel;
        const uint64_t data = base + H1_PLAYERS + (uint64_t)(int64_t)dataRel;
        for (int i = 0; i < 4; ++i) {
            Load(rd, data + (uint64_t)i * H1_PLAYER_SIZE + 0x1A, s.owner[i]);
            Load(rd, data + (uint64_t)i * H1_PLAYER_SIZE + 0x1B, s.index[i]);
        }
    }
    s.ok = true;
    return true;
}

// What identifies a session layout: any change is worth a line in the log.
static inline uint64_t Layout(const State& s) {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            h ^= v & 0xFF;
            h *= 1099511628211ull;
            v >>= 8;
        }
    };
    mix(s.session);
    mix((uint64_t)(uint32_t)s.playerCount);
    mix((uint64_t)(uint32_t)s.isClient);
    mix((uint64_t)(uint32_t)s.localMachine);
    mix((uint64_t)(uint32_t)s.hostMachine);
    mix((uint64_t)(uint32_t)s.machineCount);
    mix((uint64_t)(uint32_t)s.mccMembers);
    mix(s.glueRole);
    mix((uint64_t)(uint32_t)s.players);
    for (int i = 0; i < 8; ++i) mix((uint64_t)(uint32_t)s.peerMachine[i]);
    for (int i = 0; i < 8; ++i) mix(s.machineFlags[i] | ((uint64_t)(uint32_t)s.machinePeer[i] << 8));
    for (int i = 0; i < 4; ++i) {
        mix((uint64_t)(uint32_t)s.playerUser[i]);
        mix((uint64_t)(uint32_t)s.userPlayer[i]);
        mix(s.owner[i] | ((uint64_t)s.index[i] << 8));
    }
    mix((uint64_t)(uint32_t)s.evRaw);
    mix((uint64_t)(uint32_t)s.evDet);
    mix((uint64_t)(uint32_t)s.evSkins);
    return h;
}

static inline const char* Role(const State& s) {
    if (s.isClient < 0) return "none";
    return s.isClient == 0 ? "host" : "client";
}

// One compact line; goes into the log once a second.
static inline void FormatLine(const State& s, char* out, size_t cch) {
    _snprintf_s(out, cch, _TRUNCATE,
        "halo1 coop: role %s, players %d, state %d, started %d, raw %d/%d | det seq %d frame %d, raw seq %d"
        " | in %d out %d store %d buffered %d | skins %d/%d, rec %d | tick %d game %d input %x users %d/%d/%d/%d"
        " split %d",
        Role(s), s.playerCount, s.netState, s.started, s.rawA, s.rawB, s.detSeq, s.detFrame, s.rawSeq,
        s.inQueue, s.outQueue, s.store, s.buffered, s.skinsHave, s.skinsSend, s.recCounter, s.tick,
        s.gameState, s.inputFlags, s.userState[0], s.userState[1], s.userState[2], s.userState[3],
        s.splitScreen);
}

// The session block: whenever the layout changes.
static inline void LogLayout(const State& s, LogFn log) {
    char peers[8 * 8 + 1] = "";
    size_t used = 0;
    for (int i = 0; i < 8; ++i) {
        int n = _snprintf_s(peers + used, sizeof(peers) - used, _TRUNCATE, "%s%d", i ? " " : "", s.peerMachine[i]);
        if (n > 0) used += (size_t)n;
    }
    log("halo1 session %llx: role %s (glue object %llx, role bytes %08x), mcc interface %llx, mcc session %llx"
        " with %d members, remote peer %d, events raw %d det %d skins %d",
        (unsigned long long)s.session, Role(s), (unsigned long long)s.glueObject, s.glueRole,
        (unsigned long long)s.mccIface, (unsigned long long)s.mccSession, s.mccMembers, s.remotePeer,
        s.evRaw, s.evDet, s.evSkins);
    log("  membership: local machine %d, host machine %d, machines %d, joiner %d; peer -> machine: %s",
        s.localMachine, s.hostMachine, s.machineCount, s.joiner, peers);
    for (int i = 0; i < 8 && i < s.machineCount; ++i) {
        log("  machine %d: flags %02x (%s%s), peer %d", i, s.machineFlags[i],
            (s.machineFlags[i] & 1) ? "valid" : "free", (s.machineFlags[i] & 2) ? ", joined" : "",
            s.machinePeer[i]);
    }
    log("  player -> user: %d %d %d %d;  user -> player: %d %d %d %d",
        s.playerUser[0], s.playerUser[1], s.playerUser[2], s.playerUser[3],
        s.userPlayer[0], s.userPlayer[1], s.userPlayer[2], s.userPlayer[3]);
    log("  player array: count %d, index stride %d, data %d; owners %d %d %d %d; indexes %d %d %d %d;"
        " journal mode %d",
        s.players, s.playerStride, s.playerDataRel, s.owner[0], s.owner[1], s.owner[2], s.owner[3],
        s.index[0], s.index[1], s.index[2], s.index[3], s.journalMode);
}

// Called from the worker thread while halo1.dll is loaded.
static inline void Dump(ReadFn rd, LogFn log, uint64_t base, uint64_t nowMs) {
    static State last = {};
    static bool seen = false;
    static uint64_t nextLine = 0;
    State s;
    if (!Read(rd, base, s)) return;
    const uint64_t layout = Layout(s);
    if (!seen || layout != Layout(last)) {
        seen = true;
        LogLayout(s, log);
    }
    last = s;
    if (nowMs >= nextLine) {
        char line[512];
        FormatLine(s, line, sizeof(line));
        log("%s", line);
        nextLine = nowMs + 1000;
    }
}

}   // namespace hq_h1
