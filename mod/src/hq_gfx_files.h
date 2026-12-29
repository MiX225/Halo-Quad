#pragma once
// Only the selected MCC modules' ordinary imports. A30 trial is opt-in.
#include <windows.h>
#include <stdio.h>
#include <intrin.h>
#include <initializer_list>

namespace hq_files {
using Logger = void (*)(const char*, ...);
static Logger logger;

inline bool Asset(const wchar_t* name) {
    const wchar_t* ext = name ? wcsrchr(name, L'.') : nullptr;
    if (!ext) return false;
    for (auto suffix : {L".map", L".s3dpak", L".imeta", L".fmeta", L".ipak", L".fsb", L".fev",
                        L".pck", L".pak", L".csv", L".sdc", L".sdrc"})
        if (!_wcsicmp(ext, suffix)) return true;
    return false;
}

inline void Record(const wchar_t* path, const char* api, bool ok, DWORD error, void* caller) {
    if (!logger || !Asset(path)) return;
    MEMORY_BASIC_INFORMATION info = {};
    VirtualQuery(caller, &info, sizeof(info));
    char name[4096] = {};
    if (!WideCharToMultiByte(CP_UTF8, 0, path, -1, name, sizeof(name), nullptr, nullptr))
        strcpy_s(name, "<path too long>");
    logger("gfx file: module=%p rva=%llx api=%s ok=%d err=%lu path=%s", info.AllocationBase,
        (unsigned long long)((uintptr_t)caller - (uintptr_t)info.AllocationBase),
        api, (int)ok, ok ? 0UL : error, name);
}
inline void Record(const char* path, const char* api, bool ok, DWORD error, void* caller) {
    if (!path || !strrchr(path, '.')) return;
    wchar_t wide[2048];
    if (MultiByteToWideChar(CP_ACP, 0, path, -1, wide, _countof(wide)))
        Record(wide, api, ok, error, caller);
}
// Keep the actual system entry points independent of the instrumented import slots.
static decltype(&CreateFileW) fileW;
static decltype(&CreateFileA) fileA;
static decltype(&GetFileAttributesW) attrW;
static decltype(&GetFileAttributesA) attrA;
static decltype(&ReadFile) readFile;
static decltype(&CloseHandle) closeFile;
// Disk reads are timing evidence only: FMOD can buffer them ahead of playback.
enum BankKind { MusicBank, StreamBank, CineBank, MapBank };
inline const char* Label(BankKind k) {
    return k==MapBank?"a30":k==CineBank?"cinematic":k==StreamBank?"stream":"music";
}
inline BankKind Identify(const char* name) {
    return !_stricmp(name,"a30.map")?MapBank:!_stricmp(name,"cinematic.fsb")?CineBank:
           !_stricmp(name,"sounds_stream.fsb")?StreamBank:MusicBank;
}
inline BankKind Identify(const wchar_t* name) {
    return !_wcsicmp(name,L"a30.map")?MapBank:!_wcsicmp(name,L"cinematic.fsb")?CineBank:
           !_wcsicmp(name,L"sounds_stream.fsb")?StreamBank:MusicBank;
}
// A30 Workshop CRC fe74d899. Multiple chunks can share a single disk request.
// Bits 0..5 music, 6..9 foley, 10..13 assault rifle, 14 pistol.
inline unsigned MapMask(ULONGLONG pos,DWORD bytes) {
    if(!bytes || pos>=166023981) return 0;
    static const DWORD ranges[][2]={
        {165816200,165845906},{165845906,165888504},{165888504,165932918},
        {165932918,165980029},{165980029,166015184},{166015184,166023981},
        {165691627,165698637},{165698637,165732704},{165732704,165779531},{165779531,165816200},
        {107400422,107409134},{107409134,107417846},{107417846,107425298},{107425298,107435162},
        {141425356,141441916}
    };
    unsigned bits=0;
    for(unsigned i=0;i<_countof(ranges);++i)
        if(pos<ranges[i][1] && pos+bytes>ranges[i][0]) bits|=1u<<i;
    return bits;
}
// Workshop A30 exact sample starts from the sound tag permutation lists.
// A match is a disk request, not a playback event. Cached sounds need no read.
inline const char* SfxAt(ULONGLONG offset) {
    if(offset<107400422 || offset>155445353) return nullptr;
    struct Row {unsigned tag; const char* name; DWORD start[8];};
    static const Row rows[]={
        {320,"assault_rifle/fire",{107400422,107409134,107417846,107425298}},
        {1193,"assault_rifle/weapon_ready",{136182136}},
        {1220,"dirt/walk",{136211152,136218820,136226308,136234300,136240420,136250284}},
        {1221,"gravel/walk",{136257736,136266664,136275700,136284088,136292872,136301836}},
        {1222,"grtcement/walk",{136310296,136317136,136323940,136331464,136338700,136345864}},
        {1223,"snow/walk",{136352632,136361632,136369984,136378480,136387084,136395400}},
        {1224,"wood/walk",{136404508,136409008,136413760,136419484,136423984,136429780}},
        {1225,"grating/walk",{136435252,136442308,136449040,136456708,136464124,136471432}},
        {1226,"cleancement/walk",{136479028,136486228,136492492,136500268,136506856,136514164}},
        {1227,"marble/walk",{136520896,136524604,136529536,136534720,136538968,136543720}},
        {1229,"water/walk",{136548184,136554592,136559632,136564672,136569928}},
        {1230,"grass/walk",{136575832,136582852,136590916,136598836,136606396,136612732}},
        {1231,"dirt/run",{136621696,136625800,136630300,136633360,136637680,136641136}},
        {1232,"gravel/run",{136644808,136648624,136653340,136657516,136661692,136665904}},
        {1233,"grtcement/run",{136669936,136672780,136677532,136681312,136685020,136688692}},
        {1234,"snow/run",{136692400,136696432,136700248,136703956,136708384,136712956}},
        {1235,"wood/run",{136717024,136721524,136726384,136731244,136736644,136740928}},
        {1236,"grating/run",{136745536,136749136,136752772,136756840,136760440,136764220}},
        {1237,"cleancement/run",{136768180,136771996,136775776,136779556,136783264,136787260}},
        {1238,"marble/run",{136791076,136794136,136797376,136800724,136803820,136807024}},
        {1239,"water/run",{136809868,136814836,136819840,136824232,136830640,136835680,136840720,136845976}},
        {1240,"grass/run",{136851880,136855840,136859908,136863328,136866964,136870924}},
        {1560,"plasma_rifle/fire",{139736740,139746352,139756216,139768132,139780156}},
        {1910,"pistol/fire",{141425356}},
        {2643,"needler/fire",{155425553,155435453,155445353}},
    };
    for(const auto& row:rows) {
        if(offset<row.start[0]) break;
        for(auto pos:row.start) {
            if(!pos || pos>offset) break;
            if(pos==offset) return row.name;
        }
    }
    return nullptr;
}
struct Bank { HANDLE handle; ULONGLONG next, report; BankKind kind; bool known; unsigned id, reads, hits; };
static unsigned serial;
static Bank banks[64] = {};
static SRWLOCK bankLock = SRWLOCK_INIT;
static volatile LONG bankCount;
inline bool Music(const char* name) { return !_stricmp(name, "sounds_music.fsb"); }
inline bool Music(const wchar_t* name) { return !_wcsicmp(name, L"sounds_music.fsb"); }
// Disk ranges for the installed H1 banks. Overlap does not imply playback.
inline const char* Overlap(BankKind kind, ULONGLONG offset, DWORD bytes) {
    if (!bytes || offset > 0xffffffffULL) return "-";
    if (kind==MapBank) return MapMask(offset,bytes)?"embedded":"-";
    if (kind==CineBank) return offset<85976448 && offset+bytes>84084288?"a30_1_intro_foley.wav":"-";
    if (kind==MusicBank && offset < 194022528 && offset+bytes > 191732800) return "strnglp2";
    if (kind==MusicBank && offset < 725150880 && offset+bytes > 721722720) return "a30_insertion_music_5.1mix";
    if (kind==StreamBank && offset < 4453984 && offset+bytes > 3311264) return "a30_insertion_music";
    if (kind==StreamBank && offset < 113778016 && offset+bytes > 112955776) return "a30_insertion_foley";
    return "-";
}
template<class C> inline void WatchBank(const C* path, HANDLE handle) {
    if (!path || handle == INVALID_HANDLE_VALUE) return;
    const C* name = path;
    for (auto p = path; *p; ++p) if (*p == '\\' || *p == '/') name = p+1;
    BankKind kind=Identify(name);
    if (kind==MusicBank && !Music(name)) return;
    LARGE_INTEGER size={};
    const LONGLONG expected[]={957160032,159293408,234465120,195561369};
    bool known=GetFileSizeEx(handle,&size) && size.QuadPart==expected[kind];
    if(kind==MapBank && !known) return;
    AcquireSRWLockExclusive(&bankLock);
    unsigned id=0;
    for (auto& b : banks) if (!b.handle) {
        id=++serial;
        b = {handle, UINT64_MAX, 0, kind, known, id, 0, 0};
        InterlockedIncrement(&bankCount);
        break;
    }
    ReleaseSRWLockExclusive(&bankLock);
    if(logger) logger("halo1 music: fsb %s bank=%s id=%u bytes=%lld known=%d",
        id?"open":"overflow",Label(kind),id,size.QuadPart,(int)known);
}
static BOOL WINAPI CloseTrace(HANDLE file) {
    if (bankCount && file) {
        DWORD err = GetLastError();
        Bank closed={};
        AcquireSRWLockExclusive(&bankLock);
        for (auto& b : banks) if (b.handle == file) {
            closed=b;
            b = {};
            InterlockedDecrement(&bankCount);
        }
        ReleaseSRWLockExclusive(&bankLock);
        if(closed.id && logger) logger("halo1 music: fsb close bank=%s id=%u reads=%u overlaps=%u",
            Label(closed.kind),closed.id,closed.reads,closed.hits);
        SetLastError(err);
    }
    return closeFile(file);
}
static BOOL WINAPI ReadTrace(HANDLE file, LPVOID buf, DWORD size, LPDWORD got, LPOVERLAPPED ov) {
    BankKind kind=MusicBank;
    bool report = false, known=false;
    unsigned id=0, seq=0;
    ULONGLONG offset = UINT64_MAX;
    if (bankCount && file) {
        const DWORD saved = GetLastError();
        AcquireSRWLockExclusive(&bankLock);
        for (auto& b : banks) if (b.handle == file) {
            LARGE_INTEGER pos = {};
            if (ov) offset = ((ULONGLONG)ov->OffsetHigh << 32) | ov->Offset;
            else if (SetFilePointerEx(file, {}, &pos, FILE_CURRENT)) offset = pos.QuadPart;
            const auto now = GetTickCount64();
            kind=b.kind; known=b.known;
            id=b.id; seq=++b.reads;
            bool hit=known && (*Overlap(kind,offset,size)!='-' || (kind==MapBank && SfxAt(offset)));
            if(hit) ++b.hits;
            report = hit || (kind!=MapBank && (now>=b.report || offset!=b.next));
            if (report) b.report = now + 1000;
            b.next = offset == UINT64_MAX ? offset : offset + size;
            break;
        }
        ReleaseSRWLockExclusive(&bankLock);
        SetLastError(saved);
    }
    BOOL result = readFile(file, buf, size, got, ov);
    if (report) {
        DWORD err = GetLastError();
        if(kind==MapBank) {
            unsigned mask=MapMask(offset,size);
            if(auto sample=SfxAt(offset))
                logger("halo1 sfx: read=%s offset=%llu id=%u seq=%u status=%lu",sample,offset,id,seq,result?0UL:err);
            logger("halo1 audio: map read offset=%llu request=%lu status=%lu id=%u seq=%u music=%02x foley=%x rifle=%x pistol=%u",
                offset,size,result?0UL:err,id,seq,mask&63,(mask>>6)&15,(mask>>10)&15,mask>>14);
        } else logger("halo1 music: fsb read offset=%llu request=%lu status=%lu bank=%s overlap=%s id=%u seq=%u",
               offset, size, result ? 0UL : err, Label(kind),
               known?Overlap(kind,offset,size):"unknown",id,seq);
        SetLastError(err);
    }
    return result;
}

// Manual one-launch selection, before Workshop map identity is available.
enum : unsigned { Meta = 3, Pak = 4, ImagePak = 5, All = 7 };
inline char Variant(unsigned mask) {
    return mask == All ? 'A' : mask == Meta ? 'B' : mask == Pak ? 'C' : mask == ImagePak ? 'D' : '-';
}
struct Trial {
    SRWLOCK lock;
    HMODULE h1;
    ULONGLONG until;
    unsigned opened, selected;
    bool started, failed, objects;

