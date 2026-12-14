#define NOMINMAX
#include "plugin.h"
#include <d3d9.h>
#include <d3dcompiler.h>
#include "CWorld.h"
#include "CGame.h"
#include "CPad.h"
#include "CFont.h"
#include "CSprite2d.h"
#include "CClock.h"
#include "CTimeCycle.h"
#include <chrono>
#include "CTimer.h"
#include "CPlayerPed.h"
#include "CAnimBlendAssociation.h"
#include "CCopPed.h"
#include "CPools.h"
#include "ePedBones.h"
#include "CVehicle.h"
#include "CAutomobile.h"
#include "CHeli.h"
#include "CColModel.h"
#include "CColPoint.h"
#include "CWeapon.h"
#include "safetyhook.hpp"
#include "common.h"
#include <algorithm>
#include <cmath>
#include <string>

#include <array>
#include <vector>
#include <memory>
#include <utility>
#include "../../enhanced-grass/src/SampUtils.h"

namespace {
constexpr int Detail = 8;
constexpr float Pitch = .5f / Detail;
constexpr float MaxSide=500.f;
float elevationLimit(float x,float y) {
    return std::max(3.f,.04f*std::max(x,y));
}
// Quarter-metre coverage sampled only when a surface is placed or loaded.
struct Surface {
    int w,h;
    std::vector<unsigned char> cells;
    float inset(float x,float y) const {
        x=x*4+1; y=y*4+1;
        if (!(x>=1 && y>=1 && x<w-1 && y<h-1)) return 0;
        int i=int(y)*w+int(x);
        float a=x-int(x),b=y-int(y);
        return .25f*((1-b)*((1-a)*cells[i]+a*cells[i+1])+b*((1-a)*cells[i+w]+a*cells[i+w+1]));
    }
};
struct Zone {
    float x,y,z,rx,ry,depthCm=0;
    int rectangle=0;
    float liftCm=0;
    float slopeX=0,slopeY=0;
    float referenceAt(float px,float py) const {
        return z+slopeX*std::clamp(px-x,-rx,rx)+slopeY*std::clamp(py-y,-ry,ry);
    }
    unsigned shape=0;
    std::shared_ptr<Surface> surface{};
    bool visited=false,figureTried=false;
    int path=0;
    unsigned pathTime=0;
    float ux=0,uy=0,dx=0,dy=0,curve=0;
};
struct TerrainBuffers {
    IDirect3DVertexBuffer9* vb=nullptr;
    IDirect3DIndexBuffer9* ib=nullptr;
    ~TerrainBuffers() { if (vb) vb->Release(); if (ib) ib->Release(); }
};
// Half-metre samples with a two-cell halo. Signed millimetres relative
// to the search altitude, plus one surface-class bit. Zero means unknown.
struct Survey {
    int x,y,level;
    unsigned short h[21][21];
    unsigned checksum;
};
struct Tile {
    int x,y;
    unsigned dirty, refreshed;
    bool touched;
    float brightness, reference;
    unsigned cells, nextChange;
    unsigned lastContact[16][16]{};
    unsigned lastFoot[16][16]{};
    std::vector<RwIm3DVertex> vertices;
    std::vector<RwImVertexIndex> indices;
    bool legacyLV=false;
    bool checked=false;
    unsigned retry=0;
    std::unique_ptr<Survey> survey;
    std::shared_ptr<TerrainBuffers> gpu;
};
std::vector<Zone> zones;
std::vector<Tile> tiles;
struct SnowFigure {
    CVector base;
    float fx,fy;
    bool ambient;
    Tile mesh{};
    unsigned brokenAt=0;
};
std::vector<SnowFigure> figures;
bool rescan=true,haveLV=false;
std::string iniPath;
constexpr int MaxZones=64;
constexpr int CacheSize = 256;
struct Ground {
    int x, y;
    float z, depth, reference;
    unsigned sampled;
    bool valid;
    bool soft=false;
};
// XY comes from the page and sample index. Z only gates different ground levels.
struct Mark {
    unsigned time;
    short elevation;
    unsigned char pressureByte, rimAndFoot;
    float height() const { return elevation*(1.f/16); }
    float pressure() const { return pressureByte*(1.f/255); }
    float rim() const { return (rimAndFoot&127)*(1.f/127); }
    bool foot() const { return (rimAndFoot&128)!=0; }
    static Mark make(float z,float pressure,float rim,unsigned when,bool foot=false) {
        return {when,static_cast<short>(std::round(std::clamp(z,-2048.f,2047.f)*16)),
            static_cast<unsigned char>(std::clamp(pressure,0.f,1.f)*255+.5f),
            static_cast<unsigned char>(int(std::clamp(rim,0.f,1.f)*127+.5f) | (foot?128:0))};
    }
};
static_assert(sizeof(Mark)==8);
Ground ground[CacheSize][CacheSize]{};
constexpr unsigned PageLimit=3456;
Mark tracks[PageLimit][1024]{};
struct TrackPage { int x,y; unsigned written; unsigned short next; };
TrackPage pages[PageLimit]{};
static_assert(sizeof(tracks)+sizeof(pages)<=28u*1024*1024);
unsigned short pageMap[512][512]{};
unsigned pageCount=0,lifetime;
float focusX=0,focusY=0;

// Reuse expired storage first. Under pressure keep nearby turns intact.
unsigned recyclePage(unsigned now) {
    unsigned best=0;
    float highest=-1.f;
    for (unsigned i=0;i<PageLimit;++i) {
        const auto& page=pages[i];
        unsigned age=now-page.written;
        if (age>=lifetime) return i;
        float dx=2.f*page.x+1-focusX,dy=2.f*page.y+1-focusY;
        // Age dominates beyond the immediate view. A lap should not erase
        // its far end just because the player turned around.
        float score=float(age)/lifetime + (dx*dx+dy*dy>=32.f*32.f ? .25f : 0.f);
        if (score>highest) { best=i; highest=score; }
    }
    return best;
}
template<bool write>
Mark& trackAt(int x,int y,unsigned now) {
    int px=x>>5,py=y>>5;
    // Different locations 1024 m apart share a hash bucket.
    auto& head=pageMap[px&511][py&511];
    unsigned short slot=head;
    while (slot && (pages[slot-1].x!=px || pages[slot-1].y!=py)) slot=pages[slot-1].next;
    if (!slot) {
        if constexpr (!write) {
            static Mark empty{};
            return empty;
        }
        unsigned id=pageCount;
        if (pageCount<PageLimit) ++pageCount;
        else {
            id=recyclePage(now);
            // Drop stale cached geometry on both sides of the evicted square.
            const auto& victim=pages[id];
            if (now-victim.written<lifetime) for (auto& t:tiles)
                if (std::abs(t.x+4-(2*victim.x+1))<=5 && std::abs(t.y+4-(2*victim.y+1))<=5)
                    t.nextChange=now;
            auto* link=&pageMap[victim.x&511][victim.y&511];
            while (*link && *link!=id+1) link=&pages[*link-1].next;
            if (*link) *link=victim.next;
            std::fill_n(tracks[id],1024,Mark{});
        }
        slot=static_cast<unsigned short>(id+1);
        pages[id]={px,py,now,head};
        head=slot;
    }
    if constexpr (write) pages[slot-1].written=now;
    return tracks[slot-1][(x&31)*32+(y&31)];
}


int count;
float grass, road;
unsigned activeCells;
using Clock=std::chrono::steady_clock;
double elapsedMs(Clock::time_point start) {
    return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
}
struct Stats {
    unsigned frames, builds, probes, tris, calls;
    double update, submit, worstUpdate, worstSubmit, buildMs;
} perf{};
bool active;
bool snowEnabled = true;
std::string extras;
std::string logPath;
unsigned draws, callbacks, attempts, stamps;
bool configured, whiteSnow, matchProperSnow=true;
int shadowMaskMode=0;
int filteredPeds=0, maskStatus=0;
IDirect3DVertexShader9* snowVS=nullptr;
IDirect3DPixelShader9* snowPS=nullptr;
void releaseSnowShader() {
    for (auto& tile:tiles) tile.gpu.reset();
    for (auto& f:figures) f.mesh.gpu.reset();
    if (snowVS) snowVS->Release();
    snowVS=nullptr;
    if (snowPS) snowPS->Release();
    snowPS=nullptr;
    maskStatus=0;
}
struct ShaderState {
    using Query=int (__cdecl*)();
    using Strength=float (__cdecl*)();
    using Buffer=void* (__cdecl*)();
    bool enabled=true, ready=false, mask=false;
    HMODULE module=nullptr;
    Query version{}, initialized{}, world{}, scene{};
    Strength influence{};
    Buffer shadows{}, normals{};
    int api=0, mode=0, common=-1;
    float sun=0;
    void begin() {
        ready=mask=false;
        sun=0;
        if (!enabled) return;
        auto h=GetModuleHandleA("ProperShaders.asi");
        if (!h) return;
        if (module!=h) {
            module=h;
            version=reinterpret_cast<Query>(GetProcAddress(h,"PS_GetApiVersion"));
            initialized=reinterpret_cast<Query>(GetProcAddress(h,"PS_IsInitialized"));
            world=reinterpret_cast<Query>(GetProcAddress(h,"PS_GetWorldPipeline"));
            scene=reinterpret_cast<Query>(GetProcAddress(h,"PS_IsMostCommonRenderCall"));
            influence=reinterpret_cast<Strength>(GetProcAddress(h,"PS_GetGlobalShadowsInfluence"));
            shadows=reinterpret_cast<Buffer>(GetProcAddress(h,"PS_GetShadowsMask"));
            normals=reinterpret_cast<Buffer>(GetProcAddress(h,"PS_GetNormalsLayerBuffer"));
            api=version ? version() : 0;
        }
        if (!api || !initialized || !world || !influence || !initialized()) return;
        // These hooks can run outside the PS scene flag. Keep the v13 frame guard.
        common=scene ? scene() : -1;
        mode=world();
        mask=shadows && shadows()!=nullptr;
        ready=mode==1;
        if (ready) sun=std::clamp(influence(),0.f,1.f);
        return;
    }
} shaders;
bool otherTracks;
float drawDistance;
unsigned remoteStamps;
extern "C" IMAGE_DOS_HEADER __ImageBase;

unsigned shapeHash(const std::string& data) {
    unsigned hash=2166136261u;
    for (unsigned char c:data) hash=(hash^c)*16777619u;
    return hash;
}
bool buildSurface(Zone& z,const std::string& data) {
    if (data.empty() || data.size()%24 || data.size()>24*256 || shapeHash(data)!=z.shape) return false;
    auto m=std::make_shared<Surface>();
    int w=m->w=int(std::ceil(z.rx*8))+3,h=m->h=int(std::ceil(z.ry*8))+3;
    if (w*h>1100000) return false;
    auto& d=m->cells;
    d.resize(w*h);
    int budget=4000000;
    for (size_t t=0;t<data.size();t+=24) {
        int p[6]{};
        for (int j=0;j<24;++j) {
            char c=data[t+j];
            int digit=c>='0' && c<='9'?c-'0':c>='a' && c<='f'?c-'a'+10:-1;
            if (digit<0) return false;
            p[j/4]=16*p[j/4]+digit;
        }
        int l=std::min({p[0],p[2],p[4]})/25,r=std::max({p[0],p[2],p[4]})/25;
        int b=std::min({p[1],p[3],p[5]})/25,u=std::max({p[1],p[3],p[5]})/25;
        if (r>w-3 || u>h-3 || (budget-=(r-l+1)*(u-b+1))<0) return false;
        double ax=p[2]-p[0],ay=p[3]-p[1],bx=p[4]-p[0],by=p[5]-p[1];
        double det=ax*by-ay*bx;
        if (!det) continue;
        for (int y=b;y<=u;++y) for (int x=l;x<=r;++x) {
            double dx=x*25-p[0],dy=y*25-p[1];
            double a=(dx*by-dy*bx)/det,c=(dy*ax-dx*ay)/det;
            if (a>=-.03 && c>=-.03 && a+c<=1.06) d[(y+1)*w+x+1]=16;
        }
    }
    // Distance from the outer edges of the union, including holes.
    for (int i=w+1;i<w*(h-1);++i) if (d[i])
        d[i]=static_cast<unsigned char>(std::min<int>(d[i],1+std::min(d[i-1],d[i-w])));
    for (int i=w*(h-1)-1;i>w;--i) if (d[i])
        d[i]=static_cast<unsigned char>(std::min<int>(d[i],1+std::min(d[i+1],d[i+w])));
    z.surface=m;
    return true;
}
void discardUnusedSurface(unsigned shape) {
    if (!shape) return;
    for (auto& z:zones) if (z.shape==shape) return;
    WritePrivateProfileStringA("Surfaces",std::to_string(shape).c_str(),nullptr,iniPath.c_str());
}
bool missingSurface=false;
bool loadSurface(Zone& z) {
    if (z.rectangle!=2) return !z.shape;
    char data[6200]{};
    GetPrivateProfileStringA("Surfaces",std::to_string(z.shape).c_str(),"",data,sizeof(data),iniPath.c_str());
    if (z.shape && buildSurface(z,data)) return true;
    missingSurface=true;
    return false;
}
void configure() {
    char path[MAX_PATH]{};
    GetModuleFileNameA(reinterpret_cast<HMODULE>(&__ImageBase), path, MAX_PATH);
    std::string ini(path);
    ini = ini.substr(0, ini.find_last_of("\\/") + 1) + "SnowTrails.ini";
    logPath=ini.substr(0,ini.size()-3)+"log";
    iniPath=ini;
    for (int i=1;i<=MaxZones;++i) {
        char value[160]{};
        auto key=std::to_string(i);
        GetPrivateProfileStringA("Zones",key.c_str(),"",value,sizeof(value),ini.c_str());
        Zone zone{};
        if (sscanf(value,"%f,%f,%f,%f,%f,%f,%d,%f,%f,%f,%u",&zone.x,&zone.y,&zone.z,&zone.rx,&zone.ry,&zone.depthCm,&zone.rectangle,&zone.liftCm,&zone.slopeX,&zone.slopeY,&zone.shape)>=5 && std::abs(zone.slopeX)<=.85f && std::abs(zone.slopeY)<=.85f && std::abs(zone.liftCm)<=20 && zone.depthCm>=0 && zone.depthCm<=120 &&
            std::abs(zone.x)<6000 && std::abs(zone.y)<6000 && std::abs(zone.z)<2000 &&
            zone.rx>=1 && zone.rx<=MaxSide*.5f && zone.ry>=1 && zone.ry<=MaxSide*.5f && loadSurface(zone))
            zones.push_back(zone);
    }
    configured=true;
    if (auto* file=fopen(logPath.c_str(),"w")) {
        fprintf(file,"SnowTrails 50 initialized\n");
        fclose(file);
    }
    auto read = [&](const char* key, int fallback) {
        return int(GetPrivateProfileIntA("SnowTrails", key, fallback, ini.c_str()));
    };
    drawDistance=float(std::clamp(read("CacheDistance",750),100,750));
    shaders.enabled=read("ProperLighting",1)!=0;
    otherTracks=read("OtherPedTracks",1)!=0;
    whiteSnow=read("WhiteSnow",0)!=0;
    matchProperSnow=read("MatchProperSnow",1)!=0;
    shadowMaskMode=std::clamp(read("ShadowMask",1),0,2);
    grass = std::clamp(read("GrassDepthCm",50), 1, 120) * .01f;
    road = std::clamp(read("RoadDepthCm",50), 1, 120) * .01f;

    lifetime = std::clamp(read("TrackSeconds",30), 2, 600) * 1000;
    snowEnabled = read("Enabled",1) != 0;
    active = snowEnabled;
    if (read("RequireSnowCoverage",1)) {
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        std::string root(path);
        extras = root.substr(0,root.find_last_of("\\/")+1) +
            "modloader\\Proper Shaders\\settings\\ProperShaders - Extras.ini";
    }
}

float saturate(float value) { return std::clamp(value,0.f,1.f); }

int probeBudget;
Ground& sample(int x, int y, float z, unsigned now) {
    auto& g = ground[x & (CacheSize-1)][y & (CacheSize-1)];
    if (g.sampled && g.x == x && g.y == y && std::abs(g.reference-z)<2.f &&
        now-g.sampled < (g.valid ? 8000u : 800u)) return g;
    if (probeBudget <= 0) {
        static Ground missing{};
        return missing;
    }
    ++perf.probes;
    --probeBudget;
    g = {x,y,0,0,z,now,false};
    CColPoint hit{};
    CEntity* entity = nullptr;
    if (!CWorld::ProcessVerticalLine({x*.5f,y*.5f,z+2.f}, z-5.f, hit, entity,
        true,false,false,false,false,false,nullptr) || hit.m_vecNormal.z < .45f) return g;
    int m = hit.m_nSurfaceTypeB;
    bool soft = (m>=9 && m<=20) || (m>=24 && m<=33) || (m>=74 && m<=82) ||
                (m>=110 && m<=125) || m==133;
    g.z = hit.m_vecPoint.z;
    g.depth = soft ? grass : road;
    g.soft=soft;
    g.valid = true;
    return g;
}

// Settle gradually, reaching zero with zero slope before detail is removed.
float remainingSnowMark(unsigned age) {
    if (age>=lifetime) return 0.f;
    if (age<=lifetime/2) return 1.f;
    double t=2.0*(lifetime-age)/lifetime;
    return float(t*t*(3.0-2.0*t));
}
float strength(const Mark& m, unsigned now) {
    return m.time ? remainingSnowMark(now-m.time) : 0.f;
}

// Mark only the affected cells for remeshing.
void touch(float x,float y,float ex,float ey,unsigned now,bool foot=false) {
    ++stamps;
    unsigned ageNow=now;
    for (auto& tile:tiles) {
        if (std::abs(tile.x+4.f-x)<=4.f+ex && std::abs(tile.y+4.f-y)<=4.f+ey) {
            tile.dirty=now;
            tile.touched=true;
            // Include the neighbouring samples used for slope lighting.
            int x0=int(std::floor((x-tile.x-ex)*2));
            int x1=int(std::floor((x-tile.x+ex)*2));
            int y0=int(std::floor((y-tile.y-ey)*2));
            int y1=int(std::floor((y-tile.y+ey)*2));
            for (int j=std::max(0,y0);j<=std::min(15,y1);++j)
                for (int i=std::max(0,x0);i<=std::min(15,x1);++i) {
                    tile.lastContact[j][i]=ageNow;
                    if (foot) tile.lastFoot[j][i]=now;
                }
        }
    }
}

void stamp(float x,float y,float z,float rx,float ry,bool tire,unsigned now,bool trench=false) {
    touch(x,y,.44f,.44f,now,!tire && !trench);
    unsigned ageNow=now;
    int cx = int(std::round(x/Pitch)), cy = int(std::round(y/Pitch));
    for (int j=cy-7;j<=cy+7;++j) for (int i=cx-7;i<=cx+7;++i) {
        float dx=i*Pitch-x, dy=j*Pitch-y;
        float across=(dx*rx+dy*ry)/(trench ? .28f : (tire ? .22f : .12f));
        float along=(dy*rx-dx*ry)/(trench ? .28f : .21f);
        float radius=std::sqrt(across*across+along*along);
        if (radius>1.55f) continue;
        auto& m=trackAt<true>(i,j,now);
        float old = std::abs(m.height()-z)<.6f ? strength(m,ageNow) : 0.f;
        float profile=saturate((1.3f-radius)/1.05f);
        profile*=profile*(3.f-2.f*profile);
        float push=std::max(old*m.pressure(),profile*((tire || trench) ? 1.f : .60f));
        float rim=std::max(old*m.rim(),saturate(1.f-std::abs(radius-1.2f)*3.f));
        m=Mark::make(z,push,rim*(1.f-push),ageNow,!tire && !trench);
    }
}

void stampBullet(float x,float y,float z,unsigned now) {
    touch(x,y,.18f,.18f,now,true);
    int cx=int(std::round(x/Pitch)),cy=int(std::round(y/Pitch));
    for (int j=cy-2;j<=cy+2;++j) for (int i=cx-2;i<=cx+2;++i) {
        float dx=i*Pitch-x,dy=j*Pitch-y;
        float radius=std::hypot(dx,dy)/.065f;
        if (radius>1.55f) continue;
        auto& m=trackAt<true>(i,j,now);
        float old=std::abs(m.height()-z)<.6f ? strength(m,now) : 0.f;
        float profile=saturate((1.3f-radius)/1.05f);
        profile*=profile*(3.f-2.f*profile);
        float push=std::max(old*m.pressure(),profile*.75f);
        float rim=std::max(old*m.rim(),saturate(1.f-std::abs(radius-1.2f)*3.f));
        m=Mark::make(z,push,rim*(1.f-push),now,true);
    }
}

float compression(int x, int y, float z, unsigned now,unsigned& oldest) {
    const auto& m=trackAt<false>(x,y,now);
    if (std::abs(m.height()-z)>=.5f) return 0.f;
    unsigned age=now-m.time;
    if (!m.time || age>=lifetime) return 0.f;
    oldest=std::max(oldest,age);
    return remainingSnowMark(age)*(m.pressure()-.09f*m.rim());
}

float snowDepth(float x,float y,float z,float fallback,float* lift=nullptr,float* coverage=nullptr);
struct Walker {
    int handle=-1;
    CEntity* lastActor=nullptr;
    CVector last{0,0,0};
    CVector contact[4]{};
    bool down[4]{};
    bool deep=false;
    float doorAngle[4]{};
    unsigned doorAt=0;
    unsigned previous=0;
    unsigned packedAt=0;
    unsigned animCheck=0;
    CVector packedPos{0,0,0}, packedRight{0,0,0};
};
Walker local;
std::vector<Walker> walkers;
std::vector<Walker> vehicles;

struct Stain {
    float x,y,z,fx,fy,amount;
    unsigned time;
};
Stain stains[32]{};

bool playingPee(CPed* ped) {
    if (!ped || !ped->m_matrix || !ped->m_pRwClump || ped->m_pRwObject->type!=rpCLUMP ||
        ped->bInVehicle || ped->m_fHealth<=0) return false;
    auto* loop=RpAnimBlendClumpGetAssociation(ped->m_pRwClump,"PISS_LOOP");
    return loop && loop->m_fBlendAmount>=.45f && loop->m_fBlendDelta>=0;
}

// PISS_LOOP moves the skeleton relative to the network position.
CVector streamOrigin(CPed* ped) {
    auto root=ped->GetPosition();
    CVector hip=root;
    ped->GetBonePosition(hip,BONE_PELVIS1,false);
    float dx=hip.x-root.x,dy=hip.y-root.y;
    if (!(dx*dx+dy*dy<4.f && std::abs(hip.z-root.z)<.55f)) hip=root;
    auto f=ped->GetForward();
    return {hip.x+f.x*.19f,hip.y+f.y*.19f,hip.z+.025f};
}
float streamDrop(float t) { return .19f*t+.84f*t*t; }
constexpr float streamLength=.76f;

// Shared water particles also appear elsewhere. Add a gold core only during PISS_LOOP.
void drawStreams() {
    auto* pool=CPools::ms_pPedPool;
    auto* player=FindPlayerPed();
    if (!pool || !player || !player->m_matrix) return;
    static unsigned scanned=0;
    static int handles[12],n=0;
    unsigned now=CTimer::m_snTimeInMilliseconds;
    if (now-scanned>=180) {
        scanned=now;
        n=0;
        auto origin=player->GetPosition();
        for (int i=0;i<pool->m_nSize && n<12;++i) {
            auto* ped=pool->GetAt(i);
            if (!ped || !ped->m_matrix || !ped->bIsVisible || ped->m_nAreaCode!=player->m_nAreaCode) continue;
            auto p=ped->GetPosition();
            float x=p.x-origin.x,y=p.y-origin.y;
            if (x*x+y*y<625 && playingPee(ped)) handles[n++]=pool->GetRef(ped);
        }
    }
    if (!n) return;
    static RwIm3DVertex drops[12*18*4];
    static RwImVertexIndex indices[12*18*6];
    int nv=0,ni=0;
    auto* camera=RwCameraGetCurrentCamera();
    if (!camera || !RwCameraGetFrame(camera)) return;
    auto* view=RwFrameGetLTM(RwCameraGetFrame(camera));
    for (int i=0;i<n;++i) {
        auto* ped=pool->GetAtRef(handles[i]);
        if (!playingPee(ped) || !ped->bIsVisible) continue;
        auto p=streamOrigin(ped),f=ped->GetForward();
        for (int j=0;j<18;++j) {
            float t=(j+(now%24)/24.f)/18.f;
            float r=.009f+.003f*t,reach=streamLength*t;
            float z=p.z-streamDrop(t);
            for (int k=0;k<4;++k) {
                float a=k==0?-r:k==2?r:0,b=k==1?-r:k==3?r:0;
                auto* v=&drops[nv+k];
                RwIm3DVertexSetPos(v,p.x+f.x*reach+a*view->right.x+b*view->up.x,
                    p.y+f.y*reach+a*view->right.y+b*view->up.y,z+a*view->right.z+b*view->up.z);
                RwIm3DVertexSetRGBA(v,245,190,28,int(205-70*t));
            }
            for (int k:{0,1,2,0,2,3}) indices[ni++]=RwImVertexIndex(nv+k);
            nv+=4;
        }
    }
    if (!nv) return;
    const RwRenderState states[]={rwRENDERSTATETEXTURERASTER,rwRENDERSTATEZTESTENABLE,
        rwRENDERSTATEZWRITEENABLE,rwRENDERSTATEVERTEXALPHAENABLE,rwRENDERSTATESRCBLEND,
        rwRENDERSTATEDESTBLEND,rwRENDERSTATECULLMODE,rwRENDERSTATEALPHATESTFUNCTIONREF};
    const int values[]={0,1,0,1,rwBLENDSRCALPHA,rwBLENDINVSRCALPHA,rwCULLMODECULLNONE,0};
    void* saved[8]{};
    for (int i=0;i<8;++i) {
        RwRenderStateGet(states[i],&saved[i]);
        RwRenderStateSet(states[i],reinterpret_cast<void*>(values[i]));
    }
    if (RwIm3DTransform(drops,nv,nullptr,rwIM3D_VERTEXXYZ|rwIM3D_VERTEXRGBA)) {
        RwIm3DRenderIndexedPrimitive(rwPRIMTYPETRILIST,indices,ni);
        RwIm3DEnd();
    }
    for (int i=7;i>=0;--i) RwRenderStateSet(states[i],saved[i]);
}
void checkPee(Walker& state,CPed* ped,float groundZ,unsigned now) {
    if (now-state.animCheck<250 || !ped->m_pRwClump) return;
    state.animCheck=now;
    if (!playingPee(ped)) return;
    auto forward=ped->GetForward();
    auto p=streamOrigin(ped);
    float x=p.x,y=p.y;
    for (int i=0;i<=16;++i) {
        float t=i/16.f,lift=0;
        x=p.x+forward.x*streamLength*t;
        y=p.y+forward.y*streamLength*t;
        float depth=snowDepth(x,y,groundZ,road,&lift);
        if (p.z-streamDrop(t)<=groundZ+depth+lift || i==16) {
            if (depth<.015f) return;
            break;
        }
    }
    unsigned ageNow=now;
    Stain* slot=&stains[0];
    for (auto& s:stains) {
        unsigned age=ageNow-s.time;
        if (s.amount>0 && age<lifetime && std::abs(s.z-groundZ)<.5f &&
            (s.x-x)*(s.x-x)+(s.y-y)*(s.y-y)<.0225f) {
            if (s.amount>=1 && age<std::min(2000u,lifetime/3)) return;
            s.amount=std::min(1.f,s.amount*remainingSnowMark(age)+.16f);
            s.time=ageNow;
            touch(s.x,s.y,.5f,.5f,now);
            return;
        }
        if (!s.amount || age>ageNow-slot->time) slot=&s;
    }
    if (slot->amount) touch(slot->x,slot->y,.5f,.5f,now);
    *slot={x,y,groundZ,forward.x,forward.y,.28f,ageNow};
    touch(x,y,.5f,.5f,now);
}

// Broad, shallow pressure reuses the track ring. Never add pressure on repeated visits.
void packSnow(Walker& state,const CVector& p,const CVector& right,float z,float depth,
              float halfWidth,float halfLength,bool car,unsigned now,bool continuous) {
    if (continuous && state.packedAt && now-state.packedAt<2000 &&
        std::hypot(p.x-state.packedPos.x,p.y-state.packedPos.y)<(car?.24f:.12f) &&
        (!car || std::hypot(right.x-state.packedRight.x,right.y-state.packedRight.y)<.12f)) return;
    state.packedAt=now;
    state.packedPos=p;
    state.packedRight=right;
    float angle=std::atan2(right.y,right.x);
    float rx=std::cos(angle),ry=std::sin(angle);
    float fade=car?.104f:.39f;
    float sink=std::min(.55f,depth*(.30f+.39f*saturate((depth-.50f)/.12f)));
    // Keep a low ridge between the deeper wheel grooves.
    float peak=car ? .748f : std::min(.19f,.04f/sink);
    float ex=std::abs(rx)*halfWidth+std::abs(ry)*halfLength+fade;
    float ey=std::abs(ry)*halfWidth+std::abs(rx)*halfLength+fade;
    touch(p.x,p.y,ex+Pitch,ey+Pitch,now);
    unsigned age=now;
    for (int j=int(std::floor((p.y-ey)/Pitch));j*Pitch<=p.y+ey;++j)
        for (int i=int(std::floor((p.x-ex)/Pitch));i*Pitch<=p.x+ex;++i) {
            float dx=i*Pitch-p.x,dy=j*Pitch-p.y;
            float u=std::max(0.f,std::abs(dx*rx+dy*ry)-halfWidth);
            float v=std::max(0.f,std::abs(dy*rx-dx*ry)-halfLength);
            float r=(u*u+v*v)/(fade*fade);
            if (r>=1) continue;
            auto& m=trackAt<true>(i,j,now);
            float old=std::abs(m.height()-z)<.5f ? strength(m,age) : 0.f;
            float weight=(1-r)*(1-r)*peak;
            if (weight>=old*m.pressure()) m=Mark::make(z,weight,0.f,age);
        }
}

constexpr bool singleTrack(eVehicleType type) {
    return type==VEHICLE_BIKE || type==VEHICLE_BMX;
}

constexpr bool roadVehicle(eVehicleType type) {
    return singleTrack(type) || type==VEHICLE_AUTOMOBILE || type==VEHICLE_QUAD || type==VEHICLE_MTRUCK;
}

void imprint(Walker& state,CEntity* actor, CVehicle* car, const CVector& p, unsigned now, bool remote=false) {
    auto& lastActor=state.lastActor;
    auto& last=state.last;

    auto& previous=state.previous;
    float dx=p.x-last.x, dy=p.y-last.y;
    float distance=std::sqrt(dx*dx+dy*dy);
    auto& g=sample(int(std::round(p.x*2)),int(std::round(p.y*2)),p.z,now);
    float depth=snowDepth(p.x,p.y,g.z,g.depth);
    bool deep=depth>.5001f;
    bool grounded=g.valid && p.z-g.z < (car?1.5f:1.18f) && p.z>=g.z;
    bool continuous=lastActor==actor && now-previous<250 && distance<5.f;
    auto right=actor->GetRight();
    if (!car && grounded) checkPee(state,static_cast<CPed*>(actor),g.z,now);
    if (grounded && depth>.30f && !car)
        packSnow(state,p,right,g.z,depth,.10f,.05f,false,now,continuous);
    if (!continuous || state.deep!=deep) for(auto& d:state.down) d=false;
    state.deep=deep;
    if (car) {
        auto forward=car->GetForward();
        auto* col=car->GetColModel();
        float width=col ? std::clamp(col->m_boundBox.m_vecMax.x*.8f,.14f,1.35f) : .76f;
        float axle=col ? std::clamp(col->m_boundBox.m_vecMax.y*.63f,.55f,2.4f) : 1.25f;
        auto* autoCar=car->m_nVehicleSubClass==VEHICLE_AUTOMOBILE ? static_cast<CAutomobile*>(car) : nullptr;
        const bool bike=singleTrack(car->m_nVehicleSubClass);
        bool packed=false;
        for(int i=0;i<(bike ? 2 : 4);i++) {
            float side=bike ? 0.f : (i<2 ? -width : width);
            float offset=i%2 ? -axle : axle;
            CVector wheel{p.x+side*right.x+offset*forward.x,p.y+side*right.y+offset*forward.y,g.z};
            bool valid=grounded && (!(remote || bike) || car->GetUp().z>.25f);
            if (autoCar) {
                const auto& hit=autoCar->m_wheelColPoint[i].m_vecPoint;
                const bool touching=autoCar->m_fWheelsSuspensionCompression[i]<1.f;
                if (remote) {
                    // Synced vehicles can move without fresh local suspension data.
                    // Keep the projected wheel on sampled ground if the hit is stale.
                    float ex=hit.x-wheel.x, ey=hit.y-wheel.y;
                    if (touching && ex*ex+ey*ey<1.25f*1.25f && std::abs(hit.z-p.z)<2.f) {
                        wheel=hit;
                        valid=true;
                    }
                } else if (std::hypot(hit.x-p.x,hit.y-p.y)<5.f && std::abs(hit.z-p.z)<2.f) {
                    wheel=hit;
                    valid=touching;
                }
            }
            float wheelDepth=valid ? snowDepth(wheel.x,wheel.y,wheel.z,road) : 0.f;
            if (wheelDepth<=0) {
                state.down[i]=false;
                continue;
            }
            // Use the same contact that actually made the rut, even on bank entry.
            if (!packed && autoCar && car->GetUp().z>.65f && std::max(depth,wheelDepth)>.5001f) {
                packSnow(state,p,right,wheel.z,std::max(depth,wheelDepth),
                         std::clamp(width*1.036f,.4f,1.4f),std::clamp(axle*1.1f,.65f,2.65f),true,now,continuous);
                packed=true;
            }
            auto& prev=state.contact[i];
            if (!state.down[i]) prev=wheel;
            float dist=std::hypot(wheel.x-prev.x,wheel.y-prev.y);
            if (state.down[i] && dist<.035f && state.packedAt!=now) continue;
            int steps=dist<5.f ? std::max(1,int(std::ceil(dist/.105f))) : 1;
            for(int k=1;k<=steps;k++) {
                float t=float(k)/steps;
                stamp(prev.x+(wheel.x-prev.x)*t,prev.y+(wheel.y-prev.y)*t,wheel.z,right.x,right.y,true,now);
            }
            state.down[i]=true;
            prev=wheel;
        }
        if (autoCar && grounded && depth>.12f) {
            bool doorMoved=false;
            for (int d=0;d<4;++d) {
                float ratio=autoCar->m_doors[d+2].GetAngleOpenRatio();
                if (ratio>.12f && (std::abs(ratio-state.doorAngle[d])>.06f || (distance<.05f && now-state.doorAt>=350))) {
                    doorMoved=true;
                    float s=(d==0 || d==2) ? -1.f : 1.f;
                    float hingeY=(d<2) ? axle*.55f : -axle*.45f;
                    float hingeX=s*(width*1.18f);
                    float ang=ratio*1.15f;
                    for (float len : {.35f, .70f, 1.05f, 1.35f}) {
                        if (d>=2 && len>1.05f) continue;
                        float lx=hingeX+s*len*std::sin(ang);
                        float ly=hingeY-len*std::cos(ang);
                        stamp(p.x+lx*right.x+ly*forward.x,p.y+lx*right.y+ly*forward.y,g.z,right.x,right.y,false,now,true);
                    }
                    state.doorAngle[d]=ratio;
                } else if (ratio<=.12f) {
                    state.doorAngle[d]=0.f;
                }
            }
            if (doorMoved) state.doorAt=now;
        }
    } else if (grounded && deep) {
        if (continuous && distance<.035f) { previous=now; return; }
        auto fwd=actor->GetForward();
        int steps=continuous ? std::max(1,int(std::ceil(distance/.065f))) : 1;
        for(int k=1;k<=steps;k++) {
            float t=float(k)/steps;
            stamp(p.x-dx*(1-t)+fwd.x*.16f,p.y-dy*(1-t)+fwd.y*.16f,g.z,right.x,right.y,false,now,true);
        }
    } else if (grounded && actor->m_pRwClump) {
        for(int i=0;i<2;i++) {
            RwV3d b{};
            static_cast<CPed*>(actor)->GetBonePosition(b,i ? BONE_RIGHTFOOT : BONE_LEFTFOOT,false);
            if (!(std::hypot(b.x-p.x,b.y-p.y)<1.35f && b.z>=g.z-.20f && b.z<g.z+.19f)) {
                state.down[i]=false;
                continue;
            }
            auto& prev=state.contact[i];
            if (!state.down[i] || std::hypot(b.x-prev.x,b.y-prev.y)>.24f) {
                stamp(b.x,b.y,g.z,right.x,right.y,false,now);
                prev=CVector{b.x,b.y,b.z};
                state.down[i]=true;
            }
        }
    }
    lastActor=grounded ? actor : nullptr;
    last=p;
    previous=now;
}

// A pool slot can be reused after a player or actor streams out.
void updateWalkers(CPlayerPed* player,const CVector& origin,unsigned now) {
    auto* pool=CPools::ms_pPedPool;
    if (!otherTracks || !pool || pool->m_nSize<=0) return;
    walkers.resize(pool->m_nSize);
    for (int i=0;i<pool->m_nSize;++i) {
        auto* ped=pool->GetAt(i);
        if (!ped || ped==player || !ped->m_matrix || !ped->m_pRwObject ||
            !ped->bIsVisible || ped->bInVehicle || ped->m_fHealth<=0 || ped->m_nAreaCode) continue;
        const auto& pos=ped->GetPosition();
        float dx=origin.x-pos.x,dy=origin.y-pos.y;
        if (dx*dx+dy*dy>100.f*100.f || snowDepth(pos.x,pos.y,pos.z,1.f)<=0) continue;
        auto& state=walkers[i];
        int handle=pool->GetRef(ped);
        if (state.handle!=handle) {
            state=Walker{};
            state.handle=handle;
        }
        unsigned before=stamps;
        imprint(state,ped,nullptr,pos,now);
        remoteStamps+=stamps-before;
    }
}

void updateCars(CVehicle* localCar,const CVector& origin,unsigned now) {
    auto* pool=CPools::ms_pVehiclePool;
    if (!otherTracks || !pool || pool->m_nSize<=0) return;
    vehicles.resize(pool->m_nSize);
    static int cursor=0;
    int budget=6;
    for (int n=0;n<pool->m_nSize && budget>0;++n) {
        int i=cursor%pool->m_nSize;
        cursor=i+1;
        auto* car=pool->GetAt(i);
        if (!car || car==localCar || !car->m_matrix || !car->m_pRwObject ||
            car->m_nAreaCode || !roadVehicle(car->m_nVehicleSubClass)) continue;
        auto p=car->GetPosition();
        float dx=p.x-origin.x,dy=p.y-origin.y;
        if (dx*dx+dy*dy>32.f*32.f) continue;
        bool nearby=false;
        for (auto& z:zones)
            if (std::abs(p.x-z.x)<z.rx*1.14f+4 && std::abs(p.y-z.y)<z.ry*1.14f+4 &&
                std::abs(p.z-z.referenceAt(p.x,p.y))<3) { nearby=true; break; }
        if (!nearby) continue;
        auto& state=vehicles[i];
        int handle=pool->GetRef(car);
        if (handle!=state.handle) { state=Walker{}; state.handle=handle; }
        imprint(state,car,car,p,now,true);
        --budget;
    }
}

float blend(float a,float b,float t) { return a+(b-a)*t; }

void report() {
    if (!configured) return;
    unsigned now=GetTickCount();
    static unsigned lastReport;
    if (now-lastReport>=3000) {
        lastReport=now;
        auto* player=FindPlayerPed();
        if (auto* file=fopen(logPath.c_str(),"a")) {
            fseek(file,0,SEEK_END);
            if (ftell(file)>1048576 && !freopen(logPath.c_str(),"w",file)) return;
            double frames=std::max(1u,perf.frames);
            size_t bytes=0;
            for (const auto& t:tiles) bytes+=t.vertices.capacity()*sizeof(RwIm3DVertex)+t.indices.capacity()*sizeof(RwImVertexIndex);
            fprintf(file,"zones=%u tiles=%u meshKB=%u ",unsigned(zones.size()),unsigned(tiles.size()),unsigned(bytes/1024));
            fprintf(file,"filteredPeds=%d maskPass=%d api=%d world=%d lighting=%d sun=%.3f mask=%d common=%d ",filteredPeds,maskStatus,shaders.api,shaders.mode,shaders.ready,shaders.sun,shaders.mask,shaders.common);
            fprintf(file,"frames=%u cells=%u submittedTrisAvg=%.0f callsAvg=%.1f builds=%u probes=%u buildMsTotal=%.2f updateMsAvg=%.3f updateMsMax=%.3f submitMsAvg=%.3f submitMsMax=%.3f ",
                perf.frames,activeCells,perf.tris/frames,perf.calls/frames,perf.builds,perf.probes,perf.buildMs,
                perf.update/frames,perf.worstUpdate,perf.submit/frames,perf.worstSubmit);
            perf={};
            fprintf(file,"ms=%u enabled=%d area=%d pedArea=%d triangles=%d callbacks=%u transforms=%u draws=%u stamps=%u remoteStamps=%u\n",
                CTimer::m_snTimeInMilliseconds,active,CGame::currArea,player ? int(player->m_nAreaCode) : -1,
                count/3,callbacks,attempts,draws,stamps,remoteStamps);
            fclose(file);
        }
    }
}

struct BankEditor {
    int index=-1, drag=-1;
    Zone original{};
    bool cursor=false, pressed=false;
    float startX=0, startValue=0;
} editor;

void invalidateBank(const Zone& z) {
    rescan=true;
    for (auto& t:tiles)
        if (std::abs(t.x+4.f-z.x)<z.rx*1.14f+5 && std::abs(t.y+4.f-z.y)<z.ry*1.14f+5)
            t.refreshed=0;
}

void finishEdit(bool save) {
    auto& z=zones[editor.index];
    if (save) {
        char entry[128];
        snprintf(entry,sizeof(entry),"%.3f,%.3f,%.2f,%.3f,%.3f,%.1f,%d,%.1f,%.8f,%.8f",z.x,z.y,z.z,z.rx,z.ry,z.depthCm,z.rectangle,z.liftCm,z.slopeX,z.slopeY);
        if (!WritePrivateProfileStringA("Zones",std::to_string(editor.index+1).c_str(),entry,iniPath.c_str())) {
            SampUtils::AddChatMessage("SnowTrails: could not save bank.");
            return;
        }
    } else {
        invalidateBank(z);
        z=editor.original;
        invalidateBank(z);
    }
    if (editor.cursor) SampUtils::ToggleCursor(false);
    editor=BankEditor{};
}

CVector corner{0,0,0};
bool selecting=false;

void drawSelection() {
    auto* player=FindPlayerPed();
    if (!player || !active || CGame::currArea || player->m_nAreaCode || SampUtils::IsInputActive()) return;
    auto p=player->GetPosition();
    float dx=p.x-corner.x,dy=p.y-corner.y;
    float x=std::abs(dx),y=std::abs(dy),z=std::abs(p.z-corner.z);
    const char* hint=x>MaxSide || y>MaxSide ? "Too far - move closer" :
        x<2 ? "Move east or west" : y<2 ? "Move north or south" :
        z>elevationLimit(x,y) ? "Choose more level ground" : nullptr;
    float w=float(RsGlobal.maximumWidth),h=float(RsGlobal.maximumHeight);
    float s=std::min(w/1280.f,h/800.f);
    float left=w-350*s,top=h*.4f;
    auto box=[&](float a,float b,float width,float height,CRGBA color) {
        CSprite2d::DrawRect(CRect(left+a*s,top+b*s,left+(a+width)*s,top+(b+height)*s),color);
    };
    box(0,0,330,116,CRGBA(11,11,18,235));
    box(0,0,3,116,CRGBA(139,92,246,255));
    float scale=78.f/std::max({x,y,2.f});
    float ax=56-dx*scale*.5f,ay=58+dy*scale*.5f;
    box(56-x*scale*.5f,58-y*scale*.5f,std::max(1.f,x*scale),std::max(1.f,y*scale),CRGBA(105,73,170,235));
    box(ax-3,ay-3,6,6,CRGBA(255,255,255,255));
    auto status=hint ? CRGBA(255,184,96,255) : CRGBA(100,239,177,255);
    box(112-ax-4,116-ay-4,8,8,status);
    CFont::SetFontStyle(1);
    CFont::SetOrientation(ALIGN_LEFT);
    CFont::SetBackground(false,false);
    CFont::SetProportional(true);
    CFont::SetEdge(0);
    CFont::SetWrapx(w);
    CFont::SetScale(.29f*s,.68f*s);
    CFont::SetColor(CRGBA(232,232,240,255));
    char line[80];
    snprintf(line,sizeof(line),"X %.1f m   Y %.1f m",x,y);
    CFont::PrintString(left+112*s,top+9*s,line);
    snprintf(line,sizeof(line),"Elevation %.1f / %.1f m",z,elevationLimit(x,y));
    CFont::PrintString(left+112*s,top+33*s,line);
    CFont::PrintString(left+112*s,top+57*s,"Each side 2-500 m");
    CFont::SetColor(status);
    CFont::PrintString(left+112*s,top+82*s,hint ? hint : "Ready - /snowbank end 70");
}

void drawBankEditor() {
    if (selecting && editor.index<0) drawSelection();
    if (editor.index<0) return;
    HWND window=GetForegroundWindow();
    DWORD pid=0;
    GetWindowThreadProcessId(window,&pid);
    if (pid!=GetCurrentProcessId() || SampUtils::IsInputActive()) {
        editor.drag=-1;
        editor.cursor=false;
        return;
    }
    if (!editor.cursor) {
        SampUtils::ToggleCursor(true);
        editor.cursor=true;
        editor.pressed=true;
    }
    RECT rect{};
    POINT mouse{};
    if (!GetClientRect(window,&rect) || !rect.right || !rect.bottom ||
        !GetCursorPos(&mouse) || !ScreenToClient(window,&mouse)) return;
    float w=float(RsGlobal.maximumWidth), h=float(RsGlobal.maximumHeight);
    float scale=std::min(w/1280.f,h/800.f);
    if (scale<=0) return;
    float left=w-310*scale, top=h*.31f;
    float x=(mouse.x*w/rect.right-left)/scale, y=(mouse.y*h/rect.bottom-top)/scale;
    bool down=(GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0, click=down && !editor.pressed;
    editor.pressed=down;
    if (!down) editor.drag=-1;
    auto box=[&](float a,float b,float width,float height,CRGBA color) {
        CSprite2d::DrawRect(CRect(left+a*scale,top+b*scale,left+(a+width)*scale,top+(b+height)*scale),color);
    };
    CFont::SetFontStyle(1);
    CFont::SetOrientation(ALIGN_LEFT);
    CFont::SetBackground(false,false);
    CFont::SetProportional(true);
    CFont::SetEdge(0);
    CFont::SetWrapx(w);
    CFont::SetScale(.32f*scale,.75f*scale);
    CFont::SetColor(CRGBA(232,232,240,255));
    auto label=[&](float a,float b,const char* str){CFont::PrintString(left+a*scale,top+b*scale,str);};
    box(0,0,290,299,CRGBA(11,11,18,246));
    box(0,0,3,299,CRGBA(139,92,246,255));
    char buf[80];
    snprintf(buf,sizeof(buf),"Snowbank %d   /   Drag to adjust",editor.index+1);
    label(14,8,buf);
    auto& z=zones[editor.index];
    float* fields[]={&z.x,&z.y,&z.rx,&z.ry,&z.depthCm,&z.liftCm};
    const char* names[]={"East","North","Width","Length","Depth","Z offset"};
    for (int i=0;i<6;++i) {
        float row=40.f+35*i;
        bool hover=x>=10 && x<280 && y>=row && y<row+31;
        float& value=*fields[i];
        float current=i==4 && !value ? road*100 : value;
        if (click && hover) {
            editor.drag=i;
            editor.startX=x;
            editor.startValue=current;
        }
        if (editor.drag==i) {
            float delta=std::round(x-editor.startX);
            float next=editor.startValue+delta*(i>=4 ? .1f : i>=2 ? .01f : .02f);
            next=i==5 ? std::clamp(next,-20.f,20.f) : i==4 ? std::clamp(next,1.f,120.f) : i>=2 ? std::clamp(next,1.f,MaxSide*.5f) : std::clamp(next,-5999.f,5999.f);
            if (next!=current) {
                invalidateBank(z);
                value=current=next;
                invalidateBank(z);
            }
        }
        box(10,row,270,31,hover || editor.drag==i ? CRGBA(36,30,58,255) : CRGBA(14,14,22,255));
        label(18,row+4,names[i]);
        snprintf(buf,sizeof(buf),i>=4 ? "%.1f cm" : "%.2f m",current*((i==2 || i==3)?2:1));
        label(144,row+4,buf);
    }
    box(10,255,130,34,CRGBA(35,35,47,255));
    box(150,255,130,34,CRGBA(115,72,215,255));
    label(43,260,"Cancel");
    label(192,260,"Save");
    if (click && y>=255 && y<289 && ((x>=10 && x<140) || (x>=150 && x<280))) finishEdit(x>=150);
}

// Measure from the footprint so a long bank underfoot wins over a nearby centre.
int nearbyBank(const CVector& p) {
    int result=-1;
    float best=5.f,centre=1.e9f;
    for (int i=0;i<int(zones.size());++i) {
        const auto& z=zones[i];
        if (std::abs(p.z-z.referenceAt(p.x,p.y))>4.f) continue;
        float x=std::abs(p.x-z.x),y=std::abs(p.y-z.y);
        float d=std::hypot(x,y);
        float gap=std::hypot(std::max(0.f,x-z.rx),std::max(0.f,y-z.ry));
        if (z.surface && !z.surface->inset(p.x-z.x+z.rx,p.y-z.y+z.ry)) continue;
        if (!z.rectangle) {
            float r=std::hypot(x/z.rx,y/z.ry);
            gap=r>1 ? d*(1.f-1.f/r) : 0.f;
        }
        if (gap<best || (gap==best && d<centre)) {
            result=i;
            best=gap;
            centre=d;
        }
    }
    return result;
}

bool removeBank(int index) {
    // Rewrite the numbered section together so later edits and additions keep
    // using contiguous IDs. Preserve the exact saved values of surviving banks.
    std::string section;
    int id=0;
    for (int i=0;i<int(zones.size());++i) {
        if (i==index) continue;
        char value[256];
        auto len=GetPrivateProfileStringA("Zones",std::to_string(i+1).c_str(),"",value,sizeof(value),iniPath.c_str());
        if (!len || len>=sizeof(value)-1) return false;
        section+=std::to_string(++id)+"="+value;
        section.push_back('\0');
    }
    section.push_back('\0');
    if (!WritePrivateProfileSectionA("Zones",section.c_str(),iniPath.c_str())) return false;
    auto shape=zones[index].shape;
    zones.erase(zones.begin()+index);
    discardUnusedSurface(shape);
    tiles.clear();
    rescan=true;
    count=0;
    return true;
}

std::string cachePath;
unsigned short baseHeights[65][649]{};
unsigned short northHeights[36][403]{};
unsigned short eastHeights[200][31]{};
bool haveNorth=false,haveEast=false;
unsigned short bridgeHeights[171][41]{};
bool haveBridge=false;
bool bridgeSample(int x,int y) {
    return haveBridge && x>=3310 && x<=3350 && y>=-410 && y<=-240;
}
void loadBase() {
    auto dir=iniPath.substr(0,iniPath.find_last_of("\\/")+1);
    cachePath=dir+"SnowTrails-v1.cache";
    if (auto* bridge=fopen((dir+"RC-12898.height").c_str(),"rb")) {
        haveBridge=fread(bridgeHeights,1,sizeof bridgeHeights,bridge)==sizeof bridgeHeights;
        fclose(bridge);
    }
    if (auto* north=fopen((dir+"LV-8469.height").c_str(),"rb")) {
        haveNorth=fread(northHeights,1,sizeof northHeights,north)==sizeof northHeights;
        haveEast=haveNorth && fread(eastHeights,1,sizeof eastHeights,north)==sizeof eastHeights;
        fclose(north);
    }
    auto* f=fopen((dir+"LV-grid.height").c_str(),"rb");
    if (!f) return;
    haveLV=fread(baseHeights,1,sizeof baseHeights,f)==sizeof baseHeights;
    fclose(f);
}
// Never extend a measured slope by repeating its last row. Shared tile edges
// query exactly the same world coordinate, independent of bank ownership.
// Model 8469's wall starts at Y 902.944. The 903 sample lies inside
// the wall, so use the adjoining pavement plane instead of the wall cap.
bool lvWallSpan(float x) { return x>=1837.105f && x<=2017.405f; }
float terrainHeight(int x,int y,float reference) {
    if (bridgeSample(x,y)) {
        float z=bridgeHeights[y+410][x-3310]*.001f;
        if (z>=33 && z<=41 && std::abs(reference-z)<5) return z;
    }
    if (y>=1798 && y<=1806 && lvWallSpan(x*.5f) && std::abs(reference-9.8222f)<2.f)
        return 9.8222f;
    if (haveEast && x>=4026 && x<4057 && y>=1727 && y<1927) {
        float z=eastHeights[y-1727][x-4026]*.001f;
        if (z>=5 && z<=9.9f && reference>=z-3 && reference<=z+6) return z;
    }
    // The north embankment falls almost five metres below bank 7.
    if (haveNorth && x>=3635 && x<4038 && y>=1727 && y<1763) {
        float z=northHeights[y-1727][x-3635]*.001f;
        return z>=5 && z<=13 && reference>=z-1 && reference<=z+6 ? z : 0;
    }
    int i=x-3630,j=y-1584;
    if (!haveLV || i<0 || i>=649 || j<0 || j>=65) return 0;
    float z=baseHeights[j][i]*.001f;
    return z>=5 && z<=13 && reference>=z-1 && reference<=z+6 ? z : 0;
}
bool coveredTile(int x,int y,float ref) {
    if (!(haveBridge && x>=1656 && x<=1664 && y>=-204 && y<=-129) &&
        !(haveLV && x>=1816 && x<=2130 && y>=793 && y<=815) &&
        !(haveNorth && x>=1819 && x<=2009 && y>=865 && y<=872)) return false;
    for (int j=-2;j<=18;j++) for (int i=-2;i<=18;i++)
        if (!terrainHeight(x*2+i,y*2+j,ref)) return false;
    return true;
}
struct Pick { RpAtomic* atomic=nullptr; CVector point; float error=.45f; RpMaterial* mat=nullptr; int model=-1,surface=-1; };
RpAtomic* inspectAtomic(RpAtomic* a,void* context) {
    auto& q=*static_cast<Pick*>(context);
    auto* g=a->geometry;
    if (!g || !g->triangles || !g->morphTarget || !g->morphTarget->verts ||
        !RpAtomicGetFrame(a) || g->numVertices<=0 || g->numVertices>65536) return a;
    static std::vector<RwV3d> verts;
    verts.resize(g->numVertices);
    RwV3dTransformPoints(verts.data(),g->morphTarget->verts,g->numVertices,RwFrameGetLTM(RpAtomicGetFrame(a)));
    for (int i=0;i<g->numTriangles;++i) {
        const auto& t=g->triangles[i];
        if (t.matIndex<0 || t.matIndex>=g->matList.numMaterials) continue;
        if (t.vertIndex[0]>=g->numVertices || t.vertIndex[1]>=g->numVertices ||
            t.vertIndex[2]>=g->numVertices) continue;
        auto& p=verts[t.vertIndex[0]]; auto& b=verts[t.vertIndex[1]]; auto& c=verts[t.vertIndex[2]];
        float dx=q.point.x-p.x,dy=q.point.y-p.y;
        float bx=b.x-p.x,by=b.y-p.y,cx=c.x-p.x,cy=c.y-p.y;
        float det=bx*cy-by*cx;
        if (std::abs(det)<.00001f) continue;
        float u=(dx*cy-dy*cx)/det,v=(dy*bx-dx*by)/det;
        if (u<0 || v<0 || u+v>1) continue;
        float err=std::abs(p.z+u*(b.z-p.z)+v*(c.z-p.z)-q.point.z);
        if (err<q.error) { q.atomic=a; q.error=err; q.mat=g->matList.materials[t.matIndex]; }
    }
    return a;
}
Pick inspectGround(CVector p) {
    CColPoint hit{};
    CEntity* e=nullptr;
    Pick q{};
    if (!CWorld::ProcessVerticalLine({p.x,p.y,p.z+1},p.z-5,hit,e,true,false,false,false,false,false,nullptr)
        || !e || hit.m_vecNormal.z<.8f) return q;
    q.model=e->m_nModelIndex;
    q.surface=hit.m_nSurfaceTypeB;
    q.point=hit.m_vecPoint;
    if (e->m_pRwObject) {
        if (e->m_pRwObject->type==rpATOMIC) inspectAtomic(e->m_pRwAtomic,&q);
        else if (e->m_pRwObject->type==rpCLUMP) RpClumpForAllAtomics(e->m_pRwClump,inspectAtomic,&q);
    }
    return q;
}
using SurfaceTri = std::array<RwV3d, 3>;

bool fitSurfaceChunk(const std::vector<SurfaceTri>& tris, int cm, Zone& z, std::string& data, float& outMinX, float& outMinY) {
    if (tris.empty() || tris.size() > 256) return false;
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    for (const auto& tri : tris) for (const auto& p : tri) {
        minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
    }
    outMinX = minX; outMinY = minY;
    z = {(minX+maxX)/2, (minY+maxY)/2, 0, (maxX-minX)/2, (maxY-minY)/2, float(cm), 2};
    if (!(z.rx>=1 && z.ry>=1 && z.rx<=MaxSide/2 && z.ry<=MaxSide/2)) return false;

    // Fit a search plane for collision probes along a graded road or embankment.
    double cz = 0;
    size_t count = tris.size() * 3;
    for (const auto& tri : tris) for (const auto& p : tri) cz += p.z;
    cz /= double(count);
    double xx=0, xy=0, yy=0, xz=0, yz=0;
    for (const auto& tri : tris) for (const auto& p : tri) {
        double x = p.x - z.x, y = p.y - z.y, h = p.z - cz;
        xx+=x*x; xy+=x*y; yy+=y*y; xz+=x*h; yz+=y*h;
    }
    double det = xx*yy - xy*xy;
    if (det < .001) return false;
    z.slopeX = float((xz*yy - yz*xy) / det);
    z.slopeY = float((yz*xx - xz*xy) / det);
    if (std::abs(z.slopeX) > .85f || std::abs(z.slopeY) > .85f) return false;

    float minErr = 1e9f, maxErr = -1e9f;
    for (const auto& tri : tris) for (const auto& p : tri) {
        float err = p.z - (float(cz) + z.slopeX*(p.x - z.x) + z.slopeY*(p.y - z.y));
        minErr = std::min(minErr, err);
        maxErr = std::max(maxErr, err);
    }
    if (maxErr - minErr > 4.4f) return false;
    // Center ref inside sample()'s [ref - 4m, ref + 1m] probe window.
    z.z = float(cz) + (minErr + maxErr) * .5f + 1.5f;

    data.clear();
    data.reserve(tris.size() * 24);
    for (const auto& tri : tris) for (const auto& p : tri) {
        char pair[12];
        snprintf(pair, sizeof(pair), "%04x%04x", unsigned((p.x - minX)*100 + .5f), unsigned((p.y - minY)*100 + .5f));
        data += pair;
    }
    z.shape = shapeHash(data);
    return z.shape && buildSurface(z, data);
}

bool selectSurfaces(const Pick& q, int cm, std::vector<std::pair<Zone, std::string>>& out) {
    out.clear();
    if (!q.atomic || !q.mat || !q.mat->texture) return false;
    auto* g = q.atomic->geometry;
    std::vector<RwV3d> v(g->numVertices);
    std::vector<SurfaceTri> tris;
    RwV3dTransformPoints(v.data(), g->morphTarget->verts, g->numVertices, RwFrameGetLTM(RpAtomicGetFrame(q.atomic)));
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    for (int i = 0; i < g->numTriangles; ++i) {
        auto& t = g->triangles[i];
        if (t.matIndex < 0 || t.matIndex >= g->matList.numMaterials) continue;
        auto* mat = g->matList.materials[t.matIndex];
        if (!mat || !mat->texture || _strnicmp(mat->texture->name, q.mat->texture->name, 32)) continue;
        for (auto k : t.vertIndex) if (k >= v.size()) return false;
        auto a = v[t.vertIndex[0]], b = v[t.vertIndex[1]], c = v[t.vertIndex[2]];
        float x=b.x-a.x, y=b.y-a.y, h=b.z-a.z, u=c.x-a.x, w=c.y-a.y, k=c.z-a.z;
        if (std::abs(x*w - y*u) < .001f + 1.25f*std::hypot(h*w - y*k, x*k - h*u)) continue;
        tris.push_back({a, b, c});
        for (const auto& p : tris.back()) {
            minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
            minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
        }
    }
    if (tris.empty()) return false;

    Zone single{}; std::string singleData; float sx = 0, sy = 0;
    if (fitSurfaceChunk(tris, cm, single, singleData, sx, sy) &&
        single.surface->inset(q.point.x - sx, q.point.y - sy) > 0) {
        out.push_back({single, std::move(singleData)});
        return true;
    }

    // Split large, sloped, or curved highway meshes along their longest axis into planar chunks.
    const bool splitX = (maxX - minX) >= (maxY - minY);
    const float lo = splitX ? minX : minY;
    const float span = (splitX ? (maxX - minX) : (maxY - minY)) + 1e-4f;
    for (int k = 2; k <= 8; ++k) {
        std::vector<std::vector<SurfaceTri>> buckets(k);
        const float step = span / float(k);
        for (const auto& tri : tris) {
            float c = ((splitX ? tri[0].x : tri[0].y) + (splitX ? tri[1].x : tri[1].y) + (splitX ? tri[2].x : tri[2].y)) / 3.f;
            for (int idx = 0; idx < k; ++idx) {
                float bLo = lo + idx * step - 6.f;
                float bHi = lo + (idx + 1) * step + 6.f;
                if (c >= bLo && c <= bHi)
                    buckets[idx].push_back(tri);
            }
        }
        std::vector<std::pair<Zone, std::string>> cand;
        bool ok = true, containsPlayer = false;
        for (const auto& b : buckets) {
            if (b.empty()) continue;
            Zone cz{}; std::string cdata; float cx = 0, cy = 0;
            if (!fitSurfaceChunk(b, cm, cz, cdata, cx, cy)) { ok = false; break; }
            if (cz.surface->inset(q.point.x - cx, q.point.y - cy) > 0) containsPlayer = true;
            cand.push_back({cz, std::move(cdata)});
        }
        if (ok && !cand.empty() && containsPlayer) {
            out = std::move(cand);
            return true;
        }
    }
    return false;
}
float snowWarmth() {
    const auto& sky=CTimeCycle::m_CurrentColours;
    return whiteSnow ? 0.f : std::clamp((float(sky.m_nSkyBottomRed)-sky.m_nSkyBottomBlue)/255.f,-.2f,.65f);
}
float snowSunZ() {
    const auto& sun=CTimeCycle::m_VectorToSun[CTimeCycle::m_CurrentStoredValue & 15];
    return .75f+(shaders.ready ? shaders.sun : 0.f)*(std::max(0.f,sun.z)-.75f)*.38f;
}
float snowAlbedo(float light,float variation,float margin) {
    if (whiteSnow) return 1.f;
    if (matchProperSnow)
        return .88f+variation-.02f*saturate((1.f-light)*2.f)-.025f*margin;
    return .84f+variation-.065f*saturate((1.f-light)*2.f)-.035f*margin;
}
void tintSnow(RwIm3DVertex* vertex,float warmth,float shade,float stain=0.f) {
    if (matchProperSnow && !whiteSnow) {
        int r=std::min(255,int((236+32*warmth)*shade));
        int g=std::min(255,int((239+12*warmth)*shade*(1-.18f*stain)));
        int b=std::min(255,int((243-24*warmth)*shade*(1-.78f*stain)));
        RwIm3DVertexSetRGBA(vertex,r,g,b,255);
        return;
    }
    RwIm3DVertexSetRGBA(vertex,int((227+38*warmth)*shade),int((237+10*warmth)*shade*(1-.18f*stain)),int((250-36*warmth)*shade*(1-.78f*stain)),255);
}
// Fixed-size direct-mapped disk cache. A collision replaces one entry,
// never a saved bank. Verify the key and all heights before using a hit.
unsigned surveyHash(const Survey& s) {
    unsigned h=2166136261u;
    for (auto& row:s.h) for (auto v:row) h=(h^v)*16777619u;
    return h;
}
long surveyOffset(const Survey& s) {
    unsigned key=unsigned(s.x/8)*73856093u ^ unsigned(s.y/8)*19349663u ^ unsigned(s.level)*83492791u;
    return long((key%8192)*sizeof(Survey));
}
bool loadSurvey(Survey& s) {
    auto* f=fopen(cachePath.c_str(),"rb");
    if (!f) return false;
    Survey hit{};
    bool ok=!fseek(f,surveyOffset(s),SEEK_SET) && fread(&hit,sizeof hit,1,f)==1;
    fclose(f);
    if (!ok || hit.x!=s.x || hit.y!=s.y || hit.level!=s.level || hit.checksum!=surveyHash(hit)) return false;
    s=hit;
    return true;
}
void saveSurvey(Survey& s) {
    auto* f=fopen(cachePath.c_str(),"r+b");
    if (!f && errno==ENOENT) f=fopen(cachePath.c_str(),"w+b");
    if (!f) return; // A read-only installation can still cache in memory.
    s.checksum=surveyHash(s);
    if (!fseek(f,surveyOffset(s),SEEK_SET)) fwrite(&s,sizeof s,1,f);
    fclose(f);
}
bool prepareSurvey(Tile& t,float ref,float range,unsigned now,int& reads) {
    if (t.legacyLV) return true;
    int level=int(std::round(ref*4));
    if (!t.survey || t.survey->level!=level) {
        if (reads<=0) return false;
        --reads;
        t.survey=std::make_unique<Survey>();
        auto& s=*t.survey;
        s.x=t.x; s.y=t.y; s.level=level;
        t.checked=loadSurvey(s);
        if (!t.checked && ((haveLV && t.x>=1808 && t.x<=2139 && t.y>=784 && t.y<=824) ||
            (haveEast && t.x>=2004 && t.x<=2029 && t.y>=855 && t.y<=964) ||
            (haveNorth && t.x>=1808 && t.x<=2019 && t.y>=856 && t.y<=882))) {
            for (int j=0;j<21;++j) for (int i=0;i<21;++i) {
                float z=terrainHeight(t.x*2+i-2,t.y*2+j-2,ref);
                if (z>0 && z-level*.25f>-5.99f && z-level*.25f<=2.f)
                    s.h[j][i]=static_cast<unsigned short>(6000+int(std::round((z-level*.25f)*1000.f)));
            }
            t.retry=now;
        } else t.retry=0;
        t.refreshed=0;
    }
    if (!t.checked && range<120.f && (!t.retry || int(now-t.retry)>=0) && probeBudget>=441) {
        auto& s=*t.survey;
        int valid=0,added=0;
        for (int j=0;j<21;j++) for (int i=0;i<21;i++) {
            auto& v=s.h[j][i];
            if (!v) {
                auto& g=sample(t.x*2+i-2,t.y*2+j-2,ref,now);
                if (g.valid) {
                    int mm=int(std::round((g.z-level*.25f)*1000.f));
                    if (mm>=-5000 && mm<=2000) {
                        v=static_cast<unsigned short>(mm+6000+(g.soft?32768:0));
                        ++added;
                    }
                }
            }
            if (v) ++valid;
        }
        t.checked = (valid==441) || (valid>0 && range<95.f);
        if (t.checked) saveSurvey(s);
        t.retry=t.checked ? 0 : (now + (range<65.f ? 250 : 600));
        if (added) t.refreshed=0;
        if (!valid) return false;
    }
    if (!t.checked && !t.retry) return false;
    return true;
}
void snowbank(const char* args) {
    auto* player=FindPlayerPed();
    if (!player || !active || CGame::currArea || player->m_nAreaCode) {
        SampUtils::AddChatMessage("Enable winter mode and stand outside first.");
        return;
    }
    if (missingSurface && (!args || _stricmp(args,"pick"))) {
        SampUtils::AddChatMessage("Missing or damaged snow outline. Restore [Surfaces] in SnowTrails.ini and restart before editing.");
        return;
    }
    if (editor.index>=0) {
        if (args && !_stricmp(args,"cancel")) finishEdit(false);
        return;
    }
    if (args && !_strnicmp(args,"shadows",7)) {
        const char* p=args+7;
        while (*p==' ') ++p;
        int next=shadowMaskMode;
        if (!_stricmp(p,"off") || !strcmp(p,"0")) next=0;
        else if (!_stricmp(p,"on") || !_stricmp(p,"3d") || !strcmp(p,"1")) next=1;
        else if (!_stricmp(p,"ps") || !strcmp(p,"2")) next=2;
        else next=(shadowMaskMode+1)%3;
        shadowMaskMode=next;
        char buf[8]; snprintf(buf,sizeof buf,"%d",shadowMaskMode);
        WritePrivateProfileStringA("SnowTrails","ShadowMask",buf,iniPath.c_str());
        const char* names[]={"0 (OFF)","1 (ON - 3D ped/car snow shadows)","2 (ON - ProperShaders raw mask)"};
        char msg[128];
        snprintf(msg,sizeof msg,"SnowTrails: ShadowMask = %s",names[shadowMaskMode]);
        SampUtils::AddChatMessage(msg);
        return;
    }
    if (args && !_stricmp(args,"pick")) {
        auto p=player->GetPosition();
        char status[128];
        unsigned ready=0;
        for (auto& t:tiles) if (t.legacyLV || t.checked) ++ready;
        snprintf(status,sizeof(status),"SnowTrails | %u/%u sections cached | surrounding samples at 10 m",ready,unsigned(tiles.size()));
        SampUtils::AddChatMessage(status);
        const char* labels[]={"Here","East","West","North","South"};
        for (int i=0;i<5;i++) {
            auto q=inspectGround({p.x+(i==1?10:i==2?-10:0),p.y+(i==3?10:i==4?-10:0),p.z});
            auto* tex=q.mat?q.mat->texture:nullptr;
            char msg[160];
            snprintf(msg,sizeof(msg),"%s | model %d, surface %d, texture %.32s",labels[i],q.model,q.surface,
                tex?tex->name:"unavailable");
            SampUtils::AddChatMessage(msg);
        }
        int sx=int(std::round(p.x*2)), sy=int(std::round(p.y*2));
        for (size_t zi=0; zi<zones.size(); ++zi) {
            const auto& z=zones[zi];
            if (std::abs(p.x-z.x)>z.rx+1 || std::abs(p.y-z.y)>z.ry+1) continue;
            float ref=z.referenceAt(p.x,p.y);
            float ins=z.surface ? z.surface->inset(p.x-z.x+z.rx,p.y-z.y+z.ry) : 1.f;
            CColPoint hit{}; CEntity* ent=nullptr;
            bool col=CWorld::ProcessVerticalLine({sx*.5f,sy*.5f,ref+2.f},ref-5.f,hit,ent,true,false,false,false,false,false,nullptr);
            char dmsg[160];
            snprintf(dmsg,sizeof(dmsg),"Bank %u | ref=%.2f ins=%.2f col=%d hitZ=%.2f nz=%.2f pZ=%.2f",
                unsigned(zi+1),ref,ins,col?1:0,col?hit.m_vecPoint.z:0.f,col?hit.m_vecNormal.z:0.f,p.z);
            SampUtils::AddChatMessage(dmsg);
        }
        return;
    }
    if (args && (!_stricmp(args,"remove") || !_stricmp(args,"cleartracks"))) {
        int index=nearbyBank(player->GetPosition());
        if (index<0) {
            SampUtils::AddChatMessage("SnowTrails: stand on a snowbank or within 5 m of its edge.");
            return;
        }
        if (!_stricmp(args,"cleartracks")) {
            auto& z=zones[index];
            z.path=0;
            z.visited=true;
            for (auto& s:stains) {
                if (z.surface && !z.surface->inset(s.x-z.x+z.rx,s.y-z.y+z.ry)) continue;
                float x=(s.x-z.x)/z.rx,y=(s.y-z.y)/z.ry;
                if (std::abs(s.z-z.referenceAt(s.x,s.y))<4 && (z.rectangle ? std::max(std::abs(x),std::abs(y))<=1 : x*x+y*y<=1.3f))
                    s={};
            }
            for (unsigned id=0;id<pageCount;++id) {
                auto& page=pages[id];
                if (std::abs(page.x*2+1-z.x)>z.rx*1.15f+1 ||
                    std::abs(page.y*2+1-z.y)>z.ry*1.15f+1) continue;
                for (int k=0;k<1024;++k) {
                    auto& m=tracks[id][k];
                    if (!m.time) continue;
                    float px=(page.x*32+k/32)*Pitch,py=(page.y*32+k%32)*Pitch;
                    if (z.surface && !z.surface->inset(px-z.x+z.rx,py-z.y+z.ry)) continue;
                    if (std::abs(m.height()-z.referenceAt(px,py))>4.f) continue;
                    float x=(px-z.x)/z.rx,y=(py-z.y)/z.ry;
                    if (z.rectangle ? std::max(std::abs(x),std::abs(y))<=1 : x*x+y*y<=1.3f) m={};
                }
            }
            invalidateBank(z);
            local=Walker{};
            walkers.clear();
            vehicles.clear();
            SampUtils::AddChatMessage("SnowTrails: tracks cleared. Snowbank kept.");
            return;
        }
        char msg[100];
        if (removeBank(index)) snprintf(msg,sizeof(msg),"SnowTrails: removed bank %d. %d remaining.",index+1,int(zones.size()));
        else snprintf(msg,sizeof(msg),"SnowTrails: could not update SnowTrails.ini.");
        SampUtils::AddChatMessage(msg);
        return;
    }
    if (args && !_strnicmp(args,"edge",4)) {
        int id=0;
        char side[12]{},extra=0;
        if (sscanf(args+4,"%d %11s %c",&id,side,&extra)!=2 || id<1 || id>int(zones.size()) ||
            zones[id-1].rectangle!=1 || (_stricmp(side,"north") && _stricmp(side,"south") &&
            _stricmp(side,"east") && _stricmp(side,"west"))) {
            SampUtils::AddChatMessage("Use /snowbank edge [rectangle ID] north/south/east/west.");
            return;
        }
        auto p=player->GetPosition();
        auto& current=zones[id-1];
        Zone next=current;
        bool eastWest=!_stricmp(side,"east") || !_stricmp(side,"west");
        bool positive=!_stricmp(side,"east") || !_stricmp(side,"north");
        float& center=eastWest ? next.x : next.y;
        float& radius=eastWest ? next.rx : next.ry;
        float fixed=center+(positive ? -radius : radius);
        float target=eastWest ? p.x : p.y;
        float span=positive ? target-fixed : fixed-target;
        if (span<2 || span>MaxSide) {
            SampUtils::AddChatMessage("Stand 2-500 m from the opposite edge on the selected side.");
            return;
        }
        center=(target+fixed)*.5f;
        radius=span*.5f;
        next.z+=(next.x-current.x)*next.slopeX+(next.y-current.y)*next.slopeY;
        editor.index=id-1;
        editor.original=current;
        invalidateBank(current);
        current=next;
        invalidateBank(current);
        SampUtils::AddChatMessage("Edge preview at your position. Save to keep or Cancel to restore.");
        return;
    }
    if (args && !_strnicmp(args,"edit",4)) {
        int id=0;
        if (args[4] && (sscanf(args+4,"%d",&id)!=1 || id<1 || id>int(zones.size()))) {
            SampUtils::AddChatMessage("Use /snowbank edit or /snowbank edit [bank number].");
            return;
        }
        auto p=player->GetPosition();
        float best=1.e9f;
        for (int i=0;i<int(zones.size());++i) {
            const auto& z=zones[i];
            float d=std::hypot(z.x-p.x,z.y-p.y);
            if (id ? id==i+1 : d<best) { best=d; editor.index=i; }
        }
        if (editor.index<0) SampUtils::AddChatMessage("Create a bank first with /snowbank start.");
        else if (zones[editor.index].surface) {
            editor.index=-1;
            SampUtils::AddChatMessage("Texture bank locked to ground. Remove and place again to change depth.");
        } else editor.original=zones[editor.index];
        return;
    }
    if (args && !_stricmp(args,"start")) {
        corner=player->GetPosition();
        selecting=true;
        SampUtils::AddChatMessage("White dot = start. Move to the opposite corner. When green, use /snowbank end 70 (depth in cm).");
        return;
    }
    if (args && !_stricmp(args,"cancel")) {
        selecting=false;
        SampUtils::AddChatMessage("SnowTrails: selection cleared.");
        return;
    }
    bool undo=args && !_stricmp(args,"undo");
    if (undo) {
        if (zones.empty()) return;
        auto key=std::to_string(zones.size());
        if (!WritePrivateProfileStringA("Zones",key.c_str(),nullptr,iniPath.c_str())) return;
        invalidateBank(zones.back());
        auto shape=zones.back().shape;
        zones.pop_back();
        discardUnusedSurface(shape);
        SampUtils::AddChatMessage("SnowTrails: removed last patch.");
    } else {
        int width=0,length=0,cm=0;
        char extra=0;
        auto p=player->GetPosition();
        bool box=args && sscanf(args,"end %4d %c",&cm,&extra)==1;
        Zone z{};
        std::vector<std::pair<Zone, std::string>> surfacePatches;
        bool surface=args && (sscanf(args,"%4d %c",&cm,&extra)==1 || sscanf(args,"add %4d %c",&cm,&extra)==1);
        if (surface) {
            if (cm<1 || cm>120 || !selectSurfaces(inspectGround(p),cm,surfacePatches)) {
                SampUtils::AddChatMessage("Use 1-120 cm on a loaded ground texture. Large, steep or complex surfaces need /snowbank start.");
                return;
            }
            surfacePatches.erase(std::remove_if(surfacePatches.begin(), surfacePatches.end(), [&](const auto& item) {
                const auto& cand = item.first;
                for (auto& old:zones) if (old.shape==cand.shape && std::abs(old.x-cand.x)<.05f && std::abs(old.y-cand.y)<.05f && std::abs(old.z-cand.z)<1)
                    return true;
                return false;
            }), surfacePatches.end());
            if (surfacePatches.empty()) {
                SampUtils::AddChatMessage("Texture already covered. Use /snowbank remove first.");
                return;
            }
            if (zones.size() + surfacePatches.size() > MaxZones) {
                SampUtils::AddChatMessage("SnowTrails: 64 patches saved. Use /snowbank undo.");
                return;
            }
            for (const auto& item : surfacePatches) {
                const auto& sz = item.first;
                char entry[128];
                snprintf(entry,sizeof(entry),"%.3f,%.3f,%.2f,%.3f,%.3f,%d,%d,0,%.8f,%.8f,%u",sz.x,sz.y,sz.z,sz.rx,sz.ry,cm,sz.rectangle,sz.slopeX,sz.slopeY,sz.shape);
                if (!WritePrivateProfileStringA("Surfaces",std::to_string(sz.shape).c_str(),item.second.c_str(),iniPath.c_str())) {
                    SampUtils::AddChatMessage("Could not save texture outline.");
                    return;
                }
                auto key=std::to_string(zones.size()+1);
                if (!WritePrivateProfileStringA("Zones",key.c_str(),entry,iniPath.c_str())) {
                    discardUnusedSurface(sz.shape);
                    SampUtils::AddChatMessage("Could not save SnowTrails.ini.");
                    return;
                }
                zones.push_back(sz);
                invalidateBank(sz);
            }
            selecting=false;
            char message[128];
            if (surfacePatches.size() == 1)
                snprintf(message,sizeof(message),"SnowTrails: saved texture %.1f x %.1f m, %d cm deep.",2*surfacePatches[0].first.rx,2*surfacePatches[0].first.ry,cm);
            else
                snprintf(message,sizeof(message),"SnowTrails: saved %u texture sections, %d cm deep.",unsigned(surfacePatches.size()),cm);
            SampUtils::AddChatMessage(message);
            rescan=true;
            count=0;
            return;
        } else if (box) {
            if (!selecting) {
                SampUtils::AddChatMessage("Mark the first corner with /snowbank start.");
                return;
            }
            z={(p.x+corner.x)*.5f,(p.y+corner.y)*.5f,(p.z+corner.z)*.5f,
               std::abs(p.x-corner.x)*.5f,std::abs(p.y-corner.y)*.5f,float(cm),1};
            float maxZ=elevationLimit(2*z.rx,2*z.ry);
            if (std::abs(p.z-corner.z)>maxZ || z.rx<1 || z.rx>MaxSide*.5f || z.ry<1 || z.ry>MaxSide*.5f || cm<1 || cm>120) {
                char msg[144];
                snprintf(msg,sizeof(msg),"X %.2f m, Y %.2f m (each 2-500), elevation %.2f m (max %.1f), depth %d cm (1-120). First corner kept.",
                         2*z.rx,2*z.ry,std::abs(p.z-corner.z),maxZ,cm);
                SampUtils::AddChatMessage(msg);
                return;
            }
            if (std::max(z.rx,z.ry)>40.f) {
                // Approximate the search height along the diagonal. Ground hits still set the mesh.
                float dx=p.x-corner.x,dy=p.y-corner.y;
                float gradient=(p.z-corner.z)/(dx*dx+dy*dy);
                z.slopeX=gradient*dx;
                z.slopeY=gradient*dy;
            }
        } else {
            if (!args || sscanf(args,"%4d %4d %4d %c",&width,&length,&cm,&extra)!=3 ||
                width<2 || width>MaxSide || length<2 || length>MaxSide || cm<1 || cm>120) {
                SampUtils::AddChatMessage("/snowbank [cm] | start | end [cm] | cancel | undo | remove | cleartracks | edit [id] | edge [id] [side] | [width m] [length m] [cm]");
                return;
            }
            z={p.x,p.y,p.z,width*.5f,length*.5f,float(cm)};
        }
        if (zones.size()>=MaxZones) {
            SampUtils::AddChatMessage("SnowTrails: 64 patches saved. Use /snowbank undo.");
            return;
        }

        char entry[128];
        snprintf(entry,sizeof(entry),"%.3f,%.3f,%.2f,%.3f,%.3f,%d,%d,0,%.8f,%.8f,%u",z.x,z.y,z.z,z.rx,z.ry,cm,z.rectangle,z.slopeX,z.slopeY,z.shape);
        auto key=std::to_string(zones.size()+1);
        if (!WritePrivateProfileStringA("Zones",key.c_str(),entry,iniPath.c_str())) {
            discardUnusedSurface(z.shape);
            SampUtils::AddChatMessage("Could not save SnowTrails.ini.");
            return;
        }
        zones.push_back(z);
        invalidateBank(z);
        selecting=false;
        char message[128];
        snprintf(message,sizeof(message),"SnowTrails: saved %s %.1f x %.1f m, %d cm deep.",box?"rectangle":"oval",2*z.rx,2*z.ry,cm);
        SampUtils::AddChatMessage(message);
        if (box) for (const auto& old:zones) {
            if (&old!=&zones.back() && old.rectangle==1 && std::abs(old.x-z.x)+z.rx<=old.rx &&
                std::abs(old.y-z.y)+z.ry<=old.ry) {
                SampUtils::AddChatMessage("Inside another bank. Highest surface wins. Use /snowbank edge to extend its boundary.");
                break;
            }
        }
    }
    rescan=true;
    count=0;
}

// Fixed world coordinates keep the grain stable as tiles change detail.
float powder(float x,float y) {
    int i=int(std::floor(x)), j=int(std::floor(y));
    auto grain=[](int a,int b) {
        unsigned h=unsigned(a)*0x9e3779b9u ^ unsigned(b)*0x85ebca6bu;
        h=(h^(h>>16))*0x7feb352du;
        return float(h>>16)/32768.f-1.f;
    };
    float u=x-i,v=y-j;
    u*=u*(3.f-2.f*u);
    v*=v*(3.f-2.f*v);
    return blend(blend(grain(i,j),grain(i+1,j),u),
                 blend(grain(i,j+1),grain(i+1,j+1),u),v);
}

float snowDepth(float x,float y,float z,float fallback,float* lift,float* coverage) {
    if (coverage) *coverage=0;
    if (lift) *lift=0;
    float bestTop=-1.f;
    float best=0;
    for (const auto& area:zones) {
        float ref=area.referenceAt(x,y);
        if (std::abs(z-ref)>4.f) {
            float measured=terrainHeight(int(std::round(x*2)),int(std::round(y*2)),ref);
            if (!measured || std::abs(z-measured)>.45f) continue;
        }
        float dx=(x-area.x)/area.rx, dy=(y-area.y)/area.ry;
        float r=dx*dx+dy*dy;
        if (area.rectangle ? (std::abs(dx)>=1 || std::abs(dy)>=1) : r>1.3f) continue;
        float edge=.30f*powder(x*.48f,y*.48f)+.065f*powder(x*1.7f,y*1.7f);
        // Round the lip over a wider band on deep banks.
        float radius=std::min(area.rx,area.ry);
        float inset=area.rectangle ? std::min(area.rx-std::abs(x-area.x),area.ry-std::abs(y-area.y)) : (1.f-std::sqrt(r))*radius;
        // A rectangle ending inside the wall needs no open-air taper there.
        float north=area.y+area.ry;
        if (area.rectangle==1 && north>=903.f && north<=903.25f && y<=903.f &&
            y>=899.f && lvWallSpan(x) && std::abs(z-9.8222f)<.1f)
            inset=std::min(area.rx-std::abs(x-area.x),y-area.y+area.ry);
        if (area.surface) {
            inset=area.surface->inset(x-area.x+area.rx,y-area.y+area.ry)-.5f;
            if (inset<=0) continue;
        }
        float depth=area.depthCm>0 ? area.depthCm*.01f : fallback;
        float lip=area.surface ? std::min(2.f,.42f+depth) : std::min(radius,1.35f+2.6f*depth);
        if (area.rectangle==1 && std::max(area.rx,area.ry)>40.f)
            lip=std::min(lip,.55f*radius);
        float roughness=std::min(1.f,radius*.32f);
        float offset=area.rectangle ? std::min(0.f,edge-.16f) : edge;
        float f=saturate((inset+offset*roughness*(1.f-saturate(inset/lip)))/lip);
        float slope=f*f*(3.f-2.f*f);
        // Keep coverage and contact depth independent of vertical placement.
        float raw=depth*slope*(.58f+.42f*slope);
        float top=raw+area.liftCm*.01f;
        if (raw>0 && top>bestTop) {
            bestTop=top;
            best=raw;
            if (lift) *lift=area.liftCm*.01f;
            if (coverage) *coverage=raw*std::max(1.f,.04f/depth);
        }
    }
    return best;
}

// Store just one curve per loaded bank. It never evicts live contacts from the track ring.
void choosePath(Zone& zone,unsigned now) {
    static unsigned seed=GetTickCount() | 1u;
    auto randomUnit=[]() {
        seed^=seed<<13; seed^=seed>>17; seed^=seed<<5;
        return float(seed>>8)/16777216.f;
    };
    zone.visited=true;
    zone.pathTime=now;
    zone.path=randomUnit()<.35f ? 0 : (std::min(zone.rx,zone.ry)>2.4f && randomUnit()<.4f ? 2 : 1);
    float angle=randomUnit()*6.283185f;
    zone.ux=std::cos(angle);
    zone.uy=std::sin(angle);
    zone.dx=(randomUnit()-.5f)*zone.rx*.68f;
    zone.dy=(randomUnit()-.5f)*zone.ry*.68f;
    zone.curve=(randomUnit()-.5f)*.48f/(1.5f*std::hypot(zone.rx,zone.ry)+2.f);
}

struct PathCell {
    const Zone* zone=nullptr;
    float fade=0;
    float pressure(float x,float y,float depth) const {
        const auto& z=*zone;
        float dx=x-z.x-z.dx,dy=y-z.y-z.dy;
        float t=dy*z.ux-dx*z.uy;
        float across=dx*z.ux+dy*z.uy-z.curve*t*t;
        bool car=z.path==2;
        float along=0;
        if (car) across=(std::abs(across)-.75f)/.22f;
        else {
            int step=int(std::round(t/.59f));
            along=(t-step*.59f)/.21f;
            across=(across-(step%2?.11f:-.11f))/.12f;
        }
        float r=std::sqrt(across*across+along*along);
        float f=saturate((1.3f-r)/1.05f);
        float weight=f*f*(3-2*f)*(car?1.f:.60f);
        if (car && across<0) weight=std::max(weight,.748f*saturate((depth-.50f)/.04f));
        return fade*weight;
    }
};

// A small world-space pressure mask centred on the saved spot, facing heading 12.457.
// Bake once when the first intersecting section is built. No separate render pass.
struct Inscription {
    static constexpr int X=32253,Y=12270;
    float mask[65][129]{};
    Inscription() {
        struct Point { float x,y; };
        auto stroke=[&](std::initializer_list<Point> line) {
            auto a=*line.begin();
            for (auto b:line) {
                int steps=1+int(48*std::hypot(b.x-a.x,b.y-a.y));
                for (int k=0;k<=steps;k++) {
                    float u=blend(a.x,b.x,float(k)/steps)-2.46f;
                    float v=blend(a.y,b.y,float(k)/steps)-.39f+.035f*std::sin(u*5);
                    float cx=(2015.8325f+.97646f*u-.21571f*v)/Pitch-X+64;
                    float cy=(766.8953f+.21571f*u+.97646f*v)/Pitch-Y+32;
                    for (int j=int(cy)-2;j<=int(cy)+2;j++) for (int i=int(cx)-2;i<=int(cx)+2;i++) {
                        if (i<0 || i>=129 || j<0 || j>=65) continue;
                        float f=saturate(1.f-((cx-i)*(cx-i)+(cy-j)*(cy-j))*.38f);
                        mask[j][i]=std::max(mask[j][i],.46f*f*f*(3-2*f));
                    }
                }
                a=b;
            }
        };
        auto loop=[&](float x) {
            stroke({{x+.39f,.55f},{x+.24f,.61f},{x+.08f,.50f},{x,.22f},{x+.04f,.05f},
                    {x+.18f,0},{x+.36f,.11f},{x+.43f,.39f},{x+.39f,.55f},{x+.55f,.45f}});
        };
        stroke({{0,.56f},{-.08f,0},{.08f,.43f},{.21f,.57f},{.31f,.49f},{.22f,0},
                {.39f,.44f},{.54f,.56f},{.64f,.44f},{.57f,.06f},{.67f,0},{.82f,.16f}});
        loop(.85f); loop(1.47f);
        stroke({{1.86f,.24f},{2.06f,1.04f},{1.91f,.08f},{2.02f,.01f},{2.18f,.18f}});
        stroke({{2.30f,.58f},{2.19f,.15f},{2.25f,0},{2.42f,.04f},{2.59f,.27f},{2.69f,.59f},
                {2.59f,.07f},{2.7f,.01f},{2.84f,.16f}});
        for (float x:{2.93f,4.10f})
            stroke({{x,.57f},{x-.11f,0},{x+.04f,.39f},{x+.18f,.57f},{x+.30f,.5f}});
        stroke({{3.47f,.54f},{3.37f,.1f},{3.42f,.02f},{3.53f,.07f}});
        stroke({{3.52f,.83f},{3.54f,.88f}});
        stroke({{3.75f,.02f},{3.77f,.06f}});
        loop(4.55f);
    }
    float at(int x,int y) const {
        x+=64-X; y+=32-Y;
        return x>=0 && x<129 && y>=0 && y<65 ? mask[y][x] : 0.f;
    }
};

void rebuild(Tile& tile,float reference,unsigned now,float light,bool large) {
    bool lifted=std::any_of(zones.begin(),zones.end(),[&](const Zone& z) {
        return z.liftCm!=0 && std::abs(tile.x+4.f-z.x)<z.rx*1.14f+5 &&
               std::abs(tile.y+4.f-z.y)<z.ry*1.14f+5;
    });
    auto started=Clock::now();
    tile.gpu.reset();
    tile.reference=reference;
    tile.cells=0;
    unsigned ageNow=now;
    tile.nextChange=ageNow+lifetime;
    float dxFocus=tile.x+4.f-focusX,dyFocus=tile.y+4.f-focusY;
    float range2=dxFocus*dxFocus+dyFocus*dyFocus;
    unsigned cadence=range2<24*24 ? 400u : range2<60*60 ? 1000u : 2000u;
    cadence=std::min(cadence,std::max(32u,lifetime/80));
    auto schedule=[&](unsigned elapsed) {
        if (elapsed>=lifetime) return;
        unsigned delay=elapsed<lifetime/2 ? lifetime/2-elapsed : std::min(cadence,lifetime-elapsed);
        tile.nextChange=now+std::min(tile.nextChange-now,delay);
    };
    unsigned oldest=0;
    const Stain* spots[32];
    int spotCount=0;
    for (const auto& s:stains)
        if (s.amount && ageNow-s.time<lifetime && std::abs(s.x-tile.x-4)<4.5f &&
            std::abs(s.y-tile.y-4)<4.5f && std::abs(s.z-reference)<4)
            spots[spotCount++]=&s;
    const Zone* paths[MaxZones];
    int pathCount=0;
    for (const auto& z:zones)
        if (z.path && ageNow-z.pathTime<lifetime && std::abs(z.referenceAt(tile.x+4.f,tile.y+4.f)-reference)<4 &&
            std::abs(tile.x+4-z.x)<z.rx*1.14f+5 && std::abs(tile.y+4-z.y)<z.ry*1.14f+5)
            paths[pathCount++]=&z;
    const auto& sun=CTimeCycle::m_VectorToSun[CTimeCycle::m_CurrentStoredValue & 15];
    float direct=shaders.ready ? shaders.sun : 0.f;
    float lx=shaders.ready ? sun.x*direct : .55f;
    float ly=shaders.ready ? sun.y*direct : -.36f;
    float lz=snowSunZ();
    float warmth=snowWarmth();
    tile.vertices.clear();
    tile.indices.clear();
    // Ignore narrow obstacles only when opposite ground samples agree.
    auto terrainAt=[&](int i,int j)->Ground {
        int x=tile.x*2+i,y=tile.y*2+j;
        if (float z=terrainHeight(x,y,reference)) return {x,y,z,road,reference,now,true};
        if (!tile.survey) return {};
        auto& s=*tile.survey;
        unsigned short v=s.h[j+2][i+2];
        return {x,y,s.level*.25f+(int(v&32767)-6000)*.001f,(v&32768)?grass:road,reference,now,v!=0};
    };
    Ground grid[17][17];
    for (int j=0;j<=16;++j) for (int i=0;i<=16;++i)
        grid[j][i]=terrainAt(i,j);
    for (int j=1;j<16;++j) for (int i=1;i<16;++i) {
        auto& center=grid[j][i];
        const Ground& left=grid[j][i-1];
        const Ground& right=grid[j][i+1];
        const Ground& front=grid[j-1][i];
        const Ground& back=grid[j+1][i];
        if (!left.valid || !right.valid || !front.valid || !back.valid) continue;
        float low=std::min({left.z,right.z,front.z,back.z});
        float high=std::max({left.z,right.z,front.z,back.z});
        if (high-low>.15f || (center.valid && center.z<high+.38f)) continue;
        center=left;
        center.z=(left.z+right.z+front.z+back.z)*.25f;
    }
    // Include a one-cell halo so a continuous bank has no walls at tile seams.
    auto neighbour=[&](int i,int j)->Ground {
        if (i>=0 && i<=16 && j>=0 && j<=16) return grid[j][i];
        return terrainAt(i,j);
    };
    const Zone* slopeZone=nullptr;
    for (const auto& z:zones)
        if (z.surface && (std::abs(z.slopeX)>.2f || std::abs(z.slopeY)>.2f) &&
            std::abs(tile.x+4-z.x)<=z.rx+4 && std::abs(tile.y+4-z.y)<=z.ry+4 &&
            std::abs(z.referenceAt(tile.x+4.f,tile.y+4.f)-reference)<4) { slopeZone=&z; break; }
    bool solid[18][18]{};
    for (int y=-1;y<=16;++y) for (int x=-1;x<=16;++x) {
        auto a=neighbour(x,y), b=neighbour(x+1,y);
        auto c=neighbour(x,y+1), d=neighbour(x+1,y+1);
        if (!a.valid || !b.valid || !c.valid || !d.valid) {
            continue;
        }
        float top=std::max({a.z,b.z,c.z,d.z});
        float bottom=std::min({a.z,b.z,c.z,d.z});
        // A broad bank can cross a crown higher than the two surveyed corners.
        // Accept a raised patch only if it continues into adjacent terrain.
        float cellRef=slopeZone ? slopeZone->referenceAt(tile.x+(x+.5f)*.5f,tile.y+(y+.5f)*.5f) : reference;
        bool terrain=top<cellRef-.18f;
        // A verified, continuous slope can rise above the diagonal search plane.
        // The split carriageway rises across the median, above the search plane.
        if (!terrain && bridgeSample(a.x,a.y) && bridgeSample(d.x,d.y) &&
            terrainHeight(a.x,a.y,reference) && terrainHeight(b.x,b.y,reference) &&
            terrainHeight(c.x,c.y,reference) && terrainHeight(d.x,d.y,reference)) terrain=true;
        if (!terrain && haveEast && a.x>=4026 && d.x<4057 && a.y>=1727 && d.y<1927 &&
            top-bottom<.25f && terrainHeight(a.x,a.y,reference) && terrainHeight(b.x,b.y,reference) &&
            terrainHeight(c.x,c.y,reference) && terrainHeight(d.x,d.y,reference)) terrain=true;
        if (!terrain && large && top<reference+.90f && top-bottom<.25f) {
            auto l=neighbour(x-1,y),r=neighbour(x+2,y);
            auto n=neighbour(x,y+2),s=neighbour(x,y-1);
            terrain=(l.valid && r.valid && std::abs(l.z-a.z)<.25f && std::abs(r.z-b.z)<.25f) ||
                    (n.valid && s.valid && std::abs(n.z-c.z)<.25f && std::abs(s.z-a.z)<.25f);
        }
        solid[y+1][x+1]=top-bottom<=(slopeZone ? .85f : .38f) && terrain;
    }
    struct Patch { int start,sub; bool edge; };
    Patch patches[16][16]{};
    for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
        int gx=tile.x*2+x, gy=tile.y*2+y;
        auto& a=grid[y][x];
        auto& b=grid[y][x+1];
        auto& c=grid[y+1][x];
        auto& d=grid[y+1][x+1];
        if (!solid[y+1][x+1]) continue;
        unsigned& contact=tile.lastContact[y][x];
        // Tile meshes can be evicted while their tracks are still alive.
        if (!tile.refreshed && !contact && pageCount) {
            for (int i=0;i<=Detail;++i) for (int j=0;j<=Detail;++j) {
                int wx=gx*Detail+i,wy=gy*Detail+j;
                const auto& m=trackAt<false>(wx,wy,now);
                if (m.foot() && now-m.time<lifetime) tile.lastFoot[y][x]=m.time;
                if (m.time && now-m.time<lifetime &&
                    (!contact || now-m.time<now-contact)) contact=m.time;
            }
            if (contact) tile.touched=true;
        }
        unsigned age=ageNow-contact;
        bool marked=contact && age<lifetime;

        float fa=snowDepth(gx*.5f,gy*.5f,a.z,a.depth);
        float fb=snowDepth((gx+1)*.5f,gy*.5f,b.z,b.depth);
        float fc=snowDepth(gx*.5f,(gy+1)*.5f,c.z,c.depth);
        float fd=snowDepth((gx+1)*.5f,(gy+1)*.5f,d.z,d.depth);
        if (fa+fb+fc+fd==0.f) continue;
        // End the last row inside the wall rather than stretching its edge
        // down to the first uncovered sample on the other side.
        if (gy==1806 && lvWallSpan(gx*.5f+.25f) && std::abs(a.z-9.8222f)<.1f && fc+fd==0.f) continue;
        bool edge=std::max({fa,fb,fc,fd})-std::min({fa,fb,fc,fd})>.0001f;
        PathCell path;
        for (int n=0;n<pathCount;++n) {
            const auto& z=*paths[n];
            float dx=gx*.5f+.25f-z.x,dy=gy*.5f+.25f-z.y;
            float ax=dx/(z.rx+.4f),ay=dy/(z.ry+.4f);
            if (z.rectangle ? std::max(std::abs(ax),std::abs(ay))>1 : ax*ax+ay*ay>1.3f) continue;
            dx-=z.dx; dy-=z.dy;
            float t=dy*z.ux-dx*z.uy;
            if (std::abs(dx*z.ux+dy*z.uy-z.curve*t*t)>(z.path==2?1.65f:.92f)) continue;
            unsigned elapsed=ageNow-z.pathTime;
            path={&z,remainingSnowMark(elapsed)};
            tile.touched=true;
            schedule(elapsed);
            break;
        }
        if (marked) {
            ++tile.cells;
            schedule(age);
        }
        bool foot=marked && tile.lastFoot[y][x] && ageNow-tile.lastFoot[y][x]<lifetime;
        int sub=foot ? Detail : (marked ? 4 : 1);
        const Inscription* writing=nullptr;
        if (std::abs(gx*Detail+4-Inscription::X)<52 && std::abs(gy*Detail+4-Inscription::Y)<28 &&
            std::abs(a.z-10.12f)<1.5f) {
            static const Inscription signature;
            writing=&signature;
            sub=Detail;
        }
        unsigned spotMask=0;
        for (int n=0;n<spotCount;++n) {
            auto& s=*spots[n];
            if (std::abs(s.x-gx*.5f-.25f)>.7f || std::abs(s.y-gy*.5f-.25f)>.7f) continue;
            spotMask|=1u<<n;
            sub=std::max(sub,4);
            unsigned elapsed=ageNow-s.time;
            schedule(elapsed);
            tile.touched=true;
        }
        if (spotMask && !marked && !path.zone) ++tile.cells;
        if (path.zone) {
            if (!marked) ++tile.cells;
            sub=std::max(sub,4);
        }
        if (edge) sub=std::max(sub,2);
        // Adjacent tiles rebuild independently. Keep their deformed borders at a
        // common resolution even when their distance or track ages differ.
        if (sub>1 && (x==0 || x==15 || y==0 || y==15)) sub=std::max(sub,4);
        int side=sub+1;
        int start=int(tile.vertices.size());
        patches[y][x]={start,sub,edge};
        tile.vertices.resize(start+side*side);
        for (int j=0;j<=sub;++j) for (int i=0;i<=sub;++i) {
            int wx=gx*Detail+i*(Detail/sub), wy=gy*Detail+j*(Detail/sub);
            float px=wx*Pitch, py=wy*Pitch;
            float u=float(i)/sub,v=float(j)/sub;
            float z=blend(blend(a.z,b.z,u),blend(c.z,d.z,u),v);

            float fallback=blend(blend(a.depth,b.depth,u),blend(c.depth,d.depth,u),v);
            float lift=0,coverage=fa;
            float depth=(edge || lifted) ? snowDepth(px,py,z,fallback,&lift,&coverage) : fa;
            auto pressureAt=[&](int i,int j) {
                float live=compression(i,j,z,now,oldest);
                if (writing) live=std::max(live,writing->at(i,j));
                return path.zone ? std::max(live,path.pressure(i*Pitch,j*Pitch,depth)) : live;
            };
            float pressure=pressureAt(wx,wy);
            float sink=std::min(.55f,depth*(.30f+.39f*saturate((depth-.50f)/.12f)));
            float height=depth-sink*pressure+lift-.004f*saturate(1.f-depth/.008f);
            float sx=2.f*blend(fb-fa,fd-fc,v);
            float sy=2.f*blend(fc-fa,fd-fb,u);
            if (edge) {
                constexpr float step=.12f;
                sx=(snowDepth(px+step,py,z,fallback)-snowDepth(px-step,py,z,fallback))/(2*step);
                sy=(snowDepth(px,py+step,z,fallback)-snowDepth(px,py-step,z,fallback))/(2*step);
            }
            if (marked || path.zone || writing) {
                sx-=sink*(pressureAt(wx+1,wy)-pressureAt(wx-1,wy))/(2*Pitch);
                sy-=sink*(pressureAt(wx,wy+1)-pressureAt(wx,wy-1))/(2*Pitch);
            }
            float diffuse=(lz-lx*sx-ly*sy)/std::sqrt(1.f+sx*sx+sy*sy);
            float shade=light*saturate(.54f+.44f*diffuse-.18f*pressure);
            int k=start+j*side+i;
            auto* vertex=&tile.vertices[k];
            vertex->v=coverage;
            if (!whiteSnow) {
                float margin=saturate(1.f-depth/.16f);
                float variation=.018f*powder(px*.76f,py*.76f)
                    +(.012f+.032f*margin)*powder(px*3.1f,py*3.1f);
                shade*=snowAlbedo(light,variation,margin);
            }
            float stain=0;
            for (int n=0;spotMask && n<spotCount;++n) {
                if (!(spotMask&(1u<<n))) continue;
                auto& s=*spots[n];
                if (std::abs(s.z-z)>.5f) continue;
                float dx=px-s.x,dy=py-s.y;
                float u=(dx*s.fx+dy*s.fy)/.32f,v=(dx*s.fy-dy*s.fx)/.19f;
                float f=saturate(1.f-(u*u+v*v)/(.5f+.5f*s.amount)+.16f*powder(px*9,py*9));
                stain=std::max(stain,f*f*(3-2*f)*s.amount*remainingSnowMark(ageNow-s.time));
            }
            // Melt follows the stain's growth and fade, retaining a layer over the road.
            height-=stain*std::clamp((height-.008f)*.3f,0.f,.035f);
            shade*=1.f-.07f*stain;
            RwIm3DVertexSetPos(vertex,px,py,z+height);
            vertex->u=std::max(0.f,height);
            tintSnow(vertex,warmth,shade,stain);
        }
        auto closeEdge=[&](int first,int stride,float z0,float z1) {
            int bottom=int(tile.vertices.size());
            for (int n=0;n<=sub;++n) {
                auto vertex=tile.vertices[first+n*stride];
                vertex.u=0;
                vertex.objVertex.z=blend(z0,z1,float(n)/sub)-.12f;
                RwIm3DVertexSetRGBA(&vertex,int(115*light),int(124*light),int(138*light),255);
                tile.vertices.push_back(vertex);
                if (n==0) continue;
                int hi=first+n*stride, lo=bottom+n;
                for (int index:{hi-stride,hi,lo,hi-stride,lo,lo-1})
                    tile.indices.push_back(RwImVertexIndex(index));
            }
        };
        // Seal tile boundaries while neighbouring meshes update on different frames.
        if (y==0 || !solid[y][x+1]) closeEdge(start,1,a.z,b.z);
        if (y==15 || !solid[y+2][x+1]) closeEdge(start+sub*side,1,c.z,d.z);
        if (x==0 || !solid[y+1][x]) closeEdge(start,side,a.z,c.z);
        if (x==15 || !solid[y+1][x+2]) closeEdge(start+sub,side,b.z,d.z);
    }
    // Both resolutions are known now. Collapse extra boundary samples onto
    // the coarse grid so no T-junction opens when the surface is displaced.
    for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
        const auto& patch=patches[y][x];
        int sub=patch.sub;
        if (!sub) continue;
        auto stride=[&](int nx,int ny) {
            int other=(nx<0 || nx>=16 || ny<0 || ny>=16) ? 4 : patches[ny][nx].sub;
            return other && other<sub ? sub/other : 1;
        };
        int top=stride(x,y-1),bottom=stride(x,y+1),left=stride(x-1,y),right=stride(x+1,y);
        int side=sub+1;
        auto index=[&](int i,int j) {
            // Round towards the corners opposite the quad diagonal.
            if (!j) i-=i%top;
            else if (j==sub) i+=(sub-i)%bottom;
            if (!i) j-=j%left;
            else if (i==sub) j+=(sub-j)%right;
            return patch.start+j*side+i;
        };
        auto triangle=[&](int a,int b,int c) {
            if (a==b || b==c || c==a) return;
            if (patch.edge && tile.vertices[a].v+tile.vertices[b].v+tile.vertices[c].v<=0) return;
            for (int k:{a,b,c}) tile.indices.push_back(RwImVertexIndex(k));
        };
        for (int j=0;j<sub;++j) {
            int a=index(0,j),c=index(0,j+1);
            for (int i=1;i<=sub;++i) {
                int b=index(i,j),d=index(i,j+1);
                triangle(a,b,c);
                triangle(c,b,d);
                a=b; c=d;
            }
        }
    }
    // A new crossing updates lastContact but older samples in that cell
    // must continue to fill, including samples shared with adjacent tiles.
    if (oldest) {
        schedule(oldest);
        tile.touched=true;
    }
    tile.refreshed=now;
    ++perf.builds;
    perf.buildMs+=elapsedMs(started);
}

