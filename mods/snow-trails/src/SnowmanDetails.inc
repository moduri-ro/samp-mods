    // Bent forks with overlapping ends rather than a mirrored pair of arms.
    group=2;
    auto stick=[&](float x,float z,float endX,float endZ,float r){
        oval((x+endX)*.5f,0,(z+endZ)*.5f,r,r,.5f*std::hypot(endX-x,endZ-z)+.026f,
             wood,8,std::atan2(endX-x,endZ-z));
    };
    bool leftHigh=f.style!=SnowLook::Wool;
    float sign=leftHigh?1.f:-1.f;
    stick(-sign*.26f,.94f,-sign*.57f,1.04f,.031f);
    stick(-sign*.55f,1.03f,-sign*.76f,1.26f,.021f);
    stick(-sign*.63f,1.12f,-sign*.81f,1.14f,.014f);
    stick(-sign*.69f,1.18f,-sign*.67f,1.30f,.011f);
    stick(sign*.26f,.94f,sign*.59f,.86f,.028f);
    stick(sign*.57f,.86f,sign*.78f,.96f,.019f);
    stick(sign*.63f,.89f,sign*.73f,.80f,.012f);
    oval(-.018f,.341f,.99f,.036f,.039f,.033f,coal);
    oval(.008f,.348f,.86f,.029f,.034f,.037f,coal);
    if(f.style!=SnowLook::Twigs){
        unsigned cloth=f.style==SnowLook::Wool?0x305b53:0x89313a;
        oval(0,0,1.158f,.312f,.296f,.083f,cloth,24,.095f);
        oval(-.14f,.318f,.98f,.062f,.044f,.225f,cloth,12,.26f);
        oval(-.076f,.353f,1.033f,.052f,.036f,.137f,cloth,10,-.12f);
    }
    group=3;
    oval(-.095f,.237f,1.427f,.029f,.035f,.038f,coal,8,.23f);
    oval(.089f,.239f,1.413f,.035f,.034f,.027f,coal,8,-.25f);
    oval(-.008f,.321f,1.36f,.044f,.136f,.046f,orange,12);
    for(int i=-2;i<=2;++i){
        float r=.014f+.0035f*((i+3)%3);
        oval(.046f*i+.006f*(i%2),.232f-.003f*i*i,1.276f+.008f*i*i+.004f*i,r,r+.007f,r*.94f,coal);
    }
    if(f.style==SnowLook::Cap){
        oval(.048f,0,1.603f,.258f,.255f,.158f,0x354966,20,.21f);
        oval(.023f,0,1.548f,.283f,.273f,.054f,0x253550,24,.21f);
        oval(.135f,-.025f,1.748f,.069f,.069f,.064f,0,12);
    }