    void Reset(HMODULE module) {
        AcquireSRWLockExclusive(&lock);
        const unsigned previous = selected, done = opened;
        const bool error = failed;
        h1 = module;
        until = 0;
        opened = selected = 0;
        started = failed = objects = false;
        ReleaseSRWLockExclusive(&lock);
        if (previous) logger("halo1 a30: end variant=%c opened=%u required=%u failed=%d",
                             Variant(previous), done, previous, (int)error);
    }
    void Arm(ULONGLONG now, unsigned choice = All, bool extra = false) {
        AcquireSRWLockExclusive(&lock);
        if (!h1 || started || Variant(choice) == '-') {
            ReleaseSRWLockExclusive(&lock);
            logger("halo1 a30: selection ignored");
            return;
        }
        selected = until > now && selected == choice && objects == extra ? 0u : choice;
        objects = selected == ImagePak && extra;

        until = selected ? now + 90000 : 0;
        const unsigned current = selected;
        ReleaseSRWLockExclusive(&lock);
        logger("halo1 a30: variant=%c armed=%d required=%u objects=%d window_ms=90000",
               Variant(current), (int)(current != 0), current, (int)extra);
    }
    bool Ready(bool* extra = nullptr) {
        AcquireSRWLockShared(&lock);
        if (extra) *extra = objects;

        const bool result = started && selected && opened == selected && !failed;
        ReleaseSRWLockShared(&lock);
        return result;
    }
};
static Trial trial = {};
static const char* const fromA[] = {
    "halo1\\PREBUILD\\paks\\beavercreek.imeta", "halo1\\PREBUILD\\paks\\beavercreek.fmeta",
    "halo1\\PREBUILD\\paks\\beavercreek.s3dpak"
};
static const wchar_t* const toW[] = {
    L"halo1\\PREBUILD\\paks\\a30.imeta", L"halo1\\PREBUILD\\paks\\a30.fmeta",
    L"halo1\\PREBUILD\\paks\\a30.s3dpak"
};
inline const wchar_t* Target(const wchar_t*, int i) { return toW[i]; }
inline const char* Target(const char*, int i) {
    static const char* const names[] = {
        "halo1\\PREBUILD\\paks\\a30.imeta", "halo1\\PREBUILD\\paks\\a30.fmeta",
        "halo1\\PREBUILD\\paks\\a30.s3dpak"
    };
    return names[i];
}
template<class C> inline int Match(const C* path, DWORD access, DWORD mode, DWORD flags) {
    if (!path || access != GENERIC_READ || mode != OPEN_EXISTING || (flags & FILE_FLAG_DELETE_ON_CLOSE)) return -1;
    for (int i = 0; i < 3; ++i) {
        size_t n = 0;
        for (; fromA[i][n]; ++n) {
            int ch = path[n];
            if (ch == '/') ch = '\\';
            if (ch >= 'a' && ch <= 'z') ch -= 32;
            int ref = fromA[i][n];
            if (ref >= 'a' && ref <= 'z') ref -= 32;
            if (ch != ref) break;
        }
        if (!fromA[i][n] && !path[n]) return i;
    }
    return -1;
}

inline bool Begin(int i, uintptr_t caller, ULONGLONG now) {
    AcquireSRWLockExclusive(&trial.lock);
    bool use = trial.h1 && caller - (uintptr_t)trial.h1 == (i == 2 ? 0xcd03d : 0xccb5d) &&
        !trial.failed && (trial.selected & (1u << i)) && trial.opened != trial.selected &&
        (trial.started || trial.until > now);
    bool missing = false;
    if (use && !trial.started) {
        for (int j = 0; j < 3; ++j) {
            if (!(trial.selected & (1u << j))) continue;
            DWORD attr = attrW(toW[j]);
            if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) {
                trial.failed = true;
                missing = true;
                use = false;
                break;
            }
        }
        trial.started = true;
    }
    ReleaseSRWLockExclusive(&trial.lock);
    if (missing) logger("halo1 a30: incomplete package set, original paths retained");
    return use;
}

