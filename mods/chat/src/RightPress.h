#pragma once
// One physical press may be seen by both the window subclass and a render frame.
// Prefer the press position. A release on its own recovers a short filtered click.
struct RightPress {
    bool held=false,seen=false,handled=false,queued=false;
    POINT point{};
    ULONGLONG until=0;
    void begin(POINT p,ULONGLONG now){
        held=seen=queued=true;
        handled=false;
        point=p;
        until=now+200;
    }
    bool sample(bool down,POINT p,ULONGLONG now){
        bool edge=down && !held;
        if(edge)begin(p,now);
        held=down;
        if(queued && now>until)queued=false;
        return edge;
    }
    bool release(POINT p,ULONGLONG now){
        bool orphan=!seen;
        if(orphan)begin(p,now);
        held=seen=false;
        return orphan;
    }
};
