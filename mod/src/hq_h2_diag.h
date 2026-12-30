#pragma once
#include <stdint.h>
#include <string.h>

// One stream per destination at generic send, plus decode, encode and simulation queue.
// Tags survive reporting boundaries. The outstanding engine window is 256 records.
namespace h2diag {
struct Sample {
    unsigned total, fresh, repeats, reordered, shortGap, maxGap, maxFreshGap, last;
};
struct Stream {
    struct Tag { unsigned tick, ms; bool valid; } tags[1024];
    Sample sample;
    unsigned high, freshMs;
    bool started;
    void Add(unsigned tick, unsigned ms) {
        Tag& t=tags[tick%1024];
        ++sample.total;
        sample.last=tick;
        if(t.valid && t.tick==tick) {
            ++sample.repeats;
            const unsigned gap=ms-t.ms;
            if(gap<10) ++sample.shortGap;
            if(gap>sample.maxGap) sample.maxGap=gap;
        } else {
            ++sample.fresh;
            if(started && (int32_t)(tick-high)<0) ++sample.reordered;
            else high=tick;
            if(started && ms-freshMs>sample.maxFreshGap) sample.maxFreshGap=ms-freshMs;
            freshMs=ms;
            started=true;
        }
        t={tick,ms,true};
    }
    Sample Take() {
        Sample out=sample;
        sample={};
        return out;
    }
};
enum { peers=16, decode=peers, encode, push, count };
struct State {
    Stream streams[count];
    int observer[peers];
    unsigned used, skipped, links;
    int Peer(int id) {
        for(unsigned i=0;i<used;++i) if(observer[i]==id) return (int)i;
        if(used==peers) { ++skipped; return -1; }
        observer[used]=id;
        return (int)used++;
    }
};
}
