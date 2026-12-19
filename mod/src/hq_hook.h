// hq_hook.h - minimal x64 inline hook used by HaloQuad.
//
// Header-only so the self-test can exercise the same code on synthetic functions.
//
// Layout of an installed hook:
//   target:   E9 rel32 -> relay   (first bytes replaced; the rest of the function is untouched)
//   relay:    FF 25 00 00 00 00, <hook>        (a page allocated within 2 GB of the target)
//   trampoline: <copied whole instructions>, FF 25 .., <target + nCopy>   ("call the original")
//
// The patch is a single aligned 8-byte store, so a thread entering the function sees either the
// original or the patched code, never a mix. The copied instructions must not be RIP-relative.
#pragma once
#include <windows.h>
#include <stdint.h>
#include <string.h>

static void (*HqHookLog)(const char* fmt, ...);

// The engine is unloaded and loaded again for every mission start, and every load gets fresh hooks:
// trampolines and relays therefore come from pools that grow instead of one page per DLL load.
static uint8_t* g_hqCodePool[64];
static size_t g_hqCodeUsed[64];
static int g_hqCodePools;

static void* HqCodeAlloc(size_t n) {
    for (int i = 0; i < g_hqCodePools; ++i) {
        if (g_hqCodeUsed[i] + n <= 0x1000) {
            void* p = g_hqCodePool[i] + g_hqCodeUsed[i];
            g_hqCodeUsed[i] += n;
            return p;
        }
    }
    if (g_hqCodePools >= 64) return NULL;
    void* m = VirtualAlloc(NULL, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!m) return NULL;
    g_hqCodePool[g_hqCodePools] = (uint8_t*)m;
    g_hqCodeUsed[g_hqCodePools] = n;
    ++g_hqCodePools;
    return m;
}

// "jmp [rip+0]" followed by the absolute destination
static void HqWriteAbsJmp(uint8_t* at, void* dest) {
    at[0] = 0xFF;
    at[1] = 0x25;
    *(uint32_t*)(at + 2) = 0;
    *(void**)(at + 6) = dest;
}

// Relay pages are shared by all hooks that are within reach of them (a relay is 14 bytes).
static uint8_t* g_hqRelayPage[32];
static size_t g_hqRelayUsed[32];
static int g_hqRelayPages;

