#pragma once
// MCC CE 1.3528. Only reuse starts actually chosen in this ordered batch.
// A fresh tick, scenario or repeated player starts a new batch. Always run
// the original first so every peer consumes exactly the stock RNG sequence.
struct H1Starts {
    uint64_t scenario;
    int tick, last, count, next;
    int points[4];

    int pick(uint64_t map, int frame, int slot, int stock) {
        if (!map || slot < 0 || slot >= 4) { count = next = 0; return stock; }
        if (map != scenario || frame != tick || slot <= last) count = next = 0;
        scenario = map;
        tick = frame;
        last = slot;
        if (stock >= 0) {
            for (int i = 0; i < count; ++i) if (points[i] == stock) return stock;
            if (count < 4) points[count++] = stock;
            return stock;
        }
        return stock == -1 && count ? points[next++ % count] : stock;
    }
};
static H1Starts g_h1Starts;
static uint64_t g_h1StartSession;
static int (*H1StockStart)(uint32_t);
static void (*H1StockMove)(uint32_t*);
using H1PillFn = void (*)(void*, float, float, uint32_t, uint32_t, uint8_t, uint8_t, short, void*);
static H1PillFn H1StockPill;
static thread_local uint32_t g_h1Moving; // player datum + 1, zero outside player physics

static int H1ChooseStart(uint32_t player) {
    const int stock = H1StockStart(player);
    const int players = H1nI32(H1_PLAYER_COUNT) & 0xffff;
    const uint64_t session = H1nU64(H1_SESSION);
    if (!g_h1n.installed || players < 2 || players > 4 || H1nI32(H1_IS_CLIENT) < 0 ||
        !session || H1nU64(H1_MULTIPLAYER_ENGINE)) {
        g_h1Starts = {};
        return stock;
    }
    if (session != g_h1StartSession) {
        g_h1Starts = {};
        g_h1StartSession = session;
    }
    const auto times = (const uint8_t*)H1nU64(H1_TICK_TIMES);
    const int tick = times ? *(const int*)(times + 12) : -1;
    const int slot = player & 0xffff;
    const int result = g_h1Starts.pick(H1nU64(H1_SCENARIO), tick, slot, stock);
    Log("halo1 spawn: tick %d slot %d stock %d chosen %d players %d reused %d",
        tick, slot, stock, result, players, result != stock);
    return result;
}

static uint32_t H1Owner(uint32_t unit) {
    if (unit == UINT32_MAX) return 0;
    // Stock lookup iterates live players and compares the full unit datum (+0x64).
    return ((uint32_t (*)(uint32_t))H1nAt(H1_PLAYER_FOR_UNIT))(unit) + 1u;
}
static void H1Move(uint32_t* physics) {
    const uint32_t saved = g_h1Moving;
    g_h1Moving = g_h1n.net.active && g_h1n.net.passPlayers && !H1nU64(H1_MULTIPLAYER_ENGINE)
        ? H1Owner(*physics) : 0;
    H1StockMove(physics);
    g_h1Moving = saved;
}
static bool H1SkipPill(uint32_t mover, uint32_t other) {
    return mover && other && mover != other;
}
static void H1Pill(void* base, float height, float radius, uint32_t unit, uint32_t surface,
                   uint8_t flags, uint8_t material, short part, void* list) {
    // Only the biped branch in the movement obstacle collector. No object flags
    // are modified, and the other callers (including vehicle geometry) pass through.
    if (g_h1Moving && _ReturnAddress() == H1nAt(H1_BIPED_PILL_RET) &&
        H1SkipPill(g_h1Moving, H1Owner(unit))) {
        if (++g_h1n.net.skippedPills == 1) Log("halo1 collision: first player pair skipped");
        return;
    }
    H1StockPill(base, height, radius, unit, surface, flags, material, part, list);
}

// The selector entry is not 8-byte aligned. Redirect its single direct call
// instead. On x64 the locked rel32 exchange is entirely within one cache line.
static bool H1InstallStart(uint8_t* base) {
    auto call = base + H1_START_CALL;
    auto relay = HqRelayNear(call);
    if (!relay || call[0] != 0xe8 || ((uintptr_t)(call + 1) & 63) > 60) return false;
    const int64_t delta = (int64_t)relay - (int64_t)(call + 5);
    if (delta < INT32_MIN || delta > INT32_MAX) return false;
    H1StockStart = (decltype(H1StockStart))(base + H1_START_PICK);
    HqWriteAbsJmp(relay, (void*)H1ChooseStart);
    FlushInstructionCache(GetCurrentProcess(), relay, 14);
    DWORD old;
    if (!VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    const LONG expected = (LONG)(H1_START_PICK - (H1_START_CALL + 5));
    const LONG prev = _InterlockedCompareExchange((volatile LONG*)(call + 1), (LONG)delta, expected);
    FlushInstructionCache(GetCurrentProcess(), call, 5);
    VirtualProtect(call, 5, old, &old);
    if (prev != expected) return false;
    HqHookLog("hook  CE start selection installed at %p", call);
    return true;
}

static bool H1InstallPhysics(uint8_t* base) {
    g_h1Starts = {};
    return H1InstallStart(base) &&
           HqHookInstall(base + H1_MOVE, 7, kH1Sigs[1].bytes, (void*)H1Move,
                         (void**)&H1StockMove, "CE biped movement") &&
           HqHookInstall(base + H1_ADD_PILL, 7, kH1Sigs[2].bytes, (void*)H1Pill,
                         (void**)&H1StockPill, "CE collision pill");
}