// Local +Y faces the viewer who placed the figure. All pieces share one draw.
void buildSnowman(SnowFigure& f,float light,float seconds=0) {
    auto& m=f.mesh;
    m.vertices.clear();
    m.indices.clear();
    m.gpu.reset();
    m.brightness=light;
    m.x=int(std::floor(f.base.x))-4;
    m.y=int(std::floor(f.base.y))-4;
    m.reference=f.base.z+1.9f;
    float warmth=snowWarmth();
    constexpr unsigned coal=0x20202b,berry=0x982738,wood=0x583625,orange=0xed6916;
    auto oval=[&](float x,float y,float z,float rx,float ry,float rz,unsigned rgb=0,int n=8,float tilt=0.f) {
        int start=int(m.vertices.size());
        float c=std::cos(tilt),s=std::sin(tilt);
        for (int j=0;j<=n/2;++j) {
            float a=3.14159265f*(2.f*j/n-.5f);
            for (int i=0;i<n;++i) {
                float b=6.2831853f*i/n;
                float u=std::cos(a)*std::cos(b),v=std::cos(a)*std::sin(b),w=std::sin(a);
                float grain=0;
                if (!rgb) {
                    float a0=f.base.x+u*2.7f+w*1.6f,b0=f.base.y+v*3.1f-w*2.3f;
                    grain=powder(a0,b0)+.46f*powder(a0*3+v,b0*3+u);
                }
                float scale=rgb==orange ? 1.f-.8f*v : 1.f+(z>1.2f?.026f:.055f)*grain;
                float side=x+(rx*u*c+rz*w*s)*scale,front=y+ry*v*(rgb ? 1.f : scale);
                float wx=f.base.x+f.fy*side+f.fx*front,wy=f.base.y-f.fx*side+f.fy*front;
                float wz=f.base.z+z+(rz*w*c-rx*u*s)*scale;
                auto* out=&m.vertices.emplace_back();
                RwIm3DVertexSetPos(out,wx,wy,wz);
                out->u=0;
                out->v=-1; // Vertical surfaces need height in the grain projection.
                float shade=light*(.84f+.14f*w-.105f*u+.06f*v);
                if (!rgb) {
                    float contact=1.f-.13f*saturate((.27f-(wz-f.base.z))*4.f);
                    if (rz>.3f) contact*=1.f-.16f*saturate((w-.52f)*3.f);
                    float diffuse=.89f+.09f*w-.065f*u+.04f*v;
                    tintSnow(out,warmth,std::min(.96f,light*diffuse*contact*snowAlbedo(light,.052f*grain,0)));
                }
                else RwIm3DVertexSetRGBA(out,int((rgb>>16)*shade),int(((rgb>>8)&255)*shade),int((rgb&255)*shade),255);
                if (!j) continue;
                int k=start+j*n+i,l=start+j*n+(i+1)%n;
                for (int index:{k-n,l-n,k,k,l-n,l}) m.indices.push_back(RwImVertexIndex(index));
            }
        }
    };
    if (f.brokenAt) {
        // Powder settles into a low drift before merging with the bank.
        float fade=1.f-saturate((seconds-.85f)/1.55f);
        for (int i=0;i<24;++i) {
            float angle=i*2.39996f, h=.25f+.18f*(i%8), speed=.48f+.18f*(i%6);
            float vz=.24f*(i%7), land=(vz+std::sqrt(vz*vz+19.62f*h))/9.81f;
            float t=std::min(seconds,land),r=.12f+speed*t;
            float radius=(.075f+.029f*(i%5))*fade;
            float up=std::max(0.f,h+vz*t-4.905f*t*t);
            oval(r*std::cos(angle),r*std::sin(angle),up+.025f,radius,radius,
                 radius*(.55f+.45f*saturate(up*6)),0,6);
        }
        oval(0,0,0,.56f*fade,.51f*fade,.24f*fade,0,12);
        return;
    }
    oval(0,0,.32f,.49f,.48f,.46f,0,28);
    oval(0,0,.90f,.37f,.35f,.37f,0,24);
    oval(0,0,1.38f,.272f,.26f,.27f,0,24);
    for (int i=0;i<11;++i) {
        float a=i*6.2831853f/11,r=.165f+.02f*(i%3);
        oval(.39f*std::cos(a),.38f*std::sin(a),.025f,r,r,r*.75f,0,8);
    }
    for (int t:{-1,1}) {
        oval(t*.093f,.24f,1.43f,.032f,.028f,.034f,coal);
        oval(t*.515f,0,.99f,.03f,.03f,.286f,wood,10,t*1.14f);
        oval(t*.66f,0,1.135f,.018f,.018f,.115f,wood,8,t*.22f);
    }
    oval(0,.334f,1.365f,.052f,.13f,.051f,orange,12);
    for (int i=-2;i<=2;++i) oval(i*.049f,.238f-.004f*i*i,1.275f+.009f*i*i,.017f,.018f,.018f,coal);
    for (int i=-1;i<=1;++i) oval(0,.36f-.025f*i*i,.89f+.128f*i,.033f,.027f,.032f,coal);
    oval(0,0,1.168f,.296f,.29f,.097f,berry,20);
    oval(.149f,.319f,.978f,.065f,.048f,.248f,berry,12,-.19f);
    oval(.18f,.323f,.821f,.055f,.044f,.017f,0,10,-.19f);
    oval(0,0,1.583f,.27f,.27f,.19f,berry,16);
    oval(0,0,1.537f,.29f,.29f,.061f,0,20);
    oval(.042f,0,1.783f,.076f,.076f,.074f,0,12);
}

