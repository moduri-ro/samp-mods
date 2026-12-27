// One loose local ball, independent of the snowmen built from it.
namespace Snowball {
using Angel::V;
using Angel::length;
using Angel::unit;
using Angel::dot;
CPed* owner=nullptr;
RpClump* model=nullptr;
BallMath::Spin spin;
V last{},center{};
float radius=0;
float rolled=0;
unsigned began=0,lastMove=0;
bool pending=false,cHeld=false;
void release(){owner=nullptr; model=nullptr; pending=false;}
auto findBall(){return std::find_if(figures.begin(),figures.end(),[](auto& f){return f.ballRadius>0;});}
void __cdecl command(const char* args) {
    if(args && !_stricmp(args,"undo")){
        release();
        auto it=findBall();
        if(it!=figures.end()) figures.erase(it);
        notifySnow("Snowball removed locally.");
        return;
    }
    if(args && *args){notifySnow("Use /snowball to roll or release, /snowball undo to remove.");return;}
    if(owner || pending){release();notifySnow("Snowball released.");return;}
    if(!active || CGame::currArea || tiles.empty()){notifySnow("Find interactive outdoor snow first.");return;}
    pending=true;
}

void buildShell(SnowFigure& f,float light,float radiusAtRest,float centerZ,const BallMath::Spin& orientation) {
    constexpr int n=32,rows=n/2+1;
    struct Point {V dir;float grain;};
    static const auto shell=[]{
        std::array<Point,32*17> points{};
        for(int j=0;j<=16;++j) for(int i=0;i<32;++i){
            float a=Angel::pi*(j/16.f-.5f),b=Angel::pi*i/16.f;
            V d{std::cos(a)*std::cos(b),std::cos(a)*std::sin(b),std::sin(a)};
            float u=12+d.x*3+d.z*1.6f,v=5+d.y*3-d.z*2;
            points[j*32+i]={d,powder(u,v)+.55f*powder(3*u,3*v)};
        }
        return points;
    }();
    auto& m=f.mesh;
    m.x=int(std::floor(f.base.x))-4; m.y=int(std::floor(f.base.y))-4;
    m.reference=f.base.z+1; m.gpuDirty=true; m.brightness=light;
    if(m.indices.empty()){
        m.vertices.resize(n*rows);
        for(int j=1;j<rows;++j) for(int i=0;i<n;++i){
            int k=j*n+i,l=j*n+(i+1)%n;
            for(int index:{k-n,l-n,k,k,l-n,l}) m.indices.push_back(RwImVertexIndex(index));
        }
    }
    float warmth=snowWarmth();
    for(int i=0;i<n*rows;++i){
        auto& v=m.vertices[i];
        V d=orientation.apply(shell[i].dir);
        float grain=shell[i].grain,r=radiusAtRest*(1+.043f*grain);
        RwIm3DVertexSetPos(&v,f.base.x+r*d.x,f.base.y+r*d.y,centerZ+r*d.z);
        v.objNormal={0,0,0}; v.u=0; v.v=-1;
        float diffuse=.84f+.135f*d.z-.07f*d.x+.05f*d.y-.17f*saturate((-d.z-.6f)*3);
        tintSnow(&v,warmth,std::min(.96f,light*diffuse*snowAlbedo(light,.08f*grain,0)));
    }
}
void build(SnowFigure& f,float light) {
    buildShell(f,light,f.ballRadius,f.base.z,spin);
}

struct Floor {float z,depth,top;};
bool floorAt(V q,Floor& out) {
    CColPoint hit{}; CEntity* e=nullptr;
    if(!CWorld::ProcessVerticalLine({q.x,q.y,q.z+.35f},q.z-2.1f,hit,e,true,false,false,false,false,false,nullptr)
        || !e || hit.m_vecNormal.z<.88f) return false;
    float z=hit.m_vecPoint.z,lift=0;
    float depth=snowDepth(q.x,q.y,z,road,&lift);
    if(depth<.05f || std::abs(q.z-z-1.f)>.68f) return false;
    out={z,depth,z+depth+lift};
    return true;
}

// Count only the additional volume removed at each sample. Overlap between
// successive disks and backtracking over an existing track cannot farm snow.
float collect(V q,Floor floor,float r,unsigned now) {
    float sink=trackSink(floor.depth);
    float cut=std::min(sink,r*.32f);
    float width=BallMath::width(r,cut);
    int cx=int(std::round(q.x/Pitch)),cy=int(std::round(q.y/Pitch));
    int half=int(std::ceil(width/Pitch));
    float volume=0;
    for(int j=cy-half;j<=cy+half;++j) for(int i=cx-half;i<=cx+half;++i){
        float dx=i*Pitch-q.x,dy=j*Pitch-q.y;
        float shape=1-(dx*dx+dy*dy)/(width*width);
        if(shape<=.01f) continue;
        unsigned char* code=nullptr;
        auto& m=trackAt<true>(i,j,now,code);
        float fade=strength(m,now);
        if(fade>0 && std::abs(m.height()-floor.z)>.5f) continue;
        float old=fade*m.pressure()*(*code==TrenchCode?trenchRatio(floor.depth):1.f);
        float push=shape*cut/sink;
        if(push<=old+.5f/255.f) continue;
        volume+=(push-old)*sink*Pitch*Pitch;
        *code=0;
        m=Mark::make(floor.z,push,0,now,false,false);
    }
    if(volume>0){
        bool prev=localStamp; localStamp=true;
        touch(q.x,q.y,width+Pitch,width+Pitch,now,false,true);
        localStamp=prev;
    }
    return volume;
}

bool stackNearby(SnowFigure& ball,float top,float extra,unsigned now) {
    SnowFigure* target=nullptr;
    float best=1e6f;
    for(auto& f:figures){
        if(f.brokenAt || f.stackAt || !f.stage) continue;
        float distance=std::hypot(ball.base.x-f.base.x,ball.base.y-f.base.y);
        if(distance<best && BallMath::canStack(f.stage,f.size,ball.ballRadius,distance,
                                               std::abs(top-f.base.z),extra)){
            target=&f; best=distance;
        }
    }
    if(!target) return false;
    target->stackFrom=ball.base;
    target->stackRadius=ball.ballRadius;
    target->stackAt=now;
    bool complete=++target->stage==3;
    release();
    figures.erase(findBall());
    notifySnow(complete ? "Snowman complete! /snowman style to change its look, /snowman undo to remove." :
                          "Snowman 2/3: roll one more /snowball to the base for the head.");
    return true;
}

bool useForSnowman(CPlayerPed* player) {
    auto it=findBall();
    const auto& p=player->GetPosition();
    if(it==figures.end()) return false;
    float dx=p.x-it->base.x,dy=p.y-it->base.y;
    float distance=std::hypot(dx,dy);
    if(distance>it->ballRadius+1.65f) return false;
    Floor floor{};
    if(!floorAt({it->base.x,it->base.y,p.z},floor) ||
       std::abs(it->base.z-it->ballRadius-floor.top)>.65f) return false;
    unsigned now=CTimer::m_snTimeInMilliseconds;
    if(stackNearby(*it,floor.top,.85f,now)) return true;
    int placed=0;
    float size=BallMath::figureScale(it->ballRadius);
    for(const auto& f:figures){
        if(f.ballRadius) continue;
        if(!f.ambient) ++placed;
        if(std::abs(f.base.z-floor.top)<.8f &&
           std::hypot(f.base.x-it->base.x,f.base.y-it->base.y)<.8f*(size+f.size)){
            notifySnow("Roll closer to the unfinished snowman or farther away to start another.");
            return true;
        }
    }
    if(placed>=8){notifySnow("Eight snowmen placed. Use /snowman undo.");return true;}
    if(distance<.05f){notifySnow("Step back from the snowball.");return true;}
    release();
    // Replace the loose ball in place, keeping the snowman facing its builder.
    it->stage=1; it->size=size;
    it->style=SnowLook::next();
    it->baseSpin=spin; it->baseRadius=it->ballRadius; it->baseCenterZ=it->base.z;
    it->stackAt=0; it->mesh.brightness=-10.f;
    it->base.z=floor.top-.03f; it->ballRadius=0;
    it->layerLift=(it->baseCenterZ-it->base.z)/size-.32f;
    it->fx=dx/distance; it->fy=dy/distance;
    notifySnow("Snowman 1/3: step back, start /snowball and roll it to the base.");
    return true;
}

void updateBall(CPlayerPed* p,float light,unsigned now) {
    if(!pending && !owner) return;
    DWORD pid=0; GetWindowThreadProcessId(GetForegroundWindow(),&pid);
    if(pid!=GetCurrentProcessId() || CTimer::m_UserPause || CTimer::m_CodePause){release();return;}
    bool key=(GetAsyncKeyState('C')&0x8000)!=0;
    bool stop=key && !cHeld && !SampUtils::IsInputActive();
    cHeld=key;
    if(owner && stop){release();notifySnow("Snowball released. Use /snowball nearby to resume.");return;}
    if(!p || !p->m_matrix || !p->m_pRwClump || p->bInVehicle || p->m_fHealth<=0 ||
       p->m_nSelectedWepSlot!=0 || p->bIsInTheAir || SnowAngel::busy() ||
       (owner && (p!=owner || p->m_pRwClump!=model))){
        if(pending) notifySnow("Stand on snow outside with fists selected first.");
        release();return;
    }
    const auto& pos=p->GetPosition(); const auto& dir=p->GetForward();
    V here{pos.x,pos.y,pos.z},forward=unit({dir.x,dir.y,0});
    if(length(forward)<.9f){release();return;}
    if(owner && now-lastMove<24) return;
    V delta=here-last; delta.z=0;
    float dist=length(delta);
    if(owner && (dist>.85f || std::abs(last.z-here.z)>.65f)){release();return;}
    if(owner && dist<.018f){
        if(dot(center-here,forward)<0) release();
        return;
    }
    auto it=findBall();
    if(pending){
        pending=false;
        Floor under{};
        if(!p->bIsStanding || !floorAt(here,under)){notifySnow("Stand on level 3D snow to start.");return;}
        V offset=center-here; offset.z=0;
        bool resume=it!=figures.end() && std::abs(length(offset)-radius-.53f)<.5f &&
            dot(unit(offset),forward)>.65f && std::abs(center.z-radius-under.top)<.8f;
        float start=resume?radius:BallMath::seed;
        V q=resume?here+offset:here+forward*(start+.53f);
        Floor floor{};
        if(!floorAt(q,floor) || !CWorld::GetIsLineOfSightClear(pos,{q.x,q.y,q.z},true,true,false,true,false,false,false)){
            notifySnow("Find clear snow in front of you.");return;
        }
        if(!resume){
            if(it==figures.end()){figures.push_back({{q.x,q.y,q.z},0,1,false});it=figures.end()-1;}
            radius=start; spin={}; rolled=0;
            center={q.x,q.y,floor.top+radius-.04f};
        }
        owner=p; model=p->m_pRwClump; began=now;
        SnowAngel::installPose();
        notifySnow("Snowball: walk to grow, C to release, /snowman to build, /snowball undo to remove.");
    } else {
        if(it==figures.end()){release();return;}
        V offset=center-here; offset.z=0;
        float gap=length(offset);
        if(gap>radius+.95f || dot(unit(offset),forward)<-.15f){release();return;}
        // Steer only while travelling. A camera turn cannot sweep out snow.
        V axis=unit(unit(offset)+forward*(dist*1.6f));
        V q=here+axis*(radius+.53f);
        V travel{q.x-center.x,q.y-center.y,0};
        float d=length(travel);
        if(dot(delta,axis)<-.2f*dist || d>.85f){release();return;}
        Floor floor{};
        if(!floorAt(q,floor) || std::abs(floor.top-(center.z-radius))>.55f ||
           !CWorld::GetIsLineOfSightClear(pos,{q.x+axis.x*radius,q.y+axis.y*radius,q.z},true,true,false,true,false,false,false)){
            release();notifySnow("Snowball stopped at an obstacle or the edge of the snow.");return;
        }
        int steps=std::max(1,int(std::ceil(d/.105f)));
        float volume=0;
        for(int i=1;i<=steps;++i) volume+=collect(center+travel*(float(i)/steps),floor,radius,now);
        spin.roll(travel,radius);
        radius=BallMath::grow(radius,volume,std::min(d,dist));
        rolled+=std::min(d,dist);
        center={q.x,q.y,floor.top+radius-std::min(trackSink(floor.depth),radius*.32f)};
        it->base={center.x,center.y,center.z}; it->ballRadius=radius;
        if(rolled>=.35f && stackNearby(*it,floor.top,.13f,now)) return;
    }
    it->base={center.x,center.y,center.z}; it->ballRadius=radius;
    last=here; lastMove=now;
    build(*it,light);
}
}
