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
using namespace hq_armory;
static std::vector<Node> ReadNodes(const wchar_t* path) {
    std::vector<Node> v(count);
    std::ifstream in(path,std::ios::binary);
    if(!in.read((char*)v.data(),count*sizeof(Node))) throw "bad fixture";
    return v;
}
int wmain(int argc,wchar_t** argv){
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
    uint32_t players=2;
    auto check=[&](std::vector<Node> input,int session,const char* expected,const std::vector<Node>& reference){
        header.offset=(int64_t)((uintptr_t)input.data()-addr);
        int capacity=-1;
        uint32_t fp=0;
        const char* result=Load(module.data(),module.size(),session,players,capacity,fp);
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
    module[0x6e3358]^=1;
    check(raw,3,"skip engine",raw);
    return 0;
}
