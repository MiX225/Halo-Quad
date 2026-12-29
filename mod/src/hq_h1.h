// hq_h1.h - Halo 1 (halo1.dll) in HaloQuad. EXPERIMENTAL (branch h1-experimental).
// What is here: a read-only view of MCC's 2-player coop glue and of the graphics-mode switch for
// the log (option h1_log=1). This file only reads memory from the mod's worker thread; the hooks
// of the N-player transport (option h1_net4=1) are in hq_h1_glue.h and hq_h1_net.h. Header-only and
// free of Windows includes, so the self-test can check it.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "hq_h1_offsets.h"

namespace hq_h1 {

typedef bool (*ReadFn)(const void* addr, void* out, size_t n);
typedef void (*LogFn)(const char* fmt, ...);

enum { kMachines = 8, kMembers = 8, kMemberBytes = 32 };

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
    uint64_t session, glueObject, mccIface;
    uint64_t membership;           // M = *(S+0x30); 0 = no session
    int32_t localMachine, hostMachine, machineCount, joiner;
    int32_t peerMachine[kMachines];
    uint32_t machineFlags[kMachines];
    int32_t machinePeer[kMachines];
    int32_t mccMembers;            // count at S+0x128
    uint64_t memberObject[kMembers];
    uint8_t memberBytes[kMembers][kMemberBytes];   // start of each member object, to find "clientID"
    bool gfxValid;
    int32_t gfxShown, gfxWanted, gfxMapValue, gfxMapFlags, gfxForceByte;
    uint64_t gfxObject;
};

static inline void Clear(State& s) {
    memset(&s, 0, sizeof(s));
    s.localMachine = s.hostMachine = s.machineCount = s.joiner = s.mccMembers = -1;
    for (int i = 0; i < kMachines; ++i) s.peerMachine[i] = s.machinePeer[i] = -1;
    for (int i = 0; i < kMembers; ++i) memset(s.memberBytes[i], 0xFF, kMemberBytes);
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
    uint8_t started = 0, rawA = 0, rawB = 0, skinsHave = 0, skinsSend = 0, split = 0, forceByte = 0;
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
    Load(rd, base + H1_MCC_IFACE, s.mccIface);

    // graphics mode
    s.gfxValid = Load(rd, base + H1_GFX_SHOWN, s.gfxShown) &&
        Load(rd, base + H1_GFX_WANTED, s.gfxWanted) &&
        Load(rd, base + H1_GFX_MAP_VALUE, s.gfxMapValue) &&
        Load(rd, base + H1_GFX_MAP_FLAGS, s.gfxMapFlags) &&
        Load(rd, base + H1_GFX_FORCE_BYTE, forceByte) &&
        Load(rd, base + H1_GFX_OBJECT, s.gfxObject);
    if (s.gfxValid) s.gfxForceByte = forceByte;

    // the engine session S, its members and its membership (M is reached through the pointer at S+0x30)
    if (Load(rd, base + H1_SESSION, s.session) && s.session) {
        Load(rd, s.session + H1MCC_MEMBER_COUNT, s.mccMembers);
        uint64_t members = 0;
        if (s.mccMembers > 0 && s.mccMembers <= 64 && Load(rd, s.session + H1S_MEMBERS, members) && members) {
            for (int i = 0; i < kMembers; ++i) {
                if (i < s.mccMembers && Load(rd, members + (uint64_t)i * H1S_MEMBER_SIZE + 8, s.memberObject[i]) &&
                    s.memberObject[i]) {
                    rd((const void*)(uintptr_t)s.memberObject[i], s.memberBytes[i], kMemberBytes);
                }
            }
        }
        if (Load(rd, s.session + 0x30, s.membership) && s.membership) {
            Load(rd, s.membership + H1M_LOCAL, s.localMachine);
            Load(rd, s.membership + H1M_HOST, s.hostMachine);
            Load(rd, s.membership + H1M_COUNT, s.machineCount);
            Load(rd, s.membership + H1M_JOINER, s.joiner);
            for (int i = 0; i < kMachines; ++i) Load(rd, s.membership + H1M_PEER_MACHINE + 4 * i, s.peerMachine[i]);
            uint64_t machines = 0;
            if (s.machineCount > 0 && s.machineCount <= 64 &&
                Load(rd, s.membership + H1M_MACHINES, machines) && machines) {
                for (int i = 0; i < kMachines && i < s.machineCount; ++i) {
                    const uint64_t rec = machines + (uint64_t)i * H1M_MACHINE_SIZE;
                    Load(rd, rec, s.machineFlags[i]);
                    Load(rd, rec + 8, s.machinePeer[i]);
                }
            }
        }
    }
    s.ok = true;
    return true;
}

