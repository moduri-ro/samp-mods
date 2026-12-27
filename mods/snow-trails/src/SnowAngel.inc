#include "AngelPose.h"
namespace SnowAngel {
using namespace Angel;
V vec(RwV3d a){return {a.x,a.y,a.z};}
V position(CPed* p){const auto& a=p->GetPosition(); return {a.x,a.y,a.z};}
RwV3d rw(V a){return {a.x,a.y,a.z};}
struct Session {
    CPed* ped=nullptr;
    RpClump* model=nullptr;
    V start{},right{};
    unsigned since=0;
    float health=0,ground=0,time=0;
    bool rendered=false;
    AngelContact contact{};
    float depth=.30f,force=0;
    unsigned lastPress=0;
} run;
// SA-MP positions separate objects from the standing skeleton. Hide only
// verified local slots for the scene, without changing any attachment data.
int hidden[10],hiddenCount=0;
void restoreAccessories(){
    auto* pool=CPools::ms_pObjectPool;
    while(hiddenCount){
        int ref=hidden[--hiddenCount];
        if(pool) if(auto* obj=pool->GetAtRef(ref)) obj->bIsVisible=true;
    }
}
int collectAccessories(CPed* expected){
    auto base=reinterpret_cast<uintptr_t>(GetModuleHandleA("samp.dll"));
    auto* pool=CPools::ms_pObjectPool;
    if(!base || !pool) return -2;
    // Same local ped accessors and slot layout as HDacc PetBridge.
    struct Offsets {unsigned net,pool,player,ped;} off;
    switch(SampUtils::GetSampVersion()){
        case SampVersion::R1:off={0x21A0F8,0x1160,0x1A30,0x2D60};break;
        case SampVersion::R3:off={0x26E8DC,0x1160,0x1A30,0x2D50};break;
        case SampVersion::R5:off={0x26EB94,0x1170,0x1A40,0x2D70};break;
        case SampVersion::DL:off={0x2ACA24,0x1170,0x1A80,0x2DA0};break;
        default:return -3;
    }
    __try{
        using Get=unsigned char*(__thiscall*)(void*);
        auto net=*reinterpret_cast<void**>(base+off.net);
        if(!net) return -4;
        auto players=reinterpret_cast<Get>(base+off.pool)(net);
        if(!players) return -5;
        auto local=reinterpret_cast<Get>(base+off.player)(players);
        if(!local) return -6;
        auto ped=reinterpret_cast<Get>(base+off.ped)(local);
        if(!ped || !expected || *reinterpret_cast<CPed**>(ped+0x2A4)!=expected) return -7;
        int occupied=0;
        for(int i=0;i<10;++i){
            if(!reinterpret_cast<int*>(ped+0x4C)[i]) continue;
            ++occupied;
            auto wrapper=reinterpret_cast<unsigned char**>(ped+0x74+52*10)[i];
            if(!wrapper) continue;
            auto obj=*reinterpret_cast<CObject**>(wrapper+0x40);
            if(!obj || !pool->IsObjectValid(obj) || pool->GetAt(pool->GetIndex(obj))!=obj ||
               obj->m_nModelIndex!=*reinterpret_cast<int*>(ped+0x74+52*i) || !obj->bIsVisible) continue;
            hidden[hiddenCount++]=pool->GetRef(obj);
            obj->bIsVisible=false;
        }
        return occupied;
    }__except(EXCEPTION_EXECUTE_HANDLER){restoreAccessories();return -8;}
}
void hideAccessories(){
    if(!run.ped || run.time<.12f || run.time>duration-.12f) return;
    collectAccessories(run.ped);
}
bool request=false;
void message(const char* line){
    if(GetModuleHandleA("samp.dll")) SampUtils::AddChatMessage(line);
}
void __cdecl command(const char* args){
    if(args && !_stricmp(args,"status")){
        message("SnowAngel: built into SnowTrails. Stand on interactive snow to start.");
        return;
    }
    request=true;
}
bool stationary(CPed* p){
    return p && p->m_matrix && p->m_pRwClump && !p->bInVehicle && p->bIsStanding &&
        p->m_nSelectedWepSlot==0 && p->m_fHealth>0 && !p->m_nAreaCode &&
        p->m_vecMoveSpeed.Magnitude()<.015f;
}
void before(CPed*);
void after(CPed*);
bool busy(){return request || run.ped;}
void installPose(){
    static bool installed=false;
    if(installed) return;
    plugin::Events::pedRenderEvent.before+=before;
    plugin::Events::pedRenderEvent.after+=after;
    installed=true;
}
void tick(){
    if(hiddenCount) restoreAccessories();
    if(!run.ped && !request){
        if(SnowToss::hand.phase==SnowToss::Scoop){
            unsigned age=CTimer::m_snTimeInMilliseconds-SnowToss::hand.began;
            if(age>40 && age<1110) collectAccessories(SnowToss::hand.ped);
        }
        return;
    }
    DWORD pid=0;
    GetWindowThreadProcessId(GetForegroundWindow(),&pid);
    if(pid!=GetCurrentProcessId() || CTimer::m_UserPause || CTimer::m_CodePause){
        run={}; request=false; return;
    }
    CPed* p=FindPlayerPed();
    unsigned now=CTimer::m_snTimeInMilliseconds;
    if(request){
        request=false;
        if(run.ped){run={};message("SnowAngel: cancelled.");return;}
        if(!stationary(p)){message("SnowAngel: stand still outside on foot, fists selected.");return;}
        V a=position(p);
        bool found=false;
        float z=CWorld::FindGroundZFor3DCoord(a.x,a.y,a.z+.1f,&found,nullptr);
        if(!found || std::abs(a.z-z-1.f)>.35f){message("SnowAngel: find flat ground.");return;}
        const auto& r=p->GetRight();
        run={p,p->m_pRwClump,a,unit({r.x,r.y,0}),now,p->m_fHealth+p->m_fArmour,z};
        run.contact={a.x,a.y,z};
        run.depth=pressAngel(&run.contact,0);
        if(run.depth<.06f){
            run={}; message("SnowAngel: stand on interactive 3D snow.");return;
        }
        Snowball::release();
        installPose();
        message("SnowAngel: making a snow angel. Move to cancel.");
    }
    if(!run.ped) return;
    run.time=float(now-run.since)*.001f;
    if(p!=run.ped || !stationary(p) || p->m_pRwClump!=run.model ||
       p->m_fHealth+p->m_fArmour<run.health || length(position(p)-run.start)>.12f ||
       run.time>=duration || (GetAsyncKeyState(VK_ESCAPE)&0x8000)) {
        run={};
    }
    else if(!run.rendered && run.time>1.f){
        run={};message("SnowAngel: no compatible player skeleton was drawn.");
    }
    else if(run.force>0 && now-run.lastPress>=30){
        // Consume the captured pose only after the ped draw has restored the skeleton.
        pressAngel(&run.contact,run.force);
        run.lastPress=now;
        run.force=0;
    }
    // Keep verified attachments hidden until the next drawing tick, including
    // late SA-MP passes. tick restores them before any cancellation path.
    hideAccessories();
}

// RenderWare skin matrices are world-space. Keep gameplay transforms and animation
// associations intact and restore the complete palette after this one draw.
constexpr int capacity=128;
struct Palette {
    RwMatrix saved[capacity];
    RwMatrix* live=nullptr;
    int count=0;
    CPed* owner=nullptr;
    int nested=0;
} palette;
void before(CPed* p){
    if(palette.owner){++palette.nested;return;}
    const bool pushing=p && p==Snowball::owner;
    const bool tossing=SnowToss::posing(p);
    if(!p || (!tossing && !pushing && p!=run.ped) || !p->m_pRwClump || (!tossing && p->m_pRwClump!=(pushing?Snowball::model:run.model)) ||
       p->m_pRwClump->object.type!=rpCLUMP) return;
    auto* h=GetAnimHierarchyFromSkinClump(p->m_pRwClump);
    if(!h || !h->pNodeInfo || h->numNodes<20 || h->numNodes>capacity) return;
    auto* m=RpHAnimHierarchyGetMatrixArray(h);
    if(!m) return;
    int idx[55];
    std::fill_n(idx,55,-1);
    for(int i=0;i<h->numNodes;++i){
        int id=h->pNodeInfo[i].nodeID;
        if(id>=0 && id<55) idx[id]=i;
    }
    for(int id:{1,22,23,24,32,33,34,41,42,43,51,52,53}) if(idx[id]<0) return;
    palette.live=m; palette.count=h->numNodes; palette.owner=p;
    auto* old=palette.saved;
    std::memcpy(old,m,h->numNodes*sizeof(RwMatrix));
    auto pos=[&](int id){return vec(old[idx[id]].pos);};
    if(pushing || tossing){
        const auto& facing=p->GetForward();
        V dir=tossing?V{facing.x,facing.y,0}:Snowball::center-position(p); dir.z=0;
        dir=unit(dir);
        V side=unit(cross(dir,up));
        float blend=ease(float(CTimer::m_snTimeInMilliseconds-Snowball::began)/230.f);
        auto rotate=[&](int id,V origin,V target,Rotation r){
            int i=idx[id]; if(i<0) return;
            m[i].right=rw(r(vec(old[i].right)));
            m[i].at=rw(r(vec(old[i].at)));
            m[i].up=rw(r(vec(old[i].up)));
            m[i].pos=rw(target+r(pos(id)-origin));
        };
        auto align=[&](V a,V b){
            V n=cross(a,b);
            return Rotation(length(n)<.00001f?side:unit(n),std::atan2(length(n),dot(a,b)));
        };
        auto action=SnowToss::motion(position(p),side,CTimer::m_snTimeInMilliseconds);
        if(tossing && action.bend>0){
            // Fold at the hips and solve the knees while leaving the feet planted.
            V hip=pos(1),center=hip-dir*(.14f*action.bend)-up*(.46f*action.bend);
            Rotation torso(side,-.99f*action.bend);
            for(int i=0;i<h->numNodes;++i){
                int id=h->pNodeInfo[i].nodeID;
                // Move the entire upper skin including root and helper bones.
                // Leave both planted feet alone, solve thighs and shins below.
                if((id>=41 && id<=44) || (id>=51 && id<=54)) continue;
                m[i].right=rw(torso(vec(old[i].right)));
                m[i].up=rw(torso(vec(old[i].up)));
                m[i].at=rw(torso(vec(old[i].at)));
                m[i].pos=rw(center+torso(vec(old[i].pos)-hip));
            }
            for(int id:{41,51}){
                V a=pos(id),b=pos(id+1),c=pos(id+2),joint=a+(center-hip);
                float l=length(b-a),s=length(c-b),d=length(c-joint);
                if(d<.01f || l<.02f || s<.02f) continue;
                V axis=unit(c-joint);
                V bend=unit(dir-axis*dot(dir,axis));
                float along=(l*l-s*s+d*d)/(2*d);
                V knee=joint+axis*along+bend*std::sqrt(std::max(0.f,l*l-along*along));
                rotate(id,a,joint,align(b-a,knee-joint));
                rotate(id+1,b,knee,align(c-b,c-knee));
            }
        }
        for(int id:{22,32}){
            V original=pos(id),a=vec(m[idx[id]].pos);
            V upper=pos(id+1)-original,lowerArm=pos(id+2)-pos(id+1);
            float l=length(upper),s=length(lowerArm);
            if(l<.05f || s<.05f) continue;
            V out=side*(dot(a-position(p),side)>0?1.f:-1.f);
            V palm=Snowball::center+unit(a+out*.05f-Snowball::center)*(Snowball::radius+.055f);
            if(tossing){
                bool throwingArm=dot(out,side)>0;
                blend=throwingArm?action.arm:action.grip;
                if(blend<=0) continue;
                palm=action.ball+out*(.08f+.015f*action.bend)-dir*.045f-up*.025f;
            }
            V reach=(vec(m[idx[id+2]].pos)-a)*(1-blend)+(palm-a)*blend;
            float d=std::clamp(length(reach),std::abs(l-s)+.001f,l+s-.005f);
            V axis=unit(reach);
            V bend=(vec(m[idx[id+1]].pos)-a)*(1-blend)+(out*.45f-up)*blend;
            bend=unit(bend-axis*dot(bend,axis));
            float along=(l*l-s*s+d*d)/(2*d);
            V elbow=a+axis*along+bend*std::sqrt(std::max(0.f,l*l-along*along));
            auto shoulder=align(upper,elbow-a);
            rotate(id,original,a,shoulder);
            // Chain both rigid segments from the actual shoulder, including
            // the wrist and fingers in the same transform as the forearm.
            elbow=a+shoulder(upper);
            auto forearm=align(lowerArm,a+axis*d-elbow);
            for(int k=id+1;k<=id+4;++k) rotate(k,pos(id+1),elbow,forearm);
        }
        return;
    }
    const Pose pose(run.time,run.right);
    const V hip=pos(1);
    const float sink=std::min(.55f,run.depth*(.30f+.39f*std::clamp((run.depth-.50f)/.12f,0.f,1.f)));
    V center=pose.pelvis(hip,run.ground+run.depth-sink+.075f);
    // Keep both ankles above their standing contact during the squat.
    if(pose.rise==0) for(int id:{41,51}){
        const V thigh=pos(id+1)-pos(id),shin=pos(id+2)-pos(id+1);
        const int side=id==41?-1:1;
        float lift=thigh.z+shin.z-pose.segment(thigh,side,false,false)(thigh).z
                   -pose.segment(shin,side,false,true)(shin).z;
        center.z=std::max(center.z,hip.z+lift);
    }
    auto transform=[&](int i,V from,V to,const auto& rot){
        m[i].right=rw(rot(vec(old[i].right)));
        m[i].up=rw(rot(vec(old[i].up)));
        m[i].at=rw(rot(vec(old[i].at)));
        m[i].pos=rw(to+rot(vec(old[i].pos)-from));
    };
    auto torso=pose.torso();
    for(int i=0;i<h->numNodes;++i) transform(i,hip,center,torso);
    for(int first:{22,32,41,51}){
        bool arm=first<40;
        int side=(first==22 || first==51)?1:-1;
        V a=pos(first),b=pos(first+1),c=pos(first+2);
        V joint=arm?vec(m[idx[first]].pos):center+(a-hip);
        auto upper=pose.segment(b-a,side,arm,false);
        auto lowerPart=pose.segment(c-b,side,arm,true);
        Rotation foot(run.right,0);
        if(!arm && pose.rise>0)
            pose.stand(b-a,c-b,center-hip,side,upper,lowerPart,foot);
        transform(idx[first],a,joint,upper);
        V elbow=joint+upper(b-a);
        if(!arm && pose.rise>0){
            transform(idx[first+1],b,elbow,lowerPart);
            V ankle=elbow+lowerPart(c-b);
            for(int id=first+2;id<=first+3;++id)
                if(idx[id]>=0) transform(idx[id],c,ankle,foot);
            continue;
        }
        for(int id=first+1;id<=first+(arm?4:3);++id)
            if(idx[id]>=0) transform(idx[id],b,elbow,lowerPart);
    }
    if(run.time>=lower-.18f && run.time<=lower+sweep && idx[8]>=0 && idx[4]>=0){
        auto point=[&](int id){
            auto v=m[idx[id]].pos;
            return AngelPoint{v.x,v.y};
        };
        auto* out=run.contact.points;
        out[0]=point(1);out[1]=point(4);out[2]=point(8);
        int next=3;
        for(int first:{22,32,41,51}){
            auto a=point(first),b=point(first+1),c=point(first+2);
            // Extend the wrists through the palms.
            if(first<40){c.x+=.38f*(c.x-b.x);c.y+=.38f*(c.y-b.y);}
            out[next++]=a;out[next++]=b;out[next++]=c;
        }
        run.force=ease((run.time-lower+.18f)/.18f);
    }
    run.rendered=true;
}
void after(CPed* p){
    if(!palette.owner) return;
    if(palette.nested){--palette.nested;return;}
    if(p!=palette.owner) return;
    std::memcpy(palette.live,palette.saved,palette.count*sizeof(RwMatrix));
    palette.owner=nullptr;
}
}