bool placeFigure(CVector p,float fx,float fy,bool ambient) {
    CColPoint hit{};
    CEntity* e=nullptr;
    if (!CWorld::ProcessVerticalLine({p.x,p.y,p.z+.4f},p.z-4,hit,e,true,false,false,false,false,false,nullptr)
        || !e || hit.m_vecNormal.z<.93f) return false;
    p.z=hit.m_vecPoint.z;
    float lift=0,depth=snowDepth(p.x,p.y,p.z,road,&lift);
    if (ambient && depth<.2f) return false;
    for (auto& f:figures) if (std::hypot(p.x-f.base.x,p.y-f.base.y)<1.6f) return false;
    p.z+=depth+lift-.03f;
    figures.push_back({p,fx,fy,ambient});
    return true;
}

void snowman(const char* args) {
    if (args && !_stricmp(args,"undo")) {
        for (size_t i=figures.size();i>0;--i) if (!figures[i-1].ambient) {
            figures.erase(figures.begin()+i-1);
            SampUtils::AddChatMessage("Snowman removed.");
            return;
        }
        SampUtils::AddChatMessage("No placed snowman to remove.");
        return;
    }
    auto* player=FindPlayerPed();
    if (!active || !player || !player->m_matrix || CGame::currArea || player->m_nAreaCode || FindPlayerVehicle()) {
        SampUtils::AddChatMessage("Enable winter mode and stand outside on foot.");
        return;
    }
    if (args && *args) { SampUtils::AddChatMessage("Use /snowman or /snowman undo."); return; }
    if (std::count_if(figures.begin(),figures.end(),[](auto& f){return !f.ambient;})>=8) {
        SampUtils::AddChatMessage("Eight snowmen placed. Use /snowman undo.");
        return;
    }
    auto p=player->GetPosition(),dir=player->GetForward();
    p.x+=1.45f*dir.x;
    p.y+=1.45f*dir.y;
    SampUtils::AddChatMessage(placeFigure(p,-dir.x,-dir.y,false) ?
        "Snowman placed locally. Use /snowman undo to remove." : "Try a clear, level spot farther from other snowmen.");
}

