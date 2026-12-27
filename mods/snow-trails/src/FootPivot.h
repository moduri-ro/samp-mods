#pragma once

// Local, on-foot only. Compare against a settled stance so small turns add
// up across frames. Camera movement and an idle animation cannot trigger it.
struct FootPivot {
    float x=0,y=0,rx=0,ry=0,prevX=0,prevY=0;
    unsigned movedAt=0,pressedAt=0,walkAt=0;
    bool ready=false,walking=false,moved=false;

    bool update(float px,float py,float rightX,float rightY,float step,unsigned now,bool eligible) {
        if (!eligible) { *this={}; return false; }
        if (!ready) {
            prevX=x=px; prevY=y=py; rx=rightX; ry=rightY; ready=true;
            return false;
        }
        const float dx=px-x,dy=py-y;
        const float travel2=dx*dx+dy*dy;
        const float ax=rightX-rx,ay=rightY-ry;
        if (step>.0005f) { movedAt=now; moved=true; }
        const bool settled=moved && now-movedAt>=75;
        const bool turned=ax*ax+ay*ay>=.19f*.19f;
        // Alternating side steps may reverse without ever coming to rest.
        const bool reversed=(px-prevX)*dx+(py-prevY)*dy<-.00010f;
        prevX=px; prevY=py;
        // Keep a short travel baseline during a stride. A/D can reverse
        // continuously without a single stationary frame.
        if (travel2>.22f*.22f || step>.22f || (walking && travel2>.06f*.06f)) {
            walking=true; walkAt=now;
            x=px; y=py; rx=rightX; ry=rightY;
            return false;
        }
        if (walking) {
            if (!settled && !reversed && (now-walkAt<80 || (step<=.0005f && !turned))) return false;
            walking=false;
            // A plain stop after walking already has a landing mark.
            if (settled && !turned && !reversed) {
                x=px; y=py; rx=rightX; ry=rightY;
                moved=false;
                return false;
            }
        }
        const bool shuffle=(settled || reversed) && travel2>=.035f*.035f;
        const bool press=!walking && (turned || shuffle) && now-pressedAt>=115;
        if (press) pressedAt=now;
        if (press || settled) {
            x=px; y=py; rx=rightX; ry=rightY;
            if (settled) moved=false;
        }
        return press;
    }
};
