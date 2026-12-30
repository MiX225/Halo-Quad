// HaloQuad - proxy DLL (WTSAPI32.dll) for Halo: The Master Chief Collection 1.3528.0.0.
//
// What it does
//   * forwards the WTSAPI32 functions MCC imports to the real system library;
//   * patches halo2.dll after it is loaded (two bytes that keep campaign coop at 2 players);
//   * writes a state log of the engines to %LOCALAPPDATA%\HaloQuad\haloquad.log;
//   * EXPERIMENT (off by default): makes halo2.dll register up to three extra idle local players,
//     so the campaign can be tried with 4 players on one machine (see "variant B" below).
//
// Optional %LOCALAPPDATA%\HaloQuad\haloquad.ini:
//   [haloquad]
//   h2_patch=1          0 = log only, do not touch halo2.dll
//   poll_ms=1           logger period (milliseconds)
//   h2_fake_players=0   extra idle local players in halo2 (0..3); installs five inline hooks;
//                       switches itself off when MCC launches a network game with other machines
//                       (each extra user gets its own id, derived from the id of user 0)
//   h2_fake_mode=2      1 = only the session membership, 2 = the engine registers them as users
//   h2_fake_network=0   1 = keep the extra local players in a network game as well (experiment:
//                       the stock game never has two local players online)
//   h2_quit_to_mcc=-1   Halo 2 "Save & Quit" always returns to MCC (with 2+ local players the stock
//                       code otherwise waits forever on a loading screen): -1 = on when extra
//                       players are on, 0 = never, 1 = always
//   h2_netlog=1         log the halo2 network traffic and trace who ends a session (inline hooks)
//   h2_ifacelog=1       also log the calls between halo2 and MCC's shell through their interface
//                       objects (needs h2_netlog)
//   h2_one_link=0       test: a joiner refuses a second link to a machine it is linked to
//   h2_big_sync=1       the game's synchronous messages go through the message channel of socket 3,
//                       and one that does not fit into a single datagram (0x4A8 bytes) is dropped by
//                       the engine; 1 = send such a message in fragments instead and hand it to the
//                       message channel's dispatcher on the other machine (never needed so far: the
//                       updates of the test with three players were 84 bytes)
//   h2_sync_blocks=1    Halo 2: the control state of players 3..4 and the events of the tick travel
//                       to every guest. The engine's records of the synchronous updates have room for
//                       two players and one event list (see hq_sync.h): with a third player every
//                       update was refused by the guests. 0 = the engine's own behaviour.
//   mcc_campaign_cap=1  MCC's shell (MCC-Win64-Shipping.exe) lets the Halo 2 campaign start with up
//                       to 4 players; stock it allows 2, without asking careerdb.xml (three bytes).
//                       The Halo CE campaign gets the same once the Halo 1 transport is in (h1_net4)
//   mcc_log=1           log the shell's message boxes and launch errors (two inline hooks)
//   h1_log=0            EXPERIMENT (branch h1-experimental): the state of Halo 1's coop glue in the
//                       log (read-only)
//   h1_net4=0           EXPERIMENT: Halo 1's coop transport carries four players (hq_h1_net.h,
//                       hq_h1_glue.h): hooks in halo1.dll, installed only when every signature in
//                       hq_h1_offsets.h matches. With two players it already replaces the stock
//                       transport, so that two players can check it; the simulation is not touched.
//                       Every player needs the same setting.
//
// All offsets are for MCC build tag 2025.08.16.178512.1 (halo2.dll image base 0x180000000).
// Every write is guarded by a check of the expected original bytes, so on another build the patch
// or hook is skipped and reported in the log.
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <intrin.h>
#include "hq_hook.h"
#include "hq_offsets.h"
#include "hq_sync.h"
#include "hq_vtlog.h"
#include "hq_h1.h"
#include "hq_h2_gfx.h"
#include "hq_gfx_trial.h"
#include "hq_a30.h"
#include "hq_matrix.h"

extern "C" IMAGE_DOS_HEADER __ImageBase;   // linker-provided: this DLL

// ------------------------------------------------------------------ logging

static CRITICAL_SECTION g_logLock;
static FILE* g_log;
static ULONGLONG g_t0;

static int g_optH2Patch = 1;
static int g_optH2Pass = 0; // h2_no_player_collision, host only
static int g_optArmory = 1;
static bool g_timed=true, g_transition=true;
static thread_local bool g_reloading=false;
static int g_campaignPlayers=0;
#include "hq_h2_transition.h"
static int g_optPollMs = 1;
static int g_optFakePlayers = 0;   // extra idle local players in halo2.dll (0..3)
static int g_optFakeMode = 2;      // 1 = membership only, 2 = full user registration by the engine
static int g_optQuitToMcc = -1;    // halo2 "Save & Quit" returns to MCC: -1 = when extra players are on, 0 = never, 1 = always
static int g_optFakeNetwork = 0;   // 1 = the extra local players stay on in a network game too
static int g_optNetLog = 1;        // halo2 network traffic counters in the log
static int g_optIfaceLog = 1;      // halo2 <-> MCC interface calls in the log (needs h2_netlog)
static int g_optOneLink = 0;       // halo2 joiner refuses a second link to a machine it is linked to (test)
static int g_optMccCap = 1;        // MCC's shell lets the Halo 2 campaign start with up to 4 players (stock: 2);
                                  //   with h1_net4=1 the Halo CE campaign too
static int g_optMccLog = 1;        // log MCC's message boxes and launch errors
static int g_optBigSync = 1;       // halo2: a synchronous message too big for one datagram goes in fragments, not lost
static int g_optSyncBlocks = 1;    // halo2: players 3..4 and the events of a tick reach every guest (hq_sync.h)
static int g_optH1Log = 0;         // halo1 (experimental): the state of the coop glue in the log, read-only
static int g_optH1Pass = 0; // host only, allow walking through other players
static int g_optH1Net = 0;         // halo1 (experimental): the N-player transport of the coop glue (h1_net4)

static ULONGLONG NowMs() { return GetTickCount64() - g_t0; }

static void LogV(const char* fmt, va_list ap) {
    if (!g_log) return;
    ULONGLONG ms = NowMs();
    EnterCriticalSection(&g_logLock);
    fprintf(g_log, "[%8llu.%03llu] ", ms / 1000, ms % 1000);
    vfprintf(g_log, fmt, ap);
    fputc('\n', g_log);
    fflush(g_log);
    LeaveCriticalSection(&g_logLock);
}

static void Log(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    LogV(fmt, ap);
    va_end(ap);
}

static bool g_logAlways = false;