void punchSnowman(CPlayerPed* player,CVector p,unsigned now) {
    static unsigned swing=0;
    if (figures.empty() || !player || FindPlayerVehicle() || !player->m_pRwClump ||
        player->m_nSelectedWepSlot!=0 || SampUtils::IsInputActive()) {
        swing=0;
        return;
    }
    auto* pad=CPad::GetPad(0);
    if (pad && pad->GetMeleeAttack()) swing=now;
    if (!swing || now-swing>420) return;
    auto dir=player->GetForward();
    for (auto& f:figures) {
        float dx=f.base.x-p.x,dy=f.base.y-p.y;
        if (f.brokenAt || dx*dx+dy*dy>1.55f*1.55f || dx*dir.x+dy*dir.y<.1f) continue;
        for (auto bone:{BONE_LEFTHAND,BONE_RIGHTHAND}) {
            CVector hand=p;
            player->GetBonePosition(hand,bone,false);
            float h=hand.z-f.base.z;
            float reach=h<.7f?.66f:.55f;
            if (h>-.05f && h<1.78f && std::hypot(hand.x-f.base.x,hand.y-f.base.y)<reach) {
                f.brokenAt=now;
                swing=0;
                return;
            }
        }
    }
}

void updateSnowmen(CVector p,float light,unsigned now) {
    punchSnowman(FindPlayerPed(),p,now);
    figures.erase(std::remove_if(figures.begin(),figures.end(),[&](const auto& f){
        return f.brokenAt && now-f.brokenAt>=2400;
    }),figures.end());
    static unsigned last=0;
    static const unsigned seed=GetTickCount();
    if (now-last>=1200) {
        last=now;
        figures.erase(std::remove_if(figures.begin(),figures.end(),[&](auto& f){
            return f.ambient && std::hypot(p.x-f.base.x,p.y-f.base.y)>140.f;
        }),figures.end());
        for (auto& z:zones) {
            if (z.surface || z.depthCm<35 || std::min(z.rx,z.ry)<4) continue;
            unsigned h=seed ^ unsigned(int(z.x*8))*73856093u ^ unsigned(int(z.y*8))*19349663u;
            if (h%3) continue;
            float dx=(h&16)?.57f:-.57f,dy=(h&32)?.51f:-.51f;
            float x=z.x+dx*z.rx,y=z.y+dy*z.ry;
            float d=std::hypot(p.x-x,p.y-y);
            if (d>140) z.figureTried=false;
            if (d>85 || z.figureTried) continue;
            if (std::count_if(figures.begin(),figures.end(),[](auto& f){return f.ambient;})>=4) break;
            z.figureTried=true;
            placeFigure({x,y,z.referenceAt(x,y)},-dx/.765f,-dy/.765f,true);
        }
    }
    for (auto& f:figures) {
        if (std::hypot(p.x-f.base.x,p.y-f.base.y)>90) continue;
        if (f.brokenAt) buildSnowman(f,light,(now-f.brokenAt)*.001f);
        else if (f.mesh.indices.empty() || std::abs(light-f.mesh.brightness)>.035f) buildSnowman(f,light);
        count+=int(f.mesh.indices.size());
    }
}

