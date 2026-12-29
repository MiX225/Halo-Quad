#pragma once
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <wrl/client.h>
#include "hq_h1.h"
#include "hq_a30.h"
#pragma comment(lib,"ole32.lib")

namespace hq_sfx {
using Microsoft::WRL::ComPtr;
using Meter=IAudioMeterInformation;
static volatile LONG serial;
static volatile LONG pending;
static volatile LONG displayed=-1;
static hq_h1::LogFn logger;
inline int Mode(int key) {return key>=VK_F4 && key<=VK_F7 ? key-VK_F4+1 : 0;}
inline const char* Label(int mode) {
    return mode==1?"fire":mode==2?"steps":mode==3?"fire_low":"enemy";
}
inline bool Foreground(){
    DWORD id=0;
    GetWindowThreadProcessId(GetForegroundWindow(),&id);
    return id==GetCurrentProcessId();
}
// Meter only the active render session of this process. No endpoint mix or capture.
struct Session {
    ComPtr<Meter> meter;
    UINT count=0;
    bool stereo=false;
    HRESULT status=S_OK;
    char block[768]={};
    size_t used=0;
};
inline HRESULT Find(Session* outputsFound,UINT& found) {
    ComPtr<IMMDeviceEnumerator> devices;
    HRESULT hr=CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&devices));
    if(FAILED(hr)) return hr;
    ComPtr<IMMDeviceCollection> outputs;
    hr=devices->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,&outputs);
    if(FAILED(hr)) return hr;
    UINT n=0;
    if(FAILED(hr=outputs->GetCount(&n))) return hr;
    HRESULT last=HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    for(UINT i=0;i<n;++i){
        ComPtr<IMMDevice> device;
        ComPtr<IAudioSessionManager2> mgr;
        ComPtr<IAudioSessionEnumerator> sessions;
        int total=0;
        if(FAILED(outputs->Item(i,&device)) ||
           FAILED(device->Activate(__uuidof(IAudioSessionManager2),CLSCTX_ALL,nullptr,(void**)mgr.GetAddressOf())) ||
           FAILED(mgr->GetSessionEnumerator(&sessions)) || FAILED(sessions->GetCount(&total))) continue;
        for(int j=0;j<total;++j){
            ComPtr<IAudioSessionControl> ctl;
            ComPtr<IAudioSessionControl2> ctl2;
            AudioSessionState state;
            DWORD pid=0;
            if(FAILED(sessions->GetSession(j,&ctl)) || FAILED(ctl.As(&ctl2)) ||
               ctl2->GetProcessId(&pid)!=S_OK || pid!=GetCurrentProcessId() ||
               FAILED(ctl->GetState(&state)) || state!=AudioSessionStateActive) continue;
            ComPtr<Meter> m;
            if(FAILED(last=ctl.As(&m))) continue;
            if(found==8) return HRESULT_FROM_WIN32(ERROR_MORE_DATA);
            auto& target=outputsFound[found++];
            target.meter=m;
            if(FAILED(m->GetMeteringChannelCount(&target.count)) || target.count>32) target.count=0;
            target.stereo=target.count>=2;
        }
    }
    return found?S_OK:last;
}
struct Peaks {
    unsigned samples,nonzero;
    float maximum[2];
    void Add(float l,float r){
        ++samples;
        if(l>0 || r>0) ++nonzero;
        if(l>maximum[0]) maximum[0]=l;
        if(r>maximum[1]) maximum[1]=r;
    }
};
inline void Measure(LONG token){
    const int mode=token&7;
    const int shown=displayed;
    const auto id=token>>3;
    Session sessions[8]={};
    UINT found=0;
    HRESULT hr=Find(sessions,found);
    if(FAILED(hr)){logger("halo1 meter: id=%ld unavailable hr=%08lx",id,(unsigned long)hr);return;}
    for(UINT i=0;i<found;i++)
        logger("halo1 meter: begin id=%ld kind=%s shown=%d session=%u channels=%u",id,Label(mode),shown,i,sessions[i].count);
    ULONGLONG start=GetTickCount64();
    Peaks peaks[8]={};
    bool down=false;
    while(pending==token && displayed==shown && shown>=0 && Foreground()){
        const auto dt=GetTickCount64()-start;
        if(dt>=10000) break;
        // Only a primary mouse edge during an explicitly requested fire trial.
        bool click=(mode==1 || mode==3) && (GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0;
        if(click && !down) logger("halo1 meter: id=%ld trigger_ms=%llu",id,dt);
        down=click;
        for(UINT i=0;i<found;++i){
            auto& s=sessions[i];
            if(FAILED(s.status)) continue;
            float values[32]={};
            if(s.stereo && FAILED(s.meter->GetChannelsPeakValues(s.count,values))){
                s.stereo=false;
                logger("halo1 meter: id=%ld session=%u single-channel fallback",id,i);
            }
            if(!s.stereo){
                s.status=s.meter->GetPeakValue(values);
                if(FAILED(s.status)) continue;
                values[1]=values[0];
            }
            peaks[i].Add(values[0],values[1]);
            s.used+=sprintf_s(s.block+s.used,sizeof(s.block)-s.used," %llu:%u,%u",dt,
                (unsigned)(values[0]*10000+0.5f),(unsigned)(values[1]*10000+0.5f));
            if(s.used>370){
                logger("halo1 meter: id=%ld session=%u ms:ch0,ch1 x10000%s",id,i,s.block);
                s.used=0;
            }
        }
        Sleep(8);
    }
    for(UINT i=0;i<found;++i){
        auto& s=sessions[i];
        if(s.used) logger("halo1 meter: id=%ld session=%u ms:ch0,ch1 x10000%s",id,i,s.block);
        auto& p=peaks[i];
        logger("halo1 meter: end id=%ld session=%u samples=%u nonzero=%u peak=%.4f,%.4f separate=%d hr=%08lx",
            id,i,p.samples,p.nonzero,p.maximum[0],p.maximum[1],(int)s.stereo,(unsigned long)s.status);
    }
}
inline DWORD WINAPI Worker(void*){
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if(FAILED(hr)){logger("halo1 meter: COM unavailable hr=%08lx",(unsigned long)hr);return 1;}
    LONG seen=0;
    for(;;){
        LONG token=pending;
        if(token && token!=seen){
            seen=token;
            Measure(token);
        }
        Sleep(25);
    }
}
// Metering is independent of the Workshop-only graphics trial and F3/F8.
inline bool CanMeasure(const hq_h1::State& s,const hq_a30::Sample& map){
    return s.ok && s.gfxValid && s.tick>0 && s.playerCount==1 && !s.netState &&
        !s.session && !s.splitScreen && map.valid &&
        (map.count==2 || map.count==4) && strcmp(map.Header(),"unknown")!=0 &&
        !strcmp(map.Header(),map.Starts());
}
// Workshop A30 only. Confirm the live scenario, sound entry and fire definition.
inline uint64_t Rifle(hq_h1::ReadFn rd,uint64_t base){
    using hq_h1::Load;
    hq_a30::Sample sample;
    sample.Read(rd,base);
    if(sample.Rebuilt() || strcmp(sample.Header(),"workshop") || strcmp(sample.Starts(),"workshop")) return 0;
    uint64_t sc=0,confirm=0;
    if(!Load(rd,base+hq_a30::scenario,sc) || sc<0x4ab48) return 0;
    const auto tags=sc-0x4ab48;
    uint32_t entry[6]={},sound[4]={};
    if(!Load(rd,tags+10280,entry) || entry[0]!=0x736e6421 || entry[3]!=0xe2b40140 ||
       entry[5]!=0x501e0d74 || !Load(rd,tags+0x1e0d74,sound) ||
       sound[1]!=4 || sound[2]!=0x40800000 || sound[3]!=0x428c0000 ||
       !Load(rd,base+hq_a30::scenario,confirm) || sc!=confirm) return 0;
    return tags+0x1e0d74+40;
}
inline bool Adjust(uint64_t at,bool lower){
    constexpr LONG normal=0x3f000000,low=0x3d000000; // 0.5 -> 0.03125
    if(!at || (at&3)) return false;
    const LONG before=lower?normal:low;
    __try {
        return InterlockedCompareExchange((volatile LONG*)(uintptr_t)at,lower?low:normal,before)==before;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct Probe {
    uint64_t at,until;
    int shown;
    void End(hq_h1::ReadFn rd,uint64_t base,hq_h1::LogFn log){
        if(!at) return;
        bool restored=Rifle(rd,base)==at && Adjust(at,false);
        log("halo1 gfx15: rifle end restored=%d",(int)restored);
        at=until=0;
    }
};
inline void Poll(const hq_h1::State& s,const hq_a30::Sample& map,unsigned run,hq_h1::LogFn log,
                 Probe& probe,hq_h1::ReadFn rd,uint64_t base,bool active){
    const bool available=CanMeasure(s,map);
    static bool held=false,started=false;
    const int shown=available && s.gfxShown==s.gfxWanted?s.gfxShown:-1;
    if(displayed!=shown) {
        InterlockedExchange(&pending,0);
        InterlockedExchange(&displayed,shown);
    }
    int mode=0;
    for(int k=VK_F4;k<=VK_F7;++k) if(GetAsyncKeyState(k)&0x8000) mode=Mode(k);
    bool edge=mode && !held;
    held=mode!=0;
    if(probe.at && (edge || !active || shown!=probe.shown || !Foreground() ||
                    GetTickCount64()>=probe.until || s.isClient>=0))
        probe.End(rd,base,log);
    if(!edge || (GetAsyncKeyState(VK_MENU)&0x8000) || !Foreground()) return;
    if(shown<0){
        log("halo1 meter: skipped kind=%s map=%s valid=%d tick=%d players=%d shown=%d want=%d",
            Label(mode),map.Header(),(int)map.valid,s.tick,s.playerCount,s.gfxShown,s.gfxWanted);
        return;
    }
    if(!started){
        logger=log;
        HANDLE thread=CreateThread(nullptr,0,Worker,nullptr,0,nullptr);
        if(!thread){log("halo1 meter: thread failed");return;}
        CloseHandle(thread);
        started=true;
    }
    if(mode==3){
        const auto at=active && s.isClient<0 ? Rifle(rd,base) : 0;
        if(!Adjust(at,true)){
            log("halo1 gfx15: F6 refused active=%d resolved=%d",(int)active,(int)(at!=0));
            return;
        }
        probe={at,GetTickCount64()+10000,shown};
        log("halo1 gfx15: F6 rifle gain=0.03125 shown=%d duration_ms=10000",shown);
    }
    LONG id=InterlockedIncrement(&serial);
    log("halo1 meter: request id=%ld run=%u kind=%s shown=%d tick=%d map=%s",id,run,Label(mode),shown,s.tick,map.Header());
    InterlockedExchange(&pending,(id<<3)|mode);
}
}

