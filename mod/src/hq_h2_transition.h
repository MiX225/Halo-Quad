#pragma once
// Only the obsolete view reset emitted by 8AA000 inside a host campaign reload.
// Leave connect, handshake, ordinary quit, link failure and all client messages alone.
inline bool OldViewReset(bool reload, bool teardown, int channel, int guaranteed,
                         int type, unsigned size, int state, int sub) {
    return reload && teardown && channel==2 && !guaranteed && type==0x29 &&
           size==8 && state==0 && sub==-1;
}