// What identifies a session layout: any change is worth a line in the log. Only fields that are
// stable inside a session take part (counters and the unverified player tables do not).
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
    mix(s.membership);
    mix((uint64_t)(uint32_t)s.localMachine);
    mix((uint64_t)(uint32_t)s.hostMachine);
    mix((uint64_t)(uint32_t)s.machineCount);
    mix((uint64_t)(uint32_t)s.mccMembers);
    for (int i = 0; i < kMachines; ++i) {
        mix((uint64_t)(uint32_t)s.peerMachine[i]);
        mix(s.machineFlags[i] | ((uint64_t)(uint32_t)s.machinePeer[i] << 32));
    }
    for (int i = 0; i < kMembers; ++i) mix(s.memberObject[i]);
    mix((uint64_t)(uint32_t)s.gfxShown);
    mix((uint64_t)(uint32_t)s.gfxWanted);
    mix((uint64_t)(uint32_t)s.gfxMapValue);
    mix((uint64_t)(uint32_t)s.gfxMapFlags);
    mix((uint64_t)(uint32_t)s.gfxForceByte);
    mix(s.gfxObject != 0);
    mix((uint64_t)(uint32_t)s.evRaw);
    mix((uint64_t)(uint32_t)s.evDet);
    mix((uint64_t)(uint32_t)s.evSkins);
    return h;
}

static inline const char* Role(const State& s) {
    if (s.isClient < 0) return "none";
    return s.isClient == 0 ? "host" : "client";
}

// true when the engine's per-frame code forces classic graphics (see the H1_GFX_* defines)
static inline bool ClassicForced(const State& s) {
    return s.gfxObject != 0 || s.gfxForceByte != 0 || s.gfxMapValue == 0x261 || ((s.gfxMapFlags >> 2) & 1) != 0;
}

// Worker-owned. The Tab marker is local physical input, not a script acknowledgement.
struct GfxTrace {
    bool seen, held;
    uint64_t follow;
    int32_t shown, wanted, value, flags, force;
    uint64_t object, session;

    void Poll(const State& s, LogFn log, uint64_t ms, bool tab) {
        const bool press = tab && !held;
        held = tab;
        if (!s.gfxValid) {
            if (seen || press) log("halo1 gfx: unavailable tab=%d", (int)press);
            seen = false;
            return;
        }
        const bool initial = !seen || session != s.session;
        if (initial) follow = 0;
        const bool change = !initial && (shown != s.gfxShown || wanted != s.gfxWanted ||
            value != s.gfxMapValue || flags != s.gfxMapFlags || force != s.gfxForceByte ||
            object != s.gfxObject);
        const bool after = follow && ms >= follow;
        if (!initial && !change && !press && !after) return;
        if (after) follow = 0;
        if (press) follow = ms + 1500;
        seen = true;
        session = s.session;
        shown = s.gfxShown;
        wanted = s.gfxWanted;
        value = s.gfxMapValue;
        flags = s.gfxMapFlags;
        force = s.gfxForceByte;
        object = s.gfxObject;
        log("halo1 gfx: %s tab=%d after=%d role=%s players=%d machines=%d tick=%d game=%d"
            " shown=%d want=%d forced=%d obj=%llx byte=%d value=0x%x flags=0x%x",
            initial ? "initial" : change ? "change" : "sample", (int)press, (int)after,
            Role(s), s.playerCount, s.machineCount, s.tick, s.gameState, shown, wanted,
            (int)ClassicForced(s), (unsigned long long)object, force, (unsigned)value, (unsigned)flags);
    }
};