SafetyHookInline g_bulletImpactHook;
void __fastcall Hook_DoBulletImpact(CWeapon* self,void* /*edx*/,CEntity* owner,CEntity* victim,CVector* startPt,CVector* endPt,CColPoint* colPoint,int arg5) {
    g_bulletImpactHook.thiscall<void>(self,owner,victim,startPt,endPt,colPoint,arg5);
    if (!active || !configured || CGame::currArea || !colPoint || colPoint->m_vecNormal.z<.45f) return;
    if (victim && (victim->m_nType==ENTITY_TYPE_PED || victim->m_nType==ENTITY_TYPE_VEHICLE)) return;
    const auto& pt=colPoint->m_vecPoint;
    auto* player=FindPlayerPed();
    if (!player) return;
    const auto& pp=player->GetPosition();
    if (std::hypot(pt.x-pp.x,pt.y-pp.y)>80.f) return;
    float d=snowDepth(pt.x,pt.y,pt.z,road);
    if (d<=.04f) return;
    float ix=pt.x,iy=pt.y;
    if (startPt && startPt->z>pt.z+.05f) {
        float tBack=std::clamp((d*.48f)/(startPt->z-pt.z),0.f,.75f);
        ix=pt.x+(startPt->x-pt.x)*tBack;
        iy=pt.y+(startPt->y-pt.y)*tBack;
        if (snowDepth(ix,iy,pt.z,road)<=.04f) { ix=pt.x; iy=pt.y; }
    }
    unsigned now=CTimer::m_snTimeInMilliseconds;
    static unsigned lastFrame=0;
    static int burst=0;
    if (lastFrame!=CTimer::m_FrameCounter) { lastFrame=CTimer::m_FrameCounter; burst=0; }
    if (++burst>4) return;
    stampBullet(ix,iy,pt.z,now);
}

