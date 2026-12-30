#pragma once
#define H2_SYNCHRONOUS_UPDATE 0x2B
#define H2_SYNCHRONOUS_ACTIONS 0x2C
static unsigned clockMs;
static unsigned DiagClock(){return clockMs;}
static void Log(const char*,...) {}
#include "../src/hq_h2_pace_glue.h"
static void TestPace() {
    using namespace h2pace;
    unsigned h[3]={12,0,45};
    auto update=[&](int peer){return PaceSkip(h,peer,0x2b,0x1450,h);};
    PaceReset(1);
    clockMs=100;
    assert(!update(0) && !update(1) && !update(2));
    clockMs=115;
    assert(update(0) && update(1) && update(2));
    clockMs=116;
    assert(!update(0));
    ++h[2]; assert(!update(0)); ++h[0]; assert(!update(0));
    assert(!PaceSkip(h,0,0x2b,4,h) && !PaceSkip(h,0,0x29,8,h));
    assert(!PaceSkip(h,0,0x2b,0x1450,nullptr));
    PaceToggle(); assert(!update(0) && !update(0)); PaceToggle();
    assert(!update(0) && update(0));
    PaceReset(1); assert(!update(0));
    g_retryMs=0; assert(!update(0)); g_retryMs=16;
    Stamp wrap={};
    assert(!wrap.Skip(1,2,0xfffffff8u,16) && wrap.Skip(1,2,7,16) && !wrap.Skip(1,2,8,16));
    PaceReset(2);
    Action a={};
    auto action=[&](){++a.seq;return PaceSkip(h,1,0x2c,sizeof(a),&a);};
    assert(!update(1) && !action() && action());
    clockMs+=8;
    assert(!action());
    for(unsigned i=0;i<sizeof(a.body);++i) {
        a.body[i]=1; assert(!action()); a.body[i]=0; assert(!action());
    }
    a.body[396]=1; assert(!action() && !action());
    a.body[396]=0; assert(!action()); ++a.seq; assert(!action());
    g_actionMs=0; assert(!action()); g_actionMs=8;
    PaceReset(); assert(!action() && !action());
    PaceSummary();
    for(int fps : {60,120,980}) {
        PaceReset(1);
        unsigned sent=0,tries=0;
        int received[3][600]={};
        for(int frame=0;frame<fps*11;++frame) {
            clockMs=(unsigned)(frame*1000/fps);
            const int tick=frame*60/fps;
            for(int p=0;p<3;++p) {
                for(int r=tick;r>=0 && r>=tick-2;--r) {
                    if(r>=600) continue;
                    h[0]=r; h[2]=r+500;
                    ++tries;
                    const bool skip=update(p);
                    if(frame==0 || (frame-1)*60/fps<r) assert(!skip);
                    if(!skip) {
                        ++sent;
                        if(!received[p][r] && (r+p)%11==0) received[p][r]=-1;
                        else received[p][r]=1;
                    }
                }
            }
        }
        for(auto& peer:received) for(int r:peer) assert(r==1);
        printf("H2 pacing synthetic %d fps: attempts=%u forwarded=%u delivered=1800/1800\n",fps,tries,sent);
        if(fps==60) assert(tries==sent);
        if(fps==980) assert(sent*8<tries);
    }
}