inline bool MissionMap(const wchar_t* path) {
    const wchar_t* name = path;
    for (auto p = path; *p; ++p) if (*p == L'\\' || *p == L'/') name = p + 1;
    return !_wcsicmp(name, L"a30.map") || !_wcsicmp(name, L"beavercreek.map");
}
inline bool MissionMap(const char* path) {
    const char* name = path;
    for (auto p = path; *p; ++p) if (*p == '\\' || *p == '/') name = p + 1;
    return !_stricmp(name, "a30.map") || !_stricmp(name, "beavercreek.map");
}
template<class C, class Fn, Fn* Original>
static HANDLE Dispatch(const C* path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa,
                       DWORD mode, DWORD flags, HANDLE tmpl, void* caller) {
    const int i = Match(path, access, mode, flags);
    if (i >= 0) {
        const DWORD saved = GetLastError();
        const bool use = Begin(i, (uintptr_t)caller, GetTickCount64());
        SetLastError(saved);
        if (use) {
            const C* replacement = Target(path, i);
            HANDLE result = (*Original)(replacement, access, share, sa, mode, flags, tmpl);
            DWORD err = GetLastError();
            AcquireSRWLockExclusive(&trial.lock);
            if (result != INVALID_HANDLE_VALUE) trial.opened |= 1u << i;
            else trial.failed = true;
            unsigned mask = trial.opened, selected = trial.selected;
            ReleaseSRWLockExclusive(&trial.lock);
            logger("halo1 a30: variant=%c from=%s to=%ws mask=%u required=%u ok=%d err=%lu",
                   Variant(selected), fromA[i], toW[i], mask, selected,
                   (int)(result != INVALID_HANDLE_VALUE), result == INVALID_HANDLE_VALUE ? 0UL : err);
            Record(replacement, "CreateFile-redirect", result != INVALID_HANDLE_VALUE, err, caller);
            SetLastError(err);
            return result;
        }
    }
    HANDLE result = (*Original)(path, access, share, sa, mode, flags, tmpl);
    DWORD err = GetLastError();
    Record(path, "CreateFile", result != INVALID_HANDLE_VALUE, err, caller);
    WatchBank(path, result);
    if (path && result != INVALID_HANDLE_VALUE && MissionMap(path)) {
        LARGE_INTEGER size = {};
        wchar_t resolved[1024] = {};
        DWORD n = GetFinalPathNameByHandleW(result, resolved, _countof(resolved), FILE_NAME_OPENED);
        char utf8[4096] = {};
        if (!n || n >= _countof(resolved) ||
            !WideCharToMultiByte(CP_UTF8, 0, resolved, -1, utf8, sizeof(utf8), nullptr, nullptr))
            strcpy_s(utf8, "<unknown>");
        logger("halo1 map handle: bytes=%lld path=%s", GetFileSizeEx(result, &size) ? size.QuadPart : -1LL, utf8);
    }
    SetLastError(err);
    return result;
}
template<class C, class Fn, Fn* Original>
static HANDLE WINAPI Open(const C* path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa,
                          DWORD mode, DWORD flags, HANDLE tmpl) {
    return Dispatch<C, Fn, Original>(path, access, share, sa, mode, flags, tmpl, _ReturnAddress());
}
template<class C, class Fn, Fn* Original>
static DWORD WINAPI Attr(const C* path) {
    DWORD result = (*Original)(path);
    DWORD err = GetLastError();
    Record(path, "attributes", result != INVALID_FILE_ATTRIBUTES, err, _ReturnAddress());
    SetLastError(err);
    return result;
}

