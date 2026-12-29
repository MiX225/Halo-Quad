#pragma once
namespace contact_test {
struct FakeEngine { uint8_t* base; };
static FakeEngine g_engines[1];
static constexpr uint32_t kH2GamePlayers=0xe80a28;
static int g_optH2Pass;
#include "../src/hq_h2_contact_glue.h"

static unsigned forwarded;
static void Original(void*,uint8_t*) { ++forwarded; }
static void Write(void* packet,int size,const void* data) { memcpy(packet,data,size); }
static unsigned char Read(void* packet,int size,void* data) { memcpy(data,packet,size); return 1; }
template<class T> void put(uint8_t* p,size_t offset,T x) { memcpy(p+offset,&x,sizeof(x)); }
// Exercise the installed DLL's actual myNumber readers and writers at every
// starting bit offset. Only the unrelated simulation payload is stubbed.
static int Native(const uint8_t* file) {
    auto img=MapImageLikeLoader(file);
    if (!img) return 1;
    auto hook=[&](H2HookId id,void* fn,void** orig) {
        const auto& b=kH2HookBytes[id];
        return HqHookInstall(img+b.rva,b.n,b.bytes,fn,orig,b.what);
    };
    int bad=0;
    if (!hook(H2H_UPDATE_WRITE,(void*)H2UpdateWrite,(void**)&g_updateWrite) ||
        !hook(H2H_UPDATE_READ,(void*)H2UpdateRead,(void**)&g_updateRead) ||
        !hook(H2H_CONTACT_ADDED,(void*)H2ContactAdded,(void**)&g_contactOriginal)) {
        VirtualFree(img,0,MEM_RELEASE);
        return 1;
    }
    const auto write=(decltype(g_updateWrite))(img+kH2HookBytes[H2H_UPDATE_WRITE].rva);
    const auto read=(decltype(g_updateRead))(img+kH2HookBytes[H2H_UPDATE_READ].rva);
    const auto contact=(decltype(g_contactOriginal))(img+kH2HookBytes[H2H_CONTACT_ADDED].rva);
    uint8_t event[64]={};
    event[0x3c]=1; // already rejected, native callback returns immediately
    H2ContactReset();
    contact(nullptr,event);
    img[0x8acd10]=0xc3;
    const uint8_t success[]={0xb0,1,0xc3};
    memcpy(img+0x8aca80,success,sizeof(success));
    FlushInstructionCache(GetCurrentProcess(),img,0xb05000);
    g_contactReady=true;
    for(int pass=0;pass<=1;++pass) for(int off=0;off<32;++off) {
        uint8_t bits[256]={}, buf[64]={}, msg[0x1450]={}, out[0x1450]={};
        put(bits,0,buf); put(bits,8,64); put(bits,0x14,off);
        put(msg,0,1234567); put(out,8,77);
        g_optH2Pass=pass;
        H2ContactReset(); H2ContactStart(5,4);
        write(bits,sizeof(msg),msg);
        if(h2contact::get<int>(bits,0x14)!=off+32) ++bad;
        put(bits,0x14,off);
        H2ContactReset(); H2ContactStart(3,4);
        if(!read(bits,sizeof(out),out) || h2contact::get<int>(out,0)!=1234567) ++bad;
        H2ContactPush(77);
        if(g_passPlayers!=pass) ++bad;
    }
    H2ContactReset();
    printf("H2 mapped update codec: 64 cases, %d failures\n",bad);
    VirtualFree(img,0,MEM_RELEASE);
    return bad;
}
static int Run() {
    auto base=(uint8_t*)VirtualAlloc(nullptr,h2contact::components+8,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if (!base) return 1;
    g_engines[0].base=base;
    g_updateRead=Read; g_updateWrite=Write; g_contactOriginal=Original;
    g_contactReady=true;
    int bad=0;
    uint8_t a[0x100+16*0x224]={}, c[0x100+6*0xc0]={};
    put(base,kH2GamePlayers,a); put(base,h2contact::components,c);
    for (auto p : {a,c}) {
        put(p,0x20,p==a?16:512); put(p,0x24,p==a?0x224:0xc0);
        put(p,0x48,int64_t(0x100)); put(p,0x50,int64_t(0x60));
        p[0x60]=p==a?15:63;
    }
    uint8_t body[6][64]={}, entity[6][112]={}, props[6][16]={}, event[64]={};
    for (int i=0;i<6;++i) {
        put(body[i],0x2c,1); put(body[i],0x38,entity[i]);
        put(entity[i],0x58,props[i]); put(entity[i],0x60,1);
        put(props[i],0,0x2001); put(props[i],8,0x12340000+i);
        put(c,0x100+0xc0*i,uint16_t(0x1234)); put(c,0x108+0xc0*i,0x56780000+i);
        if(i<4) put(a,0x12c+0x224*i,0x56780000+i);
    }
    uint8_t msg[0x1450]={}, wire[0x1450]={}, decoded[0x1450]={};
    for(int count=2;count<=4;++count) for(int pass=0;pass<=1;++pass) {
        H2ContactReset(); g_optH2Pass=pass;
        H2ContactStart(5,count);
        put(msg,0,124); put(msg,8,521);
        H2UpdateWrite(wire,sizeof(msg),msg);
        if (h2contact::get<int>(msg,0)!=124 || !!g_passPlayers!=!!pass) ++bad;
        H2ContactReset(); g_optH2Pass=!pass;
        H2ContactStart(3,count);
        if (!H2UpdateRead(wire,sizeof(msg),decoded) || memcmp(msg,decoded,sizeof(msg))) ++bad;
        H2ContactPush(9); // same ring slot as 521, wrong snapshot
        if (g_passPlayers) ++bad;
        H2ContactPush(521);
        if (g_passPlayers!=pass) ++bad;
        a[0x60]=(uint8_t)((1<<count)-1);
        for(int i=0;i<6;++i) for(int j=0;j<6;++j) {
            put(event,0x10,body[i]); put(event,0x18,body[j]); put(event,0x3c,0);
            forwarded=0;
            H2ContactAdded(nullptr,event);
            bool skip=pass && i!=j && i<count && j<count;
            if (event[0x3c]!=(uint8_t)skip || forwarded!=unsigned(!skip)) ++bad;
        }
    }
    if(g_seenPairs[0]!=14 || g_seenPairs[1]!=12 || g_seenPairs[2]!=8 || g_seenPairs[3]!=0) ++bad;
    put(event,0x10,body[0]); put(event,0x18,body[1]); put(event,0x3c,0);
    c[0x100]^=1; // stale component handle
    if(h2contact::pair(event,c,a)) ++bad;
    c[0x100]^=1;
    put(a,0x12c,-1); // player without a unit
    if(h2contact::pair(event,c,a)) ++bad;
    H2ContactReset(); H2ContactStart(0,4);
    if(g_contactRole || g_passPlayers) ++bad;
    VirtualFree(base,0,MEM_RELEASE);
    printf("H2 contacts: 216 pair cases, host/guest codec, inactive slots and reset: %d failures\n",bad);
    return bad;
}
}
