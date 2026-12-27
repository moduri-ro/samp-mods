    if(f.brokenAt){
        group=0;
        // A short puff from the actual fist contact. Most of the mass
        // stays in the rolling sections until they hit the ground.
        if(elapsed<.9f) for(int i=0;i<18;++i){
            float angle=i*2.39996f, speed=.47f+.25f*(i%6);
            float vz=.42f+.31f*(i%6),t=elapsed;
            float z=f.hit.z+vz*t-4.905f*t*t;
            if(z<0) continue;
            float r=(.019f+.009f*(i%5))*(1-Angel::ease(t/.86f));
            oval(f.hit.x+t*(speed*std::cos(angle)+.48f*f.hit.dx),
                 f.hit.y+t*(speed*std::sin(angle)+.48f*f.hit.dy),z,r,r,r*.82f,0,6);
        }
        auto scatter=[&](const SnowLook::Fall& fall,float mass,int bits){
            float t=fall.t-fall.land;
            if(t<=0) return;
            float cx=fall.slide*f.hit.dx,cy=fall.slide*f.hit.dy;
            float spread=1-std::exp(-t*6);
            float pile=mass*fall.crush;
            oval(cx,cy,.035f,pile*1.1f,pile,pile*.49f,0,12);
            for(int i=0;i<bits;++i){
                float angle=i*2.39996f+mass*6;
                float r=mass*(.20f+.075f*(i%4))*fall.crush;
                float range=mass*(.75f+.34f*(i%5))*spread;
                float up=std::max(0.f,(.65f+.23f*(i%5))*t-4.905f*t*t);
                oval(cx+range*std::cos(angle),cy+range*std::sin(angle),up+.025f,
                     r*1.22f,r,r*.77f,0,8,angle);
            }
        };
        if(f.stage!=1) scatter(body,.37f,11);
        if(!f.stage || f.stage==3) scatter(head,.27f,8);
        group=1;
    }