static uint8_t* HqRelayNear(uint8_t* target) {
    for (int i = 0; i < g_hqRelayPages; ++i) {
        int64_t d = (int64_t)g_hqRelayPage[i] - (int64_t)target;
        if (d > -(int64_t)0x7FFF0000 && d < (int64_t)0x7FFF0000 && g_hqRelayUsed[i] + 16 <= 0x1000) {
            uint8_t* p = g_hqRelayPage[i] + g_hqRelayUsed[i];
            g_hqRelayUsed[i] += 16;
            return p;
        }
    }
    for (int64_t i = 1; i < 0x8000; ++i) {            // 64 KB steps, up to 2 GB on each side
        for (int side = 0; side < 2; ++side) {
            uint8_t* p = target + (side ? i : -i) * 0x10000;
            if ((uintptr_t)p < 0x10000 || (uintptr_t)p > 0x7FFFFFFDFFFFULL) continue;
            void* m = VirtualAlloc(p, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
            if (m) {
                if (g_hqRelayPages < 32) {
                    g_hqRelayPage[g_hqRelayPages] = (uint8_t*)m;
                    g_hqRelayUsed[g_hqRelayPages] = 16;
                    ++g_hqRelayPages;
                }
                return (uint8_t*)m;
            }
        }
    }
    return NULL;
}

// Length of the x86-64 instruction at `code` - what compiler prologues consist of; at most 15
// bytes are looked at. 0 when the opcode is not one this decoder knows: the caller must then
// refuse instead of guessing. `flags`: 1 = addresses memory through RIP, 2 = a branch relative to
// itself (`rel` = its displacement): both need care inside a trampoline, which sits elsewhere.
static int HqInstLen(const uint8_t* code, int* flags, int32_t* rel) {
    size_t i = 0;
    bool op66 = false, op67 = false;
    uint8_t rex = 0;
    if (flags) *flags = 0;
    if (rel) *rel = 0;
    while (i < 14) {                                             // legacy prefixes
        uint8_t b = code[i];
        if (b == 0x66) op66 = true;
        else if (b == 0x67) op67 = true;
        else if (b != 0xF0 && b != 0xF2 && b != 0xF3 && b != 0x2E && b != 0x36 && b != 0x3E && b != 0x26 &&
                 b != 0x64 && b != 0x65) break;
        ++i;
    }
    if ((code[i] & 0xF0) == 0x40) {                              // REX
        rex = code[i];
        ++i;
    }
    int op = code[i++];
    int op2 = -1, op3 = -1;
    if (op == 0x0F) {
        op2 = code[i++];
        if (op2 == 0x38 || op2 == 0x3A) op3 = code[i++];
    }
    int imm = 0;                                   // bytes of immediate
    bool modrm = true;
    if (op3 >= 0) {
        imm = op2 == 0x3A ? 1 : 0;
    } else if (op2 >= 0) {
        if (op2 >= 0x80 && op2 <= 0x8F) {
            modrm = false;
            imm = 4;
            if (flags) *flags |= 2;
        } else if (op2 == 0x05 || op2 == 0x06 || op2 == 0x07 || op2 == 0x08 || op2 == 0x09 || op2 == 0x0B ||
                   op2 == 0x77 || (op2 >= 0x30 && op2 <= 0x35) || op2 == 0xA0 || op2 == 0xA1 || op2 == 0xA2 ||
                   op2 == 0xA8 || op2 == 0xA9 || (op2 >= 0xC8 && op2 <= 0xCF)) {
            modrm = false;
        } else if (op2 == 0x04 || op2 == 0x0A || op2 == 0x0C || op2 == 0x0E || op2 == 0x0F ||
                   (op2 >= 0x24 && op2 <= 0x27)) {
            return 0;
        } else if ((op2 >= 0x70 && op2 <= 0x73) || op2 == 0xA4 || op2 == 0xAC || op2 == 0xBA ||
                   (op2 >= 0xC2 && op2 <= 0xC6)) {
            imm = 1;
        }
    } else if (op <= 0x3D && (op & 7) <= 5) {                    // add..cmp: forms 0..3 with a modrm, 4 = al
        if ((op & 7) >= 4) {                                     //   and an immediate, 5 = eax and an immediate
            modrm = false;
            imm = ((op & 7) == 4) ? 1 : (op66 ? 2 : 4);
        }
    } else if (op == 0x63 || op == 0x69 || op == 0x6B || (op >= 0x84 && op <= 0x8F) || op == 0x80 || op == 0x81 ||
               op == 0x83 || (op >= 0xC0 && op <= 0xC1) || op == 0xC6 || op == 0xC7 || (op >= 0xD0 && op <= 0xD3) ||
               (op >= 0xD8 && op <= 0xDF) || op == 0xF6 || op == 0xF7 || op == 0xFE || op == 0xFF) {
        if (op == 0x80 || op == 0x83 || op == 0x6B || (op >= 0xC0 && op <= 0xC1) || op == 0xC6) imm = 1;
        else if (op == 0x81 || op == 0xC7 || op == 0x69) imm = op66 ? 2 : 4;
    } else {
        modrm = false;
        if (op == 0x68 || op == 0xA9) imm = op66 ? 2 : 4;
        else if (op == 0x6A || op == 0xA8 || op == 0xCD || op == 0xEB) imm = 1;
        else if (op == 0xC2) imm = 2;
        else if (op == 0xC8) imm = 3;                            // enter imm16, imm8
        else if (op == 0xE8 || op == 0xE9) imm = 4;
        else if ((op >= 0x70 && op <= 0x7F) || (op >= 0xB0 && op <= 0xB7) || (op >= 0xE0 && op <= 0xE7)) imm = 1;
        else if (op >= 0xB8 && op <= 0xBF) imm = (rex & 8) && !op66 ? 8 : (op66 ? 2 : 4);
        else if (op >= 0xA0 && op <= 0xA3) imm = op67 ? 4 : 8;
        else if (!((op >= 0x50 && op <= 0x5F) || (op >= 0x6C && op <= 0x6F) || (op >= 0x90 && op <= 0x9F) ||
                   (op >= 0xA4 && op <= 0xA7) || (op >= 0xAA && op <= 0xAF) || op == 0xC3 || op == 0xC9 ||
                   op == 0xCA || op == 0xCB || op == 0xCC || op == 0xCF || op == 0xD7 || (op >= 0xEC && op <= 0xEF) ||
                   op == 0xF1 || op == 0xF4 || op == 0xF5 || (op >= 0xF8 && op <= 0xFD))) {
            return 0;                               // invalid in 64-bit code, VEX, or not known here
        }
        if (op == 0xE8 || op == 0xE9 || op == 0xEB || (op >= 0x70 && op <= 0x7F) || (op >= 0xE0 && op <= 0xE3)) {
            if (flags) *flags |= 2;
        }
    }
    if (modrm) {
        uint8_t m = code[i++];
        int mod = m >> 6, rm = m & 7, reg = (m >> 3) & 7;
        if (rm == 4 && mod != 3) {                                   // SIB (not for a register operand)
            if (mod == 0 && (code[i] & 7) == 5 && !(rex & 1)) i += 4;   // disp32 behind it
            ++i;
        }
        if (mod == 1) i += 1;
        else if (mod == 2) i += 4;
        else if (mod == 0 && rm == 5) {
            i += 4;
            if (flags) *flags |= 1;
        }
        if (reg <= 1) {
            if (op == 0xF6) imm = 1;
            else if (op == 0xF7) imm = op66 ? 2 : 4;
        }
    }
    if (i + (size_t)imm > 15) return 0;
    if (rel && flags && (*flags & 2)) {
        if (imm == 1) *rel = (int8_t)code[i];
        else memcpy(rel, code + i, 4);
    }
    return (int)(i + (size_t)imm);
}

// The bytes a trampoline copies must be whole instructions that mean the same at another address:
// the copy length has to end where an instruction does (v0.13 cut `sub rsp,20h` in two and the
// host went down at the first call), nothing in it may address memory through RIP, and a branch
// may only lead inside the copy or to its first byte after it (where the trampoline jumps back to
// the original). `why` gets the reason when false.
static bool HqHookCopyOk(const uint8_t* target, size_t nCopy, const char** why) {
    if (why) *why = "";
    size_t at = 0;
    while (at < nCopy) {
        int flags = 0;
        int32_t rel = 0;
        int len = HqInstLen(target + at, &flags, &rel);
        if (len <= 0) {
            if (why) *why = "an opcode the hook code does not know";
            return false;
        }
        if (at + (size_t)len > nCopy) {
            if (why) *why = "the copy length cuts an instruction";
            return false;
        }
        if (flags & 1) {
            if (why) *why = "a RIP-relative instruction in the copy";
            return false;
        }
        if ((flags & 2) && ((int64_t)at + len + rel < 0 || (int64_t)at + len + rel > (int64_t)nCopy)) {
            if (why) *why = "a branch out of the copy";
            return false;
        }
        at += (size_t)len;
    }
    return true;
}

// Replaces the entry of `target` with a jump to `hook`. The first nCopy bytes must equal `expect`
// (whole instructions, no RIP-relative operands); with `orig` they are kept callable.
static bool HqHookInstall(uint8_t* target, size_t nCopy, const uint8_t* expect, void* hook, void** orig,
                          const char* what) {
    if (memcmp(target, expect, nCopy) != 0) {
        HqHookLog("hook  %-28s SKIPPED: unexpected code bytes at %p - unsupported build?", what, target);
        return false;
    }
    if (((uintptr_t)target & 7) != 0 || nCopy < 5) {
        HqHookLog("hook  %-28s SKIPPED: target %p is not suitable", what, target);
        return false;
    }
    const char* why = "";
    if (orig && !HqHookCopyOk(target, nCopy, &why)) {
        HqHookLog("hook  %-28s SKIPPED: %s (copy of %u bytes at %p)", what, why, (unsigned)nCopy, target);
        return false;
    }
    uint8_t* relay = HqRelayNear(target);
    if (!relay) {
        HqHookLog("hook  %-28s FAILED: no relay page near %p", what, target);
        return false;
    }
    uint8_t* tramp = NULL;
    if (orig) {
        tramp = (uint8_t*)HqCodeAlloc(32);
        if (!tramp) {
            HqHookLog("hook  %-28s FAILED: no trampoline memory", what);
            return false;
        }
        memcpy(tramp, target, nCopy);
        HqWriteAbsJmp(tramp + nCopy, target + nCopy);
        *orig = tramp;
    }
    HqWriteAbsJmp(relay, hook);

    uint8_t patch[8];
    patch[0] = 0xE9;
    int64_t rel = (int64_t)relay - ((int64_t)target + 5);
    if (rel < -(int64_t)0x80000000 || rel > 0x7FFFFFFF) {
        HqHookLog("hook  %-28s FAILED: relay too far", what);
        return false;
    }
    *(int32_t*)(patch + 1) = (int32_t)rel;
    memcpy(patch + 5, target + 5, 3);                 // never executed, keeps the 8-byte store simple
    DWORD old;
    if (!VirtualProtect(target, 8, PAGE_EXECUTE_READWRITE, &old)) {
        HqHookLog("hook  %-28s FAILED: VirtualProtect (%lu)", what, GetLastError());
        return false;
    }
    InterlockedExchange64((volatile LONG64*)target, *(LONG64*)patch);
    FlushInstructionCache(GetCurrentProcess(), target, 8);
    VirtualProtect(target, 8, old, &old);
    HqHookLog("hook  %-28s installed at %p (relay %p)", what, target, relay);
    return true;
}
