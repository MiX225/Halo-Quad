// armory_test.exe halo2.dll original.nodes auto.nodes player0.nodes
// Inputs are the 7401 HS datums of the Workshop map and MakeArmory outputs.
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <vector>
#include <fstream>
#include <cassert>
static bool Rd(const void* p,void* out,size_t n){memcpy(out,p,n);return true;}
#include "../src/hq_h2_armory.h"
#include "../src/hq_h2_transition.h"
#include "../src/hq_h2_diag.h"
#include "test_pace.h"
static void TestDiag() {
    static h2diag::State d={};
    auto& a=d.streams[d.Peer(5)];
    auto& b=d.streams[d.Peer(37)];
    assert(d.Peer(5)==0 && &a!=&b);
    a.Add(100,0xfffffffcu);
    b.Add(100,0);
    assert(a.Take().fresh==1 && b.Take().fresh==1);
    a.Add(100,1);
    a.Add(102,10);
    a.Add(101,20);
    a.Add(101,30);
    auto s=a.Take();
    assert(s.total==4 && s.repeats==2 && s.shortGap==1 && s.maxGap==10);
    assert(s.fresh==2 && s.reordered==1 && s.maxFreshGap==14 && !a.Take().total);
    for(unsigned i=103;i<5000;++i) {
        a.Add(i,i);
        a.Add(i-1,i);
    }
    s=a.Take();
    assert(s.fresh==4897 && s.repeats==4897);
    for(int i=2;i<16;++i) assert(d.Peer(i+100)==i);
    assert(d.Peer(200)==-1 && d.skipped==1);
    memset(&d,0,sizeof(d));
    a.Add(100,0);
    assert(a.Take().fresh==1);
    puts("H2 diag: per-peer, report boundary, timing, reorder, ring, reset passed");
}
using namespace hq_armory;
static std::vector<Node> ReadNodes(const wchar_t* path) {
    std::vector<Node> v(count);
    std::ifstream in(path,std::ios::binary);
    if(!in.read((char*)v.data(),count*sizeof(Node))) throw "bad fixture";
    return v;
}
int wmain(int argc,wchar_t** argv){
    TestPace();
    TestDiag();
    if(argc!=5)return 2;
    HANDLE file=CreateFileW(argv[1],GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
    HANDLE image=CreateFileMappingW(file,NULL,PAGE_READONLY|SEC_IMAGE_NO_EXECUTE,0,0,NULL);
    const auto dll=(const uint8_t*)MapViewOfFile(image,FILE_MAP_READ,0,0,0);
    if(!dll)return 3;
    std::vector<uint8_t> module(syntaxRva+8);
    for(size_t address : {0x6e3358,0x6e34b0}) memcpy(&module[address],dll+address,16);
    UnmapViewOfFile(dll); CloseHandle(image); CloseHandle(file);
    Array header={"script node",count,20,0,1,0,{},0};
    uintptr_t addr=(uintptr_t)&header;
    memcpy(&module[syntaxRva],&addr,8);
    auto raw=ReadNodes(argv[2]), automatic=ReadNodes(argv[3]), player0=ReadNodes(argv[4]);
    bool timed=false;
    uint32_t players=2;
    auto check=[&](std::vector<Node> input,int session,const char* expected,const std::vector<Node>& reference){
        header.offset=(int64_t)((uintptr_t)input.data()-addr);
        int capacity=-1;
        uint32_t fp=0;
        const char* result=Load(module.data(),module.size(),session,players,capacity,fp,timed);
        printf("%s (%08x)\n",result,fp);
        if(strcmp(result,expected)||memcmp(input.data(),reference.data(),count*sizeof(Node))) exit(1);
    };
    check(raw,5,"Auto applied",automatic);
    check(raw,3,"Auto applied",automatic);
    check(automatic,3,"already Auto",automatic);
    check(player0,5,"skip Player0",player0);
    check(raw,0,"skip session",raw);
    players=1;
    check(raw,5,"skip player count",raw);
    players=4;
    check(raw,5,"Auto applied",automatic);
    header.capacity--;
    check(raw,5,"skip other map",raw);
    header.capacity++;
    auto altered=raw;
    altered[3922].next++;
    check(altered,5,"skip unknown script",altered);
    altered[6887].next++;
    check(altered,3,"skip mission",altered);
    timed=true;
    auto fixed=automatic;
    for(auto d:delays) {
        auto& dst=fixed[d.index];
        assert(dst.op==604 && dst.type==7 && dst.flags==8 && dst.next==0xffffffff);
        assert(fixed[d.index-1].op==19 && d.ticks>0 && d.ticks<=150);
        dst.op=7; dst.type=7; dst.flags=9;
        dst.source=fixed[4801].source; dst.value=0xffff0000u|d.ticks;
    }
    for(players=2;players<=4;++players) {
        check(raw,5,"Timed applied",fixed);
        check(raw,3,"Timed applied",fixed);
        check(automatic,3,"Timed applied",fixed);
        check(fixed,5,"already Timed",fixed);
    }
    players=4;
    check(player0,3,"skip Player0",player0);
    altered=raw; altered[5090].op++;
    check(altered,5,"skip unknown movement",altered);
    altered=fixed; altered[5090].value++;
    check(altered,3,"skip different timer",altered);
    for(int bits=0;bits<256;bits++)
        assert(OldViewReset(bits&1,bits&2,bits&4?2:1,bits&8?0:1,bits&16?0x29:0x23,
                            bits&32?8:16,bits&64?0:1,bits&128?-1:0)==(bits==255));
    puts("Host transition filter: 256 cases passed");
    module[0x6e3358]^=1;
    check(raw,3,"skip engine",raw);
    return 0;
}
