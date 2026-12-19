// Runs the vtable-slot installation of hq_vtlog.h on a copy of halo2.dll mapped as an image (no
// code of the engine runs): shows which of the engine's interface slots can be logged and why
// one cannot.   slotprobe.exe <halo2.dll>
#include <windows.h>
#include <cstdio>
#include <cstring>
#include "../src/hq_offsets.h"
#include "../src/hq_vtlog.h"

static void VtLogger(int id, const uint64_t* regs) { (void)id; (void)regs; }

static int TextSize(const IMAGE_NT_HEADERS* nt, const IMAGE_SECTION_HEADER* sec) {
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        if (memcmp(sec[i].Name, ".text", 6) == 0) return (int)sec[i].Misc.VirtualSize;
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: slotprobe.exe <halo2.dll>\n"); return 2; }
    HMODULE h = LoadLibraryExA(argv[1], NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (!h) { printf("cannot map: %lu\n", GetLastError()); return 1; }
    uint8_t* base = (uint8_t*)h;
    auto dos = (const IMAGE_DOS_HEADER*)base;
    auto nt = (const IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    auto sec = (const IMAGE_SECTION_HEADER*)((const uint8_t*)nt + 24 + nt->FileHeader.SizeOfOptionalHeader);
    const uint8_t* end = base + nt->OptionalHeader.SizeOfImage;
    // the thunks, as StartOnce allocates them
    uint8_t* code = (uint8_t*)VirtualAlloc(NULL, (size_t)HQ_VT_THUNK_SIZE * H2_VT_SLOT_COUNT, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (!code) { printf("no memory\n"); return 1; }
    int n = 0, total = 0;
    for (int id = 0; id < H2_VT_SLOT_COUNT; ++id) {
        const H2VtSlot& def = kH2VtSlots[id];
        if (def.table == VT_MCC) continue;
        ++total;
        uint32_t vtable = def.table == VT_INNER ? H2_VT_INNER : H2_VT_TOP;
        void** slot = (void**)(base + vtable + 8u * def.index);
        uint64_t cur = 0;
        memcpy(&cur, slot, 8);
        bool inImage = cur >= (uint64_t)base && cur < (uint64_t)end;
        printf("%-12s [%2d] %p %s", def.table == VT_INNER ? "engine inner" : "engine top", (int)def.index, (void*)cur,
               inImage ? "in image" : "NOT IN IMAGE");
        if (!inImage) { printf("  -> skipped\n"); continue; }
        uint8_t* thunk = code + (size_t)id * HQ_VT_THUNK_SIZE;
        HqVtEmit(thunk, id, VtLogger, (void*)cur);
        bool ok = HqVtPatch(slot, thunk);
        printf("  patch %s (error %lu), slot now %p\n", ok ? "ok" : "FAILED", GetLastError(), *slot);
        n += ok;
    }
    printf("%d of %d slots patched\n", n, total);
    return 0;
}
