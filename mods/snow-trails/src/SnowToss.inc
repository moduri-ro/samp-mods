// Visual-only. The hand pose lives for a single ped draw. Flight is a
// position in our snow renderer, never a weapon, task or game entity.
namespace SnowToss {
using namespace TossMath;
enum Phase { Off, Ready, Scoop, Held, Windup, Toss, Flying };
struct Session {
    Phase phase=Off;
    CPed* ped=nullptr;
    RpClump* model=nullptr;
    unsigned began=0,pressed=0,thrown=0,last=0;
    V start{},origin{},velocity{},point{},direction{};
    float surface=0,charge=0;
    Press press{};
    bool dug=false,visible=false;
} hand;

void cancel(){hand={};}
bool posing(CPed* p){
    return p && p==hand.ped && p->m_pRwClump==hand.model && hand.phase>=Scoop &&
        (hand.phase<Flying || (hand.thrown && CTimer::m_snTimeInMilliseconds-hand.thrown<550));
}
void __cdecl command(const char*) {
    if(hand.phase!=Off){cancel();notifySnow("Snowthrow off.");return;}
    if(!active || CGame::currArea || tiles.empty()){notifySnow("Find outdoor 3D snow first.");return;}
    hand.phase=Ready; hand.press.down=true;
    hand.began=CTimer::m_snTimeInMilliseconds;
}
Motion motion(V hip,V right,unsigned now){
    return {hip,right,hand.surface,(now-hand.began)*.001f,hand.charge,
            hand.phase>=Toss?(now-hand.thrown)*.001f:-1.f};
}
void burst(V p,unsigned now){
    if(snowSpray){
        for(int i=0;i<18;++i){
            float a=i*2.39996f,v=.35f+.29f*(i%6);
            spray[i]={p.x,p.y,p.z,v*std::cos(a),v*std::sin(a),.4f+.32f*(i%7),
                      .019f+.013f*(i%4),now,unsigned(170+40*(i%6)),false,false};
        }
        sprayLast=now;
    }
    hand.phase=Ready; hand.visible=false; hand.began=0;
}
bool hitsFigure(V a,V b,unsigned now){
    V delta=b-a;
    for(auto& f:figures){
        if(f.ambient || f.brokenAt || f.ballRadius || f.stackAt) continue;
        for(int i=0;i<(f.stage?f.stage:3);++i){
            constexpr float heights[]={.32f,.90f,1.38f},radii[]={.49f,.36f,.27f};
            V base{f.base.x,f.base.y,f.base.z};
            V center=base+up*((heights[i]+f.layerLift)*f.size);
            V q=a+delta*std::clamp(dot(center-a,delta)/std::max(.000001f,dot(delta,delta)),0.f,1.f);
            if(length(center-q)>radii[i]*f.size+.08f) continue;
            V h=(q-base)*(1/f.size),d=hand.direction;
            f.hit={h.x*f.fy-h.y*f.fx,h.x*f.fx+h.y*f.fy,h.z,
                   d.x*f.fy-d.y*f.fx,d.x*f.fx+d.y*f.fy};
            f.brokenAt=now;
            burst(q,now);return true;
        }
    }
    return false;
}
void fly(unsigned now){
    unsigned age=now-hand.thrown-190;
    if(age>4500 || now-hand.last>300){hand.phase=Ready;hand.visible=false;hand.began=0;return;}
    V a=hand.point,b=flight(hand.origin,hand.velocity,age*.001f);
    CColPoint hit{}; CEntity* entity=nullptr;
    // Query only fixed scenery. No player, pedestrian or vehicle hits.
    if(CWorld::ProcessLineOfSight({a.x,a.y,a.z},{b.x,b.y,b.z},hit,entity,true,false,false,true,false,false,false,false)){
        auto p=hit.m_vecPoint;
        burst({p.x,p.y,p.z},now);return;
    }
    if(hitsFigure(a,b,now)) return;
    if(hand.velocity.z<=9.81f*age*.001f){
        bool ok=false;
        float z=CWorld::FindGroundZFor3DCoord(b.x,b.y,b.z+.1f,&ok,nullptr);
        if(ok && b.z>=z-.1f && b.z-z<2.f){
            float lift=0,depth=snowDepth(b.x,b.y,z,road,&lift);
            if(depth>.015f && b.z<=z+lift+depth+.065f){
                bool prev=localStamp;localStamp=true;
                stampBullet(b.x,b.y,z,now);
                localStamp=prev;
                burst({b.x,b.y,z+lift+depth},now);return;
            }
        }
    }
    hand.point=b;hand.last=now;
}
void step(CPlayerPed* p,float light,unsigned now){
    if(hand.phase==Off) return;
    DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);
    bool key=(GetAsyncKeyState('H')&0x8000)!=0;
    if(pid!=GetCurrentProcessId() || CTimer::m_UserPause || CTimer::m_CodePause){
        hand={};hand.phase=Ready;hand.press.down=key;return;
    }
    if(!p || !p->m_matrix || !p->m_pRwClump || p->bInVehicle || p->m_fHealth<=0 ||
       p->m_nSelectedWepSlot!=0 || SnowAngel::busy() || Snowball::owner || Snowball::pending ||
       (hand.ped && (hand.ped!=p || hand.model!=p->m_pRwClump))){
        if(hand.phase==Ready && hand.began) notifySnow("Stand on foot with fists selected and finish other snow activities.");
        cancel(); return;
    }
    const auto& pos=p->GetPosition(); const auto& r=p->GetRight();
    V here{pos.x,pos.y,pos.z},right=unit({r.x,r.y,0}),front=cross(up,right);
    bool input=SampUtils::IsInputActive();
    hand.press.sample(key,input,now);
    if(input && hand.phase==Windup){hand.phase=Held;hand.charge=0;}
    if(hand.phase==Ready){
        if(!hand.began && !hand.press.take()) return;
        Snowball::Floor floor{};
        if(!p->bIsStanding || p->m_vecMoveSpeed.Magnitude()>.02f ||
           !Snowball::floorAt(here+front*.43f,floor) || floor.top>here.z+.18f){
            notifySnow("Snowthrow: stand still on snow below waist height, then press H again.");
            hand.began=0;return;
        }
        if(!hand.ped) notifySnow("Snowthrow: tap H to drop, hold and release H to throw. H to scoop again. /snowthrow to exit.");
        hand.ped=p;hand.model=p->m_pRwClump;hand.phase=Scoop;
        hand.began=now;hand.start=here;hand.surface=floor.top;hand.dug=false;hand.charge=0;
        SnowAngel::installPose();
    }
    if(hand.phase==Scoop){
        if(length(here-hand.start)>.23f || !p->bIsStanding){
            hand.phase=Ready;hand.visible=false;hand.began=0;hand.press.take();return;
        }
        if(!hand.dug && now-hand.began>=550){
            Snowball::Floor floor{};
            V q=here+front*.43f;
            if(!Snowball::floorAt(q,floor)){hand.phase=Ready;hand.visible=false;hand.began=0;return;}
            Snowball::collect(q,floor,.11f,now);hand.dug=true;
        }
        if(now-hand.began>=1380) hand.phase=Held;
    }
    if(hand.phase==Held && hand.press.take()){
        hand.pressed=now-hand.press.held;
        hand.phase=Windup;
    }
    if(hand.phase==Windup){
        hand.charge=power(now-hand.pressed);
        if(!key){hand.phase=Toss;hand.thrown=now;hand.direction=front;}
    }
    float radius=.091f;
    if(hand.phase==Toss && now-hand.thrown>=190){
        hand.phase=Flying;
        hand.origin=hand.point=motion(here,right,hand.thrown+190).ball;
        hand.velocity=launch(hand.direction,hand.charge);
        hand.last=now;
    }
    if(hand.phase==Flying){
        fly(now);
        if(hand.phase!=Flying) return;
    }else{
        Motion pose=motion(here,right,now);
        hand.point=pose.ball;radius=pose.radius;
    }
    hand.visible=radius>.004f;
    if(hand.visible){
        auto v=hand.point;
        handFigure.base={v.x,v.y,v.z};
        Snowball::buildShell(handFigure,light,radius,v.z,{});
    }
}
}
