#pragma once
struct AngelPoint { float x,y; };
struct AngelContact {
    float x,y,z;
    // pelvis, chest, head, then four joint chains (shoulder/hip, middle, tip)
    AngelPoint points[15];
};
