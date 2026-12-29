#pragma once
// FUN_180236fb0 polls each 0xd0-byte stream at +0x60. In established state 5
// the game compares (int16_t)(timeGetTime() - lastRx) with 15000. A literal
// 60000 would be negative. Keep the 32-bit load deadline separate from RX.
static int H1LoadingPeer(const uint8_t* control) {
    const int role = H1nI32(H1_IS_CLIENT);
    const int players = H1nI32(H1_PLAYER_COUNT) & 0xffff;
    if (players < 2 || players > 4 || role < 0 || role >= players) return -1;
    for (int p = role ? 0 : 1; p < (role ? 1 : players); ++p) {
        H1nLink link;
        if (H1nLinkRead(p, &link) && link.streamBase && link.streamBase + 0x60 == control)
            return p;
    }
    return -1;
}

static int H1LoadPoll(uint8_t* control, void* packet) {
    auto stock = g_h1n.streamPoll;
    if (!g_h1n.installed || !g_h1n.loadActive || *(int*)control != 5 ||
        H1nU64(H1_SESSION) != g_h1n.loadSession)
        return stock(control, packet);

    const uint32_t elapsed = (uint32_t)GetTickCount() - g_h1n.loadStart;
    const auto clock = *(DWORD (WINAPI **)())H1nAt(H1_STREAM_CLOCK);
    const uint16_t now = (uint16_t)clock();
    volatile short* rx = (volatile short*)(control + H1S_LAST_RX - 0x60);
    const short before = *rx;
    const uint16_t age = (uint16_t)(now - before);
    // Poll all links at the deadline, including ones whose signed age has
    // wrapped. A small negative delta can be a concurrent receive.
    if (elapsed >= 65000) {
        H1LoadEnd("deadline");
        return stock(control, packet);
    }
    if (age < 14000 || age > 65000) return stock(control, packet);
    const int peer = H1LoadingPeer(control);
    if (peer < 0 || !g_h1n.loadActive) return stock(control, packet);
    const bool waiting = elapsed < 60000;
    if (!waiting && age <= 32767) return stock(control, packet);

    // Keep the native packet builder and its TX clock running. Only the RX
    // comparison is adjusted for this one poll. Never overwrite a new RX.
    const short adjusted = (short)(now - (waiting ? 1000 : 16000));
    if (_InterlockedCompareExchange16(rx, adjusted, before) != before)
        return stock(control, packet);
    int result;
    __try {
        result = stock(control, packet);
    } __finally {
        _InterlockedCompareExchange16(rx, before, adjusted);
    }
    const LONG bit = 1L << (peer + (waiting ? 0 : 4));
    if (!(InterlockedOr(&g_h1n.loadLogged, bit) & bit))
        Log("halo1 load: peer %d rx age %u ms at %u ms, %s", peer, (unsigned)age,
            (unsigned)elapsed, waiting ? "waiting" : "expired");
    return result;
}