// One compact line; goes into the log once a second.
static inline void FormatLine(const State& s, char* out, size_t cch) {
    _snprintf_s(out, cch, _TRUNCATE,
        "halo1 coop: role %s, players %d, state %d, started %d, raw %d/%d | det seq %d frame %d, raw seq %d"
        " | in %d out %d store %d buffered %d | skins %d/%d, rec %d | tick %d game %d input %x users %d/%d/%d/%d"
        " split %d | gfx shown %d want %d classic forced %d (obj %llx byte %d value %d flags %x valid %d)",
        Role(s), s.playerCount, s.netState, s.started, s.rawA, s.rawB, s.detSeq, s.detFrame, s.rawSeq,
        s.inQueue, s.outQueue, s.store, s.buffered, s.skinsHave, s.skinsSend, s.recCounter, s.tick,
        s.gameState, s.inputFlags, s.userState[0], s.userState[1], s.userState[2], s.userState[3],
        s.splitScreen, s.gfxShown, s.gfxWanted, ClassicForced(s) ? 1 : 0, (unsigned long long)s.gfxObject,
        s.gfxForceByte, s.gfxMapValue, (unsigned)s.gfxMapFlags, (int)s.gfxValid);
}

// The session block: whenever the layout changes, at most once a second.
static inline void LogLayout(const State& s, LogFn log) {
    char peers[kMachines * 8 + 1] = "";
    size_t used = 0;
    for (int i = 0; i < kMachines; ++i) {
        int n = _snprintf_s(peers + used, sizeof(peers) - used, _TRUNCATE, "%s%d", i ? " " : "", s.peerMachine[i]);
        if (n > 0) used += (size_t)n;
    }
    log("halo1 session %llx: role %s, mcc interface %llx, remote peer %d, events raw %d det %d skins %d",
        (unsigned long long)s.session, Role(s), (unsigned long long)s.mccIface, s.remotePeer, s.evRaw, s.evDet,
        s.evSkins);
    log("  membership %llx: local machine %d, host machine %d, machines %d, joiner %d; peer -> machine: %s",
        (unsigned long long)s.membership, s.localMachine, s.hostMachine, s.machineCount, s.joiner, peers);
    for (int i = 0; i < kMachines && i < s.machineCount; ++i) {
        log("  machine %d: flags %08x (%s%s), peer %d", i, (unsigned)s.machineFlags[i],
            (s.machineFlags[i] & 1) ? "valid" : "free", (s.machineFlags[i] & 2) ? ", joined" : "",
            s.machinePeer[i]);
    }
    log("  members: %d", s.mccMembers);
    for (int i = 0; i < kMembers && i < s.mccMembers; ++i) {
        char hex[kMemberBytes * 3 + 1] = "";
        for (int b = 0; b < kMemberBytes; ++b) {
            _snprintf_s(hex + b * 3, 4, _TRUNCATE, "%02x ", s.memberBytes[i][b]);
        }
        log("  member %d: object %llx, first %d bytes: %s", i, (unsigned long long)s.memberObject[i], kMemberBytes,
            hex);
    }
}

// Called from the worker thread while halo1.dll is loaded.
static inline bool Dump(ReadFn rd, LogFn log, uint64_t base, uint64_t nowMs, GfxTrace& gfx, bool tab, State* out = nullptr) {
    static bool seen = false;
    static uint64_t lastLayout = 0, nextLine = 0, nextBlock = 0;
    State local;
    State& s = out ? *out : local;
    if (!Read(rd, base, s)) return false;
    gfx.Poll(s, log, nowMs, tab);
    const uint64_t layout = Layout(s);
    if (!seen || (layout != lastLayout && nowMs >= nextBlock)) {
        seen = true;
        lastLayout = layout;
        nextBlock = nowMs + 1000;
        LogLayout(s, log);
    }
    if (nowMs >= nextLine) {
        char line[640];
        FormatLine(s, line, sizeof(line));
        log("%s", line);
        nextLine = nowMs + 1000;
    }
    return true;
}

}   // namespace hq_h1
