#pragma once
#include "hq_h1.h"

namespace hq_a30 {
// MCC 1.3528: halo1+AD3930/AD3940 read the live scenario's player block.
// Compare the raw XYZ floats independently of the cache header and file opens.
constexpr uint32_t header = 0x2b22744, scenario = 0x1c55c78;
constexpr uint32_t tagBase = 0x2d9ce10, tagOrigin = 0x2ea3410;
constexpr uint32_t stock[][3] = {
    {0x41fd2c71, 0xc2cee979, 0x426ad893},
    {0x41fc0902, 0xc2cd11c8, 0x426aa021}
};
constexpr uint32_t workshop[][3] = {
    {0x41fd2c71, 0xc2cee979, 0x426ad893},
    {0x41fc09b7, 0xc2cd1339, 0x426aa021},
    {0x41fc9474, 0xc2cdd084, 0x426ab821},
    {0x41fb8522, 0xc2cc2eca, 0x426a85cf}
};
struct Sample {
    uint32_t bytes, crc, count, address;
    uint32_t xyz[4][3];
    bool valid;
    bool Rebuilt() const { return bytes==195561369 && crc==0x68a5def0; }
    const char* Header() const {
        if (bytes == 42819060 && crc == 0x8b2bc1b7) return "stock";
        if ((bytes == 195561369 && crc == 0xfe74d899) || Rebuilt()) return "workshop";
        return "unknown";
    }
    const char* Starts() const {
        if (!valid) return "unavailable";
        if (count == 2 && !memcmp(xyz, stock, sizeof(stock))) return "stock";
        if (count == 4 && !memcmp(xyz, workshop, sizeof(workshop))) return "workshop";
        return "unknown";
    }
    void Read(hq_h1::ReadFn rd, uint64_t base) {
        using hq_h1::Load;
        *this = {};
        uint32_t name = 0;
        if (Load(rd, base + header + 32, name) && name == 0x00303361) {
            Load(rd, base + header + 8, bytes);
            Load(rd, base + header + 100, crc);
        }
        uint64_t sc = 0, origin = 0, data = 0, confirm = 0;
        if (!Load(rd, base + scenario, sc) || !sc ||
            !Load(rd, sc + 0x354, count) || !Load(rd, sc + 0x358, address) ||
            (count != 2 && count != 4) || !address ||
            !Load(rd, base + tagOrigin, origin) || !origin || address < origin ||
            address - origin > 0x4000000 || !Load(rd, base + tagBase, data) || !data) return;
        for (unsigned i = 0; i < count; ++i)
            if (!Load(rd, data + (address - origin) + i * 0x34, xyz[i])) return;
        valid = Load(rd, base + scenario, confirm) && sc == confirm;
    }
};

struct Trace {
    uint64_t next, report;
    Sample last;
    void Poll(hq_h1::ReadFn rd, hq_h1::LogFn log, uint64_t base, uint64_t now, int tick) {
        if (now < next) return;
        next = now + 250;
        Sample s;
        s.Read(rd, base);
        if (!s.bytes && !s.valid) { last={}; return; }
        if (now < report && s.bytes == last.bytes && s.crc == last.crc && s.count == last.count &&
            s.address == last.address && s.valid == last.valid && !memcmp(s.xyz,last.xyz,sizeof(s.xyz))) return;
        last = s;
        report = now + 5000;
        log("halo1 a30 live: tick=%d header=%s bytes=%u crc=%08x starts=%u address=%08x layout=%s",
            tick, s.Header(), s.bytes, s.crc, s.count, s.address, s.Starts());
    }
};
}