void initializeSnow() {
    if (configured) return;
    configure();
    loadBase();
    g_bulletImpactHook=safetyhook::create_inline(reinterpret_cast<void*>(0x0073B550),&Hook_DoBulletImpact);
}
void update() {
    if (!configured) initializeSnow();
    static bool queued=false;
    if (!queued) {
        SampUtils::RegisterChatCommand("snowbank",snowbank);
        SampUtils::RegisterChatCommand("snowman",snowman);
        queued=true;
    }
    SampUtils::ProcessChatCommands();
    static unsigned nextCheck,lastUpdate;
    unsigned now=CTimer::m_snTimeInMilliseconds;
    if (!extras.empty() && int(now-nextCheck)>=0) {
        const bool winterOn = (GetPrivateProfileIntA("SnowCoverage","Enabled",0,extras.c_str())!=0) ||
                              (GetPrivateProfileIntA("Snowfall","Enabled",0,extras.c_str())!=0);
        active=snowEnabled && winterOn;
        nextCheck=now+750;
    }
    auto* player=FindPlayerPed();
    if (!active || !player || CGame::currArea || player->m_nAreaCode) {
        if (!tiles.empty()) { tiles.clear(); rescan=true; }
        if (editor.index>=0) finishEdit(false);
        count=0;
        return;
    }
    if (now-lastUpdate<32) return;
    lastUpdate=now;
    count=0;
    auto* car=FindPlayerVehicle();
    CEntity* actor=car ? static_cast<CEntity*>(car) : static_cast<CEntity*>(player);
    if (!actor->m_matrix) return;
    auto p=actor->GetPosition();

    focusX=p.x; focusY=p.y;
    static unsigned lastScan;
    static CVector lastCenter{0,0,0};
    if (rescan || !lastScan || now-lastScan>500 || std::hypot(p.x-lastCenter.x,p.y-lastCenter.y)>5.f) {
        rescan=false;
        lastScan=now;
        lastCenter=p;
        struct Candidate { int x,y; float d; bool lv; };
        static std::vector<Candidate> candidates;
        candidates.clear();
        // Window width is below 192 grid squares at the maximum radius.
        static int slots[192][192];
        memset(slots,0,sizeof slots);
        auto slot=[](int x,int y)->int& {return slots[(x/8%192+192)%192][(y/8%192+192)%192];};
        for (auto& zone:zones) {
            float ex=zone.rx*(zone.rectangle?1.f:1.14f),ey=zone.ry*(zone.rectangle?1.f:1.14f);
            float gap=std::hypot(std::max(0.f,std::abs(zone.x-p.x)-ex),std::max(0.f,std::abs(zone.y-p.y)-ey));
            if (gap>drawDistance+16.f) zone.visited=false;
            if (gap>drawDistance+6.f) continue;
            if (!zone.visited) choosePath(zone,now);

            int x0=int(std::floor(std::max(zone.x-ex,p.x-drawDistance-4)/8))*8;
            int y0=int(std::floor(std::max(zone.y-ey,p.y-drawDistance-4)/8))*8;
            for(int x=x0;x<std::min(zone.x+ex,p.x+drawDistance);x+=8)
                for(int y=y0;y<std::min(zone.y+ey,p.y+drawDistance);y+=8) {
                    float dx=x+4.f-p.x,dy=y+4.f-p.y,d=dx*dx+dy*dy;
                    if (d>drawDistance*drawDistance) continue;
                    if (!zone.rectangle) {
                        float ax=std::max(0.f,std::abs(x+4.f-zone.x)-4)/zone.rx;
                        float ay=std::max(0.f,std::abs(y+4.f-zone.y)-4)/zone.ry;
                        if (ax*ax+ay*ay>1.3f) continue;
                    }
                    int& id=slot(x,y);
                    if (id) continue;
                    bool lv=coveredTile(x,y,zone.referenceAt(x+4.f,y+4.f));
                    candidates.push_back({x,y,d,lv});
                    id=int(candidates.size());
                }
        }
        constexpr size_t limit=768;
        auto nearer=[](const Candidate& a,const Candidate& b){return a.d<b.d;};
        if (candidates.size()>limit) {
            std::nth_element(candidates.begin(),candidates.begin()+limit,candidates.end(),nearer);
            candidates.resize(limit);
        }
        std::sort(candidates.begin(),candidates.end(),nearer);
        memset(slots,0,sizeof slots);
        for (size_t i=0;i<tiles.size();++i) slot(tiles[i].x,tiles[i].y)=int(i+1);
        static std::vector<Tile> next;
        next.reserve(limit);
        for (const auto& c:candidates) {
            int id=slot(c.x,c.y);
            if (id && tiles[id-1].x==c.x && tiles[id-1].y==c.y && tiles[id-1].legacyLV==c.lv)
                next.push_back(std::move(tiles[id-1]));
            else {
                next.push_back(Tile{c.x,c.y});
                next.back().legacyLV=c.lv;
            }
        }
        tiles.swap(next);
        next.clear();
    }
    float hour=float(CClock::ms_nGameClockHours)+CClock::ms_nGameClockMinutes/60.f;
    float light=blend(.34f,1.f,saturate(std::min(hour-5.f,21.f-hour)/3.f));
    updateSnowmen(p,light,now);
    if (tiles.empty()) return;
    activeCells=0;
    for (const auto& t:tiles) activeCells+=t.cells;
    probeBudget=1350;
    if (car || snowDepth(p.x,p.y,p.z,1.f)>0 || snowDepth(p.x,p.y,p.z-.95f,1.f)>0) imprint(local,actor,car,p,now);
    else local.lastActor=nullptr;
    updateWalkers(player,p,now);
    updateCars(car,p,now);

    // Reserve a refill slot for the most overdue tile so sustained turns
    // near the player cannot starve the rest of the bank.
    Tile* overdue=nullptr;
    for (auto& t:tiles)
        if (t.touched && int(now-t.nextChange)>=0 &&
            (!overdue || int(t.nextChange-overdue->nextChange)<0)) overdue=&t;
    int relightBudget=1,reads=32,buildBudget=2,cachedBuildBudget=24,fadeBudget=1,contactBudget=2,totalBudget=2;
    for (auto& tile:tiles) {
        if (totalBudget<=0 && cachedBuildBudget<=0 && !tile.checked && tile.refreshed) continue;
        auto distance=[&](const Zone& zone) {
            float dx=std::abs(zone.x-tile.x-4.f),dy=std::abs(zone.y-tile.y-4.f);
            return std::max(0.f,dx-zone.rx)+std::max(0.f,dy-zone.ry)+.001f*(dx+dy);
        };
        bool contact=int(tile.dirty-tile.refreshed)>0 && (!tile.refreshed || int(now-tile.refreshed)>=50);
        bool fading=(fadeBudget>0 || (&tile==overdue && totalBudget>0)) && tile.touched && int(now-tile.nextChange)>=0;
        bool relight=std::abs(light-tile.brightness)>.035f && relightBudget>0;
        bool retry=!tile.legacyLV && !tile.checked && (!tile.retry || int(now-tile.retry)>=0);
        if (!tile.refreshed || (contact && contactBudget>0) || fading || relight || retry) {
            if (zones.empty()) break;
            auto closest=std::min_element(zones.begin(),zones.end(),
                [&](const Zone& a,const Zone& b){return distance(a)<distance(b);});
            float reference=closest->referenceAt(tile.x+4.f,tile.y+4.f);
            // A narrow strip can share an 8 m survey with the uphill bank.
            float high=reference;
            for (const auto& bank:zones) {
                if (std::abs(tile.x+4.f-bank.x)>bank.rx+4 || std::abs(tile.y+4.f-bank.y)>bank.ry+4) continue;
                float h=bank.referenceAt(tile.x+4.f,tile.y+4.f);
                if (h-reference<=3.5f) high=std::max(high,h);
            }
            reference=std::max(reference,high-.6f);
            float range=std::hypot(tile.x+4.f-p.x,tile.y+4.f-p.y);
            const bool readySurvey = prepareSurvey(tile,reference,range,now,reads);
            const bool fastCachedBuild = readySurvey && !tile.refreshed && (tile.checked || tile.legacyLV) && cachedBuildBudget>0;
            const bool normalBuild = readySurvey && totalBudget>0 &&
                ((contact && contactBudget>0) || fading || (buildBudget>0 && (!tile.refreshed || relight)));
            if (fastCachedBuild || normalBuild) {
                if (fastCachedBuild && !contact && !fading && !relight) {
                    --cachedBuildBudget;
                } else {
                    if (contact && contactBudget>0) --contactBudget;
                    else if (fading && !contact && &tile!=overdue) --fadeBudget;
                    else if (tile.refreshed && relight) --relightBudget;
                    else --buildBudget;
                    --totalBudget;
                }
                tile.touched=false;
                tile.brightness=light;
                rebuild(tile,reference,now,light,std::max(closest->rx,closest->ry)>40.f);
                tile.touched=tile.touched || tile.cells!=0;
            }
        }
        count+=int(tile.indices.size());
    }
}

