#pragma once
#include <stdint.h>
#include <string.h>

namespace h2pace {
struct Stamp {
    uint32_t record,tick,ms;
    bool valid;
    bool Skip(uint32_t r,uint32_t t,uint32_t now,unsigned limit) {
        if(valid && record==r && tick==t && now-ms<limit) return true;
        *this={r,t,now,true};
        return false;
    }
};
struct Action {
    uint32_t seq;
    uint8_t body[436];
};
static_assert(sizeof(Action)==0x1b8,"H2 action layout");
struct Client {
    Action prev;
    uint32_t ms;
    bool valid;
    bool Skip(const Action& a,uint32_t now,unsigned limit) {
        // Only ignore the sequence field when it advances by exactly one.
        // Include client tick, user mask, all actions, flags and ACK bitmap.
        uint32_t flags;
        memcpy(&flags,a.body+396,4);
        const bool same=valid && a.seq==prev.seq+1u && !flags &&
            !memcmp(a.body,prev.body,sizeof(a.body));
        prev=a;
        if(same && now-ms<limit) return true;
        valid=true;
        ms=now;
        return false;
    }
};
struct Peer {
    uintptr_t session;
    int observer;
    Stamp history[256];
    Client client;
    unsigned requests,skipped;
};
struct Table {
    Peer peers[16];
    unsigned used;
    Peer* Find(uintptr_t session,int observer) {
        for(unsigned i=0;i<used;++i)
            if(peers[i].session==session && peers[i].observer==observer) return peers+i;
        if(used>=16) return nullptr;
        Peer* p=&peers[used++];
        p->session=session;
        p->observer=observer;
        return p;
    }
};
}
