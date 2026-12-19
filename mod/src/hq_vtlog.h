// hq_vtlog.h - logs the calls that go through one vtable slot, without changing them.
//
// Used for the interface objects the engine and MCC's shell hand each other: the slots are
// replaced in the vtable itself, so every caller of the object is seen.
//
// Layout of a thunk (one per slot, 272 bytes = 17 x 16, written by HqVtEmit):
//   sub rsp,0C8h ; save xmm0..5 at [rsp+28h..87h] and rax,rcx,rdx,r8,r9,r10,r11 at
//   [rsp+90h..C7h] into the frame
//   call the logger with (slot id, rsp+90h)
//   restore everything ; add rsp,0C8h ; jmp [rip+0] <original function>
// [rsp..rsp+27h] is left alone: the logger's return address and its shadow space.
// The logger gets: regs[0] = rax, regs[1] = rcx, regs[2] = rdx, regs[3] = r8, regs[4] = r9,
// regs[5] = r10, regs[6] = r11 as they came in; regs[7] is the return address of the call,
// regs[8..11] the caller's shadow space and from regs[12] on the arguments the caller put on
// the stack (the fifth and following ones). The jump at the end leaves the caller's stack
// arguments and its return address where they are: the original function runs exactly as if it
// had been called directly, and its result (rax, xmm0) is the caller's.
#pragma once
#include <windows.h>
#include <stdint.h>
#include <string.h>

typedef void (*HqVtLogger)(int id, const uint64_t* regs);

enum { HQ_VT_FRAME = 0xC8, HQ_VT_REGS = 0x90, HQ_VT_THUNK_SIZE = 272, HQ_VT_THUNK_USED = 261 };

// Every stack displacement is written as disp32: a disp8 is signed, so 0xC8 would mean -56.
static uint8_t* HqVtEmit(uint8_t* code, int id, HqVtLogger logger, void* orig) {
    uint8_t* p = code;
    auto d32 = [&p](uint32_t v) { memcpy(p, &v, 4); p += 4; };
    auto rspOp = [&p, &d32](uint8_t op) {                   // 48 81 <op> imm32: add / sub rsp,imm32
        *p++ = 0x48; *p++ = 0x81; *p++ = op; d32(HQ_VT_FRAME);
    };
    auto gpr = [&p, &d32](bool store, int r, int disp) {    // mov [rsp+disp32],r64 / mov r64,[rsp+disp32]
        *p++ = (uint8_t)(r >= 8 ? 0x4C : 0x48);
        *p++ = (uint8_t)(store ? 0x89 : 0x8B);
        *p++ = (uint8_t)(0x84 | ((r & 7) << 3));            // mod = 10, rm = 100 (SIB follows)
        *p++ = 0x24;                                        // SIB: base rsp, no index
        d32((uint32_t)disp);
    };
    auto xmm = [&p, &d32](bool store, int n, int disp) {    // movups [rsp+disp32],xmm(n) / movups xmm(n),[rsp+disp32]
        *p++ = 0x0F;
        *p++ = (uint8_t)(store ? 0x11 : 0x10);
        *p++ = (uint8_t)(0x84 | (n << 3));
        *p++ = 0x24;
        d32((uint32_t)disp);
    };
    static const int kRegs[7] = {0 /*rax*/, 1 /*rcx*/, 2 /*rdx*/, 8, 9, 10, 11};

    rspOp(0xEC);                                           // sub rsp,FRAME
    for (int j = 0; j < 6; ++j) xmm(true, j, 0x28 + 0x10 * j);
    for (int i = 0; i < 7; ++i) gpr(true, kRegs[i], HQ_VT_REGS + 8 * i);
    *p++ = 0xB9; d32((uint32_t)id);                        // mov ecx,id
    *p++ = 0x48; *p++ = 0x8D; *p++ = 0x94; *p++ = 0x24; d32(HQ_VT_REGS);   // lea rdx,[rsp+REGS]
    *p++ = 0x48; *p++ = 0xB8; memcpy(p, &logger, 8); p += 8;               // mov rax,logger
    *p++ = 0xFF; *p++ = 0xD0;                              // call rax
    for (int i = 0; i < 7; ++i) gpr(false, kRegs[i], HQ_VT_REGS + 8 * i);
    for (int j = 0; j < 6; ++j) xmm(false, j, 0x28 + 0x10 * j);
    rspOp(0xC4);                                           // add rsp,FRAME
    *p++ = 0xFF; *p++ = 0x25; d32(0);                      // jmp [rip+0]
    memcpy(p, &orig, 8); p += 8;
    return p;
}

// Makes `slot` (a vtable entry, 8-byte aligned) call the thunk from now on.
static bool HqVtPatch(void** slot, void* thunk) {
    if (((uintptr_t)slot & 7) != 0) return false;
    DWORD old;
    if (!VirtualProtect(slot, 8, PAGE_EXECUTE_READWRITE, &old)) return false;
    InterlockedExchangePointer((void* volatile*)slot, thunk);
    VirtualProtect(slot, 8, old, &old);
    return true;
}