bool beginSnowShader(IDirect3DDevice9* dev, IDirect3DStateBlock9*& saved) {
    if (!dev || !shaders.enabled || maskStatus<0) return false;
    maskStatus=0;
    if (!snowPS) {
        const char* vsSource=R"(
            row_major float4x4 view:register(c0);
            row_major float4x4 proj:register(c4);
            float4 eyeWorld:register(c8);
            void main(float4 pos:POSITION0, float4 color:COLOR0, float2 info:TEXCOORD0,
                      out float4 clip:POSITION0, out float4 tint:COLOR0, out float3 surface:TEXCOORD0, out float2 world:TEXCOORD1, out float3 wPos:TEXCOORD2) {
                world=pos.xy+min(0,info.y)*pos.z*float2(.71,1.13);
                // Keep the near plane above the snow without moving the game camera.
                float3 delta=pos.xyz-eyeWorld.xyz;
                float clearance=1-smoothstep(.72,1.85,length(delta.xy));
                float height=abs(info.x);
                float drop=min(height,max(0,delta.z+.24))*clearance;
                pos.z-=drop;
                clip=mul(mul(pos,view),proj);
                tint=color;
                surface=float3(height-drop,abs(info.y),1);
                wPos=pos.xyz;
            }
        )";
        const char* source=R"(
            sampler2D shadowTex:register(s0);
            float4 psParams:register(c0);      // xy=1/vp, z=strength, w=mode (0=off,1=3D ped/car,2=PS raw)
            float4 psSun:register(c1);         // xyz=unit vector toward sun, w=contactAO strength
            float4 psPeds[6]:register(c2);     // xyz=ped pelvis pos, w=radius (>0 active)
            float4 psCarsPos[6]:register(c8);  // xy=car pos, zw=halfW, halfL (>0 active)
            float4 psCarsAxis[6]:register(c14);// xy=right.xy, zw=fwd.xy
            float4 psCarsZ[6]:register(c20);    // x=minZ, y=maxZ, z=centerZ, w=0
            float4 psBonesA[12]:register(c26);  // xyz=bone segment start, w=radius (>0 active)
            float4 psBonesB[12]:register(c38);  // xyz=bone segment end, w=end radius

            float evalBoneSeg(float3 wPos, float4 a, float4 b, float3 sunDir) {
                float topZ = max(a.z, b.z);
                if (topZ <= wPos.z + 0.01) return 0.0;
                float invSz = 1.0 / max(0.45, sunDir.z);
                float ha = max(0.0, a.z - wPos.z);
                float hb = max(0.0, b.z - wPos.z);
                float2 pa = a.xy - sunDir.xy * (ha * invSz);
                float2 pb = b.xy - sunDir.xy * (hb * invSz);
                float2 ab = pb - pa;
                float denom = max(0.0001, dot(ab, ab));
                float t = saturate(dot(wPos.xy - pa, ab) / denom);
                float2 closest = pa + ab * t;
                float dist = length(wPos.xy - closest);
                float h = lerp(ha, hb, t);
                float rad = lerp(a.w, b.w, t);
                float soft = 0.022 + 0.024 * h;
                return 1.0 - smoothstep(rad - soft, rad + soft, dist);
            }

            float evalPedShadow(float3 wPos, float4 ped, float3 sunDir) {
                float2 dXY = wPos.xy - ped.xy;
                float dist2D = length(dXY);
                // Subtle contact shadow right where legs enter snow
                float sh = (1.0 - smoothstep(0.12, 0.34, dist2D)) * psSun.w;
                if (sunDir.z <= 0.06) return sh;
                float sunXY2 = dot(sunDir.xy, sunDir.xy);
                if (sunXY2 < 0.0005) {
                    // Sun nearly overhead
                    float rad = ped.w;
                    return max(sh, 1.0 - smoothstep(rad * 0.7, rad * 1.35, dist2D));
                }
                float2 toPed = ped.xy - wPos.xy;
                float t = dot(toPed, sunDir.xy) / sunXY2;
                if (t > 0.02 && t < 18.0) {
                    float hitZ = wPos.z + t * sunDir.z;
                    float2 closest = wPos.xy + sunDir.xy * t;
                    float perp = length(closest - ped.xy);
                    float headT = smoothstep(ped.z + 0.38, ped.z + 0.62, hitZ);
                    float rad = lerp(ped.w, ped.w * 0.62, headT);
                    float soft = 0.055 + 0.032 * t;
                    float vMask = smoothstep(wPos.z - 0.05, wPos.z + 0.10, hitZ) *
                                  (1.0 - smoothstep(ped.z + 0.66, ped.z + 0.88, hitZ));
                    float hMask = 1.0 - smoothstep(rad - soft, rad + soft, perp);
                    sh = max(sh, vMask * hMask);
                }
                return sh;
            }

            float evalCarShadow(float3 wPos, float4 carPos, float4 axis, float4 carZ, float3 sunDir) {
                float2 rel = wPos.xy - carPos.xy;
                float2 lp = float2(dot(rel, axis.xy), dot(rel, axis.zw));
                // Subtle contact AO hugging the car perimeter in the snow
                float2 edgeD = abs(lp) - carPos.zw;
                float outside = length(max(edgeD, 0.0));
                float sh = (1.0 - smoothstep(0.0, 0.42, outside)) * (psSun.w * 1.15);
                if (sunDir.z <= 0.06) return sh;
                float3 lDir = float3(dot(sunDir.xy, axis.xy), dot(sunDir.xy, axis.zw), sunDir.z);
                // Intersect ray (lp.x, lp.y, wPos.z) + t * lDir with car box [-hw,hw] x [-hl,hl] x [zMin,zMax]
                float tmin = 0.02, tmax = 28.0;
                // Z slab
                float tz1 = (carZ.x - wPos.z) / max(0.0001, lDir.z);
                float tz2 = (carZ.y - wPos.z) / max(0.0001, lDir.z);
                tmin = max(tmin, min(tz1, tz2));
                tmax = min(tmax, max(tz1, tz2));
                // X slab
                if (abs(lDir.x) > 1e-4) {
                    float tx1 = (-carPos.z - lp.x) / lDir.x;
                    float tx2 = ( carPos.z - lp.x) / lDir.x;
                    tmin = max(tmin, min(tx1, tx2));
                    tmax = min(tmax, max(tx1, tx2));
                } else if (abs(lp.x) > carPos.z) {
                    return sh;
                }
                // Y slab
                if (abs(lDir.y) > 1e-4) {
                    float ty1 = (-carPos.w - lp.y) / lDir.y;
                    float ty2 = ( carPos.w - lp.y) / lDir.y;
                    tmin = max(tmin, min(ty1, ty2));
                    tmax = min(tmax, max(ty1, ty2));
                } else if (abs(lp.y) > carPos.w) {
                    return sh;
                }
                float hitSpan = tmax - tmin;
                if (hitSpan > 0.0) {
                    float soft = 0.14 + 0.025 * tmin;
                    sh = max(sh, smoothstep(0.0, soft, hitSpan));
                }
                return sh;
            }

            float4 main(float2 p:VPOS,float4 snow:COLOR0,float3 surface:TEXCOORD0,float2 world:TEXCOORD1,float3 wPos:TEXCOORD2):COLOR0 {
                float height=surface.x;
                float2 cell=float2(dot(world,float2(.8,.6)),dot(world,float2(-.6,.8)))*24;
                float2 t=frac(cell);
                t=t*t*(3-2*t);
                float2 base=floor(cell);
                float4 a=frac((base.x+float4(0,1,0,1))*.1031);
                float4 b=frac((base.y+float4(0,0,1,1))*.11369);
                float4 n=frac((a+b+1.7)*(a*b+2.3)*13.17);
                n=frac(52.982*n*(n+1.37));
                float grain=lerp(lerp(n.x,n.y,t.x),lerp(n.z,n.w,t.x),t.y)-.5;
                float detail=saturate(1-length(fwidth(cell)));
                // Blend only the thin ground contact band.
                float lip=1-smoothstep(.008,.045,surface.y);
                float alpha=smoothstep(.002,.036,surface.y+grain*.013*detail*lip);
                alpha*=surface.z;
                clip(alpha-.035);
                snow.rgb*=1+grain*(.038+.10*saturate(1-height*5)+.07*lip)*detail-.025*lip;
                if (psParams.w > 0.5 && psParams.w < 1.5) {
                    float sh = 0.0;
                    [unroll] for (int b = 0; b < 12; ++b) {
                        if (psBonesA[b].w > 0.0) sh = max(sh, evalBoneSeg(wPos, psBonesA[b], psBonesB[b], psSun.xyz));
                    }
                    [unroll] for (int i = 0; i < 6; ++i) {
                        if (psPeds[i].w > 0.0) sh = max(sh, evalPedShadow(wPos, psPeds[i], psSun.xyz));
                    }
                    [unroll] for (int j = 0; j < 6; ++j) {
                        if (psCarsPos[j].w > 0.0) sh = max(sh, evalCarShadow(wPos, psCarsPos[j], psCarsAxis[j], psCarsZ[j], psSun.xyz));
                    }
                    snow.rgb *= lerp(1.0, 1.0 - psParams.z, saturate(sh));
                } else if (psParams.w > 1.5) {
                    float2 uv=(p.xy+0.5)*psParams.xy;
                    float m=tex2D(shadowTex,uv).r;
                    snow.rgb*=lerp(1.0 - psParams.z, 1.0, saturate(m));
                }
                return float4(snow.rgb,alpha);
            }
        )";
        auto dll=LoadLibraryExW(L"d3dcompiler_47.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        auto compile=dll ? reinterpret_cast<decltype(&D3DCompile)>(GetProcAddress(dll,"D3DCompile")) : nullptr;
        ID3DBlob* bytes=nullptr;
        if (compile && SUCCEEDED(compile(source,strlen(source),nullptr,nullptr,nullptr,"main","ps_3_0",0,0,&bytes,nullptr))) {
            dev->CreatePixelShader(static_cast<DWORD*>(bytes->GetBufferPointer()),&snowPS);
        }
        if (bytes) bytes->Release();
        bytes=nullptr;
        if (snowPS && SUCCEEDED(compile(vsSource,strlen(vsSource),nullptr,nullptr,nullptr,"main","vs_3_0",0,0,&bytes,nullptr))) {
            dev->CreateVertexShader(static_cast<DWORD*>(bytes->GetBufferPointer()),&snowVS);
        }
        if (bytes) bytes->Release();
        if (dll) FreeLibrary(dll);
        if (!snowPS || !snowVS) { maskStatus=-1; return false; }
    }
    if (FAILED(dev->CreateStateBlock(D3DSBT_ALL,&saved))) return false;
    D3DMATRIX identity{};
    identity._11=identity._22=identity._33=identity._44=1.f;
    dev->SetTransform(D3DTS_WORLD,&identity);
    dev->SetRenderState(D3DRS_LIGHTING,FALSE);
    dev->SetRenderState(D3DRS_ZENABLE,TRUE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE,TRUE);
    dev->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);
    dev->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD);
    dev->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);
    dev->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);
    dev->SetRenderState(D3DRS_FOGENABLE,FALSE);
    D3DMATRIX view{},proj{};
    if (FAILED(dev->GetTransform(D3DTS_VIEW,&view)) || FAILED(dev->GetTransform(D3DTS_PROJECTION,&proj))) {
        saved->Apply();
        saved->Release();
        saved=nullptr;
        return false;
    }
    // Invert the rigid view transform, including the RenderWare axis reflection.
    float eyeWorld[4]{};
    for (int i=0;i<3;i++)
        for (int j=0;j<3;j++) eyeWorld[i]-=view.m[3][j]*view.m[i][j];
    D3DVIEWPORT9 vp{};
    dev->GetViewport(&vp);
    IDirect3DTexture9* shTex = (shadowMaskMode == 2 && shaders.ready && shaders.shadows)
        ? static_cast<IDirect3DTexture9*>(shaders.shadows()) : nullptr;
    int activeMode = shadowMaskMode;
    if (activeMode == 2 && (!shTex || vp.Width == 0 || vp.Height == 0)) activeMode = 0;

    const auto& rawSun = CTimeCycle::m_VectorToSun[CTimeCycle::m_CurrentStoredValue & 15];
    float sLen = std::sqrt(rawSun.x*rawSun.x + rawSun.y*rawSun.y + rawSun.z*rawSun.z);
    float sx = sLen > 0.001f ? rawSun.x / sLen : 0.45f;
    float sy = sLen > 0.001f ? rawSun.y / sLen : -0.35f;
    float szRaw = sLen > 0.001f ? rawSun.z / sLen : 0.75f;
    float sz = std::max(0.62f, szRaw);
    float sNorm = std::sqrt(sx*sx + sy*sy + sz*sz);
    sx /= sNorm; sy /= sNorm; sz /= sNorm;
    float hour = float(CClock::ms_nGameClockHours) + CClock::ms_nGameClockMinutes / 60.f;
    float dayFac = saturate(std::min(hour - 5.5f, 20.5f - hour) / 2.5f);
    float sunVis = saturate((szRaw - 0.05f) / 0.22f) * dayFac;

    float psParams[4] = {
        vp.Width  > 0 ? 1.f / float(vp.Width)  : 0.f,
        vp.Height > 0 ? 1.f / float(vp.Height) : 0.f,
        activeMode == 1 ? (0.34f * std::max(0.25f, sunVis)) : 0.38f,
        float(activeMode)
    };
    float psSun[4] = { sx, sy, sz, 0.28f };
    float psPeds[6][4]{};
    float psCarsPos[6][4]{};
    float psCarsAxis[6][4]{};
    float psCarsZ[6][4]{};
    float psBonesA[12][4]{};
    float psBonesB[12][4]{};
    if (activeMode == 1) {
        int np = 0;
        if (auto* pl = FindPlayerPed(); pl && pl->m_matrix && !pl->bInVehicle) {
            if (pl->m_pRwClump) {
                auto bonePos = [&](ePedBones id) -> RwV3d {
                    RwV3d b{};
                    pl->GetBonePosition(b, id, false);
                    return b;
                };
                RwV3d pelvis = bonePos(BONE_PELVIS1);
                RwV3d spine  = bonePos(BONE_SPINE1);
                RwV3d head   = bonePos(BONE_HEAD);
                RwV3d lSh    = bonePos(BONE_LEFTSHOULDER);
                RwV3d lElb   = bonePos(BONE_LEFTELBOW);
                RwV3d lHand  = bonePos(BONE_LEFTHAND);
                RwV3d rSh    = bonePos(BONE_RIGHTSHOULDER);
                RwV3d rElb   = bonePos(BONE_RIGHTELBOW);
                RwV3d rHand  = bonePos(BONE_RIGHTHAND);
                RwV3d lHip   = bonePos(BONE_LEFTHIP);
                RwV3d lKnee  = bonePos(BONE_LEFTKNEE);
                RwV3d lFoot  = bonePos(BONE_LEFTFOOT);
                RwV3d rHip   = bonePos(BONE_RIGHTHIP);
                RwV3d rKnee  = bonePos(BONE_RIGHTKNEE);
                RwV3d rFoot  = bonePos(BONE_RIGHTFOOT);
                RwV3d chest{ (lSh.x + rSh.x) * 0.5f, (lSh.y + rSh.y) * 0.5f, (lSh.z + rSh.z) * 0.5f };
                RwV3d headTop{ head.x, head.y, head.z + 0.11f };
                auto setSeg = [&](int idx, const RwV3d& a, const RwV3d& b, float radA, float radB) {
                    psBonesA[idx][0] = a.x; psBonesA[idx][1] = a.y; psBonesA[idx][2] = a.z; psBonesA[idx][3] = radA;
                    psBonesB[idx][0] = b.x; psBonesB[idx][1] = b.y; psBonesB[idx][2] = b.z; psBonesB[idx][3] = radB;
                };
                setSeg(0,  pelvis, chest,   0.18f, 0.20f); // torso
                setSeg(1,  lSh,    rSh,     0.12f, 0.12f); // shoulders bar
                setSeg(2,  chest,  headTop, 0.11f, 0.13f); // neck + head
                setSeg(3,  lSh,    lElb,    0.085f, 0.075f);
                setSeg(4,  lElb,   lHand,   0.070f, 0.055f);
                setSeg(5,  rSh,    rElb,    0.085f, 0.075f);
                setSeg(6,  rElb,   rHand,   0.070f, 0.055f);
                setSeg(7,  lHip,   rHip,    0.13f, 0.13f); // hips bar
                setSeg(8,  lHip,   lKnee,   0.115f, 0.095f);
                setSeg(9,  lKnee,  lFoot,   0.090f, 0.075f);
                setSeg(10, rHip,   rKnee,   0.115f, 0.095f);
                setSeg(11, rKnee,  rFoot,   0.090f, 0.075f);
            } else {
                auto pp = pl->GetPosition();
                psPeds[np][0] = pp.x; psPeds[np][1] = pp.y; psPeds[np][2] = pp.z; psPeds[np][3] = 0.24f;
                ++np;
            }
        }
        if (auto* pool = CPools::ms_pPedPool) {
            for (int i = 0; i < pool->m_nSize && np < 6; ++i) {
                auto* ped = pool->GetAt(i);
                if (!ped || ped == FindPlayerPed() || !ped->m_matrix || !ped->bIsVisible || ped->bInVehicle || ped->m_fHealth <= 0) continue;
                auto pp = ped->GetPosition();
                float dx = pp.x - eyeWorld[0], dy = pp.y - eyeWorld[1];
                if (dx*dx + dy*dy > 45.f * 45.f) continue;
                psPeds[np][0] = pp.x; psPeds[np][1] = pp.y; psPeds[np][2] = pp.z; psPeds[np][3] = 0.25f;
                ++np;
            }
        }
        int nc = 0;
        if (auto* vpool = CPools::ms_pVehiclePool) {
            struct NearCar { CVehicle* v; float d2; };
            NearCar nearCars[16]{}; int found = 0;
            for (int i = 0; i < vpool->m_nSize; ++i) {
                auto* v = vpool->GetAt(i);
                if (!v || !v->m_matrix || !v->bIsVisible) continue;
                auto vp3 = v->GetPosition();
                float dx = vp3.x - eyeWorld[0], dy = vp3.y - eyeWorld[1];
                float d2 = dx*dx + dy*dy;
                if (d2 > 60.f * 60.f) continue;
                if (found < 16) nearCars[found++] = { v, d2 };
            }
            std::sort(nearCars, nearCars + found, [](const NearCar& a, const NearCar& b){ return a.d2 < b.d2; });
            for (int i = 0; i < found && nc < 6; ++i) {
                auto* v = nearCars[i].v;
                auto vp3 = v->GetPosition();
                auto r = v->GetRight(), f = v->GetForward();
                auto* col = v->GetColModel();
                float hw = col ? std::clamp(col->m_boundBox.m_vecMax.x * 0.92f, 0.55f, 1.9f) : 1.0f;
                float hl = col ? std::clamp(col->m_boundBox.m_vecMax.y * 0.94f, 1.0f, 4.2f) : 2.2f;
                float zMin = col ? (vp3.z + col->m_boundBox.m_vecMin.z) : (vp3.z - 0.7f);
                float zMax = col ? (vp3.z + col->m_boundBox.m_vecMax.z * 0.92f) : (vp3.z + 1.1f);
                psCarsPos[nc][0] = vp3.x; psCarsPos[nc][1] = vp3.y; psCarsPos[nc][2] = hw; psCarsPos[nc][3] = hl;
                psCarsAxis[nc][0] = r.x; psCarsAxis[nc][1] = r.y; psCarsAxis[nc][2] = f.x; psCarsAxis[nc][3] = f.y;
                psCarsZ[nc][0] = zMin; psCarsZ[nc][1] = zMax; psCarsZ[nc][2] = vp3.z; psCarsZ[nc][3] = 0.f;
                ++nc;
            }
        }
    }
    if (activeMode == 2 && shTex) {
        dev->SetTexture(0, shTex);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    }
    if (FAILED(dev->SetVertexShader(snowVS)) ||
        FAILED(dev->SetVertexShaderConstantF(0,&view._11,4)) ||
        FAILED(dev->SetVertexShaderConstantF(4,&proj._11,4)) ||
        FAILED(dev->SetVertexShaderConstantF(8,eyeWorld,1)) ||
        FAILED(dev->SetPixelShaderConstantF(0,psParams,1)) ||
        FAILED(dev->SetPixelShaderConstantF(1,psSun,1)) ||
        FAILED(dev->SetPixelShaderConstantF(2,&psPeds[0][0],6)) ||
        FAILED(dev->SetPixelShaderConstantF(8,&psCarsPos[0][0],6)) ||
        FAILED(dev->SetPixelShaderConstantF(14,&psCarsAxis[0][0],6)) ||
        FAILED(dev->SetPixelShaderConstantF(20,&psCarsZ[0][0],6)) ||
        FAILED(dev->SetPixelShaderConstantF(26,&psBonesA[0][0],12)) ||
        FAILED(dev->SetPixelShaderConstantF(38,&psBonesB[0][0],12)) ||
        FAILED(dev->SetFVF(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1)) ||
        FAILED(dev->SetPixelShader(snowPS))) {
        saved->Apply();
        saved->Release();
        saved=nullptr;
        maskStatus=-2;
        return false;
    }
    return true;
}
// Upload a section once per revision. Managed buffers also survive a device reset.
bool drawSurveyed(IDirect3DDevice9* dev,Tile& t) {
    if (!t.gpu) {
        auto b=std::make_shared<TerrainBuffers>();
        UINT nv=UINT(t.vertices.size()*sizeof(RwIm3DVertex)),ni=UINT(t.indices.size()*sizeof(RwImVertexIndex));
        if (FAILED(dev->CreateVertexBuffer(nv,D3DUSAGE_WRITEONLY,0,D3DPOOL_MANAGED,&b->vb,nullptr)) ||
            FAILED(dev->CreateIndexBuffer(ni,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_MANAGED,&b->ib,nullptr))) return false;
        void* data=nullptr;
        if (FAILED(b->vb->Lock(0,nv,&data,0))) return false;
        memcpy(data,t.vertices.data(),nv);
        if (FAILED(b->vb->Unlock()) || FAILED(b->ib->Lock(0,ni,&data,0))) return false;
        memcpy(data,t.indices.data(),ni);
        if (FAILED(b->ib->Unlock())) return false;
        t.gpu=b;
    }
    return SUCCEEDED(dev->SetStreamSource(0,t.gpu->vb,0,sizeof(RwIm3DVertex))) &&
           SUCCEEDED(dev->SetIndices(t.gpu->ib)) &&
           SUCCEEDED(dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,UINT(t.vertices.size()),0,UINT(t.indices.size()/3)));
}
void render() {
    static unsigned lastFrame = ~0u;
    if (lastFrame == CTimer::m_FrameCounter) return;
    shaders.begin();
    lastFrame = CTimer::m_FrameCounter;
    ++callbacks;
    report();
    ++perf.frames;
    auto started=Clock::now();
    update();
    double cost=elapsedMs(started);
    perf.update+=cost;
    perf.worstUpdate=std::max(perf.worstUpdate,cost);
    started=Clock::now();
    if (!count) return;
    const RwRenderState states[]={rwRENDERSTATETEXTURERASTER,rwRENDERSTATEZTESTENABLE,
        rwRENDERSTATEZWRITEENABLE,rwRENDERSTATEVERTEXALPHAENABLE,rwRENDERSTATESRCBLEND,
        rwRENDERSTATEDESTBLEND,rwRENDERSTATECULLMODE,rwRENDERSTATEFOGENABLE};
    const int values[]={0,1,1,1,rwBLENDSRCALPHA,rwBLENDINVSRCALPHA,rwCULLMODECULLNONE,0};
    void* alphaRef=nullptr;
    RwRenderStateGet(rwRENDERSTATEALPHATESTFUNCTIONREF,&alphaRef);
    RwRenderStateSet(rwRENDERSTATEALPHATESTFUNCTIONREF,nullptr);
    void* saved[8]{};
    for (int i=0;i<8;++i) {
        RwRenderStateGet(states[i],&saved[i]);
        RwRenderStateSet(states[i],reinterpret_cast<void*>(values[i]));
    }
    auto* dev=static_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
    IDirect3DStateBlock9* restore=nullptr;
    bool masked=beginSnowShader(dev,restore);
    for (size_t i=0;i<tiles.size()+figures.size();++i) {
        auto& tile=i<tiles.size()?tiles[i]:figures[i-tiles.size()].mesh;
        if (tile.indices.empty()) continue;
        if (i>=tiles.size()) {
            auto& base=figures[i-tiles.size()].base;
            if (std::hypot(base.x-focusX,base.y-focusY)>90) continue;
        }
        RwSphere bounds{{tile.x+4.f,tile.y+4.f,tile.reference-1.f},7.5f};
        auto* camera=RwCameraGetCurrentCamera();
        if (camera && RwCameraFrustumTestSphere(camera,&bounds)==rwSPHEREOUTSIDE) continue;
        ++perf.calls;
        perf.tris+=unsigned(tile.indices.size()/3);
        ++attempts;
        if (masked) {
            if ((i<tiles.size() || !figures[i-tiles.size()].brokenAt) && drawSurveyed(dev,tile)) { ++draws; continue; }
            if (SUCCEEDED(dev->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST,0,UINT(tile.vertices.size()),
                UINT(tile.indices.size()/3),tile.indices.data(),D3DFMT_INDEX16,tile.vertices.data(),sizeof(RwIm3DVertex)))) {
                ++draws;
                continue;
            }
            restore->Apply();
            restore->Release();
            restore=nullptr;
            masked=false;
            maskStatus=-3;
        }
        if (!RwIm3DTransform(tile.vertices.data(),unsigned(tile.vertices.size()),nullptr,
                             rwIM3D_VERTEXXYZ|rwIM3D_VERTEXRGBA)) continue;
        if (RwIm3DRenderIndexedPrimitive(rwPRIMTYPETRILIST,tile.indices.data(),int(tile.indices.size()))) ++draws;
        RwIm3DEnd();
    }
    if (restore) {
        restore->Apply();
        restore->Release();
    }
    for (int i=7;i>=0;--i) RwRenderStateSet(states[i],saved[i]);
    RwRenderStateSet(rwRENDERSTATEALPHATESTFUNCTIONREF,alphaRef);
    cost=elapsedMs(started);
    perf.submit+=cost;
    perf.worstSubmit=std::max(perf.worstSubmit,cost);
}

