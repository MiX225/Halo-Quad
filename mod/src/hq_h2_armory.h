#pragma once
// MCC 1.3528, Workshop 3730810482. Called synchronously after a successful
// campaign load. No cached scenario pointers survive a level transition.
namespace hq_armory {
constexpr size_t syntaxRva = 0x15F2160;
constexpr int count = 7401;
struct Node {
    uint16_t salt, op, type, flags;
    uint32_t next, source, value;
};
static_assert(sizeof(Node)==20, "HS datum size");
struct Array {
    char name[32];
    int capacity, stride;
    uint8_t alignment, valid;
    uint16_t flags;
    uint8_t metadata[28];
    int64_t offset;
};
static_assert(sizeof(Array)==80, "script array header");
inline uint32_t Fingerprint(const Node* n, int first, int last) {
    uint32_t h=2166136261u;
    for(int i=first;i<=last;++i) {
        // Unused entries are marked by a zero salt. Primitive values can
        // be resolved again by the runtime (object references, strings).
        int size=!n[i].salt ? 2 : (n[i].flags&1) ? 16 : 20;
        auto p=reinterpret_cast<const uint8_t*>(&n[i]);
        for(int j=0;j<size;++j) h=(h^p[j])*16777619u;
    }
    return h;
}
inline uint32_t Ref(const Node* n, int i) {
    return (uint32_t(n[i].salt)<<16)|uint32_t(i);
}
inline bool Writable(const Node* n, int endIndex=4977) {
    uintptr_t p=(uintptr_t)(n+3847), end=(uintptr_t)(n+endIndex);
    while(p<end) {
        MEMORY_BASIC_INFORMATION m={};
        if(!VirtualQuery((void*)p,&m,sizeof(m)) || m.State!=MEM_COMMIT ||
           (m.Protect!=PAGE_READWRITE && m.Protect!=PAGE_WRITECOPY)) return false;
        uintptr_t limit=(uintptr_t)m.BaseAddress+m.RegionSize;
        if(limit<=p) return false;
        p=limit;
    }
    return true;
}
inline const char* Apply(Node* n, uint32_t& fingerprint) {
    if(Fingerprint(n,6887,6888)!=0x5c5cd558) return "skip mission";
    fingerprint=Fingerprint(n,3833,5018);
    if(fingerprint==0xa3af199a)
        return n[3849].value==0xffff003c && n[4026].value==0xffff003c ?
            "already Auto" : "skip different timer";
    if(fingerprint==0x57a21dba) return "skip Player0";
    if(fingerprint!=0xf828b9ba) return "skip unknown script";
    if(!Writable(n)) return "skip read-only script";
    // Same expression links as MakeArmory Auto. Reuse the compiled sleep
    // prototype but retain each destination's datum identifier.
    for(int delta=0;delta<=177;delta+=177) {
        int w=3847+delta;
        for(int j=0;j<3;++j) {
            uint16_t salt=n[w+j].salt;
            n[w+j]=n[4799+j];
            n[w+j].salt=salt;
        }
        n[w].value=Ref(n,w+1);
        n[w].next=Ref(n,3896+delta);
        n[w+1].next=Ref(n,w+2);
        n[w+2].value=0xffff003c; // 60 ticks
        n[3896+delta].next=Ref(n,3913+delta);
        n[3922+delta].next=Ref(n,3981+delta);
    }
    n[4949].next=Ref(n,4963);
    n[4976].next=Ref(n,5016);
    return "Auto applied";
}
// The audio length of a localized cue must not decide when movement is enabled.
// 30 HS ticks/sec. Use existing short literals and preserve the destination salts.
struct Delay { int index, ticks; };
constexpr Delay delays[] = {
    {3990,30},{4167,30},{4751,120},{4777,150},{4792,105},{4814,105},
    {4834,75},{4849,30},{4866,75},{4881,30},{4898,75},{4913,30},
    {4930,60},{4951,30},{4978,75},{5047,120},{5090,105},{5105,120}
};
inline const char* Timed(Node* n, uint32_t& fp) {
    if (Fingerprint(n,6887,6888)!=0x5c5cd558) return "skip mission";
    fp=Fingerprint(n,3833,5018);
    const auto tail=Fingerprint(n,5019,5111);
    if (fp==0x91a3bb2e && tail==0xdfc67c08) {
        for(auto d:delays) if(n[d.index].value!=(0xffff0000u|d.ticks)) return "skip different timer";
        return n[3849].value==0xffff003c && n[4026].value==0xffff003c ?
            "already Timed" : "skip different timer";
    }
    if (fp!=0xf828b9ba && fp!=0xa3af199a) return Apply(n,fp);
    if (tail!=0x4ef36b9b) return "skip unknown movement";
    if (!Writable(n,5106)) return "skip read-only script";
    const char* result=Apply(n,fp);
    if(strcmp(result,"Auto applied") && strcmp(result,"already Auto")) return result;
    for(auto d:delays) {
        Node& dst=n[d.index];
        auto salt=dst.salt;
        dst=n[4801]; dst.salt=salt;
        dst.value=0xffff0000u | d.ticks;
    }
    return "Timed applied";
}
inline const char* Load(const uint8_t* base, size_t bytes, int session, uint32_t players, int& capacity, uint32_t& fp, bool timed=false) {
    if(players<2 || players>4) return "skip player count";
    if(session!=3 && session!=5) return "skip session";
    // Verify both the initializer and the datum access instruction before
    // interpreting a module-relative pointer in this MCC revision.
    const uint8_t init[]={0x48,0x89,0x05,0x01,0xee,0xf0,0x00};
    const uint8_t access[]={0x48,0x8b,0x0d,0xa9,0xec,0xf0,0x00,0x48,0x8b,0x41,0x48};
    if(!base || bytes<syntaxRva+8 || memcmp(base+0x6e3358,init,sizeof(init)) ||
       memcmp(base+0x6e34b0,access,sizeof(access))) return "skip engine";
    uintptr_t addr=0;
    memcpy(&addr,base+syntaxRva,8);
    Array a={};
    if(!addr || !Rd((void*)addr,&a,sizeof(a)) || memcmp(a.name,"script node",12) ||
       a.stride!=20 || !a.valid || !a.offset) return "skip unavailable";
    capacity=a.capacity;
    if(capacity!=count) return "skip other map";
    uintptr_t data=addr+uintptr_t(a.offset);
    if(data<65536 || data%4 || data>UINTPTR_MAX-count*sizeof(Node)) return "skip address";
    __try { return timed ? Timed((Node*)data,fp) : Apply((Node*)data,fp); }
    __except(EXCEPTION_EXECUTE_HANDLER) { return "script access failed"; }
}
}