// Use the game's dynamic UCRT for FILE objects, never the proxy's static CRT.
template<class C> struct Crt {
    using Fn = FILE* (__cdecl*)(const C*, const C*);
    using Secure = errno_t (__cdecl*)(FILE**, const C*, const C*);
    static Fn open;
    static Secure secure;
    static FILE* __cdecl OpenFileTrace(const C* path, const C* mode) {
        FILE* result = open(path, mode);
        DWORD err = GetLastError();
        Record(path, "fopen", result != nullptr, err, _ReturnAddress());
        SetLastError(err);
        return result;
    }
    static errno_t __cdecl SecureTrace(FILE** out, const C* path, const C* mode) {
        errno_t result = secure(out, path, mode);
        DWORD err = GetLastError();
        Record(path, "fopen_s", result == 0, (DWORD)result, _ReturnAddress());
        SetLastError(err);
        return result;
    }
};
template<class C> typename Crt<C>::Fn Crt<C>::open = nullptr;
template<class C> typename Crt<C>::Secure Crt<C>::secure = nullptr;


struct Binding { const char* name; void* original; void* trace; };
inline int Install(HMODULE module, const char* label, Logger log) {
    if (!module) return 0;
    if (!logger) logger = log;
    if (!fileW) {
        HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
        fileW = (decltype(fileW))GetProcAddress(kernel, "CreateFileW");
        fileA = (decltype(fileA))GetProcAddress(kernel, "CreateFileA");
        attrW = (decltype(attrW))GetProcAddress(kernel, "GetFileAttributesW");
        attrA = (decltype(attrA))GetProcAddress(kernel, "GetFileAttributesA");
        readFile = (decltype(readFile))GetProcAddress(kernel, "ReadFile");
        closeFile = (decltype(closeFile))GetProcAddress(kernel, "CloseHandle");
    }
    HMODULE crt = GetModuleHandleW(L"ucrtbase.dll");
    if (crt && !Crt<char>::open) {
        Crt<wchar_t>::secure = (Crt<wchar_t>::Secure)GetProcAddress(crt, "_wfopen_s");
        Crt<wchar_t>::open = (Crt<wchar_t>::Fn)GetProcAddress(crt, "_wfopen");
        Crt<char>::secure = (Crt<char>::Secure)GetProcAddress(crt, "fopen_s");
        Crt<char>::open = (Crt<char>::Fn)GetProcAddress(crt, "fopen");
    }
    const Binding list[] = {
        {"ReadFile", (void*)readFile, (void*)ReadTrace},
        {"CloseHandle", (void*)closeFile, (void*)CloseTrace},
        {"CreateFileW", (void*)fileW, (void*)Open<wchar_t, decltype(fileW), &fileW>},
        {"CreateFileA", (void*)fileA, (void*)Open<char, decltype(fileA), &fileA>},
        {"GetFileAttributesW", (void*)attrW, (void*)Attr<wchar_t, decltype(attrW), &attrW>},
        {"GetFileAttributesA", (void*)attrA, (void*)Attr<char, decltype(attrA), &attrA>},
        {"fopen", (void*)Crt<char>::open, (void*)Crt<char>::OpenFileTrace},
        {"_wfopen", (void*)Crt<wchar_t>::open, (void*)Crt<wchar_t>::OpenFileTrace},
        {"fopen_s", (void*)Crt<char>::secure, (void*)Crt<char>::SecureTrace},
        {"_wfopen_s", (void*)Crt<wchar_t>::secure, (void*)Crt<wchar_t>::SecureTrace}
    };
    auto base = (BYTE*)module;
    auto nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    const auto dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return 0;
    auto imports = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress);
    int count = 0;
    for (auto d = imports; d->Name; ++d) {
        if (!d->OriginalFirstThunk || !d->FirstThunk) continue;
        auto names = (IMAGE_THUNK_DATA*)(base + d->OriginalFirstThunk);
        auto slots = (IMAGE_THUNK_DATA*)(base + d->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            auto name = (IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData);
            for (auto& b : list) {
                if (strcmp((char*)name->Name, b.name)) continue;
                if ((!strcmp(label,"mcc") || !strcmp(label,"halo2")) &&
                    (b.trace == (void*)ReadTrace || b.trace == (void*)CloseTrace)) continue;
                auto slot = (void**)&slots->u1.Function;
                DWORD old, ignored;
                if (!b.original || *slot != b.original || !VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old)) {
                    log("gfx trace: %s skip %s", label, b.name);
                    break;
                }
                void* prev = InterlockedCompareExchangePointer(slot, b.trace, b.original);
                VirtualProtect(slot, sizeof(*slot), old, &ignored);
                if (prev == b.original) ++count;
                break;
            }
        }
    }
    log("gfx trace: %s module=%p imports=%d", label, module, count);
    return count;
}
}