struct SnowTrails {
    SnowTrails() {
        plugin::Events::d3dLostEvent += releaseSnowShader;
        plugin::Events::d3dResetEvent += releaseSnowShader;
        plugin::Events::shutdownRwEvent += releaseSnowShader;
        plugin::Events::initRwEvent += initializeSnow;
        plugin::Events::drawAfterFadeEvent += report;
        plugin::Events::drawingEvent += drawBankEditor;
        plugin::Events::gameProcessEvent += report;
        plugin::Events::renderSceneEvent += render;
        plugin::Events::renderEffectsEvent += render;
        plugin::Events::renderEffectsEvent += drawStreams;
    }
} snowTrails;
}

extern "C" __declspec(dllexport) bool __cdecl Moduri_SnowTrailsEnabled()
{
    return snowEnabled;
}

extern "C" __declspec(dllexport) bool __cdecl Moduri_SetSnowTrailsEnabled(bool enabled)
{
    if (!configured || !WritePrivateProfileStringA("SnowTrails","Enabled",enabled?"1":"0",iniPath.c_str()))
        return false;
    snowEnabled = enabled;
    const bool winterOn = extras.empty() ||
                          (GetPrivateProfileIntA("SnowCoverage","Enabled",0,extras.c_str())!=0) ||
                          (GetPrivateProfileIntA("Snowfall","Enabled",0,extras.c_str())!=0);
    active = enabled && winterOn;
    rescan = true;
    return true;
}