static void OpenLog(wchar_t* path, size_t cch) {
    wchar_t dir[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;
    _snwprintf_s(path, cch, _TRUNCATE, L"%s\\HaloQuad", dir);
    CreateDirectoryW(path, NULL);
    _snwprintf_s(path, cch, _TRUNCATE, L"%s\\HaloQuad\\haloquad.log", dir);
    g_log = _wfopen(path, g_logAlways ? L"a" : L"w");
    if (g_log) setvbuf(g_log, NULL, _IONBF, 0);
}

// ------------------------------------------------------------------ safe reads / writes

// SEH-guarded copy: a stale pointer must never take the game down.
static bool Rd(const void* addr, void* out, size_t n) {
    __try {
        memcpy(out, addr, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static uint32_t Rd32(const void* addr) {
    uint32_t v = 0;
    Rd(addr, &v, 4);
    return v;
}

static bool WrByte(uint8_t* addr, uint8_t expected, uint8_t value, const char* what) {
    DWORD old;
    if (!VirtualProtect(addr, 1, PAGE_EXECUTE_READWRITE, &old)) {
        Log("patch %-28s FAILED VirtualProtect (%lu)", what, GetLastError());
        return false;
    }
    bool ok = true;
    uint8_t cur = *addr;
    if (cur == value) {
        Log("patch %-28s already applied", what);
    } else if (cur != expected) {
        Log("patch %-28s SKIPPED: unexpected byte %02X (expected %02X) - unsupported build?", what, cur, expected);
        ok = false;
    } else {
        *addr = value;
        FlushInstructionCache(GetCurrentProcess(), addr, 1);
        Log("patch %-28s applied %02X -> %02X", what, expected, value);
    }
    VirtualProtect(addr, 1, old, &old);
    return ok;
}

// A short code patch (1..5 bytes at an 8-byte aligned address): one aligned atomic 8-byte write.
static bool WrBytes(uint8_t* addr, const uint8_t* expected, const uint8_t* value, size_t n, const char* what) {
    if (((uintptr_t)addr & 7) != 0 || n < 1 || n > 5) {
        Log("patch %-28s FAILED: not a place for a short code patch", what);
        return false;
    }
    DWORD old;
    if (!VirtualProtect(addr, 8, PAGE_EXECUTE_READWRITE, &old)) {
        Log("patch %-28s FAILED VirtualProtect (%lu)", what, GetLastError());
        return false;
    }
    bool ok = true;
    if (memcmp(addr, value, n) == 0) {
        Log("patch %-28s already applied", what);
    } else if (memcmp(addr, expected, n) != 0) {
        Log("patch %-28s SKIPPED: unexpected code bytes - unsupported build?", what);
        ok = false;
    } else {
        uint8_t patch[8];
        memcpy(patch, value, n);
        memcpy(patch + n, addr + n, 8 - n);
        InterlockedExchange64((volatile LONG64*)addr, *(LONG64*)patch);
        FlushInstructionCache(GetCurrentProcess(), addr, 8);
        Log("patch %-28s applied (%d bytes)", what, (int)n);
    }
    VirtualProtect(addr, 8, old, &old);
    return ok;
}

// ------------------------------------------------------------------ offsets

// halo2.dll: the places that are patched or hooked, with the bytes that must be there, are listed
// in hq_offsets.h; the self-test compares that table with the real file. The three byte patches:
//   H2_PLAYER_COUNT_IMM 0x894127: cmp eax,2 ; jg fail   player count of the session (FUN_180893ED0)
//   H2_VALIDITY_JNE     0x6A6F7F: jne 6A6F1B           skips the "exactly 1 or 2 players" rule (FUN_1806A6C80)
//   H2_QUIT_TO_LOBBY    0x679EE0: call FUN_1806A6320 ("this game came from a Halo 2 lobby") ; test al,al ;
//     je 0x36F70, in the main-menu exit path (FUN_180679D50). When the test says "lobby" the engine
//     asks for a map change to its own main-menu map, which never finishes loading under MCC: with
//     more than one local player "Save & Quit" then sits on the loading screen forever. xor eax,eax
//     makes it take 0x36F70 ("quit to the host" = MCC), which is what a single player always does.

// halo2.dll, variant B (extra idle local players). The engine keeps the players of this machine in
// a table of exactly four slots. A local user is registered when FUN_1806D10E0 says "active"
// (XInput pad connected, or the one keyboard+mouse user); FUN_180038940 takes the id from MCC
// through FUN_18085F9F0 and the profile through FUN_18003B4F0 and allocates a slot; every frame
// FUN_180860A40 mirrors the slots into the session membership. The experiment answers "active"
// for users 1..N as well and gives each of them its own id.
static const uint32_t kH2RefreshUsers    = 0x0038940;    // void (), the engine's own user registration
static const uint32_t kH2RefreshUsersPtr = 0x00E70D08;
static const uint32_t kH2UserBlocks      = 0x01877500;   // 4 x 0x1350: flags @0, slot @4, xuid @8
static const uint32_t kH2SlotTable       = 0x01882ED8;   // 4 x 0xB8: valid @0, xuid @1, id @0xC
static const uint32_t kH2UserBytes       = 0x015EACE6;   // 4 x 0x40: connected byte, state block @+4
static const uint32_t kH2KbUser          = 0x015EA17C;   // index of the keyboard+mouse user
static const uint32_t kH2SharedState     = 0x015EA682;
static const uint32_t kH2GameLocals      = 0x00E80A20;   // -> block of the running game: i16 local count @8
static const uint32_t kH2GamePlayers     = 0x00E80A28;   // -> player array: count @0x3C, stride @0x24,
                                                        //   data @+0x48, in-use bits @+0x50 (relative);
                                                        //   element: i16 flags @6 (bit 3 = waits for a
                                                        //   start location), i16 local index @0x28, unit @0x2C
static const uint32_t kH2PhaseCount      = 0x01884078;   // i32: records of the game start phases
static const uint32_t kH2PhaseArray      = 0x01884080;   // -> records of 0x148 bytes: index @0x80,
                                                        //   state @0x90 (0 = free, 1 created, 5 running)


enum { MOD = 0, SESS = 1, MODPTR = 2 };   // relative to the module base, the session object, or
                                          // the block a module-level pointer (off) points to

struct Watch {
    const char* name;
    uint32_t off;
    uint8_t size;      // 1, 2, 4, 8 bytes, little-endian
    uint8_t base;      // MOD / SESS / MODPTR
    uint8_t periodic;  // 1 = goes into the once-a-second summary (changes every frame)
    uint8_t hex;       // 1 = print as hex
    uint64_t last;
    uint8_t seen;
    uint8_t isStr;      // 1 = the value is a pointer to a C string: log the text, not the address
    uint32_t disp;      // MODPTR only: displacement inside the pointed-to block
};

struct Engine {
    const char* name;
    const wchar_t* dll;
    bool patchH2;          // apply the two halo2.dll bytes when this module loads
    uint32_t sessionPtr;   // RVA of the pointer to the session object
    Watch* watches;
    size_t count;
    HMODULE base;
    bool loaded;
    uint32_t lastPlayers;  // halo2: membership count/mask already dumped to the log
    uint32_t lastMask;
    bool lostOdd;          // halo2: the lost callback pointer was not what the log expects
};

// halo2.dll globals
static Watch g_h2Watches[] = {
    {"launch_state",     0x01E8CE74, 4, MOD, 0, 0, 0, 0},   // start state machine (7/8/9/10)
    {"params_flags",     0x01A840A0, 4, MOD, 0, 1, 0, 0},
    {"start_kind",       0x01A840AC, 4, MOD, 0, 0, 0, 0},
    {"mcc_player_count", 0x01A84188, 4, MOD, 0, 0, 0, 0},   // launch parameters + 0xE8
    {"mcc_iface",        0x01E8CE68, 8, MOD, 0, 1, 0, 0},
    {"session",          0x0E15048, 8, MOD, 0, 1, 0, 0},
    {"s_mode",           0x0000030, 4, SESS, 0, 0, 0, 0},
    {"s_local_obs",      0x0000088, 4, SESS, 0, 0, 0, 0},
    {"s_host_obs",       0x00008C, 4, SESS, 0, 0, 0, 0},
    {"s_machines",       0x00009C, 4, SESS, 0, 0, 0, 0},
    {"s_players",        0x0010D4, 4, SESS, 0, 0, 0, 0},   // membership + 0x104C
    {"s_player_mask",    0x0010D8, 4, SESS, 0, 1, 0, 0},   // membership + 0x1050
    {"s_state",          0x00090A8, 4, SESS, 0, 0, 0, 0},
    {"launch_error",     0x01E8CE9C, 4, MOD, 0, 0, 0, 0},
    {"launch_error_name", 0x01E8CD58, 8, MOD, 0, 0, 0, 0, 1},
    {"s_coop",           0x00495C, 1, SESS, 0, 0, 0, 0},
    // the game's own session record (NOT the network session): [0xE80A78]+8 = mode (1 = campaign),
    // +0x2C8 = "the game came from a Halo 2 lobby" (FUN_1806A6320, see H2_QUIT_TO_LOBBY)
    {"g_mode",           0x00E80A78, 4, MODPTR, 0, 0, 0, 0, 0, 8},
    {"g_lobby_byte",     0x00E80A78, 1, MODPTR, 0, 0, 0, 0, 0, 0x2C8},
    {"s_game_state",     0x004960, 4, SESS, 0, 0, 0, 0},
    {"s_max_machines",   0x004964, 4, SESS, 0, 0, 0, 0},
    {"s_max_players",    0x004968, 4, SESS, 0, 0, 0, 0},
    {"s_campaign_kind",  0x004ACC, 4, SESS, 0, 0, 0, 0},
    {"s_campaign_count", 0x005A70, 1, SESS, 0, 0, 0, 0},
    {"s_campaign_flag",  0x005A71, 1, SESS, 0, 0, 0, 0},
    {"s_obs_param",      0x006BCC, 2, SESS, 0, 0, 0, 0},
    {"s_param_version",  0x004948, 4, SESS, 1, 0, 0, 0},
    {"km_user",          0x015EA17C, 4, MOD, 0, 0, 0, 0},
    {"u0_flags",         0x01877500, 4, MOD, 0, 0, 1, 0},   // bit 3 = user 0 registered
    {"u1_flags",         0x01878850, 4, MOD, 0, 0, 1, 0},
    {"u2_flags",         0x01879BA0, 4, MOD, 0, 0, 1, 0},
    {"u3_flags",         0x0187AEF0, 4, MOD, 0, 0, 1, 0},
    {"u0_slot",          0x01877504, 4, MOD, 0, 0, 0, 0},   // local slot of each user
    {"u1_slot",          0x01878854, 4, MOD, 0, 0, 0, 0},
    {"u2_slot",          0x01879BA4, 4, MOD, 0, 0, 0, 0},
    {"u3_slot",          0x0187AEF4, 4, MOD, 0, 0, 0, 0},
    {"slot0_valid",      0x01882ED8, 1, MOD, 0, 0, 0, 0},
    {"slot1_valid",      0x01882F90, 1, MOD, 0, 0, 0, 0},
    {"slot2_valid",      0x01883048, 1, MOD, 0, 0, 0, 0},
    {"slot3_valid",      0x01883100, 1, MOD, 0, 0, 0, 0},
    // the game itself: [0xE80A20]+8 = local player count, [0xE80A28]+0x3C = player count
    {"g_local_players",  0x00E80A20, 2, MODPTR, 0, 0, 0, 0, 0, 8},
    {"g_players",        0x00E80A28, 4, MODPTR, 0, 0, 0, 0, 0, 0x3C},
};

// halo1.dll globals
static Watch g_h1Watches[] = {
    {"player_count",     0x01B7B910, 2, MOD, 0, 0, 0, 0},
    {"role",             0x01B7B4AC, 4, MOD, 0, 0, 0, 0},
    {"remote_idx",       0x01BE96FC, 4, MOD, 0, 0, 0, 0},
    {"det_seq_next",     0x01B7AA70, 4, MOD, 0, 0, 0, 0},
    {"journal_mode",     0x01B7B630, 1, MOD, 0, 0, 0, 0},
    {"net_state",        0x02E3B460, 4, MOD, 0, 0, 0, 0},
    {"session",          0x02E3B478, 8, MOD, 0, 1, 0, 0},
    {"h_members",        0x0000128, 4, SESS, 0, 0, 0, 0},
    {"journal_enable",   0x02B776F0, 4, MOD, 0, 0, 0, 0},
    {"flag_2DA08E3",     0x02DA08E3, 1, MOD, 0, 0, 0, 0},
    {"det_q_count",      0x01BA39E0, 4, MOD, 1, 0, 0, 0},
    {"det_consumed",     0x01BA39F8, 4, MOD, 1, 0, 0, 0},
    {"journal_next",     0x02B776F4, 4, MOD, 1, 0, 0, 0},
    {"journal_last",     0x02B776F8, 4, MOD, 1, 0, 0, 0},
    {"journal_frame",    0x02B777BC, 4, MOD, 1, 0, 0, 0},
};

static Engine g_engines[] = {
    {"halo2", L"halo2.dll", true, 0x0E15048, g_h2Watches, sizeof(g_h2Watches) / sizeof(g_h2Watches[0]), NULL, false, 0xFFFFFFFF, 0xFFFFFFFF},
    {"halo1", L"halo1.dll", false, 0x2E3B478, g_h1Watches, sizeof(g_h1Watches) / sizeof(g_h1Watches[0]), NULL, false, 0xFFFFFFFF, 0xFFFFFFFF},
};

// ------------------------------------------------------------------ variant B: extra idle local players

enum { FAKE_OFF, FAKE_WAIT, FAKE_BUSY, FAKE_DONE, FAKE_FAILED };

static volatile LONG g_fakeState = FAKE_OFF;

typedef uint64_t (*FnUserActive)(int, uint8_t*);
typedef void* (*FnUserState)(int);
typedef uint64_t (*FnUserXuid)(int, uint64_t*);
typedef int (*FnProfile)(int, void*);
typedef void (*FnFrame)();
typedef void (*FnRefresh)();

static FnUserActive g_origUserActive;
static FnUserXuid g_origUserXuid;
static FnProfile g_origProfile;
static FnFrame g_origSyncFrame;
static volatile LONG64 g_realXuid;      // id of user 0, captured when the engine first asks for it
static volatile LONG64 g_fakeBase;      // the extra users' ids are fakeBase + 0x10 + user

// A game with other machines, by the engine's own rule for a network launch (FUN_180039CE0):
// MCC's interface is there, and this machine did not get the "hosts" flag of the launch
// parameters, or MCC expects two or more players. (A machine that joins never gets a player
// count - it stays 0 - and in the main menu there is no interface at all.) Real players from
// other machines would only be displaced by extra local ones, so the local 4-player mode
// switches itself off in such a game unless h2_fake_network=1 asks to keep them.
static bool NetworkWithOthers() {
    const uint8_t* base = (const uint8_t*)g_engines[0].base;
    uint64_t iface = 0;
    uint32_t flags = Rd32(base + H2_PARAMS_FLAGS);
    if (!Rd(base + H2_MCC_IFACE, &iface, 8) || !iface) return false;
    return !(flags & 8) || Rd32(base + H2_MCC_PLAYER_COUNT) >= 2 || Rd32(base + H2_START_KIND) == 3;
}

static bool FakesOffForNetwork() { return !g_optFakeNetwork && NetworkWithOthers(); }

static bool IsFakeUser(int idx) { return idx >= 1 && idx <= g_optFakePlayers && !FakesOffForNetwork(); }

// The extra users need ids of their own: two local players with the same id are merged into one
// session record by the engine (first run: all extras got MCC's placeholder 0x64656164 'dead').
// The base is chosen once, so an id never changes during a session.
static uint64_t FakeXuid(int k) {
    LONG64 base = InterlockedCompareExchange64(&g_fakeBase, 0, 0);
    if (!base) {
        LONG64 chosen = InterlockedCompareExchange64(&g_realXuid, 0, 0);
        if (!chosen) chosen = 0x485100000000LL;
        base = InterlockedExchange64(&g_fakeBase, chosen);
        if (!base) base = chosen;
    }
    return (uint64_t)base + 0x10 + (uint64_t)k;
}

// FUN_18085F9F0: a user MCC knows (a real second controller) keeps its own id; only the ones MCC
// does not know get an id of their own.
static uint64_t HqUserXuid(int user, uint64_t* out) {
    uint64_t ok = g_origUserXuid(user, out) & 0xFF;
    if (user == 0 && ok && out) {
        LONG64 real = (LONG64)*out;
        InterlockedExchange64(&g_realXuid, real);
        InterlockedCompareExchange64(&g_fakeBase, real, 0);   // only if nobody chose a base yet
    }
    if (ok || !IsFakeUser(user)) return ok;
    if (out) *out = FakeXuid(user);
    return 1;
}

// FUN_1806D10E0: the extra users count as connected pads (not as keyboard+mouse).
static uint64_t HqUserActive(int idx, uint8_t* isKbMouse) {
    if (IsFakeUser(idx)) {
        if (isKbMouse) *isKbMouse = 0;
        return 1;
    }
    return g_origUserActive(idx, isKbMouse) & 0xFF;   // the engine tests AL only
}

// FUN_1806D0C90, reimplemented: callers that just heard "active" dereference the result, so the
// extra users get their (zeroed = no input) state block instead of NULL. Everything else is the
// original logic: NULL when the user is neither connected nor the keyboard+mouse user.
static void* HqUserState(int idx) {
    const uint8_t* base = (const uint8_t*)g_engines[0].base;
    const uint8_t* connected = base + kH2UserBytes;
    int16_t i = (int16_t)idx;
    if (connected[i * 0x40] == 0) {
        int32_t kb = *(const int32_t*)(base + kH2KbUser);
        if (connected[0] || connected[0x40] || connected[0x80] || connected[0xC0]) kb = -1;
        if (i != (int16_t)kb && !IsFakeUser(i)) return NULL;
    }
    return base[kH2SharedState] ? (void*)(base + kH2UserBytes + 0x100)
                                : (void*)(base + kH2UserBytes + 4 + (size_t)i * 0x40);
}

// FUN_18003B4F0: a user MCC knows keeps its own profile; the others get user 0's profile under
// another name. The engine only looks at AL of the result, and the original leaves the rest of
// RAX undefined (`xor al,al` / `mov al,1`), so the answer is always cut to its low byte.
static int HqProfileProvider(int user, void* out) {
    if (!IsFakeUser(user)) return g_origProfile(user, out) & 0xFF;
    int ok = g_origProfile(user, out) & 0xFF;
    if (ok) return ok;
    ok = g_origProfile(0, out) & 0xFF;
    if (ok) {
        wchar_t name[32];
        _snwprintf_s(name, 32, _TRUNCATE, L"HaloQuad-%d", user);
        wcsncpy_s((wchar_t*)((uint8_t*)out + 8), 32, name, _TRUNCATE);
    }
    return ok;
}

// Mode 1: copy slot 0 into the free slots; the engine's per-frame sync turns them into members.
static void FakeFillTable(uint8_t* base, uint64_t realXuid) {
    uint8_t* table = base + kH2SlotTable;
    for (int k = 1; k <= g_optFakePlayers; ++k) {
        int slot = -1;
        for (int s = 0; s < 4; ++s) {
            if (!table[s * 0xB8]) { slot = s; break; }
        }
        if (slot < 0) {
            Log("fake: no free local slot for extra player %d", k);
            return;
        }
        uint8_t entry[0xB8];
        memcpy(entry, table, sizeof(entry));
        uint64_t xuid = realXuid + 0x10 + k;
        memcpy(entry + 1, &xuid, 8);
        *(int32_t*)(entry + 0xC) = slot;
        memset(entry + 0x9C, 0, 0x1C);            // timers and pending flags
        entry[0] = 1;
        memcpy(table + slot * 0xB8, entry, sizeof(entry));
        Log("fake: local slot %d filled from slot 0, xuid %llx", slot, (unsigned long long)xuid);
    }
}

// Runs on the engine thread, inside the per-frame sync hook.
static void FakeTickBody() {
    uint8_t* base = (uint8_t*)g_engines[0].base;
    uint8_t* users = base + kH2UserBlocks;
    if (!(users[0] & 8)) {                        // the real user is not registered yet
        g_fakeState = FAKE_WAIT;
        return;
    }
    if (NetworkWithOthers()) {
        if (!g_optFakeNetwork) {
            Log("fake: off - MCC launched a game with other machines (flags %x, %u players expected)",
                Rd32((const uint8_t*)base + H2_PARAMS_FLAGS), Rd32((const uint8_t*)base + H2_MCC_PLAYER_COUNT));
            g_fakeState = FAKE_DONE;
            return;
        }
        Log("fake: kept on in a network game (h2_fake_network=1) - the stock game never has "
            "two local players online");
    }
    uint64_t realXuid;
    memcpy(&realXuid, users + 8, 8);

    if (g_optFakeMode == 1) {
        FakeFillTable(base, realXuid);
        g_fakeState = FAKE_DONE;
        return;
    }

    bool all = true;
    for (int k = 1; k <= g_optFakePlayers; ++k) {
        if (!(users[k * 0x1350] & 8)) all = false;
    }
    if (!all) {
        // The engine registers its users once, at startup. If that happened before the hooks were
        // in place, ask it to do it again (same thread as the original call).
        FnRefresh refresh;
        memcpy(&refresh, base + kH2RefreshUsersPtr, 8);
        if ((uint8_t*)refresh != base + kH2RefreshUsers) {
            Log("fake: user refresh pointer is %p (expected %p) - not calling it", refresh, base + kH2RefreshUsers);
            g_fakeState = FAKE_FAILED;
            return;
        }
        Log("fake: user 0 is registered, the extra users are not -> engine user refresh");
        refresh();
    }

    // The extra users' ids must be unique from the very first session sync on: a slot whose id
    // equals another slot's is folded into that player's session record and then waits forever.
    // Normally FUN_18085F9F0 (hooked below) already hands out the right id; this only catches the
    // case where the engine registered the users before the hooks were in place.
    for (int k = 1; k <= g_optFakePlayers; ++k) {
        uint8_t* user = users + k * 0x1350;
        int32_t slot = *(int32_t*)(user + 4);
        if (!(users[k * 0x1350] & 8) || slot < 0 || slot > 3) {
            Log("fake: user %d was NOT registered (flags %lx, slot %d)", k, Rd32(user), slot);
            continue;
        }
        uint8_t* entry = base + kH2SlotTable + slot * 0xB8;
        uint64_t before = 0, userXuid = 0, xuid = FakeXuid(k);
        memcpy(&before, entry + 1, 8);
        memcpy(&userXuid, user + 8, 8);
        if (before == xuid && userXuid == xuid) {
            Log("fake: user %d -> local slot %d, xuid %llx", k, slot, (unsigned long long)xuid);
            continue;
        }
        memcpy(entry + 1, &xuid, 8);
        memcpy(user + 8, &xuid, 8);
        memset(entry + 0x9C, 0, 0x1C);             // timers and pending flags: let the slot re-apply
        Log("fake: user %d -> local slot %d, xuid %llx -> %llx (fixed late)", k, slot,
            (unsigned long long)before, (unsigned long long)xuid);
    }
    // A session record the engine may already have created from the placeholder id gets it too.
    uint64_t session = 0;
    Rd(base + g_engines[0].sessionPtr, &session, 8);
    if (session) {
        int32_t machine = 0;
        Rd((const void*)(session + 0x8EC8), &machine, 4);          // index of this machine
        uint32_t mask = Rd32((const void*)(session + 0x10D8));
        for (uint32_t i = 0; i < 16; ++i) {
            if (!(mask & (1u << i))) continue;
            uint8_t* rec = (uint8_t*)(session + 0x10DC + (size_t)i * 0x128);
            int32_t slot = (int32_t)Rd32(rec + 0xC);
            if ((int32_t)Rd32(rec + 8) != machine || slot < 1 || slot > g_optFakePlayers) continue;
            uint64_t before = 0, xuid = FakeXuid(slot);
            memcpy(&before, rec, 8);
            if (before == xuid) continue;
            memcpy(rec, &xuid, 8);
            Log("fake: session player %u (user %d) xuid %llx -> %llx (fixed late)", i, slot,
                (unsigned long long)before, (unsigned long long)xuid);
        }
    }
    Log("fake: done (%d extra local players, mode %d)", g_optFakePlayers, g_optFakeMode);
    g_fakeState = FAKE_DONE;
}

static void FakeTick() {
    if (g_fakeState != FAKE_WAIT) return;
    if (InterlockedCompareExchange(&g_fakeState, FAKE_BUSY, FAKE_WAIT) != FAKE_WAIT) return;
    __try {
        FakeTickBody();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("fake: exception %08lX in the engine user registration - extras left as they are",
            GetExceptionCode());
        g_fakeState = FAKE_FAILED;
    }
}

// FUN_180860A40
static void HqSyncFrame() {
    FakeTick();
    g_origSyncFrame();
}

// Installs one hook of the table; the bytes the file must have at that place come with it.
static bool HookById(Engine& e, H2HookId id, void* hook, void** orig) {
    const H2HookBytes& b = kH2HookBytes[id];
    return HqHookInstall((uint8_t*)e.base + b.rva, b.n, b.bytes, hook, orig, b.what);
}

static void H2InstallFake(Engine& e) {
    bool ok = HookById(e, H2H_USER_ACTIVE, (void*)HqUserActive, (void**)&g_origUserActive);
    ok = HookById(e, H2H_USER_STATE, (void*)HqUserState, NULL) && ok;
    if (g_optFakeMode >= 2) {
        // installed before the profile hook: the engine asks for the id first
        ok = HookById(e, H2H_USER_XUID, (void*)HqUserXuid, (void**)&g_origUserXuid) && ok;
        ok = HookById(e, H2H_PROFILE, (void*)HqProfileProvider, (void**)&g_origProfile) && ok;
    }
    if (!ok) {
        Log("fake: hooks incomplete, the per-frame hook is not installed");
        g_fakeState = FAKE_FAILED;
        return;
    }
    g_fakeState = FAKE_WAIT;
    if (!HookById(e, H2H_SYNC_FRAME, (void*)HqSyncFrame, (void**)&g_origSyncFrame)) {
        g_fakeState = FAKE_FAILED;
    }
}

// ------------------------------------------------------------------ network diagnostics (halo2)
//
// Three kinds of output; every hook calls the original first (or jumps to it) and changes nothing
// it returns.
//   * traffic counters: the engine's session messages by their own names, and the packets that
//     carry them through MCC's transport. The logger thread prints and clears them once a second.
//   * session trace: the calls that can end a session, each with the call stack of its caller
//     (frames as h2+rva inside halo2.dll, mcc+rva inside MCC-Win64-Shipping.exe):
//       link            FUN_1808ABB60, once per frame per link to another machine. A link that goes
//                       down in a game that came from a lobby makes it call the lost callback.
//                       Its fields are logged whenever they change.
//       link close      FUN_1808AB1F0(link, reason): 1 = closed by the engine, 3 = could not be
//                       created, 4 = no keep-alive for 16 s, 6/7 = handshake error, 8 = channel
//                       mismatch, 9/10/11 = protocol flags
//       session lost    the engine's callback FUN_1800399D0(reason), 0xB = link lost: in a game
//                       that came from a lobby it sets launch_error 8 and stops the game
//       game stop/load  FUN_180035030(definition); 0 stops the running game
//       session leave   FUN_180875220(session), when it really leaves
//       event from MCC  FUN_180053FF0(self, code, argument), the engine's interface function [3]
//   * interface log: the calls between the engine and MCC's shell through their interface
//     objects, with their arguments and the caller's stack: MCC's object (the engine calls its
//     vtable slots +0x18 .. +0x2C0) and the engine's two objects (vtables 0xBE3300, 0xBE3480).
// Read the end of a session from its last line upwards: the stacks say which code ended it and why.
// A text that repeats is rate limited (see Trace), so nothing that fires every frame can push the
// interesting lines out of the log. Every hook stands alone: one that does not fit the file only
// loses its own lines.

enum { kMsgKinds = 64, kStackKinds = 7, kEventKeys = 65, kLinkSlots = 16, kVtSlotsMax = 40 };

struct MsgKind {
    uint64_t table;      // the engine's message table the type belongs to
    int32_t type;
    char name[28];       // the engine's own name of the message, e.g. "join-request"
};

static MsgKind g_msgKinds[kMsgKinds];
static volatile LONG g_msgKindCount;             // published entries: filled before the count rises
static volatile LONG g_txMsg[kMsgKinds], g_txBytes[kMsgKinds];
static volatile LONG g_rxMsg[kMsgKinds], g_rxBytes[kMsgKinds];
static volatile LONG g_pktTx, g_pktTxBytes, g_pktTxErr[6];   // by error code -1..-6
static volatile LONG g_pktRx, g_pktRxBytes, g_pktRxErr[6];
static volatile LONG g_mccEvents[64];            // events from MCC, by code
static CRITICAL_SECTION g_netLock, g_traceLock;

// ---- synchronous messages and the fragment channel ------------------------------------------
//
// The game state travels as two "synchronous" messages (the host's update, every machine's actions),
// and only through the message channel of socket 3. A message that does not fit into one datagram
// of that channel (0x4A8 bytes) is dropped there without a word: FUN_1808A0090 returns 0. The same
// message can be sent in 32-byte fragments through the reliable channel of socket 0, and on the
// receiving side its type is only known to the message channel's dispatcher, so the fragment
// dispatcher hands such messages to that one (h2_big_sync). Every step counts; the last second is
// the "halo2 sync" line.
enum {
    SY_SEND, SY_FIT, SY_BIG,                     // message channel: sends, written, too big for one datagram
    SY_BIG_MAX,                                  // the largest refused message, in bits
    SY_REROUTE, SY_REROUTE_NOROOM,               // too big: sent in fragments / not sent (no room in the queue)
    SY_FRAG_BLOCKED,                             // fragment sends that ended with the channel marked "blocked"
    SY_DECODE_FAIL,                              // message decodes that failed
    SY_RECV, SY_RECV_NOFRAME, SY_RECV_REFUSED2, SY_RECV_REFUSED3, SY_RECV_STORED,
                                                // fragment receives: all, no frame number yet, sequence outside the
                                                //   window or no room (2), sequence without a reference (3), stored
    SY_REASM, SY_REASM_OK, SY_REASM_BAD,         // reassemblies: all, a message came out, one failed its check
    SY_WAIT_EMPTY, SY_WAIT_HOLE, SY_WAIT_PART,   // nothing came out: queue empty, a piece missing, message not complete
    SY_RX_UPDATE, SY_RX_ACTIONS, SY_RX_DROP,     // synchronous messages from fragments: handed over / lost
    SY_FRAME_ACK, SY_FRAME_LOST,                 // datagrams of this machine the other one acknowledged / lost
    SY_COUNT
};
static volatile LONG g_syn[SY_COUNT];
static volatile LONG g_txBig[kMsgKinds], g_txBigMax[kMsgKinds];   // refused message channel sends, by kind
static volatile LONG g_encBits;                  // bits of the last encoded message (one network thread)
static volatile LONG g_refused;                  // the last message channel send did not fit
static volatile LONG g_rxpBytes[4], g_rxpMax[4]; // received bytes per socket, largest datagram per socket
static volatile LONG g_pktTxMax, g_pktRxMax;

struct FragView {                                // the receive queue of the last fragment channel looked at
    const void* ch;
    int32_t front, back, have, first;            // lowest and highest sequence, pieces there (first 64), first missing
    uint8_t flag8, flag9;
};
static FragView g_frag;

enum { TR_LINK_CLOSE, TR_LOST, TR_GAME_STOP, TR_GAME_LOAD, TR_LEAVE, TR_MCC_EVENT, TR_PARAMETERS };

// What has been printed of one kind of event.
struct TraceKey {
    char last[48];      // the beginning of the text of the last printed line
    ULONGLONG lastTime;
    LONG quiet;         // calls with the same text since then
    LONG stacks;        // stacks printed since the engine was loaded
    LONG lines;         // lines printed since the engine was loaded
};

static TraceKey g_traceKeys[kStackKinds];
static TraceKey g_linkKeys[2];                   // link requests, links added
static TraceKey g_eventKeys[kEventKeys];         // events from MCC by code, [64] = any other code
static const uint8_t* g_h2End;                   // end of halo2.dll in memory
static const uint8_t* g_mccBase, *g_mccEnd;      // MCC-Win64-Shipping.exe

typedef void (*FnEncode)(uint64_t, void*, int, uint32_t, void*);
typedef uint64_t (*FnDecode)(uint64_t, void*, uint32_t*, int32_t*, void*);
typedef int (*FnPkt)(void*, void*, int, void*);
typedef void (*FnLinkMonitor)(void*);
typedef void (*FnLinkClose)(void*, int);
typedef void (*FnLostCallback)(int);
typedef uint64_t (*FnGameLoad)(void*);
typedef uint64_t (*FnSessionLeave)(void*, int);
typedef uint64_t (*FnMccEvent)(void*, int, void*);
typedef void (*FnPktProcess)(void*, void*);
typedef int (*FnLinkLookup)(void*, int, void*);
typedef uint64_t (*FnChanProcess)(void*, void*, void*, int, int);
typedef uint64_t (*FnChanMsgs)(void*, uint64_t, void*);
typedef uint64_t (*FnChanHeader)(void*);
typedef void (*FnLink2)(void*, void*);
typedef void (*FnLinkCreate)(int, void*, int, void*);
typedef USHORT (WINAPI* FnBackTrace)(ULONG, ULONG, void**, ULONG*);
typedef void (*FnGenericSend)(void*, int, int, int, int, uint32_t, void*);      // FUN_18089C220
typedef char (*FnMsgSend)(void*, void*, int, uint32_t, void*);                  // FUN_1808A0090
typedef int (*FnFragRecv)(void*, int32_t*, void*, void*);                       // FUN_1808A7B00
typedef uint64_t (*FnReassemble)(void*, void*, void*, int, void*);              // FUN_1808A7FC0
typedef void (*FnFrameResult)(void*, int, int);                                 // FUN_1808A79D0
typedef void (*FnFragDispatch)(void*, uint32_t, uint32_t, uint32_t, void*);     // FUN_180880850
typedef void (*FnMsgDispatch)(void*, void*, uint32_t, uint32_t, void*);         // FUN_1808814D0
typedef void (*FnFragSend)(void*, int, uint32_t, void*);                        // FUN_1808A8230
typedef void (*FnMccFlowStop)(void*, int, int32_t*);                            // MCC FUN_140295430
typedef uint32_t (*FnMccDialog)(void*, const void*, const void*, uint64_t, uint64_t, uint64_t);   // MCC FUN_14036F680
typedef void (*FnRecordCreate)(void*, void*);                                     // FUN_1808AA420
typedef unsigned char (*FnSnapshotPush)(void*, void*);                            // FUN_18088E160
typedef void* (*FnEngineAlloc)(size_t);                                           // FUN_1808645E0
typedef void (*FnEngineFree)(void*);                                              // FUN_180864620

static FnEncode g_origEncode;
static FnDecode g_origDecode;
static FnPkt g_origPktSend;
static FnPkt g_origPktRecv;
static FnLinkMonitor g_origLinkMonitor;
static FnLinkClose g_origLinkClose;
static FnLostCallback g_lostOrig;
static FnGameLoad g_origGameLoad;
static FnSessionLeave g_origLeave;
static FnMccEvent g_origMccEvent;
static FnPktProcess g_origPktProcess;
static FnLinkLookup g_origLinkLookup;
static FnChanProcess g_origChanProcess;
static FnChanMsgs g_origChanMsgs;
static FnChanHeader g_origChanHeader;
static FnLink2 g_origLinkRegister;
static FnLinkCreate g_origLinkCreate;
static FnBackTrace g_backTrace;
static FnGenericSend g_origGenericSend;
static FnMsgSend g_origMsgSend;
static FnFragRecv g_origFragRecv;
static FnReassemble g_origReassemble;
static FnFrameResult g_origFrameResult;
static FnFragDispatch g_origFragDispatch;
static FnFragSend g_fragSend;                   // FUN_1808A8230 itself (not hooked)
static FnMccFlowStop g_origMccFlowStop;
static FnMccDialog g_origMccDialog;
static FnRecordCreate g_origRecordCreate;
static FnSnapshotPush g_origSnapshotPush;
static HqSync g_sync;                             // the blocks of players 3..4, by update number
static HqSyncEvents g_events;                     // the events of the last snapshot whose first record was made
static volatile LONG g_syncDumps;                 // refused updates already put into the log since the engine was loaded

#include "hq_h2_contact_glue.h"

static int32_t LaunchState() { return (int32_t)Rd32((const uint8_t*)g_engines[0].base + 0x01E8CE74); }

static int32_t SessionState() {
    uint64_t session = 0;
    if (!Rd((const uint8_t*)g_engines[0].base + g_engines[0].sessionPtr, &session, 8) || !session) return -1;
    return (int32_t)Rd32((const void*)(session + 0x90A8));
}

// Prints an event of the session trace, with the stack that led to it (for the first
// `stackBudget` lines of the kind: the path is the same every time). Repeats are only counted:
// the next printed line says how many were silent (see the rule inside).
static void Trace(TraceKey& key, int stackBudget, const char* fmt, ...) {
    char text[400];
    va_list ap;
    va_start(ap, fmt);
    int w = _vsnprintf_s(text, sizeof(text), _TRUNCATE, fmt, ap);
    va_end(ap);
    if (w < 0) w = (int)strlen(text);
    _snprintf_s(text + w, sizeof(text) - w, _TRUNCATE, " (launch state %d, session state %d)",
                LaunchState(), SessionState());
    EnterCriticalSection(&g_traceLock);
    ULONGLONG now = NowMs();
    // The same text again within 400 ms is one event; any text within 50 ms of the last line is
    // part of the same burst; and no kind of event gets more than 500 lines per engine load.
    bool same = strncmp(key.last, text, sizeof(key.last) - 1) == 0;
    if ((same && now - key.lastTime < 400) || now - key.lastTime < 50 || key.lines >= 500) {
        ++key.quiet;
        LeaveCriticalSection(&g_traceLock);
        return;
    }
    LONG quiet = key.quiet;
    key.quiet = 0;
    key.lastTime = now;
    ++key.lines;
    strncpy_s(key.last, text, _TRUNCATE);
    bool stack = key.stacks < stackBudget;
    if (stack) ++key.stacks;
    LeaveCriticalSection(&g_traceLock);

    char line[1408];
    int used = _snprintf_s(line, sizeof(line), _TRUNCATE, "%s [thread %lx]", text, GetCurrentThreadId());
    if (used < 0) used = (int)strlen(line);
    if (quiet && used > 0) {
        int k = _snprintf_s(line + used, sizeof(line) - used, _TRUNCATE, " (+%ld repeats)", quiet);
        if (k > 0) used += k;
    }
    if (stack) {
        // The frames are return addresses, the instruction after each call; frames outside
        // halo2.dll and MCC's exe (the hooks themselves, the system) are left out.
        void* frames[48];
        USHORT n = g_backTrace ? g_backTrace(1, 48, frames, NULL) : 0;
        for (USHORT i = 0; i < n && used > 0 && (size_t)used + 40 < sizeof(line); ++i) {
            const uint8_t* p = (const uint8_t*)frames[i];
            const char* mod;
            size_t rva;
            if (p >= (const uint8_t*)g_engines[0].base && p < g_h2End) {
                mod = "h2";
                rva = p - (const uint8_t*)g_engines[0].base;
            } else if (g_mccBase && p >= g_mccBase && p < g_mccEnd) {
                mod = "mcc";
                rva = p - g_mccBase;
            } else {
                continue;
            }
            int k = _snprintf_s(line + used, sizeof(line) - used, _TRUNCATE, " %s+%zx", mod, rva);
            if (k < 0) break;
            used += k;
        }
    }
    Log("%s", line);
}

// Fields of a link object (the argument of FUN_1808ABB60): i16 kind @2, index @4, transport
// object @0x10, close reason @0x34 (0 = open), link state @0x38 and sub-state @0x3C, the peer's
// @0x40 and @0x44, index of the connection @0x48 (-1 = none). The link is up when there is a
// connection, both sub-states agree and both states are at least 2 (the engine's own test).
struct LinkView {
    int32_t kind, index, reason, state, sub, peerState, peerSub, conn;
    uint8_t up;
};

static bool ReadLink(const void* link, LinkView& v) {
    uint8_t rec[0x50];
    if (!Rd(link, rec, sizeof(rec))) return false;
    uint64_t transport = 0;
    memcpy(&transport, rec + 0x10, 8);
    v.kind = (int16_t)(rec[2] | (rec[3] << 8));
    memcpy(&v.index, rec + 4, 4);
    memcpy(&v.reason, rec + 0x34, 4);
    memcpy(&v.state, rec + 0x38, 4);
    memcpy(&v.sub, rec + 0x3C, 4);
    memcpy(&v.peerState, rec + 0x40, 4);
    memcpy(&v.peerSub, rec + 0x44, 4);
    memcpy(&v.conn, rec + 0x48, 4);
    v.up = transport != 0 && v.conn != -1 && v.sub == v.peerSub && v.state >= 2 && v.peerState >= 2;
    return true;
}

// Index of (message table, type) in the counters; names a kind when it is first seen.
static int MsgKindSlot(uint64_t table, int32_t type) {
    int n = (int)g_msgKindCount;
    for (int i = 0; i < n; ++i) {
        if (g_msgKinds[i].table == table && g_msgKinds[i].type == type) return i;
    }
    if (n >= kMsgKinds) return -1;
    EnterCriticalSection(&g_netLock);
    n = (int)g_msgKindCount;
    int found = -1;
    for (int i = 0; i < n && found < 0; ++i) {
        if (g_msgKinds[i].table == table && g_msgKinds[i].type == type) found = i;
    }
    if (found < 0 && n < kMsgKinds) {
        MsgKind kind;
        memset(&kind, 0, sizeof(kind));
        kind.table = table;
        kind.type = type;
        // a table entry is 0x40 bytes: valid byte, name pointer at +8
        uint64_t name = 0;
        if (type >= 0 && type < 0x100 &&
            Rd((const void*)(uintptr_t)(table + (uint64_t)type * 0x40 + 8), &name, 8) && name) {
            Rd((const void*)(uintptr_t)name, kind.name, sizeof(kind.name) - 1);
        }
        if (!kind.name[0]) _snprintf_s(kind.name, sizeof(kind.name), _TRUNCATE, "type %x", type);
        kind.name[sizeof(kind.name) - 1] = 0;
        g_msgKinds[n] = kind;
        MemoryBarrier();
        g_msgKindCount = n + 1;
        found = n;
    }
    LeaveCriticalSection(&g_netLock);
    return found;
}

// FUN_1808B2540: writes "type, size, body" into an outgoing packet.
#include "hq_h2_diag_log.h"
#include "hq_h2_pace_glue.h"
static void HqMsgEncode(uint64_t table, void* writer, int type, uint32_t size, void* data) {
    if(type==H2_SYNCHRONOUS_UPDATE) DiagObserve(h2diag::encode,0,data,size);
    int k = MsgKindSlot(table, type);
    if (k >= 0) {
        InterlockedIncrement(&g_txMsg[k]);
        InterlockedAdd(&g_txBytes[k], (LONG)size);
    }
    if (g_optSyncBlocks && data && type == H2_SYNCHRONOUS_UPDATE && size >= 0x108 + 4 * HQ_XB_BLOCK) {
        __try {
            HqSyncTxInject(g_sync, (uint8_t*)data);    // the control state of players 3..4 goes into the message
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            Log("extra: exception %08lX putting the blocks into an update", GetExceptionCode());
        }
    }
    g_origEncode(table, writer, type, size, data);
    // bits written (writer + 0x14): the message channel's refusals are measured with it
    InterlockedExchange(&g_encBits, (LONG)(int32_t)Rd32((const uint8_t*)writer + 0x14));
}

// The first refused updates of a game, as the engine's reader saw them: enough to decode one by
// hand should the guests refuse updates again. Reader: data @0, size in bytes @8, bit @0x14,
// error @0x18 (set when it read past the datagram; clear when the content failed its checks).
static void SyncDumpFail(void* reader, uint32_t type) {
    if (type != H2_SYNCHRONOUS_UPDATE) return;
    if (InterlockedIncrement(&g_syncDumps) > 4) return;
    uint8_t h[0x1C], buf[96];
    memset(h, 0, sizeof(h));
    if (!Rd(reader, h, sizeof(h))) return;
    uint64_t data = 0;
    int32_t size = 0, bit = 0;
    memcpy(&data, h, 8);
    memcpy(&size, h + 8, 4);
    memcpy(&bit, h + 0x14, 4);
    if (size < 0 || size > 0x10000) size = 0;
    uint32_t n = sizeof(buf);
    if ((uint32_t)size < n) n = (uint32_t)size;
    char hex[3 * sizeof(buf) + 1];
    size_t u = 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (!Rd((const void*)(uintptr_t)(data + i), buf + i, 1)) {
            n = i;
            break;
        }
        int w = _snprintf_s(hex + u, sizeof(hex) - u, _TRUNCATE, "%02X", buf[i]);
        if (w > 0) u += (size_t)w;
    }
    hex[u] = 0;
    Log("halo2 sync: update refused: reader error %u, bit %d of %d bytes; the first %lu bytes of its datagram: %s",
        h[0x18], bit, size, (unsigned long)n, hex);
}

// FUN_1808B2460: reads "type, size, body" from a received packet. The callers test AL only.
static uint64_t HqMsgDecode(uint64_t table, void* reader, uint32_t* type, int32_t* size, void* data) {
    uint64_t ok = g_origDecode(table, reader, type, size, data);
    if (!(ok & 0xFF) || !type) {                // both callers ask only after "there is a message": a failure
        InterlockedIncrement(&g_syn[SY_DECODE_FAIL]);
        __try {
            SyncDumpFail(reader, type ? *type : 0x100);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        return ok;
    }
    uint32_t t = *type;
    if(t==H2_SYNCHRONOUS_UPDATE && size && *size>0) DiagObserve(h2diag::decode,0,data,(unsigned)*size);
    if(g_optNetLog && t==0x23 && size && *size==0x1110 && data) {
        uint8_t flags[3]={};
        if(Rd((uint8_t*)data+0x2c,flags,3))
            Log("halo2 parameters-request rx: change=%u stop=%u detail=%u",flags[0],flags[1],flags[2]);
    }
    int k = (t < 0x100) ? MsgKindSlot(table, (int32_t)t) : -1;
    if (k >= 0) {
        InterlockedIncrement(&g_rxMsg[k]);
        InterlockedAdd(&g_rxBytes[k], size ? (LONG)*size : 0);
    }
    if (g_optSyncBlocks && t == H2_SYNCHRONOUS_UPDATE && data && size && *size >= 0x108 + 4 * HQ_XB_BLOCK) {
        __try {
            HqSyncRxSave(g_sync, (const uint8_t*)data);     // keep the control state of players 3..4
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            Log("extra: exception %08lX taking the blocks out of an update", GetExceptionCode());
        }
    }
    return ok;
}

// FUN_1808AA420: the record of a snapshot for one guest (hq_sync.h). Before it runs the blocks of
// players 3..4 are saved under the snapshot's own number (the number every message of it carries
// too), and while the snapshot still owns its event queue, i.e. for the first guest, the events
// are copied; after it a later guest gets a queue of its own, since the snapshot's was handed to
// the first one.
static void HqRecordCreate(void* obs, void* snap) {
    bool act = g_optSyncBlocks && obs && snap;
    uint64_t array = 0;
    int32_t count = 0, number = 0, snapshot = 0;
    uint8_t queue[0x28];
    bool first = false;
    if (act) {
        __try {
            act = Rd((const uint8_t*)obs + H2_OBS_RECORDS, &array, 8) && array &&
                  Rd32((const uint8_t*)obs + H2_OBS_STATE) == 5;      // the conditions of the engine's code
            if (act) {
                count = (int32_t)Rd32((const uint8_t*)array + H2_REC_COUNT);
                number = (int32_t)Rd32((const uint8_t*)array + H2_REC_NEXT_NUMBER);
                act = count >= 0 && count < 256;                       // 256 records of 0x108 bytes
            }
            if (act) {
                snapshot = (int32_t)Rd32((const uint8_t*)snap);
                uint32_t flags = Rd32((const uint8_t*)snap + H2_SNAP_FLAGS);
                uint8_t blocks[HQ_XB_BLOCKS][HQ_XB_BLOCK], have = 0;
                memset(blocks, 0, sizeof(blocks));
                for (int p = 2; p < 2 + HQ_XB_BLOCKS; ++p) {
                    if (!(flags & (1u << p))) continue;
                    if (Rd((const uint8_t*)snap + HQ_XB_SNAP_BLOCKS + (size_t)p * HQ_XB_BLOCK, blocks[p - 2], HQ_XB_BLOCK))
                        have |= (uint8_t)(1u << p);
                }
                HqSyncSave(g_sync, snapshot, HQ_XB_ROLE_TX, blocks, have);
                InterlockedIncrement(&g_sync.c[HQ_XB_SAVE]);
                first = Rd((const uint8_t*)snap + H2_SNAP_QUEUE, queue, sizeof(queue)) && queue[0] != 0;
                if (first) {
                    uint32_t declared;
                    memcpy(&declared, queue + 0xC, 4);
                    int r = HqSyncEventsCopy(g_events, queue, snapshot);
                    if (declared) {                      // a tick with events: worth a line in the counters
                        InterlockedIncrement(&g_sync.c[r == HQ_XB_EV_OK ? HQ_XB_QSAVE : r == HQ_XB_EV_BIG ? HQ_XB_QBIG
                                                                                                         : HQ_XB_QBAD]);
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            act = false;
            Log("extra: exception %08lX before an update record was made", GetExceptionCode());
        }
    }
    g_origRecordCreate(obs, snap);
    if (!act || first) return;
    __try {
        uint8_t* rec = (uint8_t*)(uintptr_t)(array + 0x18 + (size_t)count * H2_RECORD_SIZE);
        if (Rd32((const uint8_t*)array + H2_REC_COUNT) != (uint32_t)(count + 1) || (int32_t)Rd32(rec + 4) != number) return;
        uint8_t* qh = rec + H2_RECORD_QUEUE;
        if (!Rd32(qh + 0xC)) return;                 // no events in this tick
        memset(qh + 0xC, 0, 8);                      // an empty queue for the encoder until the copy is in
        if (!HqSyncEventsFor(g_events, snapshot)) {
            memset(qh, 0, 0x28);                     // no copy left: an empty queue keeps the message decodable
            InterlockedIncrement(&g_sync.c[HQ_XB_QLOST]);
            return;
        }
        if (!HqSyncRebuildQueue(g_sync, qh, g_events)) {
            memset(qh, 0, 0x28);
            InterlockedIncrement(&g_sync.c[HQ_XB_QALLOC]);
            return;
        }
        InterlockedIncrement(&g_sync.c[HQ_XB_QREBUILD]);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("extra: exception %08lX after an update record was made", GetExceptionCode());
    }
}

// A guest keeps the blocks it got; the host has none to put back (its snapshots carry them already),
// so its pushes are left alone and not counted as misses.
static bool GameJoiner() { return !(Rd32((const uint8_t*)g_engines[0].base + H2_PARAMS_FLAGS) & 8); }

// FUN_18088E160: a snapshot enters the list the ticks of this machine are made from. A guest's
// snapshots are its records of the updates, without the blocks of players 3..4: they go back in.
static unsigned char HqSnapshotPush(void* session, void* snap) {
    if (g_optSyncBlocks && snap && GameJoiner()) {
        __try {
            HqSyncRxInject(g_sync, (uint8_t*)snap);
            H2ContactPush(*(uint32_t*)snap);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            Log("extra: exception %08lX putting the blocks into a snapshot", GetExceptionCode());
        }
    }
    DiagObserve(h2diag::push,0,snap,4);
    return g_origSnapshotPush(session, snap);
}

// FUN_1808B2030: one packet to MCC's transport; returns the bytes sent or an error code < 0.
static void HqPktSend(void* sock, void* data, int size, void* addr) {
    int r = g_origPktSend(sock, data, size, addr);
    if (r > 0) {
        InterlockedIncrement(&g_pktTx);
        InterlockedAdd(&g_pktTxBytes, r);
        for (LONG m = InterlockedCompareExchange(&g_pktTxMax, 0, 0); r > m; m = InterlockedCompareExchange(&g_pktTxMax, 0, 0)) {
            InterlockedCompareExchange(&g_pktTxMax, (LONG)r, m);
        }
    } else if (r < 0 && r >= -6) {
        InterlockedIncrement(&g_pktTxErr[-1 - r]);
    }
}

// FUN_1808B1CF0: polls MCC's transport; returns the bytes received, 0 when there is nothing.
static int HqPktRecv(void* sock, void* buf, int max, void* addr) {
    int r = g_origPktRecv(sock, buf, max, addr);
    if (r > 0) {
        InterlockedIncrement(&g_pktRx);
        InterlockedAdd(&g_pktRxBytes, r);
        for (LONG m = InterlockedCompareExchange(&g_pktRxMax, 0, 0); r > m; m = InterlockedCompareExchange(&g_pktRxMax, 0, 0)) {
            InterlockedCompareExchange(&g_pktRxMax, (LONG)r, m);
        }
    } else if (r < 0 && r >= -6) {
        InterlockedIncrement(&g_pktRxErr[-1 - r]);
    }
    return r;
}

// ---- receive path: where a datagram of the other machine gets lost --------------------------
//
// FUN_18087F360 polls the sockets and hands every datagram to FUN_18087F4B0. That finds the link
// the datagram came from by its address (FUN_18087F100; the transport manager keeps i32 count
// @0x38 and entries of 0x28 bytes @0x40: i32 connection index, -1 = none, then the address), and
// the connection of the link reads the payload channel by channel (FUN_1808A1070, FUN_18089FE90;
// FUN_18089FE00 compares the channel's signature first). Every step counts; the last second is
// one "halo2 rxpath" line.

enum {
    RXP_PK, RXP_T0, RXP_T1, RXP_T2, RXP_T3, RXP_TOTHER, RXP_EMPTY, RXP_PART2, RXP_PART3,
    RXP_LOOKUP, RXP_FOUND, RXP_NOTFOUND, RXP_NOCONN, RXP_CHAN, RXP_NOSET, RXP_CH, RXP_HDR_OK, RXP_HDR_BAD,
    RXP_COUNT
};
static volatile LONG g_rxp[RXP_COUNT];
static volatile LONG g_lookupIdx[16];      // link lookups by link index
static void* g_mgr;                        // the transport manager
static uint64_t g_mgrAddr[4];              // address of the last datagram that no link was found for

struct ConnView {                          // the last connection whose payload was read
    const void* conn;
    uint32_t flags, own, hasSet, setFlag;  // flags @0x84, own channels @0x38, @0x31, set @0x70 -> byte @0x61
    uint64_t set;
};
static ConnView g_lastConn;

// FUN_18087F4B0. Packet: i32 socket @0 (the datagram came from), size @0x20, data @0x24, size of
// the second part @0x624 and of the third @0xC28.
static void HqPktProcess(void* mgr, void* packet) {
    const uint8_t* p = (const uint8_t*)packet;
    g_mgr = mgr;
    int32_t t = (int32_t)Rd32(p);
    InterlockedIncrement(&g_rxp[RXP_PK]);
    InterlockedIncrement(&g_rxp[(t >= 0 && t <= 3) ? RXP_T0 + t : RXP_TOTHER]);
    int32_t size = (int32_t)Rd32(p + 0x20);
    if (size <= 0) {
        InterlockedIncrement(&g_rxp[RXP_EMPTY]);
    } else if (t >= 0 && t <= 3) {
        InterlockedAdd(&g_rxpBytes[t], size);
        for (LONG m = InterlockedCompareExchange(&g_rxpMax[t], 0, 0); size > m;
             m = InterlockedCompareExchange(&g_rxpMax[t], 0, 0)) {
            InterlockedCompareExchange(&g_rxpMax[t], (LONG)size, m);
        }
    }
    if ((int32_t)Rd32(p + 0x624) > 0) InterlockedIncrement(&g_rxp[RXP_PART2]);
    if ((int32_t)Rd32(p + 0xC28) > 0) InterlockedIncrement(&g_rxp[RXP_PART3]);
    g_origPktProcess(mgr, packet);
}

// FUN_18087F100: the link a datagram came from, or -1.
static int HqLinkLookup(void* mgr, int type, void* addr) {
    int r = g_origLinkLookup(mgr, type, addr);
    InterlockedIncrement(&g_rxp[RXP_LOOKUP]);
    if (r < 0) {
        InterlockedIncrement(&g_rxp[RXP_NOTFOUND]);
        Rd(addr, g_mgrAddr, sizeof(g_mgrAddr));
    } else {
        InterlockedIncrement(&g_rxp[RXP_FOUND]);
        if (r < 16) InterlockedIncrement(&g_lookupIdx[r]);
        if ((int32_t)Rd32((const uint8_t*)mgr + 0x40 + (size_t)r * 0x28) == -1) {
            InterlockedIncrement(&g_rxp[RXP_NOCONN]);
        }
    }
    return r;
}

// FUN_1808A1070: the payload of a datagram on one connection.
static uint64_t HqChanProcess(void* conn, void* reader, void* reader2, int size, int flag) {
    InterlockedIncrement(&g_rxp[RXP_CHAN]);
    uint8_t rec[0x98];                           // flags @0x84 and channel set @0x70 are read up to 0x98
    if (Rd(conn, rec, sizeof(rec))) {
        ConnView v;
        memset(&v, 0, sizeof(v));
        v.conn = conn;
        memcpy(&v.own, rec + 0x38, 4);
        v.hasSet = rec[0x31];
        memcpy(&v.flags, rec + 0x84, 4);
        memcpy(&v.set, rec + 0x70, 8);
        uint8_t setFlag = 0;
        if (v.set) Rd((const void*)(uintptr_t)(v.set + 0x61), &setFlag, 1);
        v.setFlag = setFlag;
        g_lastConn = v;                         // read by the worker thread without a lock: a torn copy only spoils a log line
        if (!v.set || !v.setFlag) InterlockedIncrement(&g_rxp[RXP_NOSET]);
    } else {
        InterlockedIncrement(&g_rxp[RXP_NOSET]);
    }
    return g_origChanProcess(conn, reader, reader2, size, flag);
}

// FUN_18089FE90: the messages of one channel.
static uint64_t HqChanMsgs(void* channel, uint64_t arg, void* reader) {
    InterlockedIncrement(&g_rxp[RXP_CH]);
    return g_origChanMsgs(channel, arg, reader);
}

// FUN_18089FE00: the channel's signature check (the callers test AL only).
static uint64_t HqChanHeader(void* reader) {
    uint64_t r = g_origChanHeader(reader);
    InterlockedIncrement(&g_rxp[(r & 0xFF) ? RXP_HDR_OK : RXP_HDR_BAD]);
    return r;
}

// ---- synchronous messages: the message channel (socket 3) and the fragments (socket 0) -----------
//
// Channel object of a connection (0x5078 bytes): flags @8 and @9, both set = "blocked"; send queue
// @0x20 (i32 capacity @+4, highest sequence @+8, lowest @+0xC; entries of 0x18 bytes @0x48: byte 0
// bit 2 = to be sent again); receive queue @0x3048 (same header; entries of 0x10 bytes @0x3070:
// byte 0 bit 0 = the piece is there, bit 1 = it completes the message). The index of a sequence
// number is (number - lowest - 1) modulo the capacity.

// The fragment channel of a connection record (0x148 bytes: i32 fragment channel @0x24), if any.
static const uint8_t* FragChannel(const uint8_t* base, const uint8_t* conn) {
    int32_t frag = (int32_t)Rd32(conn + 0x24);
    uint64_t pool = 0;
    if (frag < 0 || frag > 15 || !Rd(base + H2_FRAG_CHANNELS_PTR, &pool, 8) || !pool) return NULL;
    return (const uint8_t*)(uintptr_t)(pool + (size_t)frag * 0x5078);
}

// Why the reassembler had nothing: the queue is empty, a piece is missing, or the message at the
// head is not complete. The queue is remembered for the log line.
enum { FRAG_EMPTY, FRAG_HOLE, FRAG_PART };
static int FragWait(const uint8_t* ch) {
    const uint8_t* q = ch + 0x3048;
    uint32_t cap = Rd32(q + 4), back = Rd32(q + 8), front = Rd32(q + 0xC);
    uint8_t flags[2] = {0, 0};
    Rd(ch + 8, flags, 2);
    FragView v;
    memset(&v, 0, sizeof(v));
    v.ch = ch;
    v.front = (int32_t)front;
    v.back = (int32_t)back;
    v.flag8 = flags[0];
    v.flag9 = flags[1];
    int wait = FRAG_EMPTY;
    if (cap > 0 && cap <= 4096 && back - front > 0 && back - front <= 0x100000) {
        wait = FRAG_PART;
        v.first = -1;
        uint32_t n = back - front;
        if (n > 64) n = 64;
        for (uint32_t i = 1; i <= n; ++i) {
            uint32_t there = Rd32(ch + 0x3070 + (size_t)(((front + i) - front - 1) % cap) * 0x10);
            if (!(there & 1)) {
                wait = FRAG_HOLE;
                if (v.first < 0) v.first = (int32_t)(front + i);
            } else {
                ++v.have;
            }
        }
    }
    g_frag = v;
    return wait;
}

struct FragTx {                                  // the send queue of the last fragment channel sent through
    const void* ch;
    int32_t used, cap, again;
};
static FragTx g_fragTx;

static void FragSent(const uint8_t* base, const uint8_t* conn) {
    const uint8_t* ch = FragChannel(base, conn);
    if (!ch) return;
    uint8_t flags[2] = {0, 0};
    Rd(ch + 8, flags, 2);
    if (flags[0] && flags[1]) InterlockedIncrement(&g_syn[SY_FRAG_BLOCKED]);
    static volatile LONG tick;                   // the picture for the log line, taken now and then
    if ((InterlockedIncrement(&tick) & 0x3F) != 0) return;
    uint32_t cap = Rd32(ch + 0x24), back = Rd32(ch + 0x28), front = Rd32(ch + 0x2C);
    FragTx v;
    memset(&v, 0, sizeof(v));
    v.ch = ch;
    v.cap = (int32_t)cap;
    v.used = (int32_t)(back - front);
    if (cap > 0 && cap <= 4096 && back - front > 0 && back - front <= 0x100000) {
        uint32_t n = back - front;
        if (n > 512) n = 512;
        for (uint32_t i = 1; i <= n; ++i) {
            if (Rd32(ch + 0x48 + (size_t)(((front + i) - front - 1) % cap) * 0x18) & 4) ++v.again;
        }
    }
    g_fragTx = v;
}

// FUN_18089C220: every message the session sends to one observer. Not guaranteed goes to the
// fragment channel at once; guaranteed goes to the message channel, where a message that does not
// fit into one datagram is lost (HqMsgSend sees it). The synchronous messages are then sent in
// fragments instead, if their queue has room for the whole message - a message cut short would
// leave the other machine waiting for a piece that never comes.
static void HqGenericSend(void* session, int channel, int observer, int guaranteed, int type, uint32_t size, void* data) {
    // Keep diagnostics before filtering to compare requested and forwarded counts.
    if(type==H2_SYNCHRONOUS_UPDATE) DiagObserve(-1,observer,data,size);
    if(guaranteed && PaceSkip(session,observer,type,size,data)) return;
    if (data && type==0x23 && size==0x1110 && g_optNetLog) {
        uint8_t flags[3]={};
        if(Rd((uint8_t*)data+0x2c,flags,3))
            Trace(g_traceKeys[TR_PARAMETERS], 12, "halo2 parameters-request tx: change=%u stop=%u detail=%u",
                flags[0],flags[1],flags[2]);
    }
    if (g_reloading && data && type==0x29 && size==8) {
        int phase[2];
        if (Rd(data,phase,8) && OldViewReset(true,
            _ReturnAddress()==(uint8_t*)g_engines[0].base+0x8aa081,
            channel,guaranteed,type,size,phase[0],phase[1])) {
            Log("halo2 transition: omitted old view reset observer=%d",observer);
            return;
        }
    }
    if(!g_optBigSync) {
        g_origGenericSend(session,channel,observer,guaranteed,type,size,data);
        return;
    }
    InterlockedExchange(&g_refused, 0);
    g_origGenericSend(session, channel, observer, guaranteed, type, size, data);
    const uint8_t* base = (const uint8_t*)g_engines[0].base;
    uint8_t* conn = NULL;
    uint64_t records = 0;
    int32_t index = -1;
    if (observer >= 0 && observer < 0x400 && Rd(base + H2_CONN_RECORDS_PTR, &records, 8) && records &&
        Rd((const uint8_t*)session + (size_t)observer * H2_OBSERVER_SIZE + 0xAC, &index, 4) && index >= 0 && index < 16) {
        conn = (uint8_t*)(uintptr_t)(records + (size_t)index * 0x148);
    }
    if (!guaranteed) {
        if (conn) FragSent(base, conn);
        return;
    }
    if (!InterlockedExchange(&g_refused, 0) || !conn) return;
    if (!g_optBigSync || (type != H2_SYNCHRONOUS_UPDATE && type != H2_SYNCHRONOUS_ACTIONS) ||
        (int32_t)Rd32(conn + 0x90) <= 2) {
        return;                                 // as without h2_big_sync: the message is lost
    }
    const uint8_t* ch = FragChannel(base, conn);
    if (!ch) return;
    uint8_t flags[2] = {0, 0};
    Rd(ch + 8, flags, 2);
    uint32_t cap = Rd32(ch + 0x24), back = Rd32(ch + 0x28), front = Rd32(ch + 0x2C);
    uint32_t need = size / 32 + 2;              // one piece per 256 bits, with room to spare
    if ((flags[0] && flags[1]) || cap == 0 || cap > 4096 || back - front + need > cap) {
        InterlockedIncrement(&g_syn[SY_REROUTE_NOROOM]);
        return;
    }
    g_fragSend((void*)ch, type, size, data);
    InterlockedIncrement(&g_syn[SY_REROUTE]);
}

// FUN_1808A0090: one message into the datagrams of the message channel; 0 = it does not fit.
static char HqMsgSend(void* ch, void* addr, int type, uint32_t size, void* data) {
    char r = g_origMsgSend(ch, addr, type, size, data);
    InterlockedIncrement(&g_syn[SY_SEND]);
    if (r) {
        InterlockedIncrement(&g_syn[SY_FIT]);
        return r;
    }
    uint64_t table = 0;
    Rd((const uint8_t*)ch + 0x18, &table, 8);
    int k = table ? MsgKindSlot(table, type) : -1;
    if (k >= 0) {
        InterlockedIncrement(&g_txBig[k]);
        LONG bits = InterlockedCompareExchange(&g_encBits, 0, 0);
        if (bits > InterlockedCompareExchange(&g_txBigMax[k], 0, 0)) InterlockedExchange(&g_txBigMax[k], bits);
    }
    LONG bits = InterlockedCompareExchange(&g_encBits, 0, 0);
    if (bits > InterlockedCompareExchange(&g_syn[SY_BIG_MAX], 0, 0)) InterlockedExchange(&g_syn[SY_BIG_MAX], bits);
    InterlockedIncrement(&g_syn[SY_BIG]);
    InterlockedExchange(&g_refused, 1);
    return r;
}

// FUN_1808A7B00: the fragments of one datagram; 2 or 3 when it is refused.
static int HqFragRecv(void* ch, int32_t* frame, void* reader, void* reader2) {
    const uint8_t* c = (const uint8_t*)ch;
    int32_t before = (int32_t)Rd32(c + 0x5074);
    bool noFrame = frame && (int32_t)Rd32(frame) == -1;
    int r = g_origFragRecv(ch, frame, reader, reader2);
    InterlockedIncrement(&g_syn[SY_RECV]);
    if (noFrame) InterlockedIncrement(&g_syn[SY_RECV_NOFRAME]);
    if (r == 2) InterlockedIncrement(&g_syn[SY_RECV_REFUSED2]);
    if (r == 3) InterlockedIncrement(&g_syn[SY_RECV_REFUSED3]);
    if ((int32_t)Rd32(c + 0x5074) > before) InterlockedIncrement(&g_syn[SY_RECV_STORED]);
    return r;
}

// FUN_1808A7FC0: the next whole message of the receive queue. One that fails its check leaves
// the channel's flag 9 set.
static uint64_t HqReassemble(void* ch, void* type, void* size, int max, void* data) {
    const uint8_t* c = (const uint8_t*)ch;
    uint8_t before[2] = {0, 0}, after[2] = {0, 0};
    Rd(c + 8, before, 2);
    uint64_t r = g_origReassemble(ch, type, size, max, data);
    InterlockedIncrement(&g_syn[SY_REASM]);
    if (r & 0xFF) {
        InterlockedIncrement(&g_syn[SY_REASM_OK]);
    } else {
        Rd(c + 8, after, 2);
        if (!before[1] && after[1]) {
            InterlockedIncrement(&g_syn[SY_REASM_BAD]);
        } else {
            int wait = FragWait(c);
            InterlockedIncrement(&g_syn[wait == FRAG_HOLE ? SY_WAIT_HOLE : wait == FRAG_PART ? SY_WAIT_PART : SY_WAIT_EMPTY]);
        }
    }
    return r;
}

// FUN_1808A79D0: the other machine's verdict on a datagram of this one.
static void HqFrameResult(void* ch, int frame, int received) {
    g_origFrameResult(ch, frame, received);
    InterlockedIncrement(&g_syn[received ? SY_FRAME_ACK : SY_FRAME_LOST]);
}

// The address under which the transport knows a connection: its entry in the manager's table
// (0x28 bytes each @0x40: i32 connection, address @0x10), else the one its record sends to.
static bool PeerAddress(const uint8_t* base, uint32_t index, uint8_t* addr) {
    uint64_t channel = 0, ctx = 0, manager = 0, records = 0;
    if (Rd(base + H2_MSG_CHANNEL_PTR, &channel, 8) && channel &&
        Rd((const void*)(uintptr_t)(channel + 0x20), &ctx, 8) && ctx &&
        Rd((const void*)(uintptr_t)(ctx + 8), &manager, 8) && manager) {
        int32_t n = (int32_t)Rd32((const void*)(uintptr_t)(manager + 0x38));
        for (int32_t i = 0; i < n && i < 16; ++i) {
            uint8_t entry[0x28];
            if (!Rd((const void*)(uintptr_t)(manager + 0x40 + (size_t)i * 0x28), entry, sizeof(entry))) continue;
            int32_t conn = 0;
            memcpy(&conn, entry, 4);
            if (conn == (int32_t)index) {
                memcpy(addr, entry + 0x10, 24);
                return true;
            }
        }
    }
    return index < 16 && Rd(base + H2_CONN_RECORDS_PTR, &records, 8) && records &&
           Rd((const void*)(uintptr_t)(records + (size_t)index * 0x148 + 0xB0), addr, 24);
}

// FUN_180880850: a whole message from the fragments. The synchronous types are not in its switch:
// they only exist for the message channel's dispatcher, so they go there.
static void HqFragDispatch(void* handler, uint32_t index, uint32_t type, uint32_t size, void* data) {
    if (data && g_optBigSync && (type == H2_SYNCHRONOUS_UPDATE || type == H2_SYNCHRONOUS_ACTIONS)) {
        const uint8_t* base = (const uint8_t*)g_engines[0].base;
        uint64_t channel = 0, ctx = 0;
        uint8_t addr[24];
        if (Rd(base + H2_MSG_CHANNEL_PTR, &channel, 8) && channel &&
            Rd((const void*)(uintptr_t)(channel + 0x20), &ctx, 8) && ctx && PeerAddress(base, index, addr)) {
            ((FnMsgDispatch)(base + H2_FN_MSG_DISPATCH))((void*)(uintptr_t)ctx, addr, type, size, data);
            InterlockedIncrement(&g_syn[type == H2_SYNCHRONOUS_UPDATE ? SY_RX_UPDATE : SY_RX_ACTIONS]);
            return;
        }
        InterlockedIncrement(&g_syn[SY_RX_DROP]);
    }
    g_origFragDispatch(handler, index, type, size, data);
}

// The network session of the engine, when there is one.
static uint64_t NetSession() {
    uint64_t session = 0;
    const uint8_t* base = (const uint8_t*)g_engines[0].base;
    if (base) Rd(base + H2_NET_SESSION, &session, 8);
    return session;
}

static bool HasLinkToMachine(int machine) {
    uint64_t session = NetSession();
    if (!session) return false;
    uint8_t s[0xD8];
    if (!Rd((const void*)(uintptr_t)session, s, sizeof(s))) return false;
    int32_t n = 0;
    memcpy(&n, s + 0x50, 4);
    if (n < 0 || n > 16) return false;
    for (int i = 0; i < n; ++i) {
        uint64_t link = 0;
        memcpy(&link, s + 0x58 + (size_t)i * 8, 8);
        if (link && (int32_t)Rd32((const void*)(uintptr_t)(link + 0x30)) == machine) return true;
    }
    return false;
}

// FUN_180865830: the engine asks for a link to a machine (kind 1 = to the host, 2 = to a joiner).
static void HqLinkCreate(int kind, void* addr, int machine, void* arg) {
    uint64_t a0 = 0;
    Rd(addr, &a0, 8);
    const uint8_t* base = (const uint8_t*)g_engines[0].base;
    bool joiner = base && !(Rd32(base + H2_PARAMS_FLAGS) & 8);
    if (g_optOneLink && joiner && machine >= 0 && HasLinkToMachine(machine)) {
        Trace(g_linkKeys[0], 12, "halo2 link refused (h2_one_link=1): kind %d, machine %d, address %llx, argument %p",
              kind, machine, (unsigned long long)a0, arg);
        return;
    }
    Trace(g_linkKeys[0], 12, "halo2 link requested: kind %d, machine %d, address %llx, argument %p",
          kind, machine, (unsigned long long)a0, arg);
    g_origLinkCreate(kind, addr, machine, arg);
}

// FUN_1808A9DF0: the link is in the session from now on. Link: i16 kind @2, session @0x10, index
// @0x18, machine @0x30, connection @0x48.
static void HqLinkRegister(void* link, void* session) {
    uint8_t rec[0x50];
    if (link && Rd(link, rec, sizeof(rec))) {
        int16_t kind = (int16_t)(rec[2] | (rec[3] << 8));
        int32_t machine = 0, conn = 0;
        memcpy(&machine, rec + 0x30, 4);
        memcpy(&conn, rec + 0x48, 4);
        Trace(g_linkKeys[1], 12, "halo2 link added: link %p, kind %d, machine %d, connection %d",
              link, kind, machine, conn);
    }
    g_origLinkRegister(link, session);
}

struct LinkSlot {
    const void* link;
    uint32_t sig;
    uint32_t logs;
    uint8_t seen;
};

static LinkSlot g_linkSlots[kLinkSlots];

// FUN_1808ABB60: the engine's per-frame look at a link. Its fields are logged whenever they
// change, before the engine's own look (a link that just went down makes it call the lost
// callback, which then follows in the log).
static void HqLinkMonitor(void* link) {
    AcquireSRWLockExclusive(&g_diagLock);
    ++g_diag.links;
    ReleaseSRWLockExclusive(&g_diagLock);
    LinkView v;
    bool known = ReadLink(link, v);
    uint32_t sig = 0;
    LinkSlot* s = NULL;
    bool print = false;
    if (known) {
        const int32_t fields[8] = {v.kind, v.index, v.reason, v.state, v.sub, v.peerState, v.peerSub, v.conn};
        sig = 0xCBF29CE4u;
        for (int f = 0; f < 8; ++f) sig = (sig ^ (uint32_t)fields[f]) * 0x01000193u;
        sig = (sig << 1) | v.up;
        EnterCriticalSection(&g_traceLock);
        for (int i = 0; i < kLinkSlots && !s; ++i) {
            if (g_linkSlots[i].seen && g_linkSlots[i].link == link) s = &g_linkSlots[i];
        }
        for (int i = 0; i < kLinkSlots && !s; ++i) {
            if (!g_linkSlots[i].seen) {
                s = &g_linkSlots[i];
                s->seen = 1;
                s->link = link;
                s->sig = sig ^ 0xFFFFFFFFu;
                s->logs = 0;
            }
        }
        if (s && s->sig != sig && s->logs < 400) {
            s->sig = sig;
            ++s->logs;
            print = true;
        }
        LeaveCriticalSection(&g_traceLock);
    }
    if (print) {
        Log("halo2 link %d (kind %d): %s, close reason %d, state %d.%d, peer %d.%d, connection %d",
            v.index, v.kind, v.up ? "up" : "down", v.reason, v.state, v.sub, v.peerState, v.peerSub,
            v.conn);
    }
    g_origLinkMonitor(link);
}

// FUN_1808AB1F0: the first close of a link keeps its reason; later ones change nothing.
static void HqLinkClose(void* link, int reason) {
    LinkView v;
    if (ReadLink(link, v) && v.reason == 0) {
        Trace(g_traceKeys[TR_LINK_CLOSE], 12, "halo2 link %d (kind %d) closed: reason %d", v.index, v.kind, reason);
    }
    g_origLinkClose(link, reason);
}

// The engine's "network session lost" callback. Its callers: the link monitor when a link goes
// down, and the menu's leave handlers when the session is already gone.
static void HqLostCallback(int reason) {
    uint64_t session=0;
    uint8_t stop[2]={};
    if(reason==11 && Rd((const uint8_t*)g_engines[0].base+g_engines[0].sessionPtr,&session,8) &&
        session && Rd((const void*)(session+0x499a),stop,sizeof(stop)))
        Log("halo2 loss: parameters stop=%u detail=%u reload=%d",stop[0],stop[1],(int)g_reloading);
    Trace(g_traceKeys[TR_LOST], 24, "halo2 session lost callback: reason %d", reason);
    g_lostOrig(reason);
}

// FUN_180035030: loads the game described by `definition` (0 = stops the running game). The
// callers test AL of the result; the rest of RAX is passed on untouched.
#include "hq_h2_armory.h"
static uint64_t HqGameLoad(void* def) {
    H2ContactReset();
    PaceReset();
    if(g_optNetLog) DiagReset();
    int32_t type = -1;
    if (def) Rd(def, &type, 4);
    if (!def) Trace(g_traceKeys[TR_GAME_STOP], 24, "halo2 game stop");
    else Trace(g_traceKeys[TR_GAME_LOAD], 24, "halo2 game load: type %d", type);
    const bool saved=g_reloading;
    g_reloading = g_transition && type==1 && g_campaignPlayers>=3 && g_campaignPlayers<=4 && SessionState()==5;
    if(g_reloading) Log("halo2 transition: campaign reload players=%d",g_campaignPlayers);
    uint64_t result;
    __try { result=g_origGameLoad(def); }
    __finally { g_reloading=saved; }
    g_campaignPlayers=0;
    if ((g_optArmory || g_transition || g_contactReady || g_retryMs || g_actionMs) && type == 1 && (result & 255)) {
        const uint8_t* base = (const uint8_t*)g_engines[0].base;
        int count = -1, session = SessionState();
        uint32_t fingerprint = 0;
        uintptr_t players = 0;
        uint32_t total = 0;
        if (Rd(base + kH2GamePlayers, &players, sizeof(players)) && players &&
            Rd32((void*)(players+0x24)) == 0x224) total = Rd32((void*)(players+0x3c));
        if(session==5 && total<=4) g_campaignPlayers=(int)total;
        H2ContactStart(session,total);
        if(total>=2 && total<=4 && (session==5 || session==3)) {
            PaceReset(session==5 ? 1 : 2);
            Log("halo2 pace: role=%s players=%u retry_ms=%u action_ms=%u Ctrl+F10 local bypass",
                session==5?"host":"client",total,g_retryMs,g_actionMs);
        }
        if(!g_optArmory) return result;
        const char* status = hq_armory::Load(base, (size_t)(g_h2End-base), session, total, count, fingerprint, g_timed);
        Log("halo2 armory: %s session=%d players=%u nodes=%d fingerprint=%08x", status, session, total, count, fingerprint);
    }
    return result;
}

// FUN_180875220: the engine leaves its network session. It returns at once in the states in
// which there is nothing to leave (and the menus call it all the time), so only a call that
// really does something is traced. A caller that passes no flag leaves whatever is in EDX there.
static uint64_t HqSessionLeave(void* session, int flag) {
    int32_t state = -1;
    uint8_t busy = 1, leaving = 1;
    if (session) {
        Rd((const uint8_t*)session + 0x90A8, &state, 4);
        Rd((const uint8_t*)session + 0x80, &busy, 1);
        Rd((const uint8_t*)session + 0x90B0, &leaving, 1);
    }
    bool acts = state != 0 && state != 2 && state != 4 && state != 6 && !busy &&
                !(leaving && (state == 7 || state == 8));
    if (acts) Trace(g_traceKeys[TR_LEAVE], 16, "halo2 session leave (state %d, flag %d)", state, flag);
    return g_origLeave(session, flag);
}

// FUN_180053FF0: what MCC tells the engine through interface function [3]. Codes from 0x10 on
// come with a pointer to a structure; its first 16 bytes are logged.
static uint64_t HqMccEvent(void* self, int code, void* arg) {
    uint32_t d[4] = {0, 0, 0, 0};
    if (arg) Rd(arg, d, sizeof(d));
    if (code >= 0 && code < 64) InterlockedIncrement(&g_mccEvents[code]);
    Trace(g_eventKeys[(code >= 0 && code < 64) ? code : 64], 6,
          "halo2 event from MCC: code %x, argument %p [%x %x %x %x]", code, arg, d[0], d[1], d[2], d[3]);
    return g_origMccEvent(self, code, arg);
}

// ---- MCC's shell ------------------------------------------------------------------------------
//
// The shell's functions are in MCC-Win64-Shipping.exe (ASLR: its base is looked up at the start).
// The hooks and the three bytes are put in place once, shortly after the start, by the worker thread.

// The text a dialog shows: a string key ("$DIALOG_..."), narrow or wide.
static void TextAt(const void* p, char* out, size_t cch) {
    uint8_t raw[128];
    out[0] = 0;
    if (!p || cch < 2 || !Rd(p, raw, sizeof(raw))) return;
    raw[sizeof(raw) - 1] = 0;
    raw[sizeof(raw) - 2] = 0;
    if (raw[0] && !raw[1]) {                     // UTF-16
        wchar_t w[64];
        int n = 0;
        while (n < 63 && (raw[2 * n] || raw[2 * n + 1])) {
            memcpy(&w[n], raw + 2 * n, 2);
            ++n;
        }
        w[n] = 0;
        WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cch, NULL, NULL);
        out[cch - 1] = 0;
    } else {
        strncpy_s(out, cch, (const char*)raw, _TRUNCATE);
    }
}

// " (mcc+rva)" when the address is in the shell's code.
static void MccFrom(uint64_t ret, char* out, size_t cch) {
    out[0] = 0;
    if (g_mccBase && ret >= (uint64_t)g_mccBase && ret < (uint64_t)g_mccEnd) {
        _snprintf_s(out, cch, _TRUNCATE, " (mcc+%zx)", ret - (uint64_t)g_mccBase);
    }
}

// FUN_14036F680(ctx, title, body, flag, ..., int): one of the shell's message boxes.
static uint32_t HqMccDialog(void* ctx, const void* title, const void* body, uint64_t flag, uint64_t a5, uint64_t a6) {
    char t[96] = "", b[96] = "", from[32] = "";
    TextAt(title, t, sizeof(t));
    TextAt(body, b, sizeof(b));
    MccFrom((uint64_t)_ReturnAddress(), from, sizeof(from));
    Log("mcc dialog: %s | %s%s", t[0] ? t : "?", b[0] ? b : "?", from);
    return g_origMccDialog(ctx, title, body, flag, a5, a6);
}

// FUN_140295430(flow, step, code): a launch flow drops a step. A failed launch ends this way
// through FUN_1402953FC with its error code; the instruction after that call tells them apart.
static void HqMccFlowStop(void* flow, int step, int32_t* code) {
    char from[32] = "";
    MccFrom((uint64_t)_ReturnAddress(), from, sizeof(from));
    if (strcmp(from, " (mcc+29541e)") == 0) {
        int32_t c = 0;
        if (code) Rd(code, &c, 4);
        Log("mcc launch error: step %d, code %d", step, c);
    }
    g_origMccFlowStop(flow, step, code);
}

static bool MccHookById(MccHookId id, void* hook, void** orig) {
    const H2HookBytes& b = kMccHookBytes[id];
    return HqHookInstall((uint8_t*)g_mccBase + b.rva, b.n, b.bytes, hook, orig, b.what);
}

static size_t ImageSize(const uint8_t* base);

static void MccInstall() {
    static bool done = false;
    if (done || !g_mccBase) return;
    done = true;
    g_mccEnd = g_mccBase + ImageSize(g_mccBase);
    if (g_optMccCap) {
        int n = 0;
        for (const MccPatch& p : kMccPatches) {
            uint8_t have[24];
            if (!Rd(g_mccBase + p.rva, have, p.n)) {
                Log("patch %-28s FAILED: cannot read mcc+%x", p.what, p.rva);
                continue;
            }
            bool stock = memcmp(have, p.sig, p.n) == 0;
            bool ours = have[p.at] == p.to && memcmp(have, p.sig, p.at) == 0 &&
                        memcmp(have + p.at + 1, p.sig + p.at + 1, p.n - p.at - 1) == 0;
            if (ours) {
                Log("patch %-28s already applied", p.what);
                ++n;
            } else if (stock) {
                n += WrByte((uint8_t*)g_mccBase + p.rva + p.at, p.from, p.to, p.what) ? 1 : 0;
            } else {
                Log("patch %-28s SKIPPED: unexpected code bytes at mcc+%x - unsupported build?", p.what, p.rva);
            }
        }
        Log("mcc: campaign start cap of the shell: %d of %d places open for 4 players", n, (int)MCCP_COUNT);
    }
    if (g_optMccLog) {
        MccHookById(MCCH_FLOW_STOP, (void*)HqMccFlowStop, (void**)&g_origMccFlowStop);
        MccHookById(MCCH_DIALOG, (void*)HqMccDialog, (void**)&g_origMccDialog);
    }
}

// The same three checks for Halo CE (kH1MccPatches), once the Halo 1 N-player transport is in: the
// shell was patched at its load, before halo1.dll could be checked. With the transport not in, a
// third player would be let into a campaign the stock glue cannot carry
static void H1LobbyInstall() {
    int n = 0;
    for (const H1MccPatch& p : kH1MccPatches) {
        uint8_t have[16];
        if (!Rd(g_mccBase + p.rva - p.at, have, p.n)) {
            Log("patch %-28s FAILED: cannot read mcc+%x", p.what, p.rva);
            continue;
        }
        const bool stock = memcmp(have, p.sig, p.n) == 0;
        const bool ours = have[p.at] == p.to && memcmp(have, p.sig, p.at) == 0 &&
                          memcmp(have + p.at + 1, p.sig + p.at + 1, p.n - p.at - 1) == 0;
        if (ours) {
            Log("patch %-28s already applied", p.what);
            ++n;
        } else if (stock) {
            n += WrByte((uint8_t*)g_mccBase + p.rva, p.from, p.to, p.what) ? 1 : 0;
        } else {
            Log("patch %-28s SKIPPED: unexpected code bytes at mcc+%x (mcc_campaign_cap off, or another build)",
                p.what, p.rva);
        }
    }
    Log("mcc: campaign start cap of the shell for Halo CE: %d of %d places open for 4 players", n,
        (int)H1_MCC_PATCH_COUNT);
}

// ---- interface log -------------------------------------------------------------------------
//
// The engine and MCC's shell talk through interface objects. The slots of kH2VtSlots
// (hq_offsets.h) are replaced in the vtables themselves by thunks that log the call and jump to
// the original function (hq_vtlog.h). Only the calls from the other side are logged (the return
// address tells who called: MCC's own code uses its object too).

static const char* const kVtTableNames[VT_TABLES] = {"MCC", "engine inner", "engine top"};

struct VtTrace {
    TraceKey key;
    LONG otherCaller;   // a "not logged" line was printed for a caller from another module
};

static VtTrace g_vt[kVtSlotsMax];
static uint8_t* g_vtCode;                        // thunks: slot i at g_vtCode + i * HQ_VT_THUNK_SIZE
static size_t g_vtCodeSize;
static uint64_t g_mccObj;                        // MCC's interface object whose calls are logged
static void* g_mccVtbl;                          // its vtable
static bool g_mccVtblOdd;

static uint8_t* VtThunk(int id) { return g_vtCode + (size_t)id * HQ_VT_THUNK_SIZE; }

static void VtName(char* out, size_t cch, const H2VtSlot& def) {
    _snprintf_s(out, cch, _TRUNCATE, "%s[%#x]", kVtTableNames[def.table], (unsigned)def.index * 8u);
}

// Called by every thunk; the thunk then jumps to the original function.
static void VtLogger(int id, const uint64_t* regs) {
    uint64_t r[14];
    if (!Rd(regs, r, sizeof(r))) return;         // 1..4 = rcx,rdx,r8,r9; 7 = return address; 12.. = stack arguments
    const H2VtSlot& def = kH2VtSlots[id];
    uint64_t ret = r[7];
    bool fromEngine = ret >= (uint64_t)g_engines[0].base && ret < (uint64_t)g_h2End;
    bool fromMcc = g_mccBase && ret >= (uint64_t)g_mccBase && ret < (uint64_t)g_mccEnd;
    if (def.table == VT_MCC ? (!fromEngine || r[1] != g_mccObj) : !fromMcc) {
        // another object, or a call from inside the same side (MCC calls its own object)
        if (!fromEngine && !fromMcc && InterlockedIncrement(&g_vt[id].otherCaller) == 1) {
            char other[32];
            VtName(other, sizeof(other), def);
            Log("iface: %s was called from %p (neither halo2.dll nor MCC-Win64-Shipping.exe): not logged", other,
                (void*)(uintptr_t)ret);
        }
        return;
    }
    // an argument that is a readable pointer: show the first qword it points to
    char hint[96] = "";
    size_t used = 0;
    for (int a = 2; a <= 3; ++a) {
        uint64_t q = 0;
        if (r[a] <= 0x10000 || r[a] >= 0x7FFFFFFF0000ULL || !Rd((const void*)(uintptr_t)r[a], &q, 8)) continue;
        int w = _snprintf_s(hint + used, sizeof(hint) - used, _TRUNCATE, " ; arg%d -> %llx", a - 1,
                            (unsigned long long)q);
        if (w < 0) break;
        used += (size_t)w;
    }
    char name[32];
    VtName(name, sizeof(name), def);
    Trace(g_vt[id].key, 8, "halo2 iface %s <- %s: %llx %llx %llx %llx, stack %llx %llx%s", name,
          def.table == VT_MCC ? "engine" : "MCC", (unsigned long long)r[1], (unsigned long long)r[2],
          (unsigned long long)r[3], (unsigned long long)r[4], (unsigned long long)r[12],
          (unsigned long long)r[13], hint);
}

// Puts the thunk of slot `id` into `slot`, which must hold a function of the image [lo, hi).
static bool VtInstallOne(int id, void** slot, const uint8_t* lo, const uint8_t* hi) {
    uint8_t* thunk = VtThunk(id);
    char name[32];
    VtName(name, sizeof(name), kH2VtSlots[id]);
    uint64_t cur = 0;
    if (!g_vtCode || !Rd(slot, &cur, 8)) return false;
    if ((uint8_t*)cur != thunk) {
        if (cur < (uint64_t)lo || cur >= (uint64_t)hi) {
            Log("iface  %-22s SKIPPED: the slot holds %p", name, (void*)cur);
            return false;
        }
        HqVtEmit(thunk, id, VtLogger, (void*)cur);
        if (!HqVtPatch(slot, thunk)) {
            Log("iface  %-22s FAILED: VirtualProtect (%lu)", name, GetLastError());
            return false;
        }
    }
    return true;
}

// The entries the offset table names in an engine vtable must hold the functions of this build.
static bool H2VtableIs(const uint8_t* base, uint32_t vtable) {
    for (const H2VtableEntry& entry : kH2Vtable) {
        uint64_t fn = 0;
        if (entry.vtable != vtable) continue;
        if (!Rd(base + vtable + 8u * entry.index, &fn, 8) || fn != (uint64_t)(base + entry.func)) return false;
    }
    return true;
}

static void H2InstallIfaceLog(Engine& e) {
    uint8_t* base = (uint8_t*)e.base;
    if (!g_vtCode) return;
    int n = 0, total = 0;
    char missed[320] = "";
    size_t um = 0;
    for (int id = 0; id < H2_VT_SLOT_COUNT; ++id) {
        const H2VtSlot& def = kH2VtSlots[id];
        if (def.table == VT_MCC) continue;
        ++total;
        uint32_t vtable = def.table == VT_INNER ? H2_VT_INNER : H2_VT_TOP;
        if (H2VtableIs(base, vtable) &&
            VtInstallOne(id, (void**)(base + vtable + 8u * def.index), base, g_h2End)) {
            ++n;
        } else if (um + 28 < sizeof(missed)) {
            char name[32];
            VtName(name, sizeof(name), def);
            int w = _snprintf_s(missed + um, sizeof(missed) - um, _TRUNCATE, " %s", name);
            if (w > 0) um += (size_t)w;
        }
    }
    Log("iface: engine interface tables: %d of %d slots logged%s%s", n, total, missed[0] ? ", without" : "",
        missed);
}

// MCC hands the engine its interface object when a game is launched; its vtable is logged from
// then on. (The first call into it, inside the engine's init, is made before this notices.)
static void PollMccIface(Engine& e) {
    uint64_t obj = 0, vtbl = 0;
    if (!g_mccBase || !g_vtCode || !Rd((const uint8_t*)e.base + H2_MCC_IFACE, &obj, 8) || !obj) return;
    if (obj == g_mccObj) return;
    if (!Rd((const void*)(uintptr_t)obj, &vtbl, 8) || !vtbl) return;
    if (!g_mccVtbl) {
        if (!(vtbl >= (uint64_t)g_mccBase && vtbl < (uint64_t)g_mccEnd)) {
            if (!g_mccVtblOdd) {
                g_mccVtblOdd = true;
                Log("iface: MCC's interface object %p has a vtable outside MCC-Win64-Shipping.exe (%p): "
                    "the engine's calls into it are not logged", (void*)obj, (void*)vtbl);
            }
            return;
        }
        int n = 0;
        for (int id = 0; id < H2_VT_SLOT_COUNT; ++id) {
            if (kH2VtSlots[id].table == VT_MCC &&
                VtInstallOne(id, (void**)((uint8_t*)(uintptr_t)vtbl + 8u * kH2VtSlots[id].index), g_mccBase, g_mccEnd)) {
                ++n;
            }
        }
        g_mccVtbl = (void*)(uintptr_t)vtbl;
        Log("iface: MCC's interface object %p, vtable %p: %d of %d slots logged", (void*)obj,
            (void*)(uintptr_t)vtbl, n, H2_VT_MCC_SLOTS);
    } else if ((uint64_t)g_mccVtbl != vtbl && !g_mccVtblOdd) {
        g_mccVtblOdd = true;
        Log("iface: MCC handed the engine another interface vtable (%p): calls into it are not logged",
            (void*)(uintptr_t)vtbl);
    }
    g_mccObj = (uint64_t)g_mccVtbl == vtbl ? obj : 0;
}

// With Control Flow Guard on, an indirect call may only reach registered addresses. Neither MCC
// nor halo2.dll is built with it today; this keeps the log working if one of them ever is.
static void AllowThunks() {
    typedef BOOL(WINAPI* FnValid)(HANDLE, PVOID, SIZE_T, ULONG, void*);
    FnValid valid = (FnValid)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessValidCallTargets");
    if (!valid) return;
    struct Target { ULONG_PTR offset; ULONG flags; };
    Target targets[kVtSlotsMax];
    for (int i = 0; i < H2_VT_SLOT_COUNT; ++i) {
        targets[i].offset = (ULONG_PTR)i * HQ_VT_THUNK_SIZE;
        targets[i].flags = 1;                    // CFG_CALL_TARGET_VALID
    }
    valid(GetCurrentProcess(), g_vtCode, g_vtCodeSize, (ULONG)H2_VT_SLOT_COUNT, targets);
}

static void H2InstallNetLog(Engine& e) {
    // What the options ask for: the traffic log, and the way around the datagram limit of the
    // synchronous messages (h2_big_sync; its three hooks and the size of what the message channel
    // refuses are needed even when nothing is logged).
    bool need[H2H_COUNT], on[H2H_COUNT];
    memset(need, 0, sizeof(need));
    memset(on, 0, sizeof(on));
    for (int i = H2H_MSG_DECODE; i <= H2H_LINK_CREATE; ++i) need[i] = g_optNetLog != 0;
    g_campaignPlayers=0;
    Log("halo2 test: transition=%d armory_timed=%d",(int)g_transition,(int)g_timed);
    g_contactReady=false;
    H2ContactReset();
    bool contactBuild=g_optSyncBlocks!=0;
    for (const auto& check : h2contact::checks) {
        uint8_t bytes[8];
        if (!Rd((const uint8_t*)e.base+check.rva,bytes,8) || memcmp(bytes,check.bytes,8)) contactBuild=false;
    }
    if (g_optArmory || g_transition || contactBuild) need[H2H_GAME_START_STOP] = true;
    need[H2H_CONTACT_ADDED]=need[H2H_UPDATE_WRITE]=need[H2H_UPDATE_READ]=contactBuild;
    need[H2H_FRAG_RECV] = need[H2H_REASSEMBLE] = need[H2H_FRAME_RESULT] = g_optNetLog != 0;
    need[H2H_GENERIC_SEND] = need[H2H_MSG_SEND] = need[H2H_FRAG_DISPATCH] = g_optBigSync != 0;
    if(g_transition || g_optNetLog || g_retryMs || g_actionMs) need[H2H_GENERIC_SEND]=true;
    if(g_optNetLog || g_retryMs || g_actionMs) need[H2H_GAME_START_STOP]=true;
    need[H2H_MSG_ENCODE] = g_optNetLog || g_optBigSync || g_optSyncBlocks;
    if (g_optSyncBlocks) need[H2H_MSG_DECODE] = true;    // the guests keep the blocks of players 3..4
    need[H2H_RECORD_CREATE] = need[H2H_SNAPSHOT_PUSH] = g_optSyncBlocks != 0;
    struct Hook { H2HookId id; void* hook; void** orig; };
    const Hook hooks[] = {
        {H2H_CONTACT_ADDED,(void*)H2ContactAdded,(void**)&g_contactOriginal},
        {H2H_UPDATE_WRITE,(void*)H2UpdateWrite,(void**)&g_updateWrite},
        {H2H_UPDATE_READ,(void*)H2UpdateRead,(void**)&g_updateRead},
        {H2H_MSG_DECODE, (void*)HqMsgDecode, (void**)&g_origDecode},
        {H2H_MSG_ENCODE, (void*)HqMsgEncode, (void**)&g_origEncode},
        {H2H_PKT_SEND, (void*)HqPktSend, (void**)&g_origPktSend},
        {H2H_PKT_RECV, (void*)HqPktRecv, (void**)&g_origPktRecv},
        {H2H_LINK_MONITOR, (void*)HqLinkMonitor, (void**)&g_origLinkMonitor},
        {H2H_LINK_CLOSE, (void*)HqLinkClose, (void**)&g_origLinkClose},
        {H2H_GAME_START_STOP, (void*)HqGameLoad, (void**)&g_origGameLoad},
        {H2H_SESSION_LEAVE, (void*)HqSessionLeave, (void**)&g_origLeave},
        {H2H_MCC_EVENT, (void*)HqMccEvent, (void**)&g_origMccEvent},
        {H2H_PKT_PROCESS, (void*)HqPktProcess, (void**)&g_origPktProcess},
        {H2H_LINK_LOOKUP, (void*)HqLinkLookup, (void**)&g_origLinkLookup},
        {H2H_CHAN_PROCESS, (void*)HqChanProcess, (void**)&g_origChanProcess},
        {H2H_CHAN_MSGS, (void*)HqChanMsgs, (void**)&g_origChanMsgs},
        {H2H_CHAN_HEADER, (void*)HqChanHeader, (void**)&g_origChanHeader},
        {H2H_LINK_REGISTER, (void*)HqLinkRegister, (void**)&g_origLinkRegister},
        {H2H_LINK_CREATE, (void*)HqLinkCreate, (void**)&g_origLinkCreate},
        {H2H_GENERIC_SEND, (void*)HqGenericSend, (void**)&g_origGenericSend},
        {H2H_MSG_SEND, (void*)HqMsgSend, (void**)&g_origMsgSend},
        {H2H_FRAG_DISPATCH, (void*)HqFragDispatch, (void**)&g_origFragDispatch},
        {H2H_FRAG_RECV, (void*)HqFragRecv, (void**)&g_origFragRecv},
        {H2H_REASSEMBLE, (void*)HqReassemble, (void**)&g_origReassemble},
        {H2H_FRAME_RESULT, (void*)HqFrameResult, (void**)&g_origFrameResult},
        {H2H_RECORD_CREATE, (void*)HqRecordCreate, (void**)&g_origRecordCreate},
        {H2H_SNAPSHOT_PUSH, (void*)HqSnapshotPush, (void**)&g_origSnapshotPush},
    };
    for (const Hook& h : hooks) {
        if (need[h.id]) on[h.id] = HookById(e, h.id, h.hook, h.orig);
    }
    g_contactReady=contactBuild && on[H2H_GAME_START_STOP] && on[H2H_SNAPSHOT_PUSH] &&
        on[H2H_CONTACT_ADDED] && on[H2H_UPDATE_WRITE] && on[H2H_UPDATE_READ];
    Log("halo2 collision: hooks=%d host option=%d",(int)g_contactReady,g_optH2Pass);
    g_fragSend = (FnFragSend)((uint8_t*)e.base + H2_FN_FRAG_SEND);
    g_sync.alloc = (FnEngineAlloc)((uint8_t*)e.base + H2_FN_ENGINE_ALLOC);
    g_sync.free = (FnEngineFree)((uint8_t*)e.base + H2_FN_ENGINE_FREE);
    char missing[256] = "";
    size_t used = 0;
    for (int i = H2H_MSG_DECODE; i < H2H_COUNT; ++i) {
        if (on[i] || !need[i]) continue;
        int w = _snprintf_s(missing + used, sizeof(missing) - used, _TRUNCATE, " %s;", kH2HookBytes[i].what);
        if (w < 0) break;
        used += (size_t)w;
    }
    if (g_optNetLog) {
        Log("netlog: %s%s", missing[0] ? "partly on, without" : "on - traffic counters and session trace", missing);
    }
    if (g_optBigSync) {
        bool all = on[H2H_GENERIC_SEND] && on[H2H_MSG_SEND] && on[H2H_FRAG_DISPATCH];
        Log("sync: a synchronous message too big for one datagram goes in fragments (h2_big_sync=1)%s",
            all ? "" : " - OFF: its hooks did not go in");
    }
    if (g_optSyncBlocks) {
        bool all = on[H2H_RECORD_CREATE] && on[H2H_SNAPSHOT_PUSH] && on[H2H_MSG_DECODE] && on[H2H_MSG_ENCODE];
        Log("extra: the control state of players 3..4 and the events of a tick reach every guest (h2_sync_blocks=1)%s",
            all ? "" : " - OFF: its hooks did not go in");
    }
}

// The last second of the receive path, one line; silent while no datagram arrives.
static void RxPathSummary() {
    LONG c[RXP_COUNT];
    for (int i = 0; i < RXP_COUNT; ++i) c[i] = InterlockedExchange(&g_rxp[i], 0);
    if (!c[RXP_PK]) {
        for (int i = 0; i < 16; ++i) InterlockedExchange(&g_lookupIdx[i], 0);
        return;
    }
    char idx[128] = "";
    size_t ui = 0;
    for (int i = 0; i < 16; ++i) {
        LONG a = InterlockedExchange(&g_lookupIdx[i], 0);
        if (!a || ui + 12 >= sizeof(idx)) continue;
        int w = _snprintf_s(idx + ui, sizeof(idx) - ui, _TRUNCATE, " %d:%ld", i, a);
        if (w > 0) ui += (size_t)w;
    }
    const uint8_t* mgr = (const uint8_t*)g_mgr;
    char table[192] = "";
    size_t ut = 0;
    int32_t n = (int32_t)Rd32(mgr + 0x38);
    if (mgr && n > 0 && n <= 16) {
        for (int i = 0; i < n && ut + 44 < sizeof(table); ++i) {
            uint8_t entry[0x20];
            if (!Rd(mgr + 0x40 + (size_t)i * 0x28, entry, sizeof(entry))) continue;
            int32_t conn = 0;
            uint64_t a0 = 0;
            memcpy(&conn, entry, 4);
            memcpy(&a0, entry + 8, 8);
            int w = _snprintf_s(table + ut, sizeof(table) - ut, _TRUNCATE, " %d/%llx", conn, (unsigned long long)a0);
            if (w > 0) ut += (size_t)w;
        }
    }
    LONG bytes[4], largest[4];
    for (int i = 0; i < 4; ++i) {
        bytes[i] = InterlockedExchange(&g_rxpBytes[i], 0);
        largest[i] = InterlockedExchange(&g_rxpMax[i], 0);
    }
    Log("halo2 rxpath: datagrams %ld (from socket %ld/%ld/%ld/%ld, other %ld; without payload %ld, with parts "
        "%ld/%ld; bytes %ld/%ld/%ld/%ld, largest %ld/%ld/%ld/%ld); link found %ld, none %ld, without connection %ld, "
        "by index:%s; payload read %ld (without channel set %ld); channel asked %ld, signature ok %ld bad %ld; links "
        "of the transport%s; last unknown datagram from %llx",
        c[RXP_PK], c[RXP_T0], c[RXP_T1], c[RXP_T2], c[RXP_T3], c[RXP_TOTHER], c[RXP_EMPTY], c[RXP_PART2],
        c[RXP_PART3], bytes[0], bytes[1], bytes[2], bytes[3], largest[0], largest[1], largest[2], largest[3],
        c[RXP_FOUND], c[RXP_NOTFOUND], c[RXP_NOCONN], idx, c[RXP_CHAN], c[RXP_NOSET], c[RXP_CH],
        c[RXP_HDR_OK], c[RXP_HDR_BAD], table[0] ? table : " -", (unsigned long long)g_mgrAddr[0]);
}

// The network session and its links, one line per second while there is a session: the numbers
// of the engine's flow control (it may run at most 257 ticks ahead of what the other machine
// has acknowledged) and of its keep-alive (FUN_1808AB9C0: flagged, then closed 16 s later).
// Link: i16 kind @2, machine @0x30, state @0x38, sub-state @0x3C, peer state @0x40, connection
// @0x48, up @0xB8, received @0xC0, acknowledged @0xC4, keep-alive flag @0xC8, its time @0xCC.
static void NetFlow() {
    uint64_t session = NetSession();
    if (!session) return;
    uint8_t s[0xD8];
    if (!Rd((const void*)(uintptr_t)session, s, sizeof(s))) return;
    int32_t state = 0, sub = 0, sent = 0, n = 0;
    memcpy(&state, s + 0x10, 4);
    memcpy(&sub, s + 0x24, 4);
    memcpy(&sent, s + 0x34, 4);
    memcpy(&n, s + 0x50, 4);
    if (n < 0 || n > 16) return;
    char line[1024];
    int used = _snprintf_s(line, sizeof(line), _TRUNCATE, "halo2 flow: session %d.%d, sent %d, links %d",
                           state, sub, sent, n);
    if (used < 0) return;
    // A disconnected link leaves a hole. n counts live links, not the last index.
    for (int i = 0; i < 16 && (size_t)used + 130 < sizeof(line); ++i) {
        uint64_t link = 0;
        memcpy(&link, s + 0x58 + (size_t)i * 8, 8);
        if (!link) continue;
        uint8_t l[0xD0];
        if (!Rd((const void*)(uintptr_t)link, l, sizeof(l))) continue;
        int32_t machine = 0, ls = 0, lsub = 0, peer = 0, conn = 0, got = 0, ack = 0, since = 0;
        memcpy(&machine, l + 0x30, 4);
        memcpy(&ls, l + 0x38, 4);
        memcpy(&lsub, l + 0x3C, 4);
        memcpy(&peer, l + 0x40, 4);
        memcpy(&conn, l + 0x48, 4);
        memcpy(&got, l + 0xC0, 4);
        memcpy(&ack, l + 0xC4, 4);
        memcpy(&since, l + 0xCC, 4);
        if(state==3 && sub==4 && ls==5 && ack>=0 && sent>=ack && sent-ack>=240)
            Log("halo2 backlog: machine=%d sent=%d ack=%d behind=%d",machine,sent,ack,sent-ack);
        int w = _snprintf_s(line + used, sizeof(line) - used, _TRUNCATE,
                            " | %d: kind %d to machine %d, connection %d, state %d.%d peer %d, up %u, got %d "
                            "ack %d, keep-alive %u since %d",
                            i, (int)(int16_t)(l[2] | (l[3] << 8)), machine, conn, ls, lsub, peer, l[0xB8], got,
                            ack, l[0xC8], since);
        if (w < 0) break;
        used += w;
    }
    if (g_lastConn.conn && (size_t)used + 96 < sizeof(line)) {
        used += _snprintf_s(line + used, sizeof(line) - used, _TRUNCATE,
                            " ; last connection %p flags %x, own channels %d, set %llx flag %u", g_lastConn.conn,
                            g_lastConn.flags, g_lastConn.own, (unsigned long long)g_lastConn.set,
                            g_lastConn.setFlag);
    }
    Log("%s", line);
}

// The last second of the synchronous messages and the fragment channel, one line; silent while
// nothing of that kind was sent or received.
static void SyncSummary() {
    LONG c[SY_COUNT];
    for (int i = 0; i < SY_COUNT; ++i) c[i] = InterlockedExchange(&g_syn[i], 0);
    LONG x[HQ_XB_COUNTERS];
    for (int i = 0; i < HQ_XB_COUNTERS; ++i) x[i] = InterlockedExchange(&g_sync.c[i], 0);
    if (x[HQ_XB_SAVE] || x[HQ_XB_TX] || x[HQ_XB_TX_MISS] || x[HQ_XB_QREBUILD] || x[HQ_XB_QLOST] || x[HQ_XB_QALLOC] ||
        x[HQ_XB_RX] || x[HQ_XB_PUSH] || x[HQ_XB_PUSH_MISS]) {
        Log("halo2 extra: host: snapshots saved %ld, updates with players 3..4 %ld, without a copy %ld; events: saved %ld "
            "(too big %ld, malformed %ld), copied for a later guest %ld, none left %ld, no memory %ld; "
            "guest: updates kept %ld, snapshots completed %ld, without a copy %ld",
            x[HQ_XB_SAVE], x[HQ_XB_TX], x[HQ_XB_TX_MISS], x[HQ_XB_QSAVE], x[HQ_XB_QBIG], x[HQ_XB_QBAD],
            x[HQ_XB_QREBUILD], x[HQ_XB_QLOST], x[HQ_XB_QALLOC], x[HQ_XB_RX], x[HQ_XB_PUSH], x[HQ_XB_PUSH_MISS]);
    }
    int n = (int)g_msgKindCount;
    if (n > kMsgKinds) n = kMsgKinds;
    char big[320] = "";
    size_t ub = 0;
    for (int k = 0; k < n; ++k) {
        LONG a = InterlockedExchange(&g_txBig[k], 0), m = InterlockedExchange(&g_txBigMax[k], 0);
        if (!a || ub + 48 >= sizeof(big)) continue;    // the bits without the 33 of the datagram header, in bytes
        int w = _snprintf_s(big + ub, sizeof(big) - ub, _TRUNCATE, " %s=%ld (up to %ld B)", g_msgKinds[k].name, a,
                            (LONG)(m > 33 ? (m - 26) / 8 : 0));
        if (w > 0) ub += (size_t)w;
    }
    if (!(c[SY_SEND] || c[SY_RECV] || c[SY_REASM] || c[SY_FRAME_ACK] || c[SY_FRAME_LOST])) return;
    FragView f = g_frag;
    FragTx t = g_fragTx;
    Log("halo2 sync: message channel %ld sends, %ld written, %ld too big for one datagram (largest %ld B)%s; "
        "in fragments instead %ld, not sent %ld; fragment sends that ended blocked %ld; "
        "pieces received: datagrams %ld (stored %ld, refused %ld + %ld, no frame %ld); "
        "reassembled %ld times, whole messages %ld, failed checks %ld; "
        "waiting: nothing %ld, piece missing %ld, incomplete %ld; "
        "synchronous messages from fragments %ld updates, %ld actions, lost %ld; "
        "datagrams acknowledged %ld, lost %ld; decode failures %ld; "
        "receive queue %ld..%ld (%ld pieces, first missing %d, flags %u.%u); send queue %ld of %ld, to resend %ld",
        c[SY_SEND], c[SY_FIT], c[SY_BIG], (LONG)(c[SY_BIG_MAX] > 33 ? (c[SY_BIG_MAX] - 26) / 8 : 0), big,
        c[SY_REROUTE], c[SY_REROUTE_NOROOM], c[SY_FRAG_BLOCKED],
        c[SY_RECV], c[SY_RECV_STORED], c[SY_RECV_REFUSED2], c[SY_RECV_REFUSED3], c[SY_RECV_NOFRAME],
        c[SY_REASM], c[SY_REASM_OK], c[SY_REASM_BAD],
        c[SY_WAIT_EMPTY], c[SY_WAIT_HOLE], c[SY_WAIT_PART],
        c[SY_RX_UPDATE], c[SY_RX_ACTIONS], c[SY_RX_DROP],
        c[SY_FRAME_ACK], c[SY_FRAME_LOST], c[SY_DECODE_FAIL],
        f.front, f.back, f.have, f.first, (unsigned)f.flag8, (unsigned)f.flag9, t.used, t.cap, t.again);
}

// The last second of traffic, as up to five lines; the traffic lines only with h2_netlog.
static void NetSummary(bool traffic) {
    if (!traffic) {
        SyncSummary();
        return;
    }
    char tx[768] = "", rx[768] = "";
    size_t utx = 0, urx = 0;
    LONG txMsg = 0, txBytes = 0, rxMsg = 0, rxBytes = 0;
    int n = (int)g_msgKindCount;
    if (n > kMsgKinds) n = kMsgKinds;
    for (int k = 0; k < n; ++k) {
        LONG a = InterlockedExchange(&g_txMsg[k], 0), ab = InterlockedExchange(&g_txBytes[k], 0);
        LONG b = InterlockedExchange(&g_rxMsg[k], 0), bb = InterlockedExchange(&g_rxBytes[k], 0);
        txMsg += a; txBytes += ab; rxMsg += b; rxBytes += bb;
        if (a && utx + 48 < sizeof(tx)) {
            int w = _snprintf_s(tx + utx, sizeof(tx) - utx, _TRUNCATE, " %s=%ld/%ld", g_msgKinds[k].name, a, ab);
            if (w > 0) utx += (size_t)w;
        }
        if (b && urx + 48 < sizeof(rx)) {
            int w = _snprintf_s(rx + urx, sizeof(rx) - urx, _TRUNCATE, " %s=%ld/%ld", g_msgKinds[k].name, b, bb);
            if (w > 0) urx += (size_t)w;
        }
    }
    char errTx[64] = "", errRx[64] = "";
    size_t ut = 0, ur = 0;
    for (int i = 0; i < 6; ++i) {
        LONG a = InterlockedExchange(&g_pktTxErr[i], 0), b = InterlockedExchange(&g_pktRxErr[i], 0);
        if (a && ut + 12 < sizeof(errTx)) {
            int w = _snprintf_s(errTx + ut, sizeof(errTx) - ut, _TRUNCATE, " %d:%ld", -1 - i, a);
            if (w > 0) ut += (size_t)w;
        }
        if (b && ur + 12 < sizeof(errRx)) {
            int w = _snprintf_s(errRx + ur, sizeof(errRx) - ur, _TRUNCATE, " %d:%ld", -1 - i, b);
            if (w > 0) ur += (size_t)w;
        }
    }
    LONG pt = InterlockedExchange(&g_pktTx, 0), ptb = InterlockedExchange(&g_pktTxBytes, 0);
    LONG pr = InterlockedExchange(&g_pktRx, 0), prb = InterlockedExchange(&g_pktRxBytes, 0);
    LONG ptMax = InterlockedExchange(&g_pktTxMax, 0), prMax = InterlockedExchange(&g_pktRxMax, 0);
    if (txMsg || rxMsg || pt || pr || errTx[0] || errRx[0]) {
        Log("halo2 net tx: %ld msg %ld B; packets %ld (%ld B, largest %ld), errors%s |%s", txMsg, txBytes, pt, ptb, ptMax,
            errTx, tx);
        Log("halo2 net rx: %ld msg %ld B; packets %ld (%ld B, largest %ld), transport errors%s |%s",
            rxMsg, rxBytes, pr, prb, prMax, errRx, rx);
    }
    DiagSummary();
    PaceSummary();
    RxPathSummary();
    NetFlow();
    SyncSummary();
    char events[256] = "";
    size_t ue = 0;
    for (int c = 0; c < 64; ++c) {
        LONG a = InterlockedExchange(&g_mccEvents[c], 0);
        if (!a || ue + 16 >= sizeof(events)) continue;
        int w = _snprintf_s(events + ue, sizeof(events) - ue, _TRUNCATE, " %x:%ld", c, a);
        if (w > 0) ue += (size_t)w;
    }
    if (events[0]) Log("halo2 events from MCC:%s", events);
}

// FUN_180039CE0 stores the address of its lost callback when a network launch begins. From then on
// the slot points to HaloQuad's wrapper, which logs the call and runs the engine's callback.
static void PollLostCallback(Engine& e) {
    volatile LONG64* slot = (volatile LONG64*)((uint8_t*)e.base + H2_LOST_CALLBACK_PTR);
    LONG64 cur = *slot;
    LONG64 body = (LONG64)((uint8_t*)e.base + H2_LOST_CALLBACK_BODY);
    if (cur == body) {
        g_lostOrig = (FnLostCallback)body;          // before the swap: the wrapper must never see NULL
        if (InterlockedCompareExchange64(slot, (LONG64)&HqLostCallback, body) == body) {
            Log("halo2 lost callback wrapped");
        }
    } else if (cur != 0 && cur != (LONG64)&HqLostCallback && !e.lostOdd) {
        e.lostOdd = true;
        Log("halo2 lost callback pointer is %p (expected %p): not wrapped", (void*)cur, (void*)body);
    }
}

// The connection records (0x148 bytes each; the game start phases use them too): index @0x80,
// state @0x90 (0 = free, 1 = created, 5 = running), flags @0x84, own channels @0x38, the channel
// set @0x70 (flag @0x31). Logged when one of them changes.
static void DumpH2Phases(Engine& e) {
    const uint8_t* base = (const uint8_t*)e.base;
    uint64_t array = 0;
    int32_t count = (int32_t)Rd32(base + kH2PhaseCount);
    if (!Rd(base + kH2PhaseArray, &array, 8) || !array || count < 1 || count > 16) return;
    static uint64_t lastArray = 0;
    static int32_t lastState[16];
    static uint8_t seen[16];
    if (array != lastArray) {
        lastArray = array;
        memset(seen, 0, sizeof(seen));
    }
    for (int32_t i = 0; i < count; ++i) {
        uint8_t rec[0x98];
        if (!Rd((const void*)(array + (size_t)i * 0x148), rec, sizeof(rec))) continue;
        int32_t state = 0, index = 0, flags = 0, own = 0, sig = 0;
        uint64_t set = 0;
        memcpy(&state, rec + 0x90, 4);
        memcpy(&index, rec + 0x80, 4);
        memcpy(&flags, rec + 0x84, 4);
        memcpy(&own, rec + 0x38, 4);
        memcpy(&set, rec + 0x70, 8);
        sig = (state * 0x01000193u) ^ (flags * 31u) ^ (own * 7u) ^ (int32_t)set ^ (rec[0x31] << 24);
        if (seen[i] && lastState[i] == sig) continue;
        bool was = seen[i] != 0;
        seen[i] = state != 0;
        lastState[i] = sig;
        if (state != 0 || was) {
            Log("halo2 phase %d: state %d, flags %x, own channels %d, channel set %llx (%u)", index, state,
                flags, own, (unsigned long long)set, rec[0x31]);
        }
    }
}

// ------------------------------------------------------------------ watcher

static bool ReadWatch(Engine& e, Watch& w, uint64_t& val) {
    const uint8_t* addr = (const uint8_t*)e.base + w.off;
    if (w.base == SESS) {
        uint64_t session = 0;
        if (!Rd((const uint8_t*)e.base + e.sessionPtr, &session, 8) || !session) return false;
        addr = (const uint8_t*)(uintptr_t)session + w.off;
    } else if (w.base == MODPTR) {
        uint64_t block = 0;
        if (!Rd(addr, &block, 8) || !block) return false;
        addr = (const uint8_t*)(uintptr_t)block + w.disp;
    }
    uint8_t buf[8] = {0};
    if (!Rd(addr, buf, w.size)) return false;
    val = 0;
    for (int i = (int)w.size - 1; i >= 0; --i) val = (val << 8) | buf[i];
    return true;
}

static void FormatWatch(const Watch& w, uint64_t val, char* out, size_t cch) {
    if (w.hex) {
        _snprintf_s(out, cch, _TRUNCATE, "%llx", (unsigned long long)val);
    } else if (w.size == 1) {
        _snprintf_s(out, cch, _TRUNCATE, "%d", (int)(int8_t)val);
    } else if (w.size == 2) {
        _snprintf_s(out, cch, _TRUNCATE, "%d", (int)(int16_t)val);
    } else if (w.size == 4) {
        _snprintf_s(out, cch, _TRUNCATE, "%d", (int32_t)val);
    } else {
        _snprintf_s(out, cch, _TRUNCATE, "%llx", (unsigned long long)val);
    }
}

static void Poll(Engine& e) {
    for (size_t i = 0; i < e.count; ++i) {
        Watch& w = e.watches[i];
        uint64_t val;
        if (!ReadWatch(e, w, val)) {
            w.seen = 0;
            continue;
        }
        if (!w.seen) {
            w.seen = 1;
            w.last = val;
            if (!w.periodic && !(w.isStr && val == 0)) {   // a null string pointer is just "not set"
                char s[32];
                FormatWatch(w, val, s, sizeof(s));
                Log("%s %-16s = %s", e.name, w.name, s);
            }
        } else if (val != w.last) {
            uint64_t old = w.last;
            w.last = val;
            if (!w.periodic) {
                char a[32], b[32];
                FormatWatch(w, old, a, sizeof(a));
                FormatWatch(w, val, b, sizeof(b));
                if (w.isStr) {
                    char text[96] = "";
                    if (val && !Rd((const void*)(uintptr_t)val, text, sizeof(text) - 1)) {
                        text[0] = '?';
                        text[1] = 0;
                    }
                    text[sizeof(text) - 1] = 0;
                    Log("%s %-16s %s -> %s \"%s\"", e.name, w.name, a, b, text);
                } else {
                    Log("%s %-16s %s -> %s", e.name, w.name, a, b);
                }
                if (old > 0 && val == 0 && strcmp(w.name, "s_state") == 0) {
                    Log("%s session ended", e.name);
                }
            }
        }
    }
}

// halo2: the session membership, whenever its size or set of players changes
static void DumpH2Players(Engine& e) {
    uint8_t* base = (uint8_t*)e.base;
    uint64_t session = 0;
    if (!Rd(base + e.sessionPtr, &session, 8) || !session) {
        e.lastPlayers = e.lastMask = 0xFFFFFFFF;
        return;
    }
    uint32_t count = Rd32((const void*)(session + 0x10D4)), mask = Rd32((const void*)(session + 0x10D8));
    if (count == e.lastPlayers && mask == e.lastMask) return;
    e.lastPlayers = count;
    e.lastMask = mask;
    if (count > 16) return;
    Log("halo2 membership: %u player%s, mask %x", count, count == 1 ? "" : "s", mask);
    for (uint32_t i = 0; i < 16; ++i) {
        if (!(mask & (1u << i))) continue;
        uint8_t rec[0x128];
        if (!Rd((const void*)(session + 0x10DC + (size_t)i * 0x128), rec, sizeof(rec))) continue;
        uint64_t xuid = 0;
        memcpy(&xuid, rec, 8);
        Log("  player %2u: xuid %llx, machine %d, machine slot %d, flags %x, user %d, team %d", i,
            (unsigned long long)xuid, (int32_t)Rd32(rec + 8), (int32_t)Rd32(rec + 0xC),
            Rd32(rec + 0x10) & 0xFFFF, (int32_t)Rd32(rec + 0x14), rec[0x7C]);
    }
}

// halo2: the players of the running game, whenever their number or state changes. A player that
// has no start location in the map keeps flag 8 ("waits for a starting location") and no unit.
static void DumpH2GamePlayers(Engine& e) {
    const uint8_t* base = (const uint8_t*)e.base;
    uint64_t locals = 0, array = 0;
    if (!Rd(base + kH2GameLocals, &locals, 8) || !locals) return;
    if (!Rd(base + kH2GamePlayers, &array, 8) || !array) return;
    int32_t count = (int32_t)Rd32((const void*)(array + 0x3C));
    int32_t stride = (int32_t)Rd32((const void*)(array + 0x24));
    int32_t dataRel = (int32_t)Rd32((const void*)(array + 0x48));
    int32_t bitsRel = (int32_t)Rd32((const void*)(array + 0x50));
    int32_t localCount = (int16_t)(Rd32((const void*)(locals + 8)) & 0xFFFF);
    if (count < 0 || count > 16 || stride != 0x224 || !dataRel || !bitsRel) return;
    const uint8_t* data = (const uint8_t*)(array + dataRel);
    const uint8_t* bits = (const uint8_t*)(array + bitsRel);
    uint64_t sig = ((uint64_t)(uint32_t)count << 32) ^ (uint32_t)localCount;
    for (int32_t i = 0; i < count; ++i) {
        int32_t used = (Rd32(bits + (size_t)(i >> 5) * 4) >> (i & 31)) & 1;
        int32_t local = (int16_t)(Rd32(data + (size_t)i * 0x224 + 0x28) & 0xFFFF);
        int32_t unit = (int32_t)Rd32(data + (size_t)i * 0x224 + 0x2C);
        sig = sig * 1000003 ^ (uint32_t)(used * 0x10000 + local * 0x101 + (unit != -1));
    }
    static uint64_t lastSig = 0;
    static bool seen = false;
    if (seen && sig == lastSig) return;
    seen = true;
    lastSig = sig;
    if (count == 0 && localCount == 0) return;
    Log("halo2 game: %d local player%s, %d player%s", localCount, localCount == 1 ? "" : "s",
        count, count == 1 ? "" : "s");
    for (int32_t i = 0; i < count; ++i) {
        if (!((Rd32(bits + (size_t)(i >> 5) * 4) >> (i & 31)) & 1)) continue;
        uint32_t flags = Rd32(data + (size_t)i * 0x224 + 6) & 0xFFFF;
        int32_t local = (int16_t)(Rd32(data + (size_t)i * 0x224 + 0x28) & 0xFFFF);
        int32_t unit = (int32_t)Rd32(data + (size_t)i * 0x224 + 0x2C);
        char unitText[16];
        if (unit == -1) strcpy_s(unitText, "none");
        else _snprintf_s(unitText, sizeof(unitText), _TRUNCATE, "%x", unit);
        Log("  game player %u: flags %x, local %d, unit %s", i, flags, local, unitText);
    }
}

static void Summary(Engine& e) {
    char line[1024];
    size_t used = (size_t)_snprintf_s(line, sizeof(line), _TRUNCATE, "%s tick:", e.name);
    for (size_t i = 0; i < e.count; ++i) {
        Watch& w = e.watches[i];
        if (!w.periodic || !w.seen || used + 80 > sizeof(line)) continue;
        char s[32];
        FormatWatch(w, w.last, s, sizeof(s));
        int n = _snprintf_s(line + used, sizeof(line) - used, _TRUNCATE, " %s=%s", w.name, s);
        if (n > 0) used += (size_t)n;
    }
    Log("%s", line);
}

// ------------------------------------------------------------------ engine load

static size_t ImageSize(const uint8_t* base) {
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)base;
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    return nt->OptionalHeader.SizeOfImage;
}

#include "hq_h1_glue.h"

static void OnLoaded(Engine& e) {
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)e.base;
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)((uint8_t*)e.base + dos->e_lfanew);
    Log("%s loaded: base %p, size %#x, timestamp %#x", e.name, e.base, nt->OptionalHeader.SizeOfImage,
        nt->FileHeader.TimeDateStamp);
    if (!e.patchH2) {
        H1InstallNet((uint8_t*)e.base);
        if (g_h1n.installed && g_optMccCap) H1LobbyInstall();
    }
    if (e.patchH2 && g_optH2Patch) {
        WrByte((uint8_t*)e.base + H2_PLAYER_COUNT_IMM, H2_OLD_PLAYER_COUNT[0], H2_NEW_PLAYER_COUNT[0],
               "h2 player count 2 -> 4");
        WrByte((uint8_t*)e.base + H2_VALIDITY_JNE, H2_OLD_VALIDITY[0], H2_NEW_VALIDITY[0],
               "h2 validity 1|2 -> any");
        bool quit = g_optQuitToMcc > 0 || (g_optQuitToMcc < 0 && g_optFakePlayers > 0);
        if (quit) {
            WrBytes((uint8_t*)e.base + H2_QUIT_TO_LOBBY, H2_OLD_QUIT, H2_NEW_QUIT, sizeof(H2_NEW_QUIT),
                    "h2 save and quit -> MCC");
        }
    }
    e.lastPlayers = e.lastMask = 0xFFFFFFFF;
    e.lostOdd = false;
    for (size_t i = 0; i < e.count; ++i) e.watches[i].seen = 0;
    if (e.patchH2) {
        // the message tables, the links and the callback of the previous image are gone: start
        // the names, the traces and the links again
        EnterCriticalSection(&g_netLock);
        g_msgKindCount = 0;
        LeaveCriticalSection(&g_netLock);
        EnterCriticalSection(&g_traceLock);
        memset(g_linkSlots, 0, sizeof(g_linkSlots));
        memset(g_traceKeys, 0, sizeof(g_traceKeys));
        memset(g_eventKeys, 0, sizeof(g_eventKeys));
        memset(g_vt, 0, sizeof(g_vt));
        memset(g_linkKeys, 0, sizeof(g_linkKeys));
        LeaveCriticalSection(&g_traceLock);
        for (int i = 0; i < RXP_COUNT; ++i) InterlockedExchange(&g_rxp[i], 0);
        for (int i = 0; i < 16; ++i) InterlockedExchange(&g_lookupIdx[i], 0);
        for (int i = 0; i < 4; ++i) {
            InterlockedExchange(&g_rxpBytes[i], 0);
            InterlockedExchange(&g_rxpMax[i], 0);
        }
        for (int i = 0; i < SY_COUNT; ++i) InterlockedExchange(&g_syn[i], 0);
        PaceReset();
        DiagReset();
        HqSyncReset(g_sync);                     // the update numbers start again with every game
        g_events.state = HQ_XB_EV_NONE;
        InterlockedExchange(&g_syncDumps, 0);
        memset(&g_lastConn, 0, sizeof(g_lastConn));
        memset(&g_frag, 0, sizeof(g_frag));
        memset(&g_fragTx, 0, sizeof(g_fragTx));
        memset(g_mgrAddr, 0, sizeof(g_mgrAddr));
        g_mgr = NULL;
        g_h2End = (uint8_t*)e.base + nt->OptionalHeader.SizeOfImage;
        if (g_optNetLog || g_optBigSync || g_optSyncBlocks || g_optArmory || g_transition || g_retryMs || g_actionMs) {
            H2InstallNetLog(e);
            if (g_optNetLog && g_optIfaceLog) H2InstallIfaceLog(e);
        }
        if (g_optFakePlayers > 0) H2InstallFake(e);
    }
}

// halo1 (experimental): the log reads the glue from the worker thread (hq_h1.h); with h1_net4=1 the
// hooks of the N-player transport run on the engine thread (hq_h1_glue.h)
static bool HqH1Read(const void* addr, void* out, size_t n) { return Rd(addr, out, n); }

static bool ForegroundTab() {
    DWORD pid = 0;
    if ((GetAsyncKeyState(VK_TAB) & 0x8000) && !(GetAsyncKeyState(VK_MENU) & 0x8000))
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

#ifdef HQ_SOLO_GFX
#include "hq_gfx_files.h"
#include "hq_sfx.h"


// The worker holds a module reference only during an edit.
static bool TrialSwitch(HMODULE h, bool enable, bool objects) {
    HMODULE ref = NULL;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)h, &ref)) return false;
    bool ok = false;
    if (ref == h && GetModuleHandleW(L"halo1.dll") == h &&
        ImageSize((uint8_t*)h) >= hq_trial::rva + sizeof(hq_trial::stock))
        ok = hq_trial::SwitchAll((uint8_t*)h, enable, objects, WrByte);
    FreeLibrary(ref);
    return ok;
}

static DWORD WINAPI SoloWorker(void*) {
    hq_files::Install(GetModuleHandleW(L"MCC-Win64-Shipping.exe"), "mcc", Log);

    hq_a30::Trace identity = {};
    hq_sfx::Probe rifle={};
    hq_matrix::Trace matrix={};
    unsigned run=0;
    hq_h1::GfxTrace h1 = {};
    hq_h2_gfx::Trace h2 = {};
    bool active = false, held = false, armHeld = false, failed = false;
    bool objects = false, appliedObjects = false, markerHeld = false;
    HMODULE audioModules[2] = {};
    const wchar_t* audioNames[] = {L"fmodex64.dll", L"fmod_event_net64.dll"};
    uint64_t nextAudio = 0;
    int lastRequest = -2;
    for (;;) {
        if (NowMs() >= nextAudio) {
            nextAudio = NowMs() + 100;
            for (int i = 0; i < 2; ++i) {
                HMODULE mod = GetModuleHandleW(audioNames[i]), ref = NULL;
                if (mod == audioModules[i]) continue;
                audioModules[i] = mod;
                if (mod && GetModuleHandleExW(0, audioNames[i], &ref)) {
                    if (ref == mod) hq_files::Install(ref, i ? "fmod_event" : "fmodex", Log);
                    FreeLibrary(ref);
                }
            }
        }
        const bool tab = ForegroundTab();
        const bool marker = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
        const bool extra = (GetAsyncKeyState(VK_F3) & 0x8000) != 0;
        const bool down = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
        const bool arm=extra;
        DWORD pid = 0;
        if ((down && !held) || (arm && !armHeld) || (marker && !markerHeld))
            GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        const bool marked=marker && !markerHeld && pid == GetCurrentProcessId();
        if (marked) Log("halo1 music: F9 marker");
        markerHeld = marker;
        const bool toggle = down && !held && pid == GetCurrentProcessId();
        if (arm && !armHeld && pid == GetCurrentProcessId()) {
            if (GetModuleHandleW(L"halo2.dll") && GetModuleHandleW(L"halo1.dll")) {
                hq_files::trial.Arm(GetTickCount64(),hq_files::ImagePak,true);
            }
            else Log("halo1 a30: select one key in MCC menu");
        }
        armHeld = arm;
        held = down;
        for (Engine& e : g_engines) {
            HMODULE h = GetModuleHandleW(e.dll);
            if (h != e.base) {
                e.base = h;
                if (e.patchH2) h2 = {};
                else {
                    h1 = {}; identity = {}; matrix = {}; rifle={}; if(h) ++run;
                    InterlockedExchange(&hq_sfx::pending,0); active = failed = false; lastRequest = -2;
                    objects = appliedObjects = false;
                    hq_files::trial.Reset(h);
                }
                Log("%s gfx: module=%p", e.name, h);
                HMODULE ref = NULL;
                if (h && GetModuleHandleExW(0, e.dll, &ref)) {
                    if (ref == h) hq_files::Install(ref, e.name, Log);
                    FreeLibrary(ref);
                }
            }
            if (!h) continue;
            if (e.patchH2) h2.Poll(Rd, Log, (uint64_t)h, NowMs(), tab);
            else {
                hq_h1::State s;
                if (!hq_h1::Dump(Rd, Log, (uint64_t)h, NowMs(), h1, tab, &s)) {
                    if(rifle.at && GetTickCount64()>=rifle.until) rifle.End(Rd,(uint64_t)h,Log);
                    continue;
                }
                identity.Poll(Rd, Log, (uint64_t)h, NowMs(), s.tick);
                if(marked) Log("halo1 audio: marker tick=%d game=%d input=%x user=%d shown=%d wanted=%d trial=%d",
                    s.tick,s.gameState,s.inputFlags,s.userState[0],s.gfxShown,s.gfxWanted,(int)active);
                const bool ready=hq_files::trial.Ready(&objects);
                uint32_t cacheBytes = 0, cacheCrc = 0;
                const bool match = objects && (ready && s.gfxMapFlags == 7 &&
                    hq_h1::Load(Rd, (uint64_t)h + hq_a30::header + 8, cacheBytes) && cacheBytes == 195561369 &&
                    hq_h1::Load(Rd, (uint64_t)h + hq_a30::header + 100, cacheCrc) && cacheCrc == 0xfe74d899);
                const bool eligible = match && hq_trial::Eligible(s, ready);
                bool start=false;
                if(toggle && !active && !failed){
                    hq_a30::Sample live={};
                    live.Read(Rd,(uint64_t)h);
                    const bool workshop=match && live.valid && !strcmp(live.Starts(),"workshop") &&
                        !strcmp(live.Header(),"workshop");
                    start=hq_trial::LateStart(s,ready,workshop,toggle);
                    Log("halo1 late: F8 ready=%d workshop=%d tick=%d shown=%d want=%d start=%d",
                        (int)ready,(int)workshop,s.tick,s.gfxShown,s.gfxWanted,(int)start);
                }
                uint64_t ptr = 0;
                uint8_t raw = 0;
                const int request = hq_h1::Load(Rd, (uint64_t)h + 0x2e9fd48, ptr)
                    && hq_h1::Load(Rd, ptr, raw) ? (int)raw : -1;
                if (toggle && !start && !active)
                    Log("halo1 trial: F8 refused eligible=%d failed=%d", (int)eligible, (int)failed);
                if (!failed && (start || (active && (toggle || !eligible)))) {
                    Log("halo1 trial: source=%s tick=%d shown=%d want=%d preForce=%d",
                        start ? "F8-unlock" : toggle ? "F8-reset" : "restore", s.tick, s.gfxShown, s.gfxWanted, request);
                    uint32_t guid[4] = {};
                    uint64_t context = 0;
                    hq_h1::Load(Rd, (uint64_t)h + 0x2b22734, guid);
                    hq_h1::Load(Rd, (uint64_t)h + 0x1c33f58, context);
                    Log("halo1 gfx14.1: objects=%d context=%d id=%08x-%08x-%08x-%08x",
                        (int)(active ? appliedObjects : objects), (int)(context != 0), guid[0], guid[1], guid[2], guid[3]);
                    if (TrialSwitch(h, !active, active ? appliedObjects : objects)) {
                        active = !active;
                        appliedObjects = active && objects;
                    }
                    else failed = true;
                    Log("halo1 trial: active=%d failed=%d tick=%d eligible=%d rawForced=%d",
                        (int)active, (int)failed, s.tick, (int)eligible, (int)hq_h1::ClassicForced(s));
                }
                hq_sfx::Poll(s,identity.last,run,Log,rifle,Rd,(uint64_t)h,active && eligible);
                matrix.Poll(Rd,Log,(uint64_t)h,ptr,request,s,NowMs(),tab,marked,active,run);
                if (request != lastRequest || toggle) {
                    Log("halo1 trial: preForce=%d active=%d tick=%d", request, (int)active, s.tick);
                    lastRequest = request;
                }
            }
        }
        Sleep(1);
    }
}
#endif

#pragma warning(push)
#pragma warning(disable: 4702)   // the loop never ends
static DWORD WINAPI Worker(void*) {
    Sleep(200);                    // the engines are loaded by MCC shortly after its start
    MccInstall();                  // the shell is there from the first moment: its cap and traces
    ULONGLONG nextSummary = 1000;
    bool heldF9 = false, heldBypass=false, phaseHeld[3]={};
    unsigned marks = 0;
    hq_h1::GfxTrace gfx = {};
    for (;;) {
        const bool f9 = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
        if (f9 && !heldF9) {
            DWORD pid = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            if (pid == GetCurrentProcessId())
                Log("coop F9 marker #%u", ++marks);
        }
        heldF9 = f9;
        const bool bypassKey=(GetAsyncKeyState(VK_CONTROL)&0x8000) && (GetAsyncKeyState(VK_F10)&0x8000);
        if(bypassKey && !heldBypass && g_paceRole) {
            DWORD pid=0;
            GetWindowThreadProcessId(GetForegroundWindow(),&pid);
            if(pid==GetCurrentProcessId()) PaceToggle();
        }
        heldBypass=bypassKey;
        if(g_optNetLog && g_engines[0].loaded) {
            for(int j=0;j<3;++j) {
                const bool down=(GetAsyncKeyState(VK_F6+j)&0x8000)!=0;
                if(down && !phaseHeld[j]) {
                    DWORD pid=0;
                    GetWindowThreadProcessId(GetForegroundWindow(),&pid);
                    if(pid==GetCurrentProcessId()) {
                        g_diagPhase=(unsigned)j+1;
                        Log("halo2 diag marker F%d phase=%u requested_cap=%s",6+j,g_diagPhase,
                            j==0?"60":j==1?"120":"uncapped");
                    }
                }
                phaseHeld[j]=down;
            }
        }
        for (Engine& e : g_engines) {
            HMODULE h = GetModuleHandleW(e.dll);
            if (h && !e.loaded) {
                e.base = h;
                e.loaded = true;
                OnLoaded(e);
            } else if (!h && e.loaded) {
                e.loaded = false;
                if (!e.patchH2) gfx = {};
                Log("%s unloaded", e.name);
            }
            if (e.loaded) {
                Poll(e);
                if (!e.patchH2 && g_optH1Log) {
                    hq_h1::Dump(HqH1Read, Log, (uint64_t)e.base, NowMs(), gfx, ForegroundTab());
                    H1NetLog((uint32_t)NowMs());
                }
                if (e.patchH2) {
                    DumpH2Players(e);
                    DumpH2GamePlayers(e);
                    if (g_optNetLog) {
                        PollLostCallback(e);
                        DumpH2Phases(e);
                        if (g_optIfaceLog) PollMccIface(e);
                    }
                }
            }
        }
        if (NowMs() >= nextSummary) {
            for (Engine& e : g_engines) {
                if (e.loaded) Summary(e);
            }
            NetSummary(g_optNetLog != 0);
            nextSummary = NowMs() + 1000;
        }
        Sleep((DWORD)g_optPollMs);
    }
    return 0;
}
#pragma warning(pop)

static void LoadOptions() {
    wchar_t path[MAX_PATH], dir[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\HaloQuad\\haloquad.ini", dir);
    g_logAlways = GetPrivateProfileIntW(L"haloquad", L"LogAlways", 0, path) == 1;

    g_optH2Patch = GetPrivateProfileIntW(L"haloquad", L"h2_patch", 1, path) != 0;
    g_timed = GetPrivateProfileIntW(L"haloquad", L"h2_armory_timed", 1, path) != 0;
    g_transition = g_optH2Patch && GetPrivateProfileIntW(L"haloquad", L"h2_transition", 1, path) != 0;
    g_optH2Pass = GetPrivateProfileIntW(L"haloquad", L"h2_no_player_collision", 0, path) != 0;
    g_retryMs=GetPrivateProfileIntW(L"haloquad",L"h2_retry_ms",16,path);
    g_actionMs=GetPrivateProfileIntW(L"haloquad",L"h2_action_ms",8,path);
    if(g_retryMs>50) g_retryMs=16;
    if(g_actionMs>16) g_actionMs=8;
    g_optArmory = g_optH2Patch && GetPrivateProfileIntW(L"haloquad", L"h2_armory_auto", 1, path) != 0;
    g_optPollMs = (int)GetPrivateProfileIntW(L"haloquad", L"poll_ms", 1, path);
    if (g_optPollMs < 1) g_optPollMs = 1;
    g_optFakePlayers = (int)GetPrivateProfileIntW(L"haloquad", L"h2_fake_players", 0, path);
    g_optFakeMode = (int)GetPrivateProfileIntW(L"haloquad", L"h2_fake_mode", 2, path);
    if (g_optFakePlayers < 0) g_optFakePlayers = 0;
    if (g_optFakePlayers > 3) g_optFakePlayers = 3;
    if (g_optFakeMode != 1) g_optFakeMode = 2;
    g_optQuitToMcc = (int)GetPrivateProfileIntW(L"haloquad", L"h2_quit_to_mcc", -1, path);
    if (g_optQuitToMcc < -1) g_optQuitToMcc = -1;
    if (g_optQuitToMcc > 1) g_optQuitToMcc = 1;
    g_optFakeNetwork = GetPrivateProfileIntW(L"haloquad", L"h2_fake_network", 0, path) != 0;
    g_optNetLog = GetPrivateProfileIntW(L"haloquad", L"h2_netlog", 1, path) != 0;
    g_optIfaceLog = GetPrivateProfileIntW(L"haloquad", L"h2_ifacelog", 1, path) != 0;
    g_optOneLink = GetPrivateProfileIntW(L"haloquad", L"h2_one_link", 0, path) != 0;
    g_optBigSync = GetPrivateProfileIntW(L"haloquad", L"h2_big_sync", 1, path) != 0;
    g_optSyncBlocks = GetPrivateProfileIntW(L"haloquad", L"h2_sync_blocks", 1, path) != 0;
    g_optMccCap = GetPrivateProfileIntW(L"haloquad", L"mcc_campaign_cap", 1, path) != 0;
    g_optMccLog = GetPrivateProfileIntW(L"haloquad", L"mcc_log", 1, path) != 0;
    g_optH1Log = GetPrivateProfileIntW(L"haloquad", L"h1_log", 0, path) != 0;
    g_optH1Pass = GetPrivateProfileIntW(L"haloquad", L"h1_no_player_collision", 0, path) != 0;
    g_optH1Net = GetPrivateProfileIntW(L"haloquad", L"h1_net4", 0, path) != 0;
}

// ------------------------------------------------------------------ WTSAPI32 proxy

static HMODULE g_realWts;

// The real library is loaded on first use, never under the loader lock.
static BOOL CALLBACK LoadRealWts(PINIT_ONCE, PVOID, PVOID* ctx) {
    wchar_t path[MAX_PATH];
    GetSystemDirectoryW(path, MAX_PATH);
    wcscat_s(path, L"\\wtsapi32.dll");
    g_realWts = LoadLibraryW(path);
    *ctx = g_realWts;
    return g_realWts != NULL;
}

static HMODULE RealWts() {
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    PVOID ctx = NULL;
    InitOnceExecuteOnce(&once, LoadRealWts, NULL, &ctx);
    return (HMODULE)ctx;
}

static FARPROC Real(const char* name) {
    HMODULE m = RealWts();
    return m ? GetProcAddress(m, name) : NULL;
}

extern "C" {

#pragma comment(linker, "/EXPORT:WTSRegisterSessionNotification=HqWTSRegisterSessionNotification")
BOOL __stdcall HqWTSRegisterSessionNotification(HWND hWnd, DWORD dwFlags) {
    auto fn = (BOOL(__stdcall*)(HWND, DWORD))Real("WTSRegisterSessionNotification");
    return fn ? fn(hWnd, dwFlags) : FALSE;
}

#pragma comment(linker, "/EXPORT:WTSUnRegisterSessionNotification=HqWTSUnRegisterSessionNotification")
BOOL __stdcall HqWTSUnRegisterSessionNotification(HWND hWnd) {
    auto fn = (BOOL(__stdcall*)(HWND))Real("WTSUnRegisterSessionNotification");
    return fn ? fn(hWnd) : FALSE;
}

#pragma comment(linker, "/EXPORT:WTSQueryUserToken=HqWTSQueryUserToken")
BOOL __stdcall HqWTSQueryUserToken(ULONG sessionId, PHANDLE token) {
    auto fn = (BOOL(__stdcall*)(ULONG, PHANDLE))Real("WTSQueryUserToken");
    return fn ? fn(sessionId, token) : FALSE;
}

#pragma comment(linker, "/EXPORT:WTSQuerySessionInformationW=HqWTSQuerySessionInformationW")
BOOL __stdcall HqWTSQuerySessionInformationW(HWND server, DWORD sessionId, INT cls, LPWSTR* buffer, DWORD* bytes) {
    auto fn = (BOOL(__stdcall*)(HANDLE, DWORD, INT, LPWSTR*, DWORD*))Real("WTSQuerySessionInformationW");
    return fn ? fn(server, sessionId, cls, buffer, bytes) : FALSE;
}

#pragma comment(linker, "/EXPORT:WTSFreeMemory=HqWTSFreeMemory")
void __stdcall HqWTSFreeMemory(PVOID memory) {
    auto fn = (void(__stdcall*)(PVOID))Real("WTSFreeMemory");
    if (fn) fn(memory);
}

}   // extern "C"

static BOOL CALLBACK StartOnce(PINIT_ONCE, PVOID, PVOID*) {
    InitializeCriticalSection(&g_logLock);
#ifdef HQ_SOLO_GFX
    g_t0 = GetTickCount64();
    wchar_t soloPath[MAX_PATH] = L"";
    LoadOptions();
    OpenLog(soloPath, MAX_PATH);
    Log("---- HaloQuad v0.14-h1.16-gfx15-solo start (a30 F3=prepare F4=fire F6=rifle-low F8=manual Tab=native F9=marker LogAlways=%d)", (int)g_logAlways);
    HANDLE worker = CreateThread(NULL, 0, SoloWorker, NULL, 0, NULL);
    if (worker) CloseHandle(worker);
    else Log("solo gfx: worker failed %lu", GetLastError());
#else
    InitializeCriticalSection(&g_netLock);
    QueryPerformanceFrequency(&g_diagFreq);
    InitializeCriticalSection(&g_traceLock);
    g_backTrace = (FnBackTrace)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "RtlCaptureStackBackTrace");
    if (!g_backTrace) g_backTrace = (FnBackTrace)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlCaptureStackBackTrace");
    g_vtCodeSize = ((size_t)H2_VT_SLOT_COUNT * HQ_VT_THUNK_SIZE + 0xFFF) & ~(size_t)0xFFF;
    g_vtCode = (uint8_t*)VirtualAlloc(NULL, g_vtCodeSize, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!g_vtCode) Log("iface: no memory for the call thunks - interface calls are not logged");
    else AllowThunks();
    g_t0 = GetTickCount64();
    wchar_t path[MAX_PATH] = L"";
    LoadOptions();
    OpenLog(path, MAX_PATH);
    HqHookLog = Log;
    wchar_t self[MAX_PATH] = L"";
    GetModuleFileNameW((HMODULE)&__ImageBase, self, MAX_PATH);
    g_mccBase = (const uint8_t*)GetModuleHandleW(L"MCC-Win64-Shipping.exe");
    g_mccEnd = g_mccBase ? g_mccBase + ImageSize(g_mccBase) : NULL;
    Log("---- HaloQuad v0.14-h2.6-retry start (h2_armory_auto=%d): %ws (h2_patch=%d poll_ms=%d h2_fake_players=%d h2_fake_mode=%d "
        "h2_fake_network=%d h2_quit_to_mcc=%d h2_netlog=%d h2_ifacelog=%d h2_one_link=%d h2_big_sync=%d "
        "h2_sync_blocks=%d mcc_campaign_cap=%d mcc_log=%d h1_log=%d h1_net4=%d)", g_optArmory, self,
        g_optH2Patch, g_optPollMs, g_optFakePlayers, g_optFakeMode, g_optFakeNetwork, g_optQuitToMcc, g_optNetLog,
        g_optIfaceLog, g_optOneLink, g_optBigSync, g_optSyncBlocks, g_optMccCap, g_optMccLog, g_optH1Log, g_optH1Net);
    if (g_mccBase) {
        Log("mcc loaded: base %p, size %#zx", g_mccBase, ImageSize(g_mccBase));
    } else {
        Log("mcc: MCC-Win64-Shipping.exe is not loaded - the shell's campaign cap is not opened");
    }
    HANDLE t = CreateThread(NULL, 0, Worker, NULL, 0, NULL);
    if (t) CloseHandle(t);
#endif
    return TRUE;
}

static void Start() {
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    PVOID ctx = NULL;
    InitOnceExecuteOnce(&once, StartOnce, NULL, &ctx);
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        Start();
    }
    return TRUE;
}
