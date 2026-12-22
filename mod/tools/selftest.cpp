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
#include "../src/hq_h1_net.h"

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
    printf("halo1 table: %s (%d mismatches)\n", bad ? "WRONG BUILD OR TABLE" : "matches the file", bad);
    free(d);
    return bad ? 1 : 0;
}

// The Halo 1 reader on a made-up image of the engine's globals (a host with one client), laid out
// the way the decompiled code reads it: the log must show exactly what was put in.
static const uint8_t* g_h1Img;
static uint64_t g_h1ImgSize;
static bool H1TestRead(const void* addr, void* out, size_t n) {
    uint64_t a = (uint64_t)(uintptr_t)addr;
    if (a < (uint64_t)(uintptr_t)g_h1Img || a + n > (uint64_t)(uintptr_t)g_h1Img + g_h1ImgSize) return false;
    memcpy(out, addr, n);
    return true;
}

static int TestH1() {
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
              offsetof(Raw, need) == 0x58,
          "RAW input layout");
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
    Net net;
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
    r1->pause = 0; r1->started = 1; r1->ack = 100; r1->need = 120;
    r2->pause = 1; r2->started = 1; r2->ack = 90;  r2->need = 200;
    r3->pause = 0; r3->started = 0; r3->ack = 150; r3->need = 91;
    Unified u;
    Unify(net, u);
    check(u.guests == 3 && u.pause == 1 && u.started == 0 && u.ack == 90 && u.need == 91,
          "pause OR, started AND, smallest acknowledgement");
    net.have[2] = 0;      // guest 2 left
    Unify(net, u);
    check(u.guests == 2 && u.pause == 0 && u.ack == 100 && u.need == 91, "a guest that left does not count");
    memset(net.have, 0, sizeof(net.have));
    Unify(net, u);
    check(u.guests == 0 && u.started == 0 && u.ack == 0, "no guest: not started, nothing acknowledged");

    // what one guest is sent
    int32_t plan[kPerGuest], next = 0;
    check(PlanSend(11, 10, 11, 9, plan, &next) == 0 && next == 11, "empty queue: nothing");
    check(PlanSend(10, 12, 13, 9, plan, &next) == 3 && plan[0] == 10 && plan[1] == 11 && plan[2] == 12 && next == 13,
          "nothing new: the three oldest again");
    check(PlanSend(10, 13, 13, 9, plan, &next) == 3 && plan[0] == 13 && plan[1] == 10 && plan[2] == 11 && next == 14,
          "a new record first, then the oldest");
    check(PlanSend(10, 19, 11, 9, plan, &next) == 3 && plan[0] == 11 && plan[1] == 12 && plan[2] == 13 && next == 14,
          "a guest far behind: the next three in order");
    check(PlanSend(10, 12, 5, 9, plan, &next) == 3 && plan[0] == 10 && next == 13, "behind the queue: from its first record");
    check(PlanSend(10, 12, 10, 11, plan, &next) == 3 && plan[0] == 12 && plan[1] == 10 && plan[2] == 11 && next == 13,
          "behind its own acknowledgement: the unconfirmed one, then the oldest");
    check(PlanSend(10, 12, 12, 9, plan, &next) == 3 && plan[0] == 12 && plan[1] == 10 && plan[2] == 11 && next == 13,
          "one new record, two old ones");
    check(PlanSend(5, 300, 301, -1, plan, &next) == 3 && plan[0] == 5 && plan[1] == 6 && plan[2] == 7, "no acknowledgement yet: from the first");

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

int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, NULL, _IONBF, 0);             // what printed before a crash must be visible
    if (argc < 2) {
        fwprintf(stderr, L"usage: selftest.exe <path to WTSAPI32.dll> [path to halo2.dll [path to MCC-Win64-Shipping.exe [path to halo1.dll]]]\n");
        return 2;
    }
    int hookFails = TestHooks();
    hookFails += TestVtLog();
    hookFails += TestSync();
    hookFails += TestH1();
    hookFails += TestH1Net();
    if (argc > 2) hookFails += CheckOffsets(argv[2]);
    if (argc > 3) hookFails += CheckMcc(argv[3]);
    if (argc > 4) hookFails += CheckH1(argv[4]);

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
    fseek(f, -(LONG)sizeof(char) * 600, SEEK_END);
    char buf[601] = {0};
    fread(buf, 1, 600, f);
    fclose(f);
    printf("---- log tail ----\n%s", buf);
    if (!strstr(buf, "HaloQuad v") || !strstr(buf, " start")) return 1;
    return hookFails;
}
