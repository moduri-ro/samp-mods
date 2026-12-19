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
#include <bitset>
#include <vector>
#include <memory>
#include <map>
#include <set>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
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
    // Conservative 4 m occupancy for sparse texture outlines.
    std::vector<unsigned char> occupied;
    bool intersects(float x,float y) const {
        int stride=(w+15)/16;
        int x0=std::max(0,int(std::floor(x*4))),y0=std::max(0,int(std::floor(y*4)));
        int x1=std::min(w-1,int(std::ceil((x+8)*4))+2),y1=std::min(h-1,int(std::ceil((y+8)*4))+2);
        for (int j=y0/16;j<=y1/16;++j) for (int i=x0/16;i<=x1/16;++i)
            if (occupied[j*stride+i]) return true;
        return false;
    }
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
        // LV central reservation climbs in the first 125 m, then levels out.
        // Interpolating a long manual bank between its ends put the survey
        // below the pavement and caused whole 8 m sections to be rejected.
        if (rectangle==1 && std::abs(x-2057.45f)<4.f && rx<8.f && ry>150.f &&
            y-ry>=850.f && y-ry<880.f && y+ry>1100.f && y+ry<1400.f &&
            z>8.f && z<10.f && std::abs(px-x)<=rx+5.f) {
            // Surveyed road heights plus the standing-origin offset.
            static constexpr float levels[]={5.852f,6.217f,6.831f,7.65f,8.412f,8.992f,9.370f,9.622f,9.672f};
            float t=std::clamp((py-868.f)/16.f,0.f,8.f);
            int i=std::min(int(t),7);
            return 1.f+levels[i]+(levels[i+1]-levels[i])*(t-i);
        }
        return z+slopeX*std::clamp(px-x,-rx,rx)+slopeY*std::clamp(py-y,-ry,ry);
    }
    unsigned shape=0;
    std::shared_ptr<Surface> surface{};
    bool visited=false,figureTried=false;
    int path=0;
    unsigned pathTime=0, pathAwaySince=0;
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
using StaticKey = std::array<int,3>;
struct StaticMesh {
    std::vector<RwIm3DVertex> vertices;
    std::vector<RwImVertexIndex> indices;
    std::shared_ptr<TerrainBuffers> gpu;
    float reference=0.f;
    float brightness=0.f;
    int snowBrightPreset=1;
    bool whiteSnowFlag=false;
    bool matchProperFlag=true;
    bool complete=false;
    unsigned revision=0;
    unsigned lastUse=0;
};
struct Tile {
    struct LipSample {
        int key;
        float z,fallback,depth,lift,coverage,sx,sy;
    };
    int x,y;
    unsigned dirty, refreshed;
    unsigned remotePending=0;
    // One bit per pressure sample, including the one-sample normal halo.
    static constexpr int Side=16*Detail+3;
    using RemoteMask=std::bitset<Side*Side>;
    std::unique_ptr<RemoteMask> remoteMesh;
    std::bitset<256> remoteCells;
    bool touched;
    float brightness, reference;
    unsigned cells, nextChange;
    unsigned refillSpan=0;
    unsigned lastContact[16][16]{};
    unsigned lastFoot[16][16]{};
    std::vector<RwIm3DVertex> vertices;
    std::vector<RwImVertexIndex> indices;
    std::shared_ptr<StaticMesh> staticMesh;
    bool legacyLV=false;
    bool roadPreview=false;
    bool deformed=false;
    bool pathRange=false, hasPath=false;
    bool coarse=false;
    unsigned cleanAt=0;
    bool cleanPathRange=false;
    unsigned revision=0;
    bool visible=false;
    bool checked=false;
    bool usable=false;
    unsigned attempts=0;
    unsigned retry=0;
    float retryRange=9999.f;
    std::unique_ptr<Survey> survey;
    std::shared_ptr<TerrainBuffers> gpu;
    std::unique_ptr<LipSample[]> lips;
    const std::vector<RwIm3DVertex>& meshVerts() const { return staticMesh ? staticMesh->vertices : vertices; }
    const std::vector<RwImVertexIndex>& meshIndices() const { return staticMesh ? staticMesh->indices : indices; }
    size_t indexCount() const { return meshIndices().size(); }
    bool hasMesh() const { return !meshIndices().empty(); }
};
std::vector<Zone> zones;
std::vector<Tile> tiles;
constexpr float FineRadius=48.f,CoarseRadius=60.f;
// Random paths are analytic. Keep them far enough ahead so traces don't pop in up close.
bool ambientTracks=true,trackDiag=false;
bool showPaths(const Tile& tile,float range2) {
    if (!ambientTracks) return false;
    float reach=tile.pathRange ? 128.f : 112.f;
    return range2<=reach*reach;
}
// Group static ground by 32 m world squares. Never keep pointers across scans.
struct GroundBatch {
    std::array<unsigned,16> revisions{};
    std::array<Tile*,16> members{};
    std::shared_ptr<TerrainBuffers> gpu;
    unsigned vertices=0,indices=0,seen=0;
};
std::map<std::pair<int,int>,GroundBatch> groundBatches;
// Direct lookup for contact patches. The active window spans <192 tiles.
int tileSlots[192][192]{};
int& tileSlot(int x,int y) { return tileSlots[(x/8%192+192)%192][(y/8%192+192)%192]; }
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
constexpr int MaxZones=256;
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
    float rim() const { return (rimAndFoot&63)*(1.f/63); }
    bool remote() const { return (rimAndFoot&64)!=0; }
    bool foot() const { return (rimAndFoot&128)!=0; }
    static Mark make(float z,float pressure,float rim,unsigned when,bool foot=false,bool remote=false) {
        return {when,static_cast<short>(std::round(std::clamp(z,-2048.f,2047.f)*16)),
            static_cast<unsigned char>(std::clamp(pressure,0.f,1.f)*255+.5f),
            static_cast<unsigned char>(int(std::clamp(rim,0.f,1.f)*63+.5f) | (remote?64:0) | (foot?128:0))};
    }
};
static_assert(sizeof(Mark)==8);
Ground ground[CacheSize][CacheSize]{};
constexpr unsigned PageLimit=3456;
Mark tracks[PageLimit][1024]{};
struct TrackPage { int x,y; unsigned written; unsigned short next; unsigned localTime=0; };
TrackPage pages[PageLimit]{};
static_assert(sizeof(tracks)+sizeof(pages)<=28u*1024*1024);
unsigned short pageMap[512][512]{};
unsigned pageCount=0,lifetime,remoteLifetime;
unsigned markLife(const Mark& m) { return m.remote()?remoteLifetime:lifetime; }
float focusX=0,focusY=0,focusZ=0,streamLight=1;
bool streamPending=false;
// Lives outside the resident mesh list so a return trip retains ownership.
struct LocalTrail { int x,y; unsigned time; };
LocalTrail localTrails[128][128]{};
LocalTrail remoteTrails[128][128]{};
constexpr float RemoteCarRange=120.f, RemoteFootRange=90.f;
bool localStamp=false;
LocalTrail& localTrail(int x,int y) { return localTrails[(x>>3)&127][(y>>3)&127]; }
bool playerTrail(int x,int y,unsigned now) {
    const auto& t=localTrail(x,y);
    return t.time && t.x==x && t.y==y && now-t.time<lifetime;
}
bool useCoarse(const Tile& t,float distance2,unsigned now) {
    const float radius=t.coarse ? FineRadius : CoarseRadius;
    if (distance2<=radius*radius || playerTrail(t.x,t.y,now)) return false;
    // Include wheel offsets and the tile half diagonal, then keep a buffer
    // on departure so only tiles with live marks pay for distant detail.
    const float limit=RemoteCarRange+(t.coarse ? 10.f : 26.f);
    if (distance2>limit*limit) return true;
    const auto& mark=remoteTrails[(t.x>>3)&127][(t.y>>3)&127];
    return !mark.time || mark.x!=t.x || mark.y!=t.y || now-mark.time>=remoteLifetime;
}

// Reuse expired storage first. Under pressure keep nearby turns intact.
unsigned recyclePage(unsigned now) {
    unsigned best=0;
    float highest=-4.f;
    for (unsigned i=0;i<PageLimit;++i) {
        const auto& page=pages[i];
        unsigned age=now-page.written;
        if (age>=remoteLifetime) return i;
        float dx=2.f*page.x+1-focusX,dy=2.f*page.y+1-focusY;
        // Age dominates beyond the immediate view. A lap should not erase
        // its far end just because the player turned around.
        float score=float(age)/remoteLifetime + (dx*dx+dy*dy>=32.f*32.f ? .25f : 0.f);
        if (page.localTime && now-page.localTime<lifetime) score-=2.f;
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
            if (now-victim.written<remoteLifetime) for (auto& t:tiles)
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
    if constexpr (write) {
        pages[slot-1].written=now;
        if (localStamp) pages[slot-1].localTime=now;
    }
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
    unsigned remoteLateTiles=0,remoteLateMax=0;
    unsigned remotePriority=0,remoteWaitMax=0,remoteSeeds=0,remoteJumps=0;
    double walkMs,nearCarMs,farCarMs,farMeshMs;
    unsigned farMarks,farBuilds,deferred;
    unsigned fresh, refill, detail, other;
    unsigned frames, builds, probes, tris, calls, batched, groups;
    double update, submit, worstUpdate, worstSubmit, buildMs;
} perf{};
bool active;
bool snowEnabled = true;
std::string extras;
std::string logPath;
unsigned draws, callbacks, attempts, stamps;
unsigned sceneCalls, effectsCalls, pairedCalls, reusedFrames, extraBuilds;
bool configured, whiteSnow, matchProperSnow=true;
bool carSnowEnabled=true, snowSpray=true;
float carSnowMax=.24f;
unsigned carSnowDelayMs=10000;
int snowBrightness=1;
int shadowMaskMode=0;
bool diagMode=false;
int filteredPeds=0, maskStatus=0;
std::atomic<unsigned> nextMeshRevision{1};
std::atomic<unsigned> staticGeneration{1};
std::map<StaticKey,std::shared_ptr<StaticMesh>> staticCache;
std::set<StaticKey> staticColdMiss;
unsigned staticUseTick=0;
unsigned staticCacheHits=0, staticWorkerBuilt=0, staticWorkerQueuedMax=0;
std::mutex cacheFileMutex;
void stopStaticWorker();
void clearStaticGpu();
IDirect3DVertexShader9* snowVS=nullptr;
IDirect3DPixelShader9* snowPS=nullptr;
IDirect3DPixelShader9* snowNoShadowPS=nullptr;
IDirect3DPixelShader9* snowMaskPS=nullptr;
IDirect3DPixelShader9* snowMaskLitPS=nullptr;
IDirect3DPixelShader9* snowDistantMaskPS=nullptr;
IDirect3DPixelShader9* plainPS=nullptr;
IDirect3DTexture9* snowNoiseTex=nullptr;
int activeShaderMode=0;
struct LitCarBound { float x,y,r2; };
LitCarBound litCarBounds[16]{};
int litCarCount=0;
void releaseSnowShader() {
    groundBatches.clear();
    clearStaticGpu();
    if (snowNoiseTex) snowNoiseTex->Release();
    snowNoiseTex=nullptr;
    if (plainPS) plainPS->Release();
    plainPS=nullptr;
    if (snowDistantMaskPS) snowDistantMaskPS->Release();
    snowDistantMaskPS=nullptr;
    if (snowMaskLitPS) snowMaskLitPS->Release();
    snowMaskLitPS=nullptr;
    if (snowMaskPS) snowMaskPS->Release();
    snowMaskPS=nullptr;
    if (snowNoShadowPS) snowNoShadowPS->Release();
    snowNoShadowPS=nullptr;
    for (auto& tile:tiles) tile.gpu.reset();
    for (auto& f:figures) f.mesh.gpu.reset();
    if (snowVS) snowVS->Release();
    snowVS=nullptr;
    if (snowPS) snowPS->Release();
    snowPS=nullptr;
    maskStatus=0;
}
void shutdownSnow() {
    stopStaticWorker();
    releaseSnowShader();
    staticCache.clear();
    staticColdMiss.clear();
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
    int stride=(w+15)/16;
    m->occupied.resize(stride*((h+15)/16));
    for (int y=0;y<h;++y) for (int x=0;x<w;++x)
        if (d[y*w+x]>2) m->occupied[(y/16)*stride+x/16]=1;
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
    if (auto* file=fopen(logPath.c_str(),"a")) {
        fprintf(file,"SnowTrails 73 embedded heights + gpu-lit static mesh cache initialized\n");
        fclose(file);
    }
    auto read = [&](const char* key, int fallback) {
        return int(GetPrivateProfileIntA("SnowTrails", key, fallback, ini.c_str()));
    };
    drawDistance=float(std::clamp(read("CacheDistance",750),100,750));
    shaders.enabled=read("ProperLighting",1)!=0;
    otherTracks=read("OtherPedTracks",1)!=0;
    int legacy=read("WhiteSnow",0)!=0 ? 3 : 1;
    snowBrightness=read("SnowBrightness",legacy);
    if (snowBrightness<0 || snowBrightness>3) snowBrightness=legacy;
    whiteSnow=snowBrightness==3;
    matchProperSnow=read("MatchProperSnow",1)!=0;
    snowSpray=read("SnowSpray",1)!=0;
    carSnowEnabled=read("CarSnow",1)!=0;
    carSnowMax=.01f*std::clamp(read("CarSnowDepthCm",24),1,200);
    carSnowDelayMs=1000u*std::clamp(read("CarSnowDelaySeconds",10),0,120);
    shadowMaskMode=std::clamp(read("ShadowMask",1),0,2);
    grass = std::clamp(read("GrassDepthCm",50), 1, 120) * .01f;
    road = std::clamp(read("RoadDepthCm",50), 1, 120) * .01f;

    lifetime = std::clamp(read("TrackSeconds",30), 2, 600) * 1000;
    remoteLifetime=lifetime*std::clamp(read("RemoteTrackMultiplier",1),1,3);
    ambientTracks = read("RandomTracks",1)!=0;
    snowEnabled = read("Enabled",1) != 0;
    active = snowEnabled;
    if (read("RequireSnowCoverage",1)) {
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        std::string root(path);
        std::string candidate = root.substr(0,root.find_last_of("\\/")+1) +
            "modloader\\Proper Shaders\\settings\\ProperShaders - Extras.ini";
        if (GetFileAttributesA(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
            extras = std::move(candidate);
    }
}

float saturate(float value) { return std::clamp(value,0.f,1.f); }

int probeBudget;
Ground& sample(int x, int y, float z, unsigned now) {
    auto& g = ground[x & (CacheSize-1)][y & (CacheSize-1)];
    if (g.sampled && g.x == x && g.y == y && std::abs(g.reference-z)<2.f &&
        now-g.sampled < (g.valid ? 8000u : 250u)) return g;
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
float remainingSnowMark(unsigned age,unsigned duration=lifetime) {
    if (age>=duration) return 0.f;
    if (age<=duration/2) return 1.f;
    double t=2.0*(duration-age)/duration;
    return float(t*t*(3.0-2.0*t));
}
float strength(const Mark& m, unsigned now) {
    return m.time ? remainingSnowMark(now-m.time,markLife(m)) : 0.f;
}

// Mark only the affected cells for remeshing.
void touch(float x,float y,float ex,float ey,unsigned now,bool foot=false) {
    ++stamps;
    unsigned ageNow=now;
    for (int tx=int(std::ceil((x-ex)/8))*8-8;tx<=x+ex;tx+=8)
    for (int ty=int(std::ceil((y-ey)/8))*8-8;ty<=y+ey;ty+=8) {
        if (localStamp) localTrail(tx,ty)={tx,ty,now};
        else remoteTrails[(tx>>3)&127][(ty>>3)&127]={tx,ty,now};
        int id=tileSlot(tx,ty);
        if (!id || size_t(id)>tiles.size()) continue;
        auto& tile=tiles[id-1];
        if (tile.x!=tx || tile.y!=ty) continue;
        if (std::abs(tile.x+4.f-x)<=4.f+ex && std::abs(tile.y+4.f-y)<=4.f+ey) {
            // Repeated contacts must not restart the wait for the first unbuilt stamp.
            if (!localStamp && !tile.remotePending) tile.remotePending=now;
            tile.dirty=now;
            tile.touched=true;
            tile.cleanAt=0;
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

float trackSink(float depth) {
    return std::min(.55f,depth*(.30f+.39f*saturate((depth-.50f)/.12f)));
}
float trackProfile(float radius) {
    float t=saturate((1.3f-radius)/1.05f);
    return t*t*(3.f-2.f*t);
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
        float profile=trackProfile(radius);
        float push=std::max(old*m.pressure(),profile*((tire || trench) ? 1.f : .60f));
        float rim=std::max(old*m.rim(),saturate(1.f-std::abs(radius-1.2f)*3.f));
        // A weak crossing must neither renew nor erase another driver's deeper groove.
        const bool previousWins=old*m.pressure()>profile*((tire || trench)?1.f:.60f);
        if (previousWins && m.remote()!=(!localStamp)) continue;
        m=Mark::make(z,push,rim*(1.f-push),ageNow,!tire && !trench,!localStamp);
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
        float profile=trackProfile(radius);
        float push=std::max(old*m.pressure(),profile*.75f);
        float rim=std::max(old*m.rim(),saturate(1.f-std::abs(radius-1.2f)*3.f));
        m=Mark::make(z,push,rim*(1.f-push),now,true);
    }
}

// Evaluate both ends of a mesh update together. A fresh crossing can win
// over an older mark at either end of the interval.
struct PressurePair {
    float current=0, next=0;
};
PressurePair compression(const Mark& m,float z,unsigned now,unsigned& oldest,unsigned span) {
    if (std::abs(m.height()-z)>=.5f) return {};
    unsigned age=now-m.time;
    const unsigned duration=markLife(m);
    if (!m.time || age>=duration) return {};
    oldest=std::max(oldest,age);
    float amount=m.pressure()-.09f*m.rim();
    if (age+span<=duration/2) return {amount,amount};
    return {remainingSnowMark(age,duration)*amount,remainingSnowMark(age+span,duration)*amount};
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

void drawSoftBatch(RwIm3DVertex* drops,int nv,RwImVertexIndex* indices,int ni) {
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
    drawSoftBatch(drops,nv,indices,ni);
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
    float sink=trackSink(depth);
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
            if (weight>=old*m.pressure()) m=Mark::make(z,weight,0.f,age,false,!localStamp);
        }
}

constexpr bool singleTrack(eVehicleType type) {
    return type==VEHICLE_BIKE || type==VEHICLE_BMX;
}

constexpr bool roadVehicle(eVehicleType type) {
    return singleTrack(type) || type==VEHICLE_AUTOMOBILE || type==VEHICLE_QUAD || type==VEHICLE_MTRUCK;
}

struct DoorSweep {
    float side,x,y,length,angle;
};
DoorSweep doorSweep(CAutomobile* car,int d,float ratio,float width,float axle) {
    const int nodes[]={CAR_DOOR_LF,CAR_DOOR_RF,CAR_DOOR_LR,CAR_DOOR_RR};
    float side=(d%2)?1.f:-1.f;
    float x=side*width*1.18f,y=axle*(d<2?.55f:-.45f);
    if(auto* node=car->m_aCarNodes[nodes[d]]) {
        auto delta=RwFrameGetLTM(node)->pos;
        auto p=car->GetPosition();
        auto project=[&](CVector axis){return (delta.x-p.x)*axis.x+(delta.y-p.y)*axis.y+(delta.z-p.z)*axis.z;};
        float u=project(car->GetRight()),v=project(car->GetForward());
        if(side*u>.35f && side*u<1.9f && std::abs(v)<2.5f) {x=u;y=v;}
    }
    return {side,x,y,d<2?1.35f:1.05f,ratio*1.15f};
}
// Only local tracks emit powder. A bounded ring shares one untextured alpha pass.
struct Spray {
    float x,y,z,vx,vy,vz,r;
    unsigned born,life;
    bool foot=false,wall=false;
};
constexpr int SprayCount=48;
struct SprayTest {
    int phase=0;
    Clock::time_point start{};
    unsigned frames[2]{}, visible=0;
    double ms[2]{};
    bool enabled() const { return phase!=2 && phase!=3; }
} sprayTest;
unsigned sprayFrames=0,sprayDraws=0,sprayParticles=0;
double sprayDrawMs=0;
Spray spray[SprayCount]{};
unsigned sprayLast=0;
void kickSnow(float x,float y,float z,float depth,float dx,float dy,float side,
              float speed,bool tire,unsigned now) {
    if(!snowSpray || depth<.025f || speed<(tire?2.f:.45f)) return;
    static unsigned seed=98763,slot=0;
    auto rand01=[](){seed=1664525u*seed+1013904223u; return (seed>>8)/16777216.f;};
    if(!tire && depth>.5001f) {
        // Shed powder from several heights along the stamped slope into the trench.
        float sink=trackSink(depth);
        for(int i=0;i<4;++i) {
            float across=.185f+.033f*i+.018f*rand01();
            float behind=.045f*i+.024f*rand01();
            float inward=-side*(.35f+.32f*rand01());
            float back=.12f+.25f*rand01();
            float h=z-sink*trackProfile(across/.28f)+.027f;
            float radius=i==3?.021f:.054f+.029f*rand01();
            spray[slot++%SprayCount]={x+dx*side*across+dy*behind,y+dy*side*across-dx*behind,h,
                dx*inward+dy*back,dy*inward-dx*back,.12f+.25f*rand01(),
                radius,now,unsigned(185+90*rand01()),false,true};
        }
        sprayLast=now;
        return;
    }
    float force=saturate(depth*3.5f);
    if(!tire) {
        // A short, dense curl at the outside of the boot and a softer trailing veil.
        const float strength=(.45f+.55f*force)*(.8f+.2f*saturate(speed/4.f));
        for(int i=0;i<2;++i) {
            float out=side*(i?.035f:.093f);
            float behind=i?.105f:.012f;
            float drift=side*(i?.17f:.49f)*strength;
            float back=(i?.52f:.19f)*strength;
            spray[slot++%SprayCount]={x+dx*out+dy*behind,y+dy*out-dx*behind,z+.023f,
                dx*drift+dy*back,dy*drift-dx*back,0.f,
                (i?.133f:.107f)*strength,now,unsigned((i?320:240)+rand01()*35),true};
        }
        sprayLast=now;
        return;
    }
    // Four wheels x three particles x four overlapping bursts fit the ring.
    force*=.45f+.55f*saturate(speed/16.f);
    int count=force>.5f?3:2;
    for(int i=0;i<count;++i) {
        float sign=side==0 ? (rand01()<.5f?-1.f:1.f) : side;
        float lateral=sign*(.22f+rand01()*(.45f+force));
        float back=(.18f+rand01())*(1.2f+force*2.f);
        float offset=sign*.15f;
        float vz=.65f+(.65f+1.6f*force)*rand01();
        float radius=i==0 ? .048f+.055f*force : .009f+.025f*rand01();
        spray[slot++%SprayCount]={x+dy*offset,y-dx*offset,z+.003f,
            dy*lateral-dx*back,-dx*lateral-dy*back,vz,
            radius,now,unsigned(std::min(320.f,200.f*vz))};
    }
    sprayLast=now;
}

void imprint(Walker& state,CEntity* actor, CVehicle* car, const CVector& p, unsigned now, bool remote=false) {
    auto& lastActor=state.lastActor;
    auto& last=state.last;

    auto& previous=state.previous;
    float dx=p.x-last.x, dy=p.y-last.y;
    float distance=std::sqrt(dx*dx+dy*dy);
    auto& g=sample(int(std::round(p.x*2)),int(std::round(p.y*2)),p.z,now);
    float lift=0,depth=snowDepth(p.x,p.y,g.z,g.depth,&lift);
    const bool sprayHere=localStamp && snowSpray && sprayTest.enabled() && lastActor==actor && distance>.003f &&
        distance<3.f && now-previous>0 && now-previous<200;
    float speed=0;
    if(sprayHere) {
        const auto& velocity=car ? car->m_vecMoveSpeed : static_cast<CPed*>(actor)->m_vecMoveSpeed;
        speed=50.f*std::sqrt(velocity.x*velocity.x+velocity.y*velocity.y);
    }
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
            float wheelLift=0;
            float wheelDepth=valid ? snowDepth(wheel.x,wheel.y,wheel.z,road,&wheelLift) : 0.f;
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
            if(sprayHere && state.down[i] && dist>.025f && dist<3.f && speed>1.4f) {
                static unsigned emitted[4]{};
                if(now-emitted[i]>=unsigned(100-20*saturate(speed/18.f))) {
                    emitted[i]=now;
                    float out=side==0?0.f:(side>0?1.f:-1.f);
                    if(dx*forward.x+dy*forward.y<0) out=-out;
                    kickSnow(wheel.x,wheel.y,wheel.z+wheelLift+wheelDepth-trackSink(wheelDepth)*trackProfile(.15f/.22f)*saturate((wheelDepth-.62f)/.35f),
                        wheelDepth,dx/distance,dy/distance,out,speed,true,now);
                }
            }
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
                    auto swing=doorSweep(autoCar,d,ratio,width,axle);
                    for (float len : {.35f, .70f, 1.05f, 1.35f}) {
                        if (d>=2 && len>1.05f) continue;
                        float lx=swing.x+swing.side*len*std::sin(swing.angle);
                        float ly=swing.y-len*std::cos(swing.angle);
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
        static float stride=0,footSide=1;
        if(localStamp) {
            if(!continuous) stride=0;
            else if(sprayHere && (stride+=distance)>.62f) {
                stride=0; footSide=-footSide;
                kickSnow(p.x,p.y,g.z+lift+depth,depth,dy/distance,-dx/distance,footSide,speed,false,now);
            }
        }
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
                static unsigned stepAt[2]{};
                if(sprayHere && now-stepAt[i]>=170) {
                    stepAt[i]=now;
                    kickSnow(b.x,b.y,g.z+lift+depth,depth,right.x,right.y,i?1.f:-1.f,speed,false,now);
                }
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
        if (dx*dx+dy*dy>RemoteFootRange*RemoteFootRange || snowDepth(pos.x,pos.y,pos.z,1.f)<=0) continue;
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
    // Keep nearby vehicles on the original schedule even in busy traffic.
    static int cursors[2]{};
    auto visit=[&](int& cursor,int budget,bool distant) {
        for (int n=0;n<pool->m_nSize && budget>0;++n) {
            int i=cursor%pool->m_nSize;
            cursor=i+1;
            auto* car=pool->GetAt(i);
            if (!car || car==localCar || !car->m_matrix || !car->m_pRwObject ||
                car->m_nAreaCode || !roadVehicle(car->m_nVehicleSubClass) ||
                !car->bIsVisible || !car->m_pDriver) {
                if (car) vehicles[i].lastActor=nullptr;
                continue;
            }
            auto p=car->GetPosition();
            float dx=p.x-origin.x,dy=p.y-origin.y;
            float d2=dx*dx+dy*dy;
            if (d2>RemoteCarRange*RemoteCarRange || (d2>44.f*44.f)!=distant) continue;
            bool nearby=false;
            for (auto& z:zones)
                if (std::abs(p.x-z.x)<z.rx*1.14f+4 && std::abs(p.y-z.y)<z.ry*1.14f+4 &&
                    std::abs(p.z-z.referenceAt(p.x,p.y))<3) { nearby=true; break; }
            if (!nearby) continue;
            auto& state=vehicles[i];
            int handle=pool->GetRef(car);
            if (handle!=state.handle) { state=Walker{}; state.handle=handle; }
            // Observe driven vehicles only while visible. Keep genuine prints
            // when the camera turns, but never bridge a gap in observations.
            if (!car->IsVisible()) { state.lastActor=nullptr; continue; }
            unsigned elapsed=now-state.previous;
            float mx=p.x-state.last.x,my=p.y-state.last.y;
            float move2=mx*mx+my*my;
            const auto& velocity=car->m_vecMoveSpeed;
            float speed2=velocity.x*velocity.x+velocity.y*velocity.y;
            float limit=std::min(5.f,.55f+.085f*elapsed*std::sqrt(speed2));
            bool seed=state.lastActor!=car || elapsed>=250;
            bool jump=!seed && (move2>limit*limit || std::abs(p.z-state.last.z)>1.25f);
            if (seed || jump || speed2<.000064f) {
                if (jump) ++perf.remoteJumps;
                if (seed) ++perf.remoteSeeds;
                state.lastActor=car;
                state.last=p;
                state.previous=now;
                for (auto& down:state.down) down=false;
                state.packedAt=0;
                continue;
            }
            if (move2<.0004f) continue;
            unsigned before=stamps;
            imprint(state,car,car,p,now,true);
            remoteStamps+=stamps-before;
            --budget;
        }
    };
    auto start=Clock::now();
    visit(cursors[0],6,false);
    perf.nearCarMs+=elapsedMs(start);
    unsigned before=stamps;
    start=Clock::now();
    visit(cursors[1],4,true);
    perf.farCarMs+=elapsedMs(start);
    perf.farMarks+=stamps-before;
}

// Sample the upper envelope of rendered triangles once per parked car.
// Collision bounds include accessories and cannot describe the body panels.
constexpr int CW=39, CH=89;
constexpr int TrimScale=9, TrimWidth=(CW-1)*TrimScale+1;
constexpr int TrimLimit=CH*2*8;
constexpr int DriftW=39, DriftH=65;
struct DoorCut {
    unsigned when=0;
    float amount=0;
    float remaining(unsigned now) const {
        return amount*saturate((now-when)/180.f)*saturate((30000.f-(now-when))/24000.f);
    }
    void clear(float value,unsigned now) {
        if(value<=0) return;
        if(now-when<500 && amount>0) {
            amount=std::max(value,amount);
            if(now-when>180) when=now-180;
        } else {
            float old=remaining(now);
            amount=std::max(value,old);
            when=now-unsigned(180.f*old/amount);
        }
    }
};
struct CarSurface {
    float doors[4]{};
    unsigned doorTick[4]{};
    struct Drift {float x,y,z,shade; int contact; DoorCut cut{};};
    std::vector<Drift> drift;
    float baseZ=0;
    int panelIndices=0;
    struct Ledge {float x,y,z,weight,opacity=1.f; DoorCut cut{};};
    std::vector<Ledge> ledges;
    struct Sample {float z=-100.f, slope=0;};
    std::vector<Sample> scan;
    RwMatrix inverse{};
    float x0,y0,step;
    struct Point {
        float z=-100.f, slope=0, edge=0, grain=0;
        float offsetX=0,offsetY=0,offsetZ=0;
        float dent=0;
        unsigned pressed=0;
    };
    unsigned footSample=0;
    Point points[CW*CH]{};
    std::vector<RwImVertexIndex> indices;
    int budget=120000;
};
RpAtomic* sampleCarPanel(RpAtomic* a,void* context) {
    auto& m=*static_cast<CarSurface*>(context);
    auto* g=a->geometry;
    if (!(RpAtomicGetFlags(a)&rpATOMICRENDER) || !g || !g->triangles || !g->morphTarget ||
        !g->morphTarget->verts || !RpAtomicGetFrame(a) || g->numVertices<=0 ||
        g->numVertices>65536 || g->numTriangles<=0 || g->numTriangles>m.budget) return a;
    m.budget-=g->numTriangles;
    RwMatrix rel{};
    RwMatrixMultiply(&rel,RwFrameGetLTM(RpAtomicGetFrame(a)),&m.inverse);
    static std::vector<RwV3d> v;
    v.resize(g->numVertices);
    RwV3dTransformPoints(v.data(),g->morphTarget->verts,g->numVertices,&rel);
    for(int i=0;i<g->numTriangles;++i) {
        auto& t=g->triangles[i];
        if(t.vertIndex[0]>=v.size() || t.vertIndex[1]>=v.size() || t.vertIndex[2]>=v.size()) continue;
        auto p=v[t.vertIndex[0]],b=v[t.vertIndex[1]],c=v[t.vertIndex[2]];
        float bx=b.x-p.x,by=b.y-p.y,bz=b.z-p.z,cx=c.x-p.x,cy=c.y-p.y,cz=c.z-p.z;
        float det=bx*cy-by*cx;
        if(!(std::abs(det)>1e-7f && std::abs(det)<100.f)) continue;
        float sx=(bz*cy-cz*by)/det,sy=(cz*bx-bz*cx)/det;
        float slope=saturate(1.25f-2.9f*(sx*sx+sy*sy));
        if(t.matIndex>=0 && t.matIndex<g->matList.numMaterials) {
            auto* mat=g->matList.materials[t.matIndex];
            if(mat && mat->color.alpha<235) slope=0;
            // Tinted glass can be opaque. Only exclude the actual material.
            if(slope>0 && mat && mat->texture) {
                char name[33]={};
                memcpy(name,mat->texture->name,32);
                _strlwr_s(name,sizeof(name));
                if(strstr(name,"glass") || strstr(name,"windscreen") ||
                   strstr(name,"windshield") || strstr(name,"window")) slope=0;
            }
        }
        float dxStep=m.step/TrimScale;
        int x0=std::max(0,int(std::ceil((std::min({p.x,b.x,c.x})-m.x0)/dxStep)));
        int x1=std::min(TrimWidth-1,int((std::max({p.x,b.x,c.x})-m.x0)/dxStep));
        int y0=std::max(0,int(std::ceil((std::min({p.y,b.y,c.y})-m.y0)/m.step)));
        int y1=std::min(CH-1,int((std::max({p.y,b.y,c.y})-m.y0)/m.step));
        for(int y=y0;y<=y1;++y) for(int x=x0;x<=x1;++x) {
            float dx=m.x0+x*dxStep-p.x,dy=m.y0+y*m.step-p.y;
            float u=(dx*cy-dy*cx)/det,w=(dy*bx-dx*by)/det;
            if(u<-.0001f || w<-.0001f || u+w>1.0001f) continue;
            float z=p.z+u*bz+w*cz;
            auto& q=m.scan[y*TrimWidth+x];
            if(z>q.z && z<3.f) {q.z=z;q.slope=slope;}
        }
    }
    return a;
}
void shapeCarSnow(CarSurface& m,CVehicle* car,const CBox& box) {
    auto& lo=box.m_vecMin;
    auto& hi=box.m_vecMax;
    m.step=std::max((hi.x-lo.x)/(CW-3),(hi.y-lo.y)/(CH-3));
    m.x0=(lo.x+hi.x-(CW-1)*m.step)*.5f;
    m.y0=(lo.y+hi.y-(CH-1)*m.step)*.5f;
    RwMatrixInvert(&m.inverse,RwFrameGetLTM(RpClumpGetFrame(car->m_pRwClump)));
    m.scan.resize(TrimWidth*CH);
    RpClumpForAllAtomics(car->m_pRwClump,sampleCarPanel,&m);
    for(int y=0;y<CH;++y) for(int x=0;x<CW;++x) {
        auto& sample=m.scan[y*TrimWidth+x*TrimScale];
        auto& q=m.points[y*CW+x];
        q.z=sample.z; q.slope=sample.slope;
    }
    // Keep only narrow exposed shelves beside the cabin. Join consecutive
    // cross sections only when the sill continues at the same height.
    for(int side:{-1,1}) {
        int prev=-1;
        for(int y=1;y<CH-1;++y) {
            auto* row=&m.scan[y*TrimWidth];
            const float step=m.step/TrimScale;
            int x=side<0?0:TrimWidth-1;
            const int mid=TrimWidth/2;
            while(std::abs(x-mid)>TrimScale*10 && (row[x].slope<.09f ||
                  row[x].z<lo.z+.35f*(hi.z-lo.z))) x-=side;
            if(std::abs(x-mid)<=TrimScale*10 || row[x].z>lo.z+.81f*(hi.z-lo.z)) {prev=-1;continue;}
            int end=x;
            while(end!=mid && row[end-side].slope>.08f &&
                  std::abs(row[end-side].z-row[end].z)<step*.7f) end-=side;
            int span=std::abs(end-x);
            if(span>TrimScale*3 || end==mid ||
               row[end-side].z<row[end].z-.015f) {prev=-1;continue;}
            int base=int(m.ledges.size());
            // Follow the shoulder out to the door skin. On vertical panels
            // the top-down scan ends at the silhouette, so hold its last X.
            float drop=.054f+.009f*std::sin(y*.43f)+.006f*std::cos(y*.91f);
            for(float t:{1.f,.67f,.32f}) {
                float z=row[x].z-drop*t;
                int outer=x;
                while(outer+side>=0 && outer+side<TrimWidth &&
                      std::abs(outer+side-x)*step<.09f &&
                      row[outer+side].z>=z && row[outer+side].z<=row[x].z+.01f)
                    outer+=side;
                float px=m.x0+outer*step+side*(step+.002f);
                m.ledges.push_back({px,m.y0+y*m.step,z,0.f,1.f-t*t});
            }
            // Round the cap over the sampled sill, with a small outer lip.
            const float width=span*step;
            const float peak=std::min(.022f,.004f+width*.32f);
            for(int j=0;j<5;++j) {
                float t=j*.25f;
                float s=t*span;
                int at=x-side*int(s);
                float z=row[at].z;
                if(at!=end) z+=(row[at-side].z-z)*(s-int(s));
                float px=m.x0+(x+(end-x)*t)*step+side*(step+.002f)*(1.f-t);
                z-=.006f*t*t;
                float profile=4.f*t*(1.f-t);
                m.ledges.push_back({px,m.y0+y*m.step,z,peak*profile});
            }
            if(prev>=0 && std::abs(m.ledges[prev+5].x-m.ledges[base+5].x)<m.step*.85f &&
               std::abs(m.ledges[prev+5].z-m.ledges[base+5].z)<m.step*.65f) {
                for(int j=0;j<7;++j) for(int k:{prev+j,base+j,prev+j+1,prev+j+1,base+j,base+j+1})
                    m.indices.push_back(RwImVertexIndex(CW*CH+k));
            }
            prev=base;
        }
    }
    std::vector<CarSurface::Sample>().swap(m.scan);
    auto valid=[&](int k){return m.points[k].z>lo.z+.39f*(hi.z-lo.z) && m.points[k].slope>.08f;};
    for(int y=1;y<CH-1;++y) for(int x=1;x<CW-1;++x) {
        int k=y*CW+x;
        if(!valid(k)) continue;
        auto& q=m.points[k];
        q.edge=1;
        for(int d:{-1,1,-CW,CW,-CW-1,-CW+1,CW-1,CW+1})
            if(!valid(k+d) || std::abs(q.z-m.points[k+d].z)>m.step*.85f) q.edge=.055f;
        q.grain=.5f+.25f*std::sin(x*.48f+y*.34f)+.25f*std::cos(y*.71f-x*.26f);
    }
    for(int pass=0;pass<4;++pass) for(int i=CW+1;i<CW*(CH-1)-1;++i) {
        int k=(pass&1)?CW*CH-1-i:i;
        auto& q=m.points[k];
        for(int d:{-1,1,-CW,CW}) q.edge=std::min(q.edge,m.points[k+d].edge+.26f);
    }
    // Shared triangle edges cancel, leaving only the actual snow outline.
    constexpr int dirs[]={-CW-1,-CW,-CW+1,-1,1,CW-1,CW,CW+1};
    std::vector<unsigned char> border(CW*CH);
    auto toggleEdge=[&](int a,int b){
        for(int i=0;i<8;++i) if(b-a==dirs[i]) {
            border[a]^=1u<<i;
            border[b]^=1u<<(7-i);
            break;
        }
    };
    auto tri=[&](int a,int b,int c){
        auto* p=m.points;
        if(!valid(a)||!valid(b)||!valid(c) || std::max({p[a].z,p[b].z,p[c].z})-
            std::min({p[a].z,p[b].z,p[c].z})>m.step*.94f) return;
        toggleEdge(a,b);toggleEdge(b,c);toggleEdge(c,a);
        for(int k:{a,b,c}) m.indices.push_back(RwImVertexIndex(k));
    };
    for(int y=1;y<CH-2;++y) for(int x=1;x<CW-2;++x) {
        int k=y*CW+x;
        // Keep the remaining triangle whichever corner is glass.
        if(!valid(k+1) || !valid(k+CW)) {
            tri(k,k+1,k+CW+1);tri(k,k+CW+1,k+CW);
        } else {
            tri(k,k+1,k+CW);tri(k+1,k+CW+1,k+CW);
        }
    }
    // Relax along the contour only. Bound the displacement to keep narrow
    // pillars intact and preserve the original grid for foot contacts.
    struct Rim {int k,a,b; float x,y,z;};
    std::vector<Rim> rim;
    for(int k=0;k<CW*CH;++k) if(border[k]) {
        int n=0,adj[8];
        for(int i=0;i<8;++i) if(border[k]&(1u<<i)) adj[n++]=k+dirs[i];
        if(n==2) rim.push_back({k,adj[0],adj[1],0,0,0});
    }
    for(int pass=0;pass<4;++pass) {
        for(auto& r:rim) {
            auto& p=m.points[r.k];
            auto& a=m.points[r.a];
            auto& b=m.points[r.b];
            float dx=(r.a%CW+r.b%CW-2*(r.k%CW))*m.step+a.offsetX+b.offsetX;
            float dy=(r.a/CW+r.b/CW-2*(r.k/CW))*m.step+a.offsetY+b.offsetY;
            r.x=.4f*p.offsetX+.3f*dx;
            r.y=.4f*p.offsetY+.3f*dy;
            r.z=.4f*p.offsetZ+.3f*(a.z+b.z-2*p.z+a.offsetZ+b.offsetZ);
            float scale=.44f*m.step/std::max(.44f*m.step,std::abs(r.x)+std::abs(r.y));
            r.x*=scale;r.y*=scale;
            r.z=std::clamp(r.z*scale,-.012f,.004f);
        }
        for(auto& r:rim) {
            auto& p=m.points[r.k];
            p.offsetX=r.x;p.offsetY=r.y;p.offsetZ=r.z;
        }
    }
    m.panelIndices=int(m.indices.size());
    if(carSnowMax<=.45f || !m.panelIndices) return;
    // Spread the sampled car silhouette into a bank with sloping sides.
    // Cache the final envelope once. Only the snow line moves per frame.
    m.baseZ=lo.z-.32f;
    float dx=(hi.x-lo.x+3.6f)/(DriftW-1),dy=(hi.y-lo.y+3.6f)/(DriftH-1);
    for(int y=0;y<DriftH;++y) for(int x=0;x<DriftW;++x)
        m.drift.push_back({lo.x-1.8f+x*dx,lo.y-1.8f+y*dy,m.baseZ,1.f,-1});
    for(int k=0;k<CW*CH;++k) {
        auto& p=m.points[k];
        if(p.z<=lo.z || p.z>hi.z+.45f) continue;
        int x=int(std::round((m.x0+k%CW*m.step-lo.x+1.8f)/dx));
        int y=int(std::round((m.y0+k/CW*m.step-lo.y+1.8f)/dy));
        if(x<1 || x>=DriftW-1 || y<1 || y>=DriftH-1) continue;
        auto& d=m.drift[y*DriftW+x];
        float target=std::max(lo.z+1.42f,p.z+.68f);
        if(target>d.z) {d.z=target;d.contact=k;}
    }
    float diagonal=std::hypot(dx,dy);
    for(int sign:{1,-1}) for(int j=1;j<DriftH-1;++j) for(int i=1;i<DriftW-1;++i) {
        int k=j*DriftW+i;
        if(sign<0) k=DriftW*DriftH-1-k;
        auto& d=m.drift[k];
        for(int off:{1,DriftW,DriftW-1,DriftW+1}) {
            float h=m.drift[k-sign*off].z-1.65f*(off==1?dx:off==DriftW?dy:diagonal);
            if(h>d.z) {d.z=h;d.contact=-1;}
        }
    }
    // Soften the coarse drift where it crosses the sloped glass.
    std::vector<float> smooth(m.drift.size());
    for(int pass=0;pass<2;++pass) {
        for(int y=1;y<DriftH-1;++y) for(int x=1;x<DriftW-1;++x) {
            int k=y*DriftW+x;
            smooth[k]=.5f*m.drift[k].z+.125f*(m.drift[k-1].z+m.drift[k+1].z+
                m.drift[k-DriftW].z+m.drift[k+DriftW].z);
        }
        for(int y=1;y<DriftH-1;++y) for(int x=1;x<DriftW-1;++x)
            m.drift[y*DriftW+x].z=smooth[y*DriftW+x];
    }
    const int base=CW*CH+int(m.ledges.size());
    for(int y=0;y<DriftH-1;++y) for(int x=0;x<DriftW-1;++x) {
        int k=y*DriftW+x;
        auto& d=m.drift[k];
        float slope=std::hypot((m.drift[k+1].z-d.z)/dx,(m.drift[k+DriftW].z-d.z)/dy);
        d.shade=1.f-.19f*saturate(slope*.6f)+.014f*std::sin(x*.81f+y*.52f);
        for(int a:{0,1,DriftW,1,DriftW+1,DriftW}) m.indices.push_back(RwImVertexIndex(base+k+a));
    }
}
float snowWarmth();
float snowDayLight(float hour) {
    float day=saturate(std::min(hour-5.f,21.f-hour)/3.f);
    // Leave room for the original game's bright daytime colour filter.
    return .34f+(shaders.module ? .66f : .34f)*day;
}
float snowAlbedo(float,float,float);
int drawSpray() {
    unsigned now=CTimer::m_snTimeInMilliseconds;
    if(!sprayLast || now-sprayLast>440 || !active || !snowEnabled || !snowSpray || CGame::currArea) return 0;
    auto* camera=RwCameraGetCurrentCamera();
    if(!camera || !RwCameraGetFrame(camera)) return 0;
    auto* view=RwFrameGetLTM(RwCameraGetFrame(camera));
    static RwIm3DVertex verts[SprayCount*7];
    static RwImVertexIndex indices[SprayCount*18];
    int nv=0,ni=0;
    float light=snowDayLight(CClock::ms_nGameClockHours+CClock::ms_nGameClockMinutes/60.f);
    float warmth=snowWarmth(),shade=light*snowAlbedo(light,.025f,0);
    int red=std::min(255,int((236+32*warmth)*shade));
    int green=std::min(255,int((239+12*warmth)*shade));
    int blue=std::min(255,int((243-24*warmth)*shade));
    constexpr float u[]={0,1,.5f,-.5f,-1,-.5f,.5f},v[]={0,0,.866f,.866f,0,-.866f,-.866f};
    // Keep fine snow lighter than the shaded track while respecting night lighting.
    int pearl=std::min(255,int(255*light*1.19f));
    for(const auto& q:spray) {
        unsigned age=now-q.born;
        if(age>=q.life) continue;
        float t=age*.001f,f=float(age)/q.life;
        float x=q.x+q.vx*t,y=q.y+q.vy*t,z=q.z+t*(q.vz-4.9f*t);
        float dx=x-view->pos.x,dy=y-view->pos.y,dz=z-view->pos.z;
        if(dx*dx+dy*dy+dz*dz>24*24) continue;
        bool mist=q.r>.04f;
        if(q.foot) z=q.z+.032f*(4.f*f*(1.f-f));
        float r=q.r*(mist?1+f:1),alpha=(mist?116.f:245.f)*(1-f*f);
        if(q.wall) {
            r=q.r*(.75f+.65f*f);
            alpha=(mist?124.f:175.f)*saturate(f*6.f)*(1.f-f)*(1.f-f*f);
        }
        if(q.foot) {
            r=q.r*(.70f+.94f*f);
            alpha=191.f*saturate(f*7.f)*(1.f-f*f*(3.f-2.f*f));
        }
        for(int j=0;j<7;++j) {
            auto* vert=&verts[nv+j];
            float a=r*u[j],b=r*v[j]*(q.foot?.58f:1.f);
            RwIm3DVertexSetPos(vert,x+a*view->right.x+b*view->up.x,
                y+a*view->right.y+b*view->up.y,z+a*view->right.z+b*view->up.z);
            if(q.foot) {
                RwIm3DVertexSetRGBA(vert,pearl,pearl,pearl,j==0?int(alpha):0);
            } else {
                RwIm3DVertexSetRGBA(vert,red,green,blue,int(j==0?alpha:(mist?0.f:alpha*.38f)));
            }
            if(j) {
                indices[ni++]=RwImVertexIndex(nv);
                indices[ni++]=RwImVertexIndex(nv+j);
                indices[ni++]=RwImVertexIndex(nv+1+j%6);
            }
        }
        nv+=7;
    }
    drawSoftBatch(verts,nv,indices,ni);
    return nv/7;
}

void sprayPass() {
    auto& test=sprayTest;
    ++sprayFrames;
    if(test.enabled() && sprayLast) {
        auto begin=Clock::now();
        int n=drawSpray();
        if(n) {
            ++sprayDraws;
            sprayParticles+=n;
            if(test.phase) ++test.visible;
        }
        sprayDrawMs+=elapsedMs(begin);
        if(CTimer::m_snTimeInMilliseconds-sprayLast>440) sprayLast=0;
    }
    if(!test.phase) return;
    if(!active || CGame::currArea) { test={}; return; }
    int mode=test.enabled()?1:0;
    ++test.frames[mode];
    double duration=elapsedMs(test.start);
    if(duration<5000) return;
    test.ms[mode]+=duration;
    if(++test.phase<=4) { test.start=Clock::now(); return; }
    double on=1000.*test.frames[1]/test.ms[1], off=1000.*test.frames[0]/test.ms[0];
    char msg[196];
    snprintf(msg,sizeof msg,"Snow spray ON %.1f FPS | OFF %.1f FPS | OFF-ON %+.1f FPS | visible %u/%u%s",
        on,off,off-on,test.visible,test.frames[1],test.visible<test.frames[1]/10?" (low activity)":"");
    if(auto* f=fopen(logPath.c_str(),"a")) { fprintf(f,"%s\n",msg); fclose(f); }
    SampUtils::AddChatMessage(msg);
    test={};
}

struct CarSnowState {
    int handle=-1,model=-1;
    CVector anchor{0,0,0},heading{0,1,0};
    unsigned sampled=0,parkedMs=0,shiftMs=0,shedMs=0;
    float amount=0;
    std::unique_ptr<CarSurface> mesh;
};
std::vector<CarSnowState> carSnowStates;
unsigned snowDepartures=0,snowUnloads=0,snowCorrections=0;
void shedDoorSnow(CarSurface& m,CAutomobile* car,unsigned now) {
    for(int d=0;d<4;++d) {
        float ratio=car->m_doors[d+2].GetAngleOpenRatio();
        if(!(ratio>.035f && ratio<=1.1f)) {m.doors[d]=0;continue;}
        if(std::abs(m.doors[d]-ratio)<.045f && now-m.doorTick[d]<300) continue;
        m.doors[d]=ratio;m.doorTick[d]=now;
        auto* col=car->GetColModel();
        if(!col) continue;
        auto swing=doorSweep(car,d,ratio,std::clamp(col->m_boundBox.m_vecMax.x*.8f,.14f,1.35f),
                             std::clamp(col->m_boundBox.m_vecMax.y*.63f,.55f,2.4f));
        float cs=std::cos(swing.angle),sn=std::sin(swing.angle);
        for(auto& l:m.ledges) {
            float along=swing.y-l.y;
            if(l.x*swing.side>0 && along>-.04f && along<swing.length)
                l.cut.clear(saturate(ratio*8.f),now);
        }
        for(auto& v:m.drift) {
            float x=(v.x-swing.x)*swing.side,y=swing.y-v.y;
            if(x<-.30f || y<-.22f || y>swing.length+.23f) continue;
            float outside=std::max({-x-.08f,-y,x*cs-y*sn,std::hypot(x,y)-swing.length});
            v.cut.clear(saturate((.21f-outside)/.18f)*saturate(ratio*8.f),now);
        }
    }
}
float carDent(const CarSurface::Point& q,unsigned now) {
    if(!q.dent || now-q.pressed>=lifetime) return 0.f;
    return q.dent*saturate(2.f-2.f*float(now-q.pressed)/lifetime);
}
void pressCarSnow(CarSurface& m,CVehicle* car,CPlayerPed* player,unsigned now,float amount) {
    if(player->bInVehicle || !player->bIsStanding || !player->m_pRwClump ||
       now-m.footSample<40) return;
    m.footSample=now;
    auto right=car->GetRight(),forward=car->GetForward(),up=car->GetUp();
    auto dot=[](const CVector& a,const CVector& b){return a.x*b.x+a.y*b.y+a.z*b.z;};
    auto facing=player->GetForward();
    float fx=dot(facing,right),fy=dot(facing,forward);
    int radius=int(std::ceil(.24f/m.step));
    for(int bone:{BONE_LEFTFOOT,BONE_RIGHTFOOT}) {
        auto foot=player->GetPosition();
        player->GetBonePosition(foot,bone,false);
        auto delta=foot-car->GetPosition();
        float x=dot(delta,right)+.055f*fx,y=dot(delta,forward)+.055f*fy,z=dot(delta,up)-.095f;
        int ix=int(std::round((x-m.x0)/m.step)),iy=int(std::round((y-m.y0)/m.step));
        if(ix<0 || ix>=CW || iy<0 || iy>=CH) continue;
        auto& center=m.points[iy*CW+ix];
        if(!center.edge || std::abs(z-center.z)>(player->m_pContactEntity==car?.29f:.13f)) continue;
        for(int j=std::max(0,iy-radius);j<=std::min(CH-1,iy+radius);++j)
        for(int i=std::max(0,ix-radius);i<=std::min(CW-1,ix+radius);++i) {
            auto& q=m.points[j*CW+i];
            if(!q.edge || std::abs(q.z-center.z)>.105f) continue;
            float dx=m.x0+i*m.step-x,dy=m.y0+j*m.step-y;
            float along=(dx*fx+dy*fy)/.205f,side=(dx*fy-dy*fx)/.115f;
            float weight=saturate((1.f-along*along-side*side)*1.6f);
            if(weight<=0) continue;
            q.dent=std::max(carDent(q,now),amount*.87f*weight);
            q.pressed=now;
        }
    }
}
void drawCarSnow() {
    auto* player=FindPlayerPed();
    auto* pool=CPools::ms_pVehiclePool;
    if(!configured || !active || !snowEnabled || !carSnowEnabled || !player || !player->m_matrix ||
       !pool || pool->m_nSize<=0 || CGame::currArea) {carSnowStates.clear();return;}
    if(!count) return;
    carSnowStates.resize(pool->m_nSize);
    const auto origin=player->GetPosition();
    unsigned now=CTimer::m_snTimeInMilliseconds;
    static unsigned builtFrame=~0u;
    static RwIm3DVertex verts[CW*CH+TrimLimit+DriftW*DriftH]{};
    unsigned drawn=0;
    for(int i=0;i<pool->m_nSize;++i) {
        auto* car=pool->GetAt(i);
        auto& state=carSnowStates[i];
        if(!car || car->m_nAreaCode || car->m_nVehicleSubClass!=VEHICLE_AUTOMOBILE || car->m_fHealth<=0) {
            if(state.amount>0) ++snowUnloads;
            if(state.handle!=-1) state={};
            continue;
        }
        if(!car->m_matrix || !car->m_pRwClump || car->m_pRwObject->type!=rpCLUMP ||
           !car->bIsVisible) continue;
        auto pos=car->GetPosition(),forward=car->GetForward();
        float dx=pos.x-origin.x,dy=pos.y-origin.y;
        float dist2=dx*dx+dy*dy;
        auto* automobile=static_cast<CAutomobile*>(car);
        if(dist2>64*64 || std::abs(pos.z-origin.z)>18 || car->GetUp().z<.82f ||
           std::abs(automobile->m_doors[0].m_fAngle)>.04f || std::abs(automobile->m_doors[1].m_fAngle)>.04f) {
            if(state.amount>0) ++snowUnloads;
            if(state.handle!=-1) state={};
            continue;
        }
        int handle=pool->GetRef(car);
        if(state.handle!=handle || state.model!=car->m_nModelIndex) {
            if(state.amount>0) ++snowUnloads;
            state={};state.handle=handle;state.model=car->m_nModelIndex;
            state.anchor=pos;state.heading=forward;state.sampled=now;
        }
        unsigned elapsed=std::min(250u,now-state.sampled);
        float dt=elapsed*.001f;
        state.sampled=now;
        // Confirm travel against a fixed anchor. A velocity packet or suspension
        // bounce alone should never remove the snow from a parked vehicle.
        float travel=std::hypot(pos.x-state.anchor.x,pos.y-state.anchor.y);
        float turn=std::hypot(forward.x-state.heading.x,forward.y-state.heading.y);
        bool shifted=travel>.15f || turn>.12f;
        if(!shifted && state.shiftMs && state.amount>0) ++snowCorrections;
        state.shiftMs=shifted?state.shiftMs+elapsed:0;
        bool moving=travel>.45f || turn>.30f || std::abs(pos.z-state.anchor.z)>.75f || state.shiftMs>=350;
        if(moving) {
            if(state.amount>0 && !state.shedMs) ++snowDepartures;
            state.anchor=pos;state.heading=forward;
            state.parkedMs=state.shiftMs=0;
            state.shedMs=1500;
        }
        if(state.shedMs) {
            state.shedMs-=std::min(state.shedMs,elapsed);
            state.amount=std::max(0.f,state.amount-dt*.72f);
        } else if(!shifted && dist2<42*42 && snowDepth(pos.x,pos.y,pos.z,road)>.035f) {
            if(state.parkedMs<carSnowDelayMs) state.parkedMs+=elapsed;
            else state.amount=std::min(1.f,state.amount+dt/(90.f+90.f*saturate((carSnowMax-.45f)/1.55f)));
        }
        // Pause outside the growth radius, retaining buildup across the fade zone.
        if(dist2>=48*48) {state.mesh.reset();continue;}
        if(state.amount<=0) {state.mesh.reset();continue;}
        if(drawn>=8 || !car->IsVisible()) continue;
        if(!state.mesh) {
            if(builtFrame==CTimer::m_FrameCounter) continue;
            auto* model=car->GetColModel();
            if(!model || !RpClumpGetFrame(car->m_pRwClump)) continue;
            auto& box=model->m_boundBox;
            float width=box.m_vecMax.x-box.m_vecMin.x,length=box.m_vecMax.y-box.m_vecMin.y;
            if(!(width>1.15f && width<3.5f && length>2.1f && length<8.f)) continue;
            builtFrame=CTimer::m_FrameCounter;
            state.mesh=std::make_unique<CarSurface>();
            shapeCarSnow(*state.mesh,car,box);
        }
        auto& m=*state.mesh;
        if(m.indices.empty()) continue;
        shedDoorSnow(m,automobile,now);
        if(dist2<25.f && !moving) pressCarSnow(m,car,player,now,state.amount);
        // Use the same render frame as the panel scan, including suspension offsets.
        auto* root=RpClumpGetFrame(car->m_pRwClump);
        if(!root) continue;
        const auto& frame=*RwFrameGetLTM(root);
        const auto& right=frame.right;
        const auto& up=frame.at;
        pos=CVector(frame.pos.x,frame.pos.y,frame.pos.z);
        forward=CVector(frame.up.x,frame.up.y,frame.up.z);
        float hour=CClock::ms_nGameClockHours+CClock::ms_nGameClockMinutes/60.f;
        float light=snowDayLight(hour);
        float warmth=snowWarmth(),fade=saturate((48.f-std::sqrt(dist2))/10.f);
        // Ease in the first fifth, matching both height and growth rate at the join.
        float start=saturate(state.amount*5.f);
        float settled=state.amount*start*start*(3.f-2.f*start);
        // Spread the first dusting over several seconds regardless of the depth preset.
        float dust=saturate(state.amount*(5.f+4.f*saturate((carSnowMax-.24f)/1.76f)));
        float depth=settled*carSnowMax;
        float bury=saturate((depth-.45f)/1.55f);
        for(int k=0;k<CW*CH;++k) {
            auto& q=m.points[k];
            if(q.edge<=0) continue;
            float x=m.x0+(k%CW)*m.step+q.offsetX,y=m.y0+(k/CW)*m.step+q.offsetY;
            float profile=q.edge*q.slope*(.84f+.16f*q.grain);
            float dent=std::min(state.amount,carDent(q,now));
            // Sink the perimeter into the panel so there is no open air under the cap.
            float z=q.z+q.offsetZ+(q.edge<=.055f ? -.006f : .002f+std::min(depth,.45f)*(1.f-dent/state.amount)*profile);
            auto* vert=&verts[k];
            RwIm3DVertexSetPos(vert,pos.x+right.x*x+forward.x*y+up.x*z,
                pos.y+right.y*x+forward.y*y+up.y*z,pos.z+right.z*x+forward.z*y+up.z*z);
            float shade=light*snowAlbedo(light,.025f*(q.grain-.5f),1-q.edge)*(.79f+.21f*profile);
            shade*=1.f-.36f*saturate(dent*carSnowMax/.12f);
            // Thickness tapers at the perimeter. Keep settled snow opaque even on slopes.
            float onset=.42f*(1.f-q.grain)+.14f*(1.f-profile);
            float opacity=saturate((dust-onset)/(1.f-onset));
            int alpha=int(255*fade*opacity*opacity*(3.f-2.f*opacity));
            RwIm3DVertexSetRGBA(vert,int((236+32*warmth)*shade),int((239+12*warmth)*shade),int((243-24*warmth)*shade),alpha);
        }
        int nv=CW*CH;
        for(auto& l:m.ledges) {
            auto* v=&verts[nv++];
            float shed=l.cut.remaining(now);
            float z=l.z+.001f+settled*std::min(l.weight,carSnowMax*.22f)-.15f*shed;
            RwIm3DVertexSetPos(v,pos.x+right.x*l.x+forward.x*l.y+up.x*z,
                pos.y+right.y*l.x+forward.y*l.y+up.y*z,pos.z+right.z*l.x+forward.z*l.y+up.z*z);
            bool crest=l.weight>.002f;
            float shade=light*snowAlbedo(light,0,0)*(crest?.98f:.79f);
            int alpha=int((crest?250:220)*fade*l.opacity*saturate(settled*4*l.opacity)*(1.f-shed));
            RwIm3DVertexSetRGBA(v,int((236+32*warmth)*shade),int((239+12*warmth)*shade),int((243-24*warmth)*shade),alpha);
        }
        if(bury>0) for(auto& d:m.drift) {
            auto* v=&verts[nv++];
            float dent=d.contact<0?0.f:carDent(m.points[d.contact],now);
            float z=m.baseZ+(d.z-m.baseZ)*bury*(1.f-d.cut.remaining(now))-.42f*dent*bury;
            RwIm3DVertexSetPos(v,pos.x+right.x*d.x+forward.x*d.y+up.x*z,
                pos.y+right.y*d.x+forward.y*d.y+up.y*z,pos.z+right.z*d.x+forward.z*d.y+up.z*z);
            float shade=light*snowAlbedo(light,0,0)*d.shade*(1.f-.28f*dent);
            RwIm3DVertexSetRGBA(v,int((236+32*warmth)*shade),int((239+12*warmth)*shade),int((243-24*warmth)*shade),int(255*fade*saturate(bury*6)));
        }
        const RwRenderState states[]={rwRENDERSTATETEXTURERASTER,rwRENDERSTATEZTESTENABLE,
            rwRENDERSTATEZWRITEENABLE,rwRENDERSTATEVERTEXALPHAENABLE,rwRENDERSTATESRCBLEND,
            rwRENDERSTATEDESTBLEND,rwRENDERSTATECULLMODE,rwRENDERSTATEALPHATESTFUNCTIONREF};
        const int values[]={0,1,1,1,rwBLENDSRCALPHA,rwBLENDINVSRCALPHA,rwCULLMODECULLNONE,1};
        void* saved[8]{};
        for(int k=0;k<8;++k){RwRenderStateGet(states[k],&saved[k]);RwRenderStateSet(states[k],reinterpret_cast<void*>(values[k]));}
        if(RwIm3DTransform(verts,nv,nullptr,rwIM3D_VERTEXXYZ|rwIM3D_VERTEXRGBA)) {
            RwIm3DRenderIndexedPrimitive(rwPRIMTYPETRILIST,m.indices.data(),bury>0?int(m.indices.size()):m.panelIndices);
            RwIm3DEnd();
        }
        for(int k=7;k>=0;--k) RwRenderStateSet(states[k],saved[k]);
        ++drawn;
    }
}

float blend(float a,float b,float t) { return a+(b-a)*t; }

unsigned stripSamples=0,stripFull=0,stripPartial=0;
std::map<std::array<int,3>,Survey> bundledSurveys;
unsigned surveyHits=0;
unsigned priorityPreviews=0;
unsigned priorityDetails=0;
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
            unsigned deformedTiles=0;
            for (const auto& t:tiles) {
                bytes+=t.vertices.capacity()*sizeof(RwIm3DVertex)+t.indices.capacity()*sizeof(RwImVertexIndex);
                if (t.deformed) ++deformedTiles;
            }
            for (const auto& kv:staticCache) if (kv.second)
                bytes+=kv.second->vertices.capacity()*sizeof(RwIm3DVertex)+kv.second->indices.capacity()*sizeof(RwImVertexIndex);
            unsigned pending=0,nearPending=0,partial=0,coarse=0,empty=0,roadLod=0;
            unsigned closePreviews=0,farPathTiles=0,nearPathTiles=0;
            auto* camera=RwCameraGetCurrentCamera();
            unsigned visibleLow=0,visibleGaps=0;
            float nearestLow=9999.f;
            unsigned waiting120=0,waiting200=0,missing200=0,interchangePreviews=0,unstarted=0;
            float closestPreview=9999.f;
            for (const auto& t:tiles) {
                float dx=t.x+4.f-focusX,dy=t.y+4.f-focusY;
                float d2=dx*dx+dy*dy;
                if (camera && d2<120.f*120.f && (t.roadPreview || !t.refreshed)) {
                    RwSphere bounds{{t.x+4.f,t.y+4.f,t.roadPreview?t.reference-1.f:focusZ},10.f};
                    if (RwCameraFrustumTestSphere(camera,&bounds)!=rwSPHEREOUTSIDE) {
                        if (t.roadPreview && t.hasMesh()) {
                            ++visibleLow;
                            nearestLow=std::min(nearestLow,std::sqrt(d2));
                        } else if (!t.refreshed) ++visibleGaps;
                    }
                }
                if (!t.refreshed && d2<200.f*200.f) {
                    ++waiting200;
                    if (d2<120.f*120.f) ++waiting120;
                    if (t.survey && !t.usable) ++missing200;
                    if (!t.survey && !t.legacyLV) ++unstarted;
                }
                if (t.roadPreview && t.y<864 && d2<200.f*200.f) ++interchangePreviews;
                if (t.hasPath) {
                    if (std::hypot(t.x+4.f-focusX,t.y+4.f-focusY)>60.f) ++farPathTiles;
                    else ++nearPathTiles;
                }
                if (t.roadPreview) {
                    ++roadLod;
                    float range=std::hypot(t.x+4-focusX,t.y+4-focusY);
                    closestPreview=std::min(closestPreview,range);
                    if (range<80.f) ++closePreviews;
                }
                if (t.coarse) ++coarse;
                if (t.refreshed && !t.hasMesh()) ++empty;
                if (t.usable && !t.checked) ++partial;
                if (t.refreshed) continue;
                ++pending;
                if (std::hypot(t.x+4-focusX,t.y+4-focusY)<48.f) ++nearPending;
            }
            fprintf(file,"zones=%u tiles=%u meshKB=%u pending=%u nearPending=%u partial=%u ",
                    unsigned(zones.size()),unsigned(tiles.size()),unsigned(bytes/1024),pending,nearPending,partial);
            fprintf(file,"coarse=%u empty=%u roadLod=%u xy=%.1f,%.1f closePreviews=%u closestPreview=%.1f farPathTiles=%u ",coarse,empty,roadLod,focusX,focusY,closePreviews,roadLod?closestPreview:-1.f,farPathTiles);
            fprintf(file,"groupedAvg=%.1f groupsAvg=%.1f ",perf.batched/frames,perf.groups/frames);
            fprintf(file,"filteredPeds=%d maskPass=%d api=%d world=%d lighting=%d sun=%.3f mask=%d common=%d ",filteredPeds,maskStatus,shaders.api,shaders.mode,shaders.ready,shaders.sun,shaders.mask,shaders.common);
            fprintf(file,"nearPathTiles=%u randomTracks=%d trackDiag=%d ",nearPathTiles,int(ambientTracks),int(trackDiag));
            fprintf(file,"frames=%u cells=%u submittedTrisAvg=%.0f callsAvg=%.1f builds=%u probes=%u buildMsTotal=%.2f updateMsAvg=%.3f updateMsMax=%.3f submitMsAvg=%.3f submitMsMax=%.3f ",
                perf.frames,activeCells,perf.tris/frames,perf.calls/frames,perf.builds,perf.probes,perf.buildMs,
                perf.update/frames,perf.worstUpdate,perf.submit/frames,perf.worstSubmit);
            fprintf(file,"fresh=%u refill=%u detail=%u other=%u ",perf.fresh,perf.refill,perf.detail,perf.other);
            fprintf(file,"walkMsAvg=%.4f nearCarMsAvg=%.4f farCarMsAvg=%.4f farMarks=%u farBuilds=%u farMeshMsAvg=%.4f deferredTileFrames=%u ",
                    perf.walkMs/frames,perf.nearCarMs/frames,perf.farCarMs/frames,perf.farMarks,
                    perf.farBuilds,perf.farMeshMs/frames,perf.deferred);
            fprintf(file,"remoteSeconds=%u carRange=%.0f footRange=%.0f ",remoteLifetime/1000,RemoteCarRange,RemoteFootRange);
            fprintf(file,"remoteLateTiles=%u remoteLateMaxMs=%u ",perf.remoteLateTiles,perf.remoteLateMax);
            fprintf(file,"remoteSeeds=%u remoteJumps=%u ",perf.remoteSeeds,perf.remoteJumps);
            fprintf(file,"remotePriority=%u remoteWaitMaxMs=%u ",perf.remotePriority,perf.remoteWaitMax);
            fprintf(file,"sprayDraws=%u/%u sprayAvgParticles=%.1f sprayDrawCpuMsPerFrame=%.4f ",
                sprayDraws,sprayFrames,double(sprayParticles)/std::max(1u,sprayDraws),sprayDrawMs/std::max(1u,sprayFrames));
            sprayFrames=sprayDraws=sprayParticles=0;
            sprayDrawMs=0;
            perf={};
            fprintf(file,"stripSamples=%u stripFull=%u stripPartial=%u ",stripSamples,stripFull,stripPartial);
            fprintf(file,"bundledTiles=%u bundledHits=%u ",unsigned(bundledSurveys.size()),surveyHits);
            fprintf(file,"priorityPreviews=%u unstarted200=%u ",priorityPreviews,unstarted);
            fprintf(file,"priorityDetails=%u camera=%d viewLow120=%u viewGap120=%u nearestViewLow=%.1f ",
                priorityDetails,camera?1:0,visibleLow,visibleGaps,visibleLow?nearestLow:-1.f);
            fprintf(file,"pending120=%u pending200=%u missing200=%u junctionLod200=%u ",
                waiting120,waiting200,missing200,interchangePreviews);
            fprintf(file,"scene=%u effects=%u paired=%u reused=%u extraBuilds=%u ",sceneCalls,effectsCalls,pairedCalls,reusedFrames,extraBuilds);
            fprintf(file,"staticCache=%u staticHits=%u workerBuilt=%u workerQMax=%u coldMiss=%u deformed=%u ",
                unsigned(staticCache.size()),staticCacheHits,staticWorkerBuilt,staticWorkerQueuedMax,unsigned(staticColdMiss.size()),deformedTiles);
            staticWorkerQueuedMax=0;
            fprintf(file,"carDepartures=%u carUnloads=%u carJitterIgnored=%u ",snowDepartures,snowUnloads,snowCorrections);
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

void invalidateStaticCache();
void invalidateBank(const Zone& z) {
    rescan=true;
    invalidateStaticCache();
    for (auto& t:tiles)
        if (std::abs(t.x+4.f-z.x)<z.rx*1.14f+5 && std::abs(t.y+4.f-z.y)<z.ry*1.14f+5) {
            t.staticMesh.reset();
            t.refreshed=0;
        }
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
static std::string spNotice;
static unsigned spNoticeUntil=0;
void notifySnow(const char* msg) {
    if (!msg || !*msg) return;
    SampUtils::AddChatMessage(msg);
    if (!GetModuleHandleA("samp.dll")) {
        spNotice=msg;
        spNoticeUntil=GetTickCount()+3500;
    }
}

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
    const bool isSamp=GetModuleHandleA("samp.dll")!=nullptr;
    CFont::PrintString(left+112*s,top+82*s,hint ? hint : (isSamp ? "Ready - /snowbank end 70" : "Ready - type SNOWBANK"));
}

bool showingPreview();
static unsigned guideUntil=0;
void drawBankEditor() {
    if (!GetModuleHandleA("samp.dll") && spNoticeUntil && int(spNoticeUntil-GetTickCount())>0 && !spNotice.empty()) {
        float w=float(RsGlobal.maximumWidth),h=float(RsGlobal.maximumHeight);
        float s=std::min(w/1280.f,h/800.f);
        float boxW=std::min(w-40.f*s, std::max(260.f*s, float(spNotice.size())*8.2f*s+32.f*s));
        float x=(w-boxW)*.5f, y=h-62.f*s;
        CSprite2d::DrawRect(CRect(x,y,x+boxW,y+32.f*s),CRGBA(11,11,18,236));
        CSprite2d::DrawRect(CRect(x,y,x+3.f*s,y+32.f*s),CRGBA(139,92,246,255));
        CFont::SetFontStyle(1);
        CFont::SetOrientation(ALIGN_CENTER);
        CFont::SetBackground(false,false);
        CFont::SetProportional(true);
        CFont::SetEdge(0);
        CFont::SetWrapx(w);
        CFont::SetScale(.26f*s,.62f*s);
        CFont::SetColor(CRGBA(232,232,240,255));
        CFont::PrintString(w*.5f,y+7.f*s,const_cast<char*>(spNotice.c_str()));
    } else if (spNoticeUntil && int(spNoticeUntil-GetTickCount())<=0) {
        spNoticeUntil=0;
    }
    if (guideUntil && int(guideUntil-GetTickCount())>0) {
        static const char* rows[][2]={
            {"add  /  add preview","Lock a green outline under you"},
            {"add 30","Save locked or current texture at 30 cm"},
            {"30","Cover current texture directly"},
            {"start  /  end 20","Mark opposite corners for a 20 cm patch"},
            {"10 20 30","Oval 10 x 20 m, 30 cm deep"},
            {"pick","Inspect model, texture and nearby banks"},
            {"pos","Print coordinates and log to SnowTrails.log"},
            {"edit [id]","Adjust nearest bank or selected ID"},
            {"edge 3 north","Move edge to you (north, south, east, west)"},
            {"cancel","Clear selection or discard edit"},
            {"undo  /  remove","Delete last bank / delete nearest bank"},
            {"cleartracks","Erase tracks on nearest bank"},
            {"shadows off | on | ps","Disable / 3D / Proper Shaders shadows"},
            {"perf","Run 20 second test, repeat to stop"},
            {"help","Toggle this guide"}
        };
        float w=float(RsGlobal.maximumWidth),h=float(RsGlobal.maximumHeight);
        float k=std::min(w/1280.f,h/800.f),x=w-610*k,y=h*.5f-238*k;
        CSprite2d::DrawRect(CRect(x,y,x+586*k,y+476*k),CRGBA(11,11,18,236));
        CSprite2d::DrawRect(CRect(x,y,x+3*k,y+476*k),CRGBA(255,97,110,255));
        CFont::SetFontStyle(1);
        CFont::SetOrientation(ALIGN_LEFT);
        CFont::SetBackground(false,false);
        CFont::SetProportional(true);
        CFont::SetEdge(0);
        CFont::SetWrapx(w);
        CFont::SetScale(.27f*k,.64f*k);
        CFont::SetColor(CRGBA(255,120,130,255));
        CFont::PrintString(x+18*k,y+10*k,"/snowbank    Append a command below    /snowbank to close");
        if (auto* ped=FindPlayerPed()) {
            auto pos=ped->GetPosition();
            char info[112];
            snprintf(info,sizeof info,"X %.2f    Y %.2f    Z %.2f       Banks %u / %u",pos.x,pos.y,pos.z,unsigned(zones.size()),unsigned(MaxZones));
            CFont::SetColor(CRGBA(255,255,255,255));
            CFont::PrintString(x+18*k,y+38*k,info);
        }
        float top=y+74*k;
        for (auto& row:rows) {
            CFont::SetColor(CRGBA(245,245,255,255));
            CFont::PrintString(x+18*k,top,row[0]);
            CFont::SetColor(CRGBA(192,195,212,255));
            CFont::PrintString(x+202*k,top,row[1]);
            top+=26*k;
        }
    } else guideUntil=0;
    if (showingPreview() && active && !CGame::currArea) {
        float w=float(RsGlobal.maximumWidth),h=float(RsGlobal.maximumHeight);
        float s=std::min(w/1280.f,h/800.f),x=w*.5f-238*s,y=h-88*s;
        CSprite2d::DrawRect(CRect(x,y,x+476*s,y+35*s),CRGBA(11,11,18,225));
        CSprite2d::DrawRect(CRect(x,y,x+3*s,y+35*s),CRGBA(16,230,164,255));
        CFont::SetFontStyle(1);
        CFont::SetOrientation(ALIGN_LEFT);
        CFont::SetBackground(false,false);
        CFont::SetProportional(true);
        CFont::SetEdge(0);
        CFont::SetWrapx(w);
        CFont::SetScale(.26f*s,.62f*s);
        CFont::SetColor(CRGBA(232,232,240,255));
        CFont::PrintString(x+12*s,y+7*s,"Locked    /snowbank add 30  -  Save    /snowbank cancel  -  Clear");
    }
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
    invalidateBank(zones[index]);
    zones.erase(zones.begin()+index);
    discardUnusedSurface(shape);
    rescan=true;
    return true;
}

std::string cachePath;
// Absolute millimetres on the half-metre lattice. Zero means unknown.
// Retain the soft-ground flag and reject surfaces on other levels.
unsigned short stripGrid[1793][321]{};
unsigned stripSample(int x,int y,int refMm) {
    if (!stripSamples || x<3968 || x>4288 || y<1856 || y>3648) return 0;
    unsigned v=stripGrid[y-1856][x-3968];
    int z=int(v&32767);
    return z>=6000 && z<=11000 && refMm-z>=-500 && refMm-z<=3500 ? v : 0;
}
unsigned short baseHeights[65][649]{};
unsigned short northHeights[36][403]{};
unsigned short eastHeights[200][31]{};
bool haveNorth=false,haveEast=false;
unsigned short bridgeHeights[171][41]{};
bool haveBridge=false;
unsigned short highway[80][920]{};
bool haveHighway=false;
unsigned short ramps[361][320]{};
bool haveRamps=false;
float highwayHeight(int x,int y,float ref) {
    if (!haveHighway || x<3635 || x>4554) return 0;
    float z=y>=1647 && y<=1726 ? highway[y-1647][x-3635]*.001f : 0;
    if (!z && haveRamps && x>=4235 && y>=1506 && y<=1866)
        z=ramps[y-1506][x-4235]*.001f;
    return z>=4.8f && z<=11.f && ref>=z-2.f && ref<=z+5.f ? z : 0;
}
bool bridgeSample(int x,int y) {
    return haveBridge && x>=3310 && x<=3350 && y>=-410 && y<=-240;
}
// Load height data from an optional external override file first, falling back
// to the LZNT1-compressed RCDATA resource embedded inside SnowTrails.asi.
bool loadHeightBlob(const std::string& diskPath,int resId,std::vector<unsigned char>& out,bool& fromDisk) {
    out.clear();
    fromDisk=false;
    if (auto* f=fopen(diskPath.c_str(),"rb")) {
        fseek(f,0,SEEK_END);
        long sz=ftell(f);
        if (sz>0 && sz<=16*1024*1024) {
            rewind(f);
            out.resize(size_t(sz));
            if (fread(out.data(),1,out.size(),f)==out.size()) {
                fclose(f);
                fromDisk=true;
                return true;
            }
            out.clear();
        }
        fclose(f);
    }
    auto mod=reinterpret_cast<HMODULE>(&__ImageBase);
    HRSRC res=FindResourceA(mod,MAKEINTRESOURCEA(resId),RT_RCDATA);
    if (!res) return false;
    DWORD sz=SizeofResource(mod,res);
    if (sz<=4) return false;
    HGLOBAL hg=LoadResource(mod,res);
    if (!hg) return false;
    const auto* ptr=static_cast<const unsigned char*>(LockResource(hg));
    if (!ptr) return false;
    unsigned rawSize=0;
    memcpy(&rawSize,ptr,4);
    if (!rawSize || rawSize>16u*1024u*1024u) return false;
    using RtlDecompressBufferFn=long(__stdcall*)(unsigned short,unsigned char*,unsigned long,const unsigned char*,unsigned long,unsigned long*);
    static auto decompress=reinterpret_cast<RtlDecompressBufferFn>(
        GetProcAddress(GetModuleHandleA("ntdll.dll"),"RtlDecompressBuffer"));
    if (!decompress) return false;
    out.resize(rawSize);
    unsigned long finalSize=0;
    if (decompress(2,out.data(),rawSize,ptr+4,sz-4,&finalSize)!=0 || finalSize!=rawSize) {
        out.clear();
        return false;
    }
    return true;
}
// Optional read-only measurements. Decode the packed rows independently
// of the runtime cache's hash slots, padding and eviction policy.
void loadBundledSurveys(const unsigned char* raw,size_t len) {
    if (len<12) return;
    unsigned header[3]{};
    memcpy(header,raw,12);
    if (memcmp(header,"STS1",4) || !header[1] || header[1]>8192) return;
    constexpr size_t stride=12+sizeof(Survey::h);
    const size_t dataLen=size_t(header[1])*stride;
    if (len!=12+dataLen) return;
    const unsigned char* data=raw+12;
    unsigned hash=2166136261u;
    for (size_t i=0;i<dataLen;++i) hash=(hash^data[i])*16777619u;
    if (hash!=header[2]) return;
    decltype(bundledSurveys) validated;
    for (size_t i=0;i<dataLen;i+=stride) {
        Survey s{};
        memcpy(&s,data+i,stride);
        if (s.x%8 || s.y%8) return;
        for (auto& row:s.h) for (auto v:row)
            if ((v&32767)<1000 || (v&32767)>11000) return;
        if (!validated.emplace(std::array<int,3>{s.x,s.y,s.level},s).second) return;
    }
    bundledSurveys.swap(validated);
}
void loadBase() {
    auto dir=iniPath.substr(0,iniPath.find_last_of("\\/")+1);
    cachePath=dir+"SnowTrails-v1.cache";
    std::vector<unsigned char> blob;
    int diskCount=0,resCount=0;
    bool fromDisk=false;
    auto countSrc=[&](bool ok) { if (ok) { if (fromDisk) ++diskCount; else ++resCount; } };
    if (loadHeightBlob(dir+"SA-surveys.height",101,blob,fromDisk)) {
        countSrc(true);
        loadBundledSurveys(blob.data(),blob.size());
    }
    if (loadHeightBlob(dir+"LV-strip.height",102,blob,fromDisk)) {
        countSrc(true);
        if (blob.size()==8+sizeof stripGrid) {
            unsigned header[2]{};
            memcpy(header,blob.data(),8);
            if (!memcmp(header,"LVS1",4)) {
                memcpy(stripGrid,blob.data()+8,sizeof stripGrid);
                unsigned hash=2166136261u,n=0;
                for (const auto& row:stripGrid) for (auto v:row) {
                    hash=(hash^v)*16777619u;
                    n+=v!=0;
                }
                if (hash==header[1]) stripSamples=n;
            }
        }
    }
    if (loadHeightBlob(dir+"LV-highway.height",103,blob,fromDisk)) {
        countSrc(true);
        if (blob.size()>=sizeof highway) {
            memcpy(highway,blob.data(),sizeof highway);
            haveHighway=true;
            if (blob.size()>=sizeof highway+sizeof ramps) {
                memcpy(ramps,blob.data()+sizeof highway,sizeof ramps);
                haveRamps=true;
            }
        }
    }
    if (loadHeightBlob(dir+"RC-12898.height",104,blob,fromDisk)) {
        countSrc(true);
        if (blob.size()>=sizeof bridgeHeights) {
            memcpy(bridgeHeights,blob.data(),sizeof bridgeHeights);
            haveBridge=true;
        }
    }
    if (loadHeightBlob(dir+"LV-8469.height",105,blob,fromDisk)) {
        countSrc(true);
        if (blob.size()>=sizeof northHeights) {
            memcpy(northHeights,blob.data(),sizeof northHeights);
            haveNorth=true;
            if (blob.size()>=sizeof northHeights+sizeof eastHeights) {
                memcpy(eastHeights,blob.data()+sizeof northHeights,sizeof eastHeights);
                haveEast=true;
            }
        }
    }
    if (loadHeightBlob(dir+"LV-grid.height",106,blob,fromDisk)) {
        countSrc(true);
        if (blob.size()>=sizeof baseHeights) {
            memcpy(baseHeights,blob.data(),sizeof baseHeights);
            haveLV=true;
        }
    }
    if (auto* f=fopen(logPath.c_str(),"a")) {
        fprintf(f,"heights: surveys=%zu strip=%u hwy=%d/%d bridge=%d north=%d/%d lv=%d (embedded=%d disk=%d)\n",
            bundledSurveys.size(),stripSamples,int(haveHighway),int(haveRamps),
            int(haveBridge),int(haveNorth),int(haveEast),int(haveLV),resCount,diskCount);
        fclose(f);
    }
}
// Never extend a measured slope by repeating its last row. Shared tile edges
// query exactly the same world coordinate, independent of bank ownership.
// Model 8469's wall starts at Y 902.944. The 903 sample lies inside
// the wall, so use the adjoining pavement plane instead of the wall cap.
bool lvWallSpan(float x) { return x>=1837.105f && x<=2017.405f; }
float terrainHeight(int x,int y,float reference) {
    if (float z=highwayHeight(x,y,reference)) return z;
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
    // The highway mesh supplies the full drawable grid. The outer halo is
    // optional here because verified road cells bypass the obstacle test.
    if (haveHighway && x>=1816 && x<=2272 && y>=824 && y<=856) {
        for (int j=0;j<=16;++j) for (int i=0;i<=16;++i)
            if (!highwayHeight(x*2+i,y*2+j,ref)) return false;
        return true;
    }
    if (!(haveBridge && x>=1656 && x<=1664 && y>=-204 && y<=-129) &&
        !(haveLV && x>=1816 && x<=2130 && y>=793 && y<=815) &&
        !(haveNorth && x>=1819 && x<=2009 && y>=865 && y<=872)) return false;
    for (int j=-2;j<=18;j++) for (int i=-2;i<=18;i++)
        if (!terrainHeight(x*2+i,y*2+j,ref)) return false;
    return true;
}
struct Pick { RpAtomic* atomic=nullptr; CVector point; float error=.45f; RpMaterial* mat=nullptr; int model=-1,surface=-1,triangle=-1; };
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
        if (err<q.error) { q.atomic=a; q.triangle=i; q.error=err; q.mat=g->matList.materials[t.matIndex]; }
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

// GTA roads reuse materials across detached lanes. Weld UV seams by
// position, but never cross a point contact or jump onto a bridge above.
bool connectedSurface(std::vector<SurfaceTri>& tris,int seed) {
    if (seed<0 || size_t(seed)>=tris.size()) return false;
    using Point=std::array<int,3>;
    auto key=[](const RwV3d& p) {
        return Point{int(std::round(p.x*100)),int(std::round(p.y*100)),int(std::round(p.z*100))};
    };
    std::map<std::pair<Point,Point>,int> edges;
    std::vector<int> parent(tris.size());
    auto root=[&](int i) {
        while (parent[i]!=i) { parent[i]=parent[parent[i]]; i=parent[i]; }
        return i;
    };
    for (int i=0;i<int(tris.size());++i) {
        parent[i]=i;
        for (int j=0;j<3;++j) {
            auto a=key(tris[i][j]),b=key(tris[i][(j+1)%3]);
            if (a==b) continue;
            if (b<a) std::swap(a,b);
            auto e=edges.emplace(std::make_pair(a,b),i);
            if (!e.second) parent[root(i)]=root(e.first->second);
        }
    }
    int group=root(seed),n=0;
    for (int i=0;i<int(tris.size());++i) if (root(i)==group) tris[n++]=tris[i];
    tris.resize(n);
    return n>0;
}
struct PatchSelection {
    Zone first;
    std::string second;
    std::vector<SurfaceTri> faces;
};
using Selection=std::vector<PatchSelection>;
Selection preview;
bool showingPreview() { return !preview.empty(); }
bool selectSurfaces(const Pick& q, int cm, Selection& out) {
    out.clear();
    if (!q.atomic || !q.mat || !q.mat->texture) return false;
    auto* g = q.atomic->geometry;
    std::vector<RwV3d> v(g->numVertices);
    std::vector<SurfaceTri> tris;
    int seed=-1;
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
        if (i==q.triangle) seed=int(tris.size());
        tris.push_back({a, b, c});
    }
    if (!connectedSurface(tris,seed)) return false;
    for (const auto& tri:tris) {
        for (const auto& p : tri) {
            minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
            minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
        }
    }
    if (tris.empty()) return false;

    Zone single{}; std::string singleData; float sx = 0, sy = 0;
    if (fitSurfaceChunk(tris, cm, single, singleData, sx, sy) &&
        single.surface->inset(q.point.x - sx, q.point.y - sy) > 0) {
        out.push_back({single, std::move(singleData),std::move(tris)});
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
        Selection cand;
        bool ok = true, containsPlayer = false;
        for (const auto& b : buckets) {
            if (b.empty()) continue;
            Zone cz{}; std::string cdata; float cx = 0, cy = 0;
            if (!fitSurfaceChunk(b, cm, cz, cdata, cx, cy)) { ok = false; break; }
            if (cz.surface->inset(q.point.x - cx, q.point.y - cy) > 0) containsPlayer = true;
            cand.push_back({cz, std::move(cdata),b});
        }
        if (ok && !cand.empty() && containsPlayer) {
            out = std::move(cand);
            return true;
        }
    }
    return false;
}
// Own world-space copies only. The source atomic can stream out while inspecting.
void drawTexturePreview() {
    if (preview.empty() || !active || CGame::currArea) return;
    const RwRenderState states[]={rwRENDERSTATETEXTURERASTER,rwRENDERSTATEZTESTENABLE,
        rwRENDERSTATEZWRITEENABLE,rwRENDERSTATEVERTEXALPHAENABLE,rwRENDERSTATESRCBLEND,
        rwRENDERSTATEDESTBLEND,rwRENDERSTATECULLMODE,rwRENDERSTATEALPHATESTFUNCTIONREF};
    const int values[]={0,1,0,1,rwBLENDSRCALPHA,rwBLENDINVSRCALPHA,rwCULLMODECULLNONE,0};
    void* saved[8]{};
    for (int i=0;i<8;i++) {
        RwRenderStateGet(states[i],&saved[i]);
        RwRenderStateSet(states[i],reinterpret_cast<void*>(values[i]));
    }
    static RwIm3DVertex verts[256*3];
    static RwImVertexIndex lines[256*6];
    for (auto& patch:preview) {
        unsigned n=0;
        for (auto& tri:patch.faces) for (auto& p:tri) {
            auto* v=&verts[n];
            RwIm3DVertexSetPos(v,p.x,p.y,p.z+.09f);
            RwIm3DVertexSetRGBA(v,16,230,164,108);
            lines[n*2]=RwImVertexIndex(n);
            lines[n*2+1]=RwImVertexIndex(n%3==2 ? n-2 : n+1);
            ++n;
        }
        if (n && RwIm3DTransform(verts,n,nullptr,rwIM3D_VERTEXXYZ|rwIM3D_VERTEXRGBA)) {
            RwIm3DRenderPrimitive(rwPRIMTYPETRILIST);
            RwIm3DEnd();
        }
        for (unsigned i=0;i<n;++i) { RwIm3DVertexSetRGBA(&verts[i],140,255,215,245); }
        if (n && RwIm3DTransform(verts,n,nullptr,rwIM3D_VERTEXXYZ|rwIM3D_VERTEXRGBA)) {
            RwIm3DRenderIndexedPrimitive(rwPRIMTYPELINELIST,lines,2*n);
            RwIm3DEnd();
        }
    }
    for (int i=7;i>=0;--i) RwRenderStateSet(states[i],saved[i]);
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
    float base=matchProperSnow
        ? .88f+variation-.02f*saturate((1.f-light)*2.f)-.025f*margin
        : .84f+variation-.065f*saturate((1.f-light)*2.f)-.035f*margin;
    return base*(snowBrightness==0 ? .78f : snowBrightness==2 ? 1.09f : 1.f);
}
void tintSnow(RwIm3DVertex* vertex,float warmth,float shade,float stain=0.f) {
    int a=255-std::clamp(int(std::round(stain*100.f)),0,100);
    if (matchProperSnow && !whiteSnow) {
        int r=std::min(255,int((236+32*warmth)*shade));
        int g=std::min(255,int((239+12*warmth)*shade*(1-.18f*stain)));
        int b=std::min(255,int((243-24*warmth)*shade*(1-.78f*stain)));
        RwIm3DVertexSetRGBA(vertex,r,g,b,a);
        return;
    }
    RwIm3DVertexSetRGBA(vertex,int((227+38*warmth)*shade),int((237+10*warmth)*shade*(1-.18f*stain)),int((250-36*warmth)*shade*(1-.78f*stain)),a);
}
void packSnowNormal(RwIm3DVertex* vertex,float sx,float sy,float pressure,float varMarg) {
    float invLen=1.f/std::sqrt(1.f+sx*sx+sy*sy);
    int pCode=std::clamp(int(std::round(pressure*1000.f)),0,1000);
    float packedZ=2.f+float(pCode)+std::clamp(varMarg+.25f,.01f,.99f);
    vertex->objNormal={-sx*invLen,-sy*invLen,packedZ};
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
// Keep recent heights independently of the visible meshes and disk collisions.
// Four entries per bucket, about 3.5 MiB even on read-only installations.
struct RecentSurveys {
    Survey entries[4]{};
    unsigned next=0;
    Survey* find(const Survey& key) {
        for (auto& s:entries)
            if (s.x==key.x && s.y==key.y && s.level==key.level && s.checksum) return &s;
        return nullptr;
    }
    void remember(const Survey& s) {
        auto* slot=find(s);
        if (!slot) slot=&entries[next++%4];
        *slot=s;
    }
};
RecentSurveys& recent(const Survey& s) {
    static RecentSurveys buckets[1024];
    return buckets[(surveyOffset(s)/sizeof(Survey))%1024];
}
struct SurveyReader {
    FILE* file=nullptr;
    bool opened=false;
    ~SurveyReader() { if (file) fclose(file); }
};
bool loadSurvey(Survey& s,SurveyReader& reader) {
    std::lock_guard<std::mutex> lock(cacheFileMutex);
    if (auto* hit=recent(s).find(s)) { s=*hit; return true; }
    if (!reader.opened) {
        reader.file=fopen(cachePath.c_str(),"rb");
        reader.opened=true;
    }
    auto* f=reader.file;
    if (!f) return false;
    Survey hit{};
    bool ok=!fseek(f,surveyOffset(s),SEEK_SET) && fread(&hit,sizeof hit,1,f)==1;
    if (!ok || hit.x!=s.x || hit.y!=s.y || hit.level!=s.level || hit.checksum!=surveyHash(hit)) return false;
    s=hit;
    recent(s).remember(s);
    return true;
}
void saveSurvey(Survey& s) {
    staticColdMiss.erase({s.x,s.y,s.level});
    std::lock_guard<std::mutex> lock(cacheFileMutex);
    s.checksum=surveyHash(s);
    recent(s).remember(s);
    auto* f=fopen(cachePath.c_str(),"r+b");
    if (!f && errno==ENOENT) f=fopen(cachePath.c_str(),"w+b");
    if (!f) return; // A read-only installation can still cache in memory.
    if (!fseek(f,surveyOffset(s),SEEK_SET)) fwrite(&s,sizeof s,1,f);
    fclose(f);
}
bool surveyReadyToRetry(const Tile& t,float range,unsigned now) {
    if (!t.retry || int(now-t.retry)>=0) return true;
    // Retry immediately once the player moves closer to an incomplete or unsurveyed
    // tile that previously missed before GTA SA streamed its collision mesh.
    if (!t.checked && range+14.f<t.retryRange) return true;
    return false;
}
// Match bundled survey at exact level, or within +-4 levels (+-1.0 m) when a nearby
// zone edit shifted tileReference slightly, re-biasing the relative mm height offsets.
bool applyBundledSurvey(Survey& s) {
    if (bundledSurveys.empty()) return false;
    const Survey* src=nullptr;
    auto it=bundledSurveys.find({s.x,s.y,s.level});
    if (it!=bundledSurveys.end()) src=&it->second;
    else {
        for (int dl=1;dl<=4 && !src;++dl) {
            for (int sign:{-1,1}) {
                auto jt=bundledSurveys.find({s.x,s.y,s.level+sign*dl});
                if (jt!=bundledSurveys.end()) { src=&jt->second; break; }
            }
        }
    }
    if (!src) return false;
    int deltaMm=(src->level-s.level)*250;
    bool used=false;
    for (int j=0;j<21;++j) for (int i=0;i<21;++i) {
        if (s.h[j][i]) continue;
        unsigned short sv=src->h[j][i];
        if (!sv) continue;
        int rel=(int(sv&32767)-6000)+deltaMm;
        if (rel>=-5000 && rel<=2000) {
            s.h[j][i]=static_cast<unsigned short>((sv&32768)|(rel+6000));
            used=true;
        }
    }
    return used;
}
bool prepareSurvey(Tile& t,float ref,float range,unsigned now,int& reads,SurveyReader& reader) {
    if (t.legacyLV) return true;
    int level=int(std::round(ref*4));
    if (!t.survey || t.survey->level!=level) {
        if (reads<=0) return false;
        --reads;
        t.survey=std::make_unique<Survey>();
        auto& s=*t.survey;
        s.x=t.x; s.y=t.y; s.level=level;
        t.attempts=0;
        unsigned seeded=0;
        if (stripSamples && t.x>=1976 && t.x<=2144 && t.y>=928 && t.y<=1824) {
            for (int j=0;j<21;++j) for (int i=0;i<21;++i) {
                auto v=stripSample(t.x*2+i-2,t.y*2+j-2,level*250);
                if (!v) continue;
                s.h[j][i]=static_cast<unsigned short>((v&32768)|(6000+int(v&32767)-level*250));
                ++seeded;
            }
        }
        if (seeded==441) {
            ++stripFull;
            t.usable=true;
        } else if (seeded) {
            ++stripPartial;
            Survey local{};
            local.x=t.x; local.y=t.y; local.level=level;
            bool hit=loadSurvey(local,reader);
            if (hit) for (int j=0;j<21;++j) for (int i=0;i<21;++i)
                if (!s.h[j][i]) s.h[j][i]=local.h[j][i];
            t.usable=hit || seeded>=400;
        } else t.usable=loadSurvey(s,reader);
        if (seeded<441 && applyBundledSurvey(s)) {
            ++surveyHits;
            t.usable=true;
        }
        t.checked=t.usable;
        if (t.usable) {
            for (const auto& row:s.h) for (auto v:row) if (!v) t.checked=false;
        }
        if (!t.usable && ((haveRamps && t.x>=2112 && t.x<=2272 && t.y>=752 && t.y<=928) ||
            (haveHighway && t.x>=1808 && t.x<=2272 && t.y>=816 && t.y<=856) ||
            (haveLV && t.x>=1808 && t.x<=2139 && t.y>=784 && t.y<=824) ||
            (haveEast && t.x>=2004 && t.x<=2029 && t.y>=855 && t.y<=964) ||
            (haveNorth && t.x>=1808 && t.x<=2019 && t.y>=856 && t.y<=882))) {
            for (int j=0;j<21;++j) for (int i=0;i<21;++i) {
                float z=terrainHeight(t.x*2+i-2,t.y*2+j-2,ref);
                if (z>0 && z-level*.25f>-5.99f && z-level*.25f<=2.f)
                    s.h[j][i]=static_cast<unsigned short>(6000+int(std::round((z-level*.25f)*1000.f)));
            }
            for (const auto& row:s.h) for (auto v:row) if (v) t.usable=true;
        }
        t.retry=0;
        t.retryRange=9999.f;
        if (!t.roadPreview || t.usable) t.refreshed=0;
    }
    if (!t.checked && range<(t.usable?88.f:120.f) && surveyReadyToRetry(t,range,now) && probeBudget>=441) {
        auto& s=*t.survey;
        if (!t.checked && range+14.f<t.retryRange) t.attempts=0;
        int valid=0,added=0;
        // Quick 5-point collision probe for completely unsurveyed tiles so an
        // unstreamed tile only costs 5 probes instead of burning the 441-probe budget.
        if (!t.usable) {
            static constexpr int quick[5][2]={{10,10},{2,2},{18,2},{2,18},{18,18}};
            bool anyHit=false;
            for (const auto& q:quick) {
                if (s.h[q[1]][q[0]]) { anyHit=true; break; }
                auto& g=sample(t.x*2+q[0]-2,t.y*2+q[1]-2,ref,now);
                if (g.valid) {
                    int mm=int(std::round((g.z-level*.25f)*1000.f));
                    if (mm>=-5000 && mm<=2000) {
                        s.h[q[1]][q[0]]=static_cast<unsigned short>(mm+6000+(g.soft?32768:0));
                        ++added;
                        anyHit=true;
                        break;
                    }
                }
            }
            if (!anyHit) {
                t.retryRange=range;
                unsigned wait=range<48.f ? 350u : (range<90.f ? 600u : 900u);
                if (range<48.f) wait=std::min(1200u,wait<<std::min(t.attempts++,2u));
                t.retry=now+wait;
                return false;
            }
        }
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
        t.usable=valid>0;
        t.checked=valid==441;
        if (added && (t.checked || range<88.f)) saveSurvey(s);
        // Missing collision can be temporary. Keep nearby retries fast while backing off over real voids.
        t.retryRange=range;
        if (t.checked) t.retry=0;
        else if (!t.usable) {
            unsigned wait=range<48.f ? 400u : (range<90.f ? 700u : 900u);
            if (range<48.f) wait=std::min(1200u,wait<<std::min(t.attempts++,2u));
            t.retry=now+wait;
        } else {
            t.retry=now+(900u<<std::min(t.attempts++,4u));
        }
        if (added) t.refreshed=0;
        if (!valid) return false;
    }
    return t.usable;
}
struct SnowBenchmark {
    int phase=0;
    Clock::time_point start{};
    unsigned frames=0;
    double ms[4]{};
    double updates=0,meshes=0,farMeshes=0,farCars=0,nearCars=0;
    unsigned marks=0;
    void advance(const Stats& before) {
        if (!phase) return;
        double elapsed=elapsedMs(start);
        if (elapsed<750) return;
        if (!frames) {
            updates=meshes=farMeshes=farCars=nearCars=0;
            marks=0;
        }
        ++frames;
        updates+=perf.update-before.update;
        meshes+=perf.buildMs-before.buildMs;
        farMeshes+=perf.farMeshMs-before.farMeshMs;
        farCars+=perf.farCarMs-before.farCarMs;
        nearCars+=perf.nearCarMs-before.nearCarMs;
        marks+=perf.farMarks-before.farMarks;
        if (elapsed<4750) return;
        ms[phase-1]=(elapsed-750)/frames;
        if (auto* f=fopen(logPath.c_str(),"a")) {
            fprintf(f,"remoteSeconds=%u ",remoteLifetime/1000);
            fprintf(f,"perfPhase=%d xy=%.1f,%.1f frames=%u frameMs=%.3f updateMs=%.4f meshMs=%.4f meshBeyond44mMs=%.4f nearCarMs=%.4f farCarMs=%.4f farMarks=%u\n",
                phase,focusX,focusY,frames,ms[phase-1],updates/frames,meshes/frames,
                farMeshes/frames,nearCars/frames,farCars/frames,marks);
            fclose(f);
        }
        frames=0;
        start=Clock::now();
        if (++phase<=4) return;
        phase=0;
        char line[144];
        snprintf(line,sizeof line,"SnowTrails frame ms | normal %.2f | simple shader %.2f | no snow draw %.2f | no draw or rebuild %.2f",ms[0],ms[1],ms[2],ms[3]);
        SampUtils::AddChatMessage(line);
        if (auto* f=fopen(logPath.c_str(),"a")) { fprintf(f,"%s\n",line); fclose(f); }
    }
} bench;
void snowbank(const char* args) {
    if (!args || !*args || !_stricmp(args,"help")) {
        guideUntil=guideUntil?0:GetTickCount()+45000;
        return;
    }
    guideUntil=0;
    if (!_stricmp(args,"pos")) {
        if (auto* ped=FindPlayerPed()) {
            auto p=ped->GetPosition();
            char line[128];
            snprintf(line,sizeof line,"Snow position X %.3f Y %.3f Z %.3f | area %d",p.x,p.y,p.z,int(CGame::currArea));
            SampUtils::AddChatMessage(line);
            if (auto* file=fopen(logPath.c_str(),"a")) { fprintf(file,"%s\n",line); fclose(file); }
        }
        return;
    }
    if (args && !_stricmp(args,"trackdiag")) {
        if (!shaders.enabled || maskStatus<0) {
            SampUtils::AddChatMessage("Track colors require ProperLighting=1 and a working snow shader.");
            return;
        }
        trackDiag=!trackDiag;
        if (trackDiag) diagMode=false;
        SampUtils::AddChatMessage(trackDiag
            ? "Cyan = yours, pink = other peds/vehicles, orange = random. Contact marks turn yellow in the last 5s (max 20%)."
            : "Track colors OFF.");
        SampUtils::AddChatMessage(ambientTracks ? "Random tracks enabled." : "Random tracks disabled.");
        return;
    }
    if (args && !_stricmp(args,"randomtracks")) {
        ambientTracks=!ambientTracks;
        // Re-evaluate only path eligibility. Keep live marks, layout and timestamps intact.
        for (auto& t:tiles) t.cleanPathRange=false;
        SampUtils::AddChatMessage(ambientTracks
            ? "Random tracks ON for this session. Existing tracks keep their age."
            : "Random tracks OFF for this session. Player and vehicle tracks still active.");
        return;
    }
    if (args && !_stricmp(args,"diag")) {
        diagMode=!diagMode;
        if (diagMode) trackDiag=false;
        SampUtils::AddChatMessage(diagMode
            ? "SnowTrails diag ON: Green=static surveyed, Cyan=deformed, Yellow=partial, Red=preview."
            : "SnowTrails diag OFF.");
        return;
    }
    if(args && !_stricmp(args,"spraytest")) {
        if(sprayTest.phase) { sprayTest={}; SampUtils::AddChatMessage("Spray test cancelled."); return; }
        if(!active || !snowSpray || !count || bench.phase) {
            SampUtils::AddChatMessage("Enable spray and move onto visible snow outside other tests."); return;
        }
        SampUtils::AddChatMessage("Keep moving through snow at a steady speed for 20s. Spray ON/OFF/OFF/ON.");
        sprayTest={};
        sprayTest.phase=1;
        sprayTest.start=Clock::now();
        return;
    }
    if (args && !_stricmp(args,"perf")) {
        if(sprayTest.phase) { SampUtils::AddChatMessage("Finish the spray test first."); return; }
        if (bench.phase) { bench.phase=0; SampUtils::AddChatMessage("Snow test cancelled."); return; }
        if (!active || !count) { SampUtils::AddChatMessage("Stand near visible 3D snow first."); return; }
        SampUtils::AddChatMessage("Stay still for 20s. Snow hides during the last two phases. Repeat /snowbank perf to cancel.");
        bench.phase=1;
        bench.frames=0;
        bench.start=Clock::now();
        return;
    }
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
    bool previewOnly=args && (!_stricmp(args,"add") || !_stricmp(args,"add preview"));
    int requestedDepth=0;
    char trailing=0;
    bool addDepth=args && !_strnicmp(args,"add ",4) && sscanf(args+4,"%4d %c",&requestedDepth,&trailing)==1;
    if (!addDepth && (!args || _stricmp(args,"pick"))) preview.clear();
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
        for (auto& t:tiles) if (t.legacyLV || t.usable) ++ready;
        snprintf(status,sizeof(status),"SnowTrails | %u/%d banks | %u/%u sections surveyed | samples at 10 m",unsigned(zones.size()),MaxZones,ready,unsigned(tiles.size()));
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
        notifySnow(GetModuleHandleA("samp.dll")
            ? "White dot = start. Move to the opposite corner. When green, use /snowbank end 70 (depth in cm)."
            : "Start corner set. Walk to opposite corner and type SNOWBANK again.");
        return;
    }
    if (args && !_stricmp(args,"cancel")) {
        selecting=false;
        notifySnow("SnowTrails: selection cleared.");
        return;
    }
    bool undo=args && !_stricmp(args,"undo");
    if (undo) {
        if (zones.empty()) { notifySnow("SnowTrails: no placed snowbanks to undo."); return; }
        auto key=std::to_string(zones.size());
        if (!WritePrivateProfileStringA("Zones",key.c_str(),nullptr,iniPath.c_str())) return;
        invalidateBank(zones.back());
        auto shape=zones.back().shape;
        zones.pop_back();
        discardUnusedSurface(shape);
        notifySnow("SnowTrails: removed last patch.");
    } else {
        int width=0,length=0,cm=0;
        char extra=0;
        auto p=player->GetPosition();
        bool box=args && sscanf(args,"end %4d %c",&cm,&extra)==1;
        Zone z{};
        Selection surfacePatches;
        bool surface=previewOnly || addDepth || (args && sscanf(args,"%4d %c",&cm,&extra)==1);
        if (surface) {
            if (previewOnly) cm=30;
            if (addDepth) cm=requestedDepth;
            if (cm<1 || cm>120) {
                SampUtils::AddChatMessage("Use /snowbank add 1-120 (depth in cm).");
                return;
            }
            Pick hit{};
            if (addDepth && !preview.empty()) {
                surfacePatches=std::move(preview);
                preview.clear();
                for (auto& item:surfacePatches) item.first.depthCm=float(cm);
            } else if (!selectSurfaces(hit=inspectGround(p),cm,surfacePatches)) {
                notifySnow("Use on a loaded road/ground texture, or type SNOWBANK to mark a rectangle.");
                return;
            }
            surfacePatches.erase(std::remove_if(surfacePatches.begin(), surfacePatches.end(), [&](const auto& item) {
                const auto& cand = item.first;
                for (auto& old:zones) if (old.shape==cand.shape && std::abs(old.x-cand.x)<.05f && std::abs(old.y-cand.y)<.05f && std::abs(old.z-cand.z)<1)
                    return true;
                return false;
            }), surfacePatches.end());
            if (surfacePatches.empty() || (hit.atomic && std::none_of(surfacePatches.begin(),surfacePatches.end(),[&](const auto& item) {
                const auto& bank=item.first;
                return bank.surface->inset(hit.point.x-bank.x+bank.rx,hit.point.y-bank.y+bank.ry)>0.f;
            }))) {
                notifySnow("Texture already covered here. Type SNOWBANK to mark a rectangle.");
                return;
            }
            if (zones.size() + surfacePatches.size() > MaxZones) {
                SampUtils::AddChatMessage("SnowTrails: not enough slots for this selection (256 maximum).");
                return;
            }
            if (previewOnly) {
                selecting=false;
                preview=std::move(surfacePatches);
                char msg[144];
                snprintf(msg,sizeof msg,"Locked green preview | model %d | %.32s | %u section(s)",hit.model,hit.mat->texture->name,unsigned(preview.size()));
                SampUtils::AddChatMessage(msg);
                SampUtils::AddChatMessage("/snowbank add 30 saves here. Use /snowbank add to repick or /snowbank cancel to clear.");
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
            notifySnow(message);
            rescan=true;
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
                notifySnow(msg);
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
            SampUtils::AddChatMessage("SnowTrails: 256 patches saved. Use /snowbank undo.");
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

float depthFor(float x,float y,float z,float fallback,float* lift,float* coverage,
               const Zone* const* local,size_t n) {
    if (coverage) *coverage=0;
    if (lift) *lift=0;
    float bestTop=-1.f;
    float best=0;
    // Bank edges stop either side of the LV divider. Keep a shallow cap
    // only where both long strips exist, including breaks in the divider.
    bool median=haveHighway && z>4.f && x>=1817.5f && x<=2277.f && y>=841.f && y<=845.f &&
        std::abs(z-highwayHeight(int(std::round(x*2)),int(std::round(y*2)),z))<1.1f;
    float south=0,northEdge=0;
    bool haveEdge=false;
    float edge=0;
    for (size_t i=0;i<n;++i) {
        const auto& area=local ? *local[i] : zones[i];
        if (median && area.rectangle==1 && area.rx>100 && area.ry<3 &&
            std::abs(x-area.x)<area.rx && std::abs(area.referenceAt(x,y)-z)<5) {
            if (area.y<842 && area.y+area.ry>=841.75f) south=area.y+area.ry;
            if (area.y>844 && area.y-area.ry<=844.f) northEdge=area.y-area.ry;
        }
        float dx=(x-area.x)/area.rx, dy=(y-area.y)/area.ry;
        float r=dx*dx+dy*dy;
        if (area.rectangle ? (std::abs(dx)>=1 || std::abs(dy)>=1) : r>1.3f) continue;
        float ref=area.referenceAt(x,y);
        if (std::abs(z-ref)>4.f) {
            float measured=terrainHeight(int(std::round(x*2)),int(std::round(y*2)),ref);
            if (!measured || std::abs(z-measured)>.45f) continue;
        }
        if (!haveEdge) {
            edge=.30f*powder(x*.48f,y*.48f)+.065f*powder(x*1.7f,y*1.7f);
            haveEdge=true;
        }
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
    if (south && northEdge && northEdge>south && northEdge-south<=2.25f) {
        float cap=.10f*saturate(std::min(y-south+.85f,northEdge-y+.85f)*2.f);
        if (cap>0 && cap>bestTop) {
            if (lift) *lift=0;
            if (coverage) *coverage=cap;
            return cap;
        }
    }
    return best;
}

float snowDepth(float x,float y,float z,float fallback,float* lift,float* coverage) {
    return depthFor(x,y,z,fallback,lift,coverage,nullptr,zones.size());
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

// Reject empty 8 m tiles before spending a mesh build. Project the whole
// tile onto the path axes and bound the quadratic bend over that interval.
bool pathCrosses(const Zone& z,const Tile& tile,unsigned now) {
    if (!z.path || now-z.pathTime>=lifetime) return false;
    float dx=tile.x+4.f-z.x,dy=tile.y+4.f-z.y;
    if (std::abs(dx)>=z.rx*1.14f+5 || std::abs(dy)>=z.ry*1.14f+5) return false;
    dx-=z.dx; dy-=z.dy;
    float t=dy*z.ux-dx*z.uy;
    float r=4.f*(std::abs(z.ux)+std::abs(z.uy));
    float error=r+std::abs(z.curve)*r*(2.f*std::abs(t)+r);
    return std::abs(dx*z.ux+dy*z.uy-z.curve*t*t)<=error+(z.path==2?1.65f:.92f);
}

struct PathCell {
    const Zone* zone=nullptr;
    float fade=0,nextFade=0;
    float profile(float x,float y,float depth) const {
        const auto& z=*zone;
        // Taper smoothly to zero before the zone footprint boundary so a deep
        // random car/foot path never tears open a vertical seam across a cell edge.
        float bx=std::abs(x-z.x)/std::max(.5f,z.rx);
        float by=std::abs(y-z.y)/std::max(.5f,z.ry);
        float edgeDist=z.rectangle
            ? (1.f-std::max(bx,by))*std::min(z.rx,z.ry)
            : (1.f-std::hypot(bx,by))*std::min(z.rx,z.ry);
        float zoneFade=saturate(edgeDist/1.2f);
        zoneFade*=zoneFade*(3.f-2.f*zoneFade);
        if (zoneFade<=0.f) return 0.f;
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
        // Older, partly filled background marks should never cut as deep as fresh tracks.
        return .55f*weight*zoneFade;
    }
};

// A small world-space pressure mask centred on the saved spot, facing heading 12.457.
// Bake once when the first intersecting section is built. No separate render pass.
struct Inscription {
    static constexpr int X=32253,Y=12270;
    float mask[65][129]{};
    static constexpr int CreditX=1259*16,CreditY=775*16+8;
    bool credit;
    explicit Inscription(bool second=false):credit(second) {
        if (credit) {
            // Five-column glyphs sampled once into the deformation mask.
            static const char alphabet[]="MadebyTi(mour.)";
            static const unsigned char glyph[][7]={
                {17,27,21,21,17,17,17},{0,0,14,1,15,17,15},{1,1,15,17,17,17,15},
                {0,0,14,17,31,16,14},{16,16,30,17,17,17,30},{0,17,17,17,15,1,14},
                {31,4,4,4,4,4,4},{4,0,12,4,4,4,14},{2,4,8,8,8,4,2},
                {0,0,26,21,21,21,21},{0,0,14,17,17,17,14},{0,0,17,17,17,17,15},
                {0,0,22,25,16,16,16},{0,0,0,0,0,0,4},{8,4,2,2,2,4,8}
            };
            auto line=[&](const char* str,int top) {
                float start=64.f-4.f*float(strlen(str))+1.3f;
                for (;*str;++str,start+=8.f) {
                    auto* letter=strchr(alphabet,*str);
                    if (!letter) continue;
                    for (int j=0;j<7;++j) for (int i=0;i<5;++i) {
                        if (!(glyph[letter-alphabet][j] & (16>>i))) continue;
                        float x=start+i*1.35f;
                        for (int a=int(x)-1;a<=int(x)+2;++a) for (int b=-1;b<=1;++b) {
                            if (a<0 || a>=129) continue;
                            auto& v=mask[top-2*j+b][a];
                            v=std::max(v,.62f*saturate(1.35f-(x-a)*(x-a)-.75f*b*b));
                        }
                    }
                }
            };
            line("Made by",49);
            line("Tibi (moduri.ro)",28);
            return;
        }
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
        x+=64-(credit?CreditX:X); y+=32-(credit?CreditY:Y);
        return x>=0 && x<129 && y>=0 && y<65 ? mask[y][x] : 0.f;
    }
};

// The original interchange retains its measured height grid. Farther north
// the saved outlines themselves supply a temporary, collision-free road LOD.
bool stripRoad(int x,int y) {
    return x>=1792 && x<=2552 && y>=864 && y<=2536;
}
// South Strip rises nearly four metres, then levels out. A single
// texture plane can intersect the pavement well before the overpass.
float stripGrade(float x,float y) {
    if (x<2036 || x>2079 || y<864 || y>1704) return 0;
    static constexpr float road[]={5.75f,5.93f,6.11f,6.37f,6.68f,7.004f,7.438f,7.872f,
        8.247f,8.577f,8.895f,9.089f,9.282f,9.44f,9.56f,9.672f};
    float t=std::min(15.f,(y-864.f)/8.f);
    int i=std::min(14,int(t));
    return blend(road[i],road[i+1],t-i)+.02f+((x>=2054 && x<=2059)?.14f:0.f);
}
bool bakedRoad(int x,int y) {
    return haveHighway && x>=1776 && x<=2272 && y>=752 && y<=928;
}
void rebuild(Tile& tile,float reference,unsigned now,float light,bool large,bool distantRoad=false) {
    // Include the halo used for normal calculations, preserving bank order.
    const Zone* nearby[MaxZones];
    size_t nearbyCount=0;
    for (const auto& z:zones)
        if (std::abs(tile.x+4-z.x)<=z.rx*1.141f+5 && std::abs(tile.y+4-z.y)<=z.ry*1.141f+5)
            nearby[nearbyCount++]=&z;
    auto depthAt=[&](float x,float y,float z,float fallback,float* lift=nullptr,float* coverage=nullptr) {
        return depthFor(x,y,z,fallback,lift,coverage,nearby,nearbyCount);
    };
    bool lifted=false;
    for (size_t i=0;i<nearbyCount;++i)
        if (nearby[i]->liftCm!=0) { lifted=true; break; }
    auto started=Clock::now();
    tile.staticMesh.reset();
    tile.gpu.reset();
    tile.reference=reference;
    tile.cells=0;
    unsigned ageNow=now;
    tile.nextChange=ageNow+lifetime;
    tile.refillSpan=0;
    float dxFocus=tile.x+4.f-focusX,dyFocus=tile.y+4.f-focusY;
    float range2=dxFocus*dxFocus+dyFocus*dyFocus;
    tile.coarse=useCoarse(tile,range2,now);
    if (tile.coarse || !tile.refreshed) tile.lips.reset();
    tile.revision=nextMeshRevision.fetch_add(1,std::memory_order_relaxed);
    tile.roadPreview=distantRoad;
    tile.deformed=!distantRoad;
    if (distantRoad) tile.remoteMesh.reset();
    Tile::RemoteMask nextRemote;
    std::bitset<256> nextRemoteCells;
    unsigned lateAge=0;
    // Remote contacts can enter a mesh only shortly after observation.
    // Once present, retain them through normal refills. A static replacement
    // or eviction ends continuity even when the pressure pages still exist.
    constexpr unsigned remoteAdmissionMs=200;
    auto allowSample=[&](const Mark& m,int i,int j) {
        if (!m.remote()) return true;
        const unsigned age=now-m.time;
        if (!m.time || age>=remoteLifetime) return false;
        const int index=(j-tile.y*2*Detail+1)*Tile::Side+(i-tile.x*2*Detail+1);
        if (age<=remoteAdmissionMs || (tile.remoteMesh && (*tile.remoteMesh)[index])) return true;
        lateAge=std::max(lateAge,age);
        return false;
    };
    tile.pathRange=!distantRoad && showPaths(tile,range2);
    tile.hasPath=false;
    if (distantRoad) {
        tile.coarse=true;
        tile.lips.reset();
        tile.vertices.resize(81);
        tile.indices.clear();
        float warmth=snowWarmth();
        float flatLight=light*saturate(.54f+.44f*snowSunZ());
        for (int j=0;j<=8;++j) for (int i=0;i<=8;++i) {
            float x=float(tile.x+i),y=float(tile.y+j);
            float z=reference-1.f,best=1e9f;
            for (size_t n=0;n<nearbyCount;++n) {
                const auto& b=*nearby[n];
                float dist=std::max(0.f,std::abs(x-b.x)-b.rx)+std::max(0.f,std::abs(y-b.y)-b.ry);
                // Texture fits store a 1.5 m probe offset. Rectangle corners
                // store the standing player's origin, about 1 m above ground.
                if (b.surface && b.surface->inset(x-b.x+b.rx,y-b.y+b.ry)<=0) dist+=3;
                if (!b.surface) dist+=.25f;
                if (dist<best) { best=dist; z=b.referenceAt(x,y)-(b.surface?1.5f:1.f); }
            }
            auto measuredStrip=stripSample(int(x*2),int(y*2),int(std::round(reference*4))*250);
            if (measuredStrip) z=float(measuredStrip&32767)*.001f;
            else if (float grade=stripGrade(x,y)) z=grade;
            else if (float measured=terrainHeight(int(x*2),int(y*2),reference)) z=measured;
            float lift=0,coverage=0,depth=depthAt(x,y,z,(measuredStrip&32768)?grass:road,&lift,&coverage);
            auto* v=&tile.vertices[j*9+i];
            RwIm3DVertexSetPos(v,x,y,z+depth+lift);
            v->u=depth+lift;
            v->v=coverage;
            // Use the same world-space colour as the detailed mesh so a
            // flat patch does not change tint when its detail arrives.
            float margin=saturate(1.f-depth/.16f);
            float variation=.018f*powder(x*.76f,y*.76f)
                +(.012f+.032f*margin)*powder(x*3.1f,y*3.1f);
            float varMarg=variation-(matchProperSnow?.025f:.035f)*margin;
            packSnowNormal(v,0.f,0.f,0.f,varMarg);
            tintSnow(v,warmth,flatLight*snowAlbedo(light,whiteSnow?0.f:variation,margin),0);
        }
        for (int j=0;j<8;++j) for (int i=0;i<8;++i) {
            int k=j*9+i;
            const auto& v=tile.vertices;
            if (v[k].v+v[k+1].v+v[k+9].v+v[k+10].v<=0) continue;
            for (int a:{k,k+1,k+9,k+1,k+10,k+9}) tile.indices.push_back(RwImVertexIndex(a));
        }
        tile.refreshed=now;
        ++perf.builds;
        perf.buildMs+=elapsedMs(started);
        return;
    }
    unsigned cadence=range2<24*24 ? 400u : range2<45*45 ? 1000u : range2<80*80 ? 2500u : 4500u;
    cadence=std::min(cadence,std::max(32u,lifetime/(range2>45*45 ? 10 : 60)));
    const unsigned span=shaders.enabled && maskStatus>=0 ? cadence : 0;
    auto schedule=[&](unsigned elapsed,unsigned duration=lifetime) {
        if (elapsed>=duration) return;
        // A tile contains many contact times. Group starts and ends of
        // smooth refills instead of rebuilding for each nearly flat sample.
        // New wheel and foot contacts still use their separate 50 ms path.
        unsigned delay=elapsed<duration/2 ? std::max(cadence,duration/2-elapsed) : cadence;
        tile.nextChange=now+std::min(tile.nextChange-now,delay);
    };
    unsigned oldest=0,oldestRemote=0;
    // Resolve each 2 m page once, including the halo for normal sampling.
    // No stamp or eviction runs during rebuild. Never retain these pointers.
    const Mark* blocks[6][6]{};
    int blockX=(tile.x>>1)-1,blockY=(tile.y>>1)-1;
    // Match the streamer's page recovery range, even if a cached static tile
    // lost its remote activity marker. Never certify a tile clean without
    // reading the live pages that triggered the rebuild.
    constexpr float recoveryRange=RemoteCarRange+26.f;
    if (pageCount && (!tile.coarse || range2<=recoveryRange*recoveryRange)) {
        bool recover=false;
        for (int j=0;j<6;++j) for (int i=0;i<6;++i) {
            int x=blockX+i,y=blockY+j;
            auto slot=pageMap[x&511][y&511];
            while (slot && (pages[slot-1].x!=x || pages[slot-1].y!=y)) slot=pages[slot-1].next;
            if (!slot || now-pages[slot-1].written>=remoteLifetime) continue;
            blocks[j][i]=tracks[slot-1];
            recover=true;
        }
        if (recover && tile.coarse) {
            tile.coarse=false;
            tile.refreshed=0;
        }
    }
    const Stain* spots[32];
    int spotCount=0;
    for (const auto& s:stains)
        if (s.amount && ageNow-s.time<lifetime && std::abs(s.x-tile.x-4)<4.5f &&
            std::abs(s.y-tile.y-4)<4.5f && std::abs(s.z-reference)<4)
            spots[spotCount++]=&s;
    const Zone* paths[MaxZones];
    int pathCount=0;
    for (const auto& z:zones)
        if (tile.pathRange && pathCrosses(z,tile,ageNow) && std::abs(z.referenceAt(tile.x+4.f,tile.y+4.f)-reference)<4)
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
        if (highwayHeight(tile.x*2+i,tile.y*2+j,reference)) continue;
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
    for (size_t i=0;i<nearbyCount;++i) {
        const auto& z=*nearby[i];
        if (z.surface && (std::abs(z.slopeX)>.2f || std::abs(z.slopeY)>.2f) &&
            std::abs(tile.x+4-z.x)<=z.rx+4 && std::abs(tile.y+4-z.y)<=z.ry+4 &&
            std::abs(z.referenceAt(tile.x+4.f,tile.y+4.f)-reference)<4) { slopeZone=&z; break; }
    }
    bool solid[18][18]{};
    for (int y=-1;y<=16;++y) for (int x=-1;x<=16;++x) {
        auto a=neighbour(x,y), b=neighbour(x+1,y);
        auto c=neighbour(x,y+1), d=neighbour(x+1,y+1);
        if (!a.valid || !b.valid || !c.valid || !d.valid) {
            continue;
        }
        float top=std::max({a.z,b.z,c.z,d.z});
        float bottom=std::min({a.z,b.z,c.z,d.z});
        // The LV median rises ~57 cm per half metre. Collision-only samples
        // cannot distinguish this continuous concrete slope from a wall.
        if (highwayHeight(a.x,a.y,reference) && highwayHeight(b.x,b.y,reference) &&
            highwayHeight(c.x,c.y,reference) && highwayHeight(d.x,d.y,reference)) {
            solid[y+1][x+1]=top-bottom<=1.05f;
            continue;
        }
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
    bool scratchReady=false;
    float depths[17][17]{};
    for (int j=0;j<=16;++j) for (int i=0;i<=16;++i) {
        const auto& g=grid[j][i];
        if (g.valid) depths[j][i]=depthAt(tile.x+i*.5f,tile.y+j*.5f,g.z,g.depth);
    }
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
        if (!tile.coarse && !tile.refreshed && (!contact || now-contact>=lifetime) && pageCount) {
            contact=0;
            int bx=(gx>>2)-blockX,by=(gy>>2)-blockY;
            bool occupied=blocks[by][bx] || ((gx&3)==3 && blocks[by][bx+1]) ||
                ((gy&3)==3 && blocks[by+1][bx]) ||
                ((gx&3)==3 && (gy&3)==3 && blocks[by+1][bx+1]);
            if (occupied) for (int i=0;i<=Detail;++i) for (int j=0;j<=Detail;++j) {
                int wx=gx*Detail+i,wy=gy*Detail+j;
                const auto* block=blocks[(wy>>5)-blockY][(wx>>5)-blockX];
                if (!block) continue;
                const auto& m=block[(wx&31)*32+(wy&31)];
                if (!m.time || now-m.time>=lifetime || !allowSample(m,wx,wy)) continue;
                if (m.foot()) tile.lastFoot[y][x]=m.time;
                if (!contact || now-m.time<now-contact) contact=m.time;
            }
            if (contact) tile.touched=true;
        }
        unsigned age=ageNow-contact;
        // Keep detail only where a remote sample survived the last mesh.
        const unsigned cellLife=tile.remoteMesh && tile.remoteCells[y*16+x] ? remoteLifetime : lifetime;
        bool marked=!tile.coarse && contact && age<cellLife;

        float fa=depths[y][x],fb=depths[y][x+1],fc=depths[y+1][x],fd=depths[y+1][x+1];
        if (fa+fb+fc+fd==0.f) continue;
        // End the last row inside the wall rather than stretching its edge
        // down to the first uncovered sample on the other side.
        if (gy==1806 && lvWallSpan(gx*.5f+.25f) && std::abs(a.z-9.8222f)<.1f && fc+fd==0.f) continue;
        bool edge=std::max({fa,fb,fc,fd})-std::min({fa,fb,fc,fd})>.0001f;
        PathCell cellPaths[8];
        int cellPathCount=0;
        for (int n=0;n<pathCount && cellPathCount<8;++n) {
            const auto& z=*paths[n];
            float dx=gx*.5f+.25f-z.x,dy=gy*.5f+.25f-z.y;
            float ax=dx/(z.rx+.4f),ay=dy/(z.ry+.4f);
            if (z.rectangle ? std::max(std::abs(ax),std::abs(ay))>1 : ax*ax+ay*ay>1.3f) continue;
            dx-=z.dx; dy-=z.dy;
            float t=dy*z.ux-dx*z.uy;
            if (std::abs(dx*z.ux+dy*z.uy-z.curve*t*t)>(z.path==2?1.65f:.92f)) continue;
            unsigned elapsed=ageNow-z.pathTime;
            cellPaths[cellPathCount++]={&z,remainingSnowMark(elapsed),remainingSnowMark(elapsed+span)};
            tile.hasPath=true;
            tile.touched=true;
            schedule(elapsed);
        }
        if (marked) {
            ++tile.cells;
            schedule(age,cellLife);
        }
        bool foot=marked && tile.lastFoot[y][x] && ageNow-tile.lastFoot[y][x]<cellLife;
        int sub=foot ? Detail : (marked ? 4 : 1);
        const Inscription* writing=nullptr;
        if (std::abs(gx*Detail+4-Inscription::X)<52 && std::abs(gy*Detail+4-Inscription::Y)<28 &&
            std::abs(a.z-10.12f)<1.5f) {
            static const Inscription signature;
            writing=&signature;
            sub=Detail;
        }
        if (std::abs(gx*Detail+4-Inscription::CreditX)<69 &&
            std::abs(gy*Detail+4-Inscription::CreditY)<24 && std::abs(a.z-9.81f)<1.f) {
            static const Inscription credit(true);
            writing=&credit;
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
        if (spotMask && !marked && !cellPathCount) ++tile.cells;
        if (cellPathCount) {
            if (!marked) ++tile.cells;
            sub=std::max(sub,4);
        }
        // A 25 cm grid could miss a wheel groove and reveal it on the next
        // close rebuild. Keep 12.5 cm samples on marked cells at every range.
        if (range2>44.f*44.f && foot && x>0 && x<15 && y>0 && y<15 && !writing && !spotMask)
            sub=4;
        // Distant cells keep the measured half-metre lattice. The skirts
        // below close the boundary against a more detailed neighbour.
        // A bank seam is permanent scenery. Switching the track LOD must
        // not change its profile or how the light catches it.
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
            float depth;
            // Only bank shape is static. Sample track pressure and lighting
            // afresh even on a cache hit. Collisions simply replace a sample.
            Tile::LipSample* lip=nullptr;
            if (edge) {
                // Reuse scratch space for one-off coarse builds. Only the
                // frequently deformed tiles retain a cache across frames.
                static Tile::LipSample scratch[1024];
                if (tile.coarse && !scratchReady) {
                    scratchReady=true;
                    std::fill_n(scratch,1024,Tile::LipSample{});
                }
                if (!tile.coarse && !tile.lips) tile.lips=std::make_unique<Tile::LipSample[]>(1024);
                constexpr int span=16*Detail;
                int key=1+(wy-tile.y*2*Detail)*(span+1)+(wx-tile.x*2*Detail);
                lip=&(tile.coarse?scratch:tile.lips.get())[(unsigned(key)*2654435761u)>>22];
                if (lip->key!=key || lip->z!=z || lip->fallback!=fallback) {
                    constexpr float step=.12f;
                    lip->key=key;
                    lip->z=z;
                    lip->fallback=fallback;
                    lip->depth=depthAt(px,py,z,fallback,&lip->lift,&lip->coverage);
                    lip->sx=(depthAt(px+step,py,z,fallback)-depthAt(px-step,py,z,fallback))/(2*step);
                    lip->sy=(depthAt(px,py+step,z,fallback)-depthAt(px,py-step,z,fallback))/(2*step);
                }
                depth=lip->depth;
                lift=lip->lift;
                coverage=lip->coverage;
            } else if (tile.coarse && sub==1 && !lifted) {
                coverage=depth=depths[y+j][x+i];
            } else depth=(edge || lifted) ? depthAt(px,py,z,fallback,&lift,&coverage) : fa;
            unsigned sourceTag=0;
            auto pressureAt=[&](int i,int j,bool centreSample=false) {
                const auto* block=blocks[(j>>5)-blockY][(i>>5)-blockX];
                PressurePair live{};
                if (block) {
                    const auto& m=block[(i&31)*32+(j&31)];
                    if (allowSample(m,i,j)) {
                        live=compression(m,z,now,m.remote()?oldestRemote:oldest,span);
                        if (m.remote() && live.current!=0.f) {
                            nextRemoteCells[y*16+x]=true;
                            nextRemote[(j-tile.y*2*Detail+1)*Tile::Side+(i-tile.x*2*Detail+1)]=true;
                        }
                    }
                }
                if (centreSample && live.current>0.f && block) {
                    const auto& m=block[(i&31)*32+(j&31)];
                    sourceTag=m.remote()?2u:0u;
                    if (now-m.time>=markLife(m)-std::min(5000u,markLife(m)/5u)) sourceTag+=4;
                }
                auto merge=[&](float a,float b) {
                    live.current=std::max(live.current,a);
                    live.next=std::max(live.next,b);
                };
                if (writing) {
                    float value=writing->at(i,j);
                    merge(value,value);
                }
                for (int pn=0;pn<cellPathCount;++pn) {
                    const auto& path=cellPaths[pn];
                    float value=path.profile(i*Pitch,j*Pitch,depth);
                    if (centreSample && value*path.fade>std::max(0.f,live.current)) sourceTag=1;
                    merge(value*path.fade,value*path.nextFade);
                }
                return live;
            };
            auto centre=pressureAt(wx,wy,true);
            float sink=trackSink(depth);
            float sx=2.f*blend(fb-fa,fd-fc,v);
            float sy=2.f*blend(fc-fa,fd-fb,u);
            if (lip) { sx=lip->sx; sy=lip->sy; }
            float dsx=0,dsy=0;
            if (marked || cellPathCount || writing) {
                auto east=pressureAt(wx+1,wy),west=pressureAt(wx-1,wy);
                auto north=pressureAt(wx,wy+1),south=pressureAt(wx,wy-1);
                if (!shaders.module && !writing) {
                    float w=.46f*saturate(sink/.30f);
                    centre.current+=w*(.25f*(east.current+west.current+north.current+south.current)-centre.current);
                    centre.next+=w*(.25f*(east.next+west.next+north.next+south.next)-centre.next);
                }
                float scale=sink/(2*Pitch);
                float ex=east.current-west.current,ny=north.current-south.current;
                sx-=scale*ex;
                sy-=scale*ny;
                dsx=scale*(ex-(east.next-west.next));
                dsy=scale*(ny-(north.next-south.next));
            }
            float pressure=centre.current;
            float height=depth-sink*pressure+lift-.004f*saturate(1.f-depth/.008f);
            float diffuse=(lz-lx*sx-ly*sy)/std::sqrt(1.f+sx*sx+sy*sy);
            float shade=light*saturate(.54f+.44f*diffuse-.18f*pressure);
            if (!shaders.module) shade=light*saturate(.705f+.22f*diffuse-.105f*pressure);
            int k=start+j*side+i;
            auto* vertex=&tile.vertices[k];
            vertex->v=coverage;
            float margin=saturate(1.f-depth/.16f);
            float variation=.018f*powder(px*.76f,py*.76f)
                +(.012f+.032f*margin)*powder(px*3.1f,py*3.1f);
            float varMarg=variation-(matchProperSnow?.025f:.035f)*margin;
            if (!whiteSnow) {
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
            packSnowNormal(vertex,sx,sy,pressure,varMarg);
            // Pressure codes end at 1002. Tag the winning sample in the unused high bit.
            vertex->objNormal.z+=1024.f*float(sourceTag);
            vertex->u=std::max(0.f,height);
            // The untextured mesh keeps its native stride. Negative U below -2
            // tags refill vertices. Fractional UVs retain height and coverage.
            if (span && coverage>.045f && (centre.next!=pressure || dsx!=0 || dsy!=0)) {
                int dp=std::clamp(int(std::round((pressure-centre.next)*8192.f)),-128,1023);
                int ax=std::clamp(int(std::round(dsx*192.f)),-128,127);
                int ay=std::clamp(int(std::round(dsy*192.f)),-128,127);
                if (dp || ax || ay) {
                    vertex->u=-(float(dp+132)+vertex->u*.5f);
                    vertex->v=float((ax+128)*256+ay+128)+coverage*.5f;
                    tile.refillSpan=span;
                }
            }
            tintSnow(vertex,warmth,shade,stain);
        }
        auto closeEdge=[&](int first,int stride,float z0,float z1) {
            int bottom=int(tile.vertices.size());
            for (int n=0;n<=sub;++n) {
                auto vertex=tile.vertices[first+n*stride];
                if (vertex.u<-2.f) vertex.v=2.f*(vertex.v-std::floor(vertex.v));
                vertex.u=0;
                vertex.objVertex.z=blend(z0,z1,float(n)/sub)-.12f;
                vertex.objNormal={0.f,0.f,-1.f};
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
    // Replace planar interiors with fans, keeping every perimeter sample.
    // This leaves the same seams against the next tile and all banks/holes.
    bool merged[16][16]{};
    if (tile.coarse && !lifted && !spotCount) {
        auto flatCell=[&](int x,int y) {
            const auto& p=patches[y][x];
            return !merged[y][x] && p.sub==1 && !p.edge && depths[y][x]>.04f;
        };
        for (int y=0;y<15;++y) for (int x=0;x<15;++x) {
            if (!flatCell(x,y)) continue;
            float z=grid[y][x].z;
            float dx=grid[y][x+1].z-z,dy=grid[y+1][x].z-z;
            auto fits=[&](int i,int j) {
                return std::abs(grid[y+j][x+i].z-(z+i*dx+j*dy))<.015f;
            };
            int width=16-x,w=0,h=0,saved=0;
            for (int j=0;y+j<16 && width>=2;++j) {
                if (!fits(0,j+1)) break;
                int i=0;
                while (i<width && flatCell(x+i,y+j) && fits(i+1,j+1) && (j || fits(i+1,0))) ++i;
                width=i;
                int gain=width*(j+1)-width-(j+1);
                if (gain>saved) { w=width; h=j+1; saved=gain; }
            }
            if (!saved) continue;
            int centre=patches[y+h/2][x+w/2].start;
            auto emit=[&](int a,int b) {
                for (int i:{centre,a,b}) tile.indices.push_back(RwImVertexIndex(i));
            };
            for (int i=x;i<x+w;++i) {
                int bottom=patches[y][i].start,top=patches[y+h-1][i].start;
                emit(bottom,bottom+1);
                emit(top+3,top+2);
            }
            for (int j=y;j<y+h;++j) {
                int left=patches[j][x].start,right=patches[j][x+w-1].start;
                emit(left+2,left);
                emit(right+1,right+3);
                std::fill_n(&merged[j][x],w,true);
            }
        }
    }
    // Both resolutions are known now. Collapse extra boundary samples onto
    // the coarse grid so no T-junction opens when the surface is displaced.
    for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
        const auto& patch=patches[y][x];
        int sub=patch.sub;
        if (!sub || merged[y][x]) continue;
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
    if (tile.coarse && !tile.indices.empty()) {
        // Pack surviving vertices before upload. Skirts and lips keep their
        // separate shading even where their XY matches a surface vertex.
        static std::vector<RwImVertexIndex> remap;
        remap.assign(tile.vertices.size(),0);
        for (auto i:tile.indices) remap[i]=1;
        // Adjacent patches emit their own corners. Share only byte-identical
        // surface vertices, leaving distinct lighting and skirt vertices alone.
        int corner[17][17]{};
        for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
            const auto& p=patches[y][x];
            if (p.sub!=1) continue;
            for (int k=0;k<4;++k) {
                int i=p.start+k;
                if (!remap[i]) continue;
                int& first=corner[y+(k>>1)][x+(k&1)];
                if (!first) first=i+1;
                else if (memcmp(&tile.vertices[i],&tile.vertices[first-1],sizeof(RwIm3DVertex))==0)
                    remap[i]=RwImVertexIndex(first+1);
            }
        }
        unsigned used=0;
        for (size_t i=0;i<remap.size();++i) if (remap[i]) {
            if (remap[i]>1) {
                remap[i]=remap[remap[i]-2];
                continue;
            }
            remap[i]=RwImVertexIndex(used);
            tile.vertices[used++]=tile.vertices[i];
        }
        for (auto& i:tile.indices) i=remap[i];
        tile.vertices.resize(used);
    }
    if (lateAge) {
        ++perf.remoteLateTiles;
        perf.remoteLateMax=std::max(perf.remoteLateMax,lateAge);
    }
    tile.remoteCells=nextRemoteCells;
    if (nextRemote.any()) {
        if (!tile.remoteMesh) tile.remoteMesh=std::make_unique<Tile::RemoteMask>();
        *tile.remoteMesh=nextRemote;
    } else tile.remoteMesh.reset();
    // A new crossing updates lastContact but older samples in that cell
    // must continue to fill, including samples shared with adjacent tiles.
    if (oldestRemote) {
        schedule(oldestRemote,remoteLifetime);
        tile.touched=true;
    }
    if (oldest) {
        schedule(oldest);
        tile.touched=true;
    }
    tile.refreshed=now;
    ++perf.builds;
    perf.buildMs+=elapsedMs(started);
}

// =========================================================================
// Persistent Static Mesh Cache + Background Static Geometry Builder
// =========================================================================
struct StaticLightParams {
    float light=1.f, lx=.55f, ly=-.36f, lz=.75f, warmth=0.f;
    float grassDepth=.5f, roadDepth=.5f;
    int snowBrightPreset=1;
    bool whiteSnowFlag=false, matchProperFlag=true;
};
struct StaticJob {
    int x=0, y=0, level=0;
    float reference=0.f;
    bool large=false, legacyLV=false;
    bool hasSurvey=false;
    Survey survey{};
    StaticLightParams lp{};
    unsigned generation=0;
    std::shared_ptr<const std::vector<Zone>> zoneSnap;
    float priorityScore=0.f;
};
struct StaticResult {
    StaticKey key{};
    unsigned generation=0;
    std::shared_ptr<StaticMesh> mesh;
    bool hasSurvey=false;
    Survey survey{};
    bool complete=false;
    bool coldMiss=false;
};

std::mutex workerMtx;
std::condition_variable workerCv;
bool workerRunning=false;
bool workerStop=false;
std::thread workerThread;
std::vector<StaticJob> workerQueue;
std::set<StaticKey> workerInFlight;
std::vector<StaticResult> workerDone;
std::shared_ptr<const std::vector<Zone>> zonesSnapshot;
unsigned zonesSnapGen=0;
bool stripWarmed=false;
unsigned stripWarmedGen=0;
float stripWarmedLight=-10.f;
int stripWarmedPreset=-1;
constexpr size_t MaxStaticCache=4096;

bool gpuSnowLit() {
    return shaders.enabled && maskStatus>=0;
}

StaticLightParams captureLightParams(float light) {
    StaticLightParams lp{};
    const auto& sun=CTimeCycle::m_VectorToSun[CTimeCycle::m_CurrentStoredValue & 15];
    float direct=shaders.ready ? shaders.sun : 0.f;
    lp.light=light;
    lp.lx=shaders.ready ? sun.x*direct : .55f;
    lp.ly=shaders.ready ? sun.y*direct : -.36f;
    lp.lz=snowSunZ();
    lp.warmth=snowWarmth();
    lp.grassDepth=grass;
    lp.roadDepth=road;
    lp.snowBrightPreset=snowBrightness;
    lp.whiteSnowFlag=whiteSnow;
    lp.matchProperFlag=matchProperSnow;
    return lp;
}

bool staticLightingMatches(const StaticMesh& sm, float light) {
    // When snowVS computes dynamic lighting on the GPU, static geometry is
    // completely invariant to time-of-day, warmth, sun angle, and SnowBrightness.
    if (gpuSnowLit()) return sm.matchProperFlag==matchProperSnow;
    return std::abs(light-sm.brightness)<=.035f &&
           sm.snowBrightPreset==snowBrightness &&
           sm.whiteSnowFlag==whiteSnow &&
           sm.matchProperFlag==matchProperSnow;
}

std::shared_ptr<const std::vector<Zone>> getZonesSnapshot() {
    unsigned gen=staticGeneration.load(std::memory_order_acquire);
    if (!zonesSnapshot || zonesSnapGen!=gen) {
        zonesSnapshot=std::make_shared<const std::vector<Zone>>(zones);
        zonesSnapGen=gen;
    }
    return zonesSnapshot;
}

void clearStaticGpu() {
    for (auto& kv:staticCache) if (kv.second) kv.second->gpu.reset();
}

void invalidateStaticCache() {
    staticGeneration.fetch_add(1,std::memory_order_release);
    staticCache.clear();
    staticColdMiss.clear();
    zonesSnapshot.reset();
    stripWarmed=false;
    std::lock_guard<std::mutex> lock(workerMtx);
    workerQueue.clear();
    workerDone.clear();
    workerInFlight.clear();
}

void trimStaticCache() {
    if (staticCache.size()<=MaxStaticCache) return;
    std::vector<std::pair<unsigned,StaticKey>> order;
    order.reserve(staticCache.size());
    for (const auto& kv:staticCache)
        order.push_back({kv.second ? kv.second->lastUse : 0u, kv.first});
    size_t drop=staticCache.size()-(MaxStaticCache-256);
    if (drop>order.size()) drop=order.size();
    std::nth_element(order.begin(),order.begin()+drop,order.end(),
        [](const auto& a,const auto& b){ return a.first<b.first; });
    for (size_t i=0;i<drop;++i) staticCache.erase(order[i].second);
}

// Pure thread-safe static coarse mesh builder (zero GTA SA / D3D9 / mutable global access).
StaticResult buildStaticTileMesh(const StaticJob& job, SurveyReader& reader) {
    StaticResult res{};
    res.key={job.x,job.y,job.level};
    res.generation=job.generation;
    if (!job.zoneSnap || job.zoneSnap->empty()) { res.coldMiss=true; return res; }
    const auto& zs=*job.zoneSnap;
    const auto& lp=job.lp;

    Survey s{};
    bool usable=job.legacyLV;
    bool complete=job.legacyLV;
    if (!job.legacyLV) {
        if (job.hasSurvey) {
            s=job.survey;
            usable=false;
            complete=true;
            for (const auto& row:s.h) for (auto v:row) {
                if (v) usable=true;
                else complete=false;
            }
        } else {
            s.x=job.x; s.y=job.y; s.level=job.level;
            unsigned seeded=0;
            if (stripSamples && job.x>=1976 && job.x<=2144 && job.y>=928 && job.y<=1824) {
                for (int j=0;j<21;++j) for (int i=0;i<21;++i) {
                    auto v=stripSample(job.x*2+i-2,job.y*2+j-2,job.level*250);
                    if (!v) continue;
                    s.h[j][i]=static_cast<unsigned short>((v&32768)|(6000+int(v&32767)-job.level*250));
                    ++seeded;
                }
            }
            if (seeded==441) {
                usable=true;
            } else if (seeded) {
                Survey local{};
                local.x=job.x; local.y=job.y; local.level=job.level;
                bool hit=loadSurvey(local,reader);
                if (hit) for (int j=0;j<21;++j) for (int i=0;i<21;++i)
                    if (!s.h[j][i]) s.h[j][i]=local.h[j][i];
                usable=hit || seeded>=400;
            } else {
                usable=loadSurvey(s,reader);
            }
            if (seeded<441 && applyBundledSurvey(s)) {
                usable=true;
            }
            complete=usable;
            if (usable) {
                for (const auto& row:s.h) for (auto v:row) if (!v) complete=false;
            }
            if (!usable && ((haveRamps && job.x>=2112 && job.x<=2272 && job.y>=752 && job.y<=928) ||
                (haveHighway && job.x>=1808 && job.x<=2272 && job.y>=816 && job.y<=856) ||
                (haveLV && job.x>=1808 && job.x<=2139 && job.y>=784 && job.y<=824) ||
                (haveEast && job.x>=2004 && job.x<=2029 && job.y>=855 && job.y<=964) ||
                (haveNorth && job.x>=1808 && job.x<=2019 && job.y>=856 && job.y<=882))) {
                for (int j=0;j<21;++j) for (int i=0;i<21;++i) {
                    float z=terrainHeight(job.x*2+i-2,job.y*2+j-2,job.reference);
                    if (z>0 && z-job.level*.25f>-5.99f && z-job.level*.25f<=2.f)
                        s.h[j][i]=static_cast<unsigned short>(6000+int(std::round((z-job.level*.25f)*1000.f)));
                }
                for (const auto& row:s.h) for (auto v:row) if (v) usable=true;
                complete=usable;
                if (usable) for (const auto& row:s.h) for (auto v:row) if (!v) complete=false;
            }
        }
        if (!usable) {
            res.coldMiss=true;
            return res;
        }
        res.hasSurvey=true;
        res.survey=s;
    }
    res.complete=complete;

    const Zone* nearby[MaxZones];
    size_t nearbyCount=0;
    for (const auto& z:zs)
        if (std::abs(job.x+4-z.x)<=z.rx*1.141f+5 && std::abs(job.y+4-z.y)<=z.ry*1.141f+5)
            nearby[nearbyCount++]=&z;
    auto depthAt=[&](float x,float y,float z,float fallback,float* lift=nullptr,float* coverage=nullptr) {
        return depthFor(x,y,z,fallback,lift,coverage,nearby,nearbyCount);
    };
    bool lifted=false;
    for (size_t i=0;i<nearbyCount;++i)
        if (nearby[i]->liftCm!=0) { lifted=true; break; }

    auto localAlbedo=[&](float variation,float margin) {
        if (lp.whiteSnowFlag) return 1.f;
        float base=lp.matchProperFlag
            ? .88f+variation-.02f*saturate((1.f-lp.light)*2.f)-.025f*margin
            : .84f+variation-.065f*saturate((1.f-lp.light)*2.f)-.035f*margin;
        return base*(lp.snowBrightPreset==0 ? .78f : lp.snowBrightPreset==2 ? 1.09f : 1.f);
    };
    auto localTint=[&](RwIm3DVertex* vertex,float shade) {
        if (lp.matchProperFlag && !lp.whiteSnowFlag) {
            int r=std::min(255,int((236+32*lp.warmth)*shade));
            int g=std::min(255,int((239+12*lp.warmth)*shade));
            int b=std::min(255,int((243-24*lp.warmth)*shade));
            RwIm3DVertexSetRGBA(vertex,r,g,b,255);
            return;
        }
        RwIm3DVertexSetRGBA(vertex,int((227+38*lp.warmth)*shade),int((237+10*lp.warmth)*shade),int((250-36*lp.warmth)*shade),255);
    };

    auto terrainAt=[&](int i,int j)->Ground {
        int gx=job.x*2+i, gy=job.y*2+j;
        if (float z=terrainHeight(gx,gy,job.reference)) return {gx,gy,z,lp.roadDepth,job.reference,0,true};
        if (job.legacyLV) return {};
        unsigned short v=s.h[j+2][i+2];
        return {gx,gy,s.level*.25f+(int(v&32767)-6000)*.001f,(v&32768)?lp.grassDepth:lp.roadDepth,job.reference,0,v!=0};
    };
    Ground grid[17][17];
    for (int j=0;j<=16;++j) for (int i=0;i<=16;++i) grid[j][i]=terrainAt(i,j);
    for (int j=1;j<16;++j) for (int i=1;i<16;++i) {
        auto& center=grid[j][i];
        if (highwayHeight(job.x*2+i,job.y*2+j,job.reference)) continue;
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
    auto neighbour=[&](int i,int j)->Ground {
        if (i>=0 && i<=16 && j>=0 && j<=16) return grid[j][i];
        return terrainAt(i,j);
    };
    const Zone* slopeZone=nullptr;
    for (size_t i=0;i<nearbyCount;++i) {
        const auto& z=*nearby[i];
        if (z.surface && (std::abs(z.slopeX)>.2f || std::abs(z.slopeY)>.2f) &&
            std::abs(job.x+4-z.x)<=z.rx+4 && std::abs(job.y+4-z.y)<=z.ry+4 &&
            std::abs(z.referenceAt(job.x+4.f,job.y+4.f)-job.reference)<4) { slopeZone=&z; break; }
    }
    bool solid[18][18]{};
    for (int y=-1;y<=16;++y) for (int x=-1;x<=16;++x) {
        auto a=neighbour(x,y), b=neighbour(x+1,y);
        auto c=neighbour(x,y+1), d=neighbour(x+1,y+1);
        if (!a.valid || !b.valid || !c.valid || !d.valid) continue;
        float top=std::max({a.z,b.z,c.z,d.z});
        float bottom=std::min({a.z,b.z,c.z,d.z});
        if (highwayHeight(a.x,a.y,job.reference) && highwayHeight(b.x,b.y,job.reference) &&
            highwayHeight(c.x,c.y,job.reference) && highwayHeight(d.x,d.y,job.reference)) {
            solid[y+1][x+1]=top-bottom<=1.05f;
            continue;
        }
        float cellRef=slopeZone ? slopeZone->referenceAt(job.x+(x+.5f)*.5f,job.y+(y+.5f)*.5f) : job.reference;
        bool terrain=top<cellRef-.18f;
        if (!terrain && bridgeSample(a.x,a.y) && bridgeSample(d.x,d.y) &&
            terrainHeight(a.x,a.y,job.reference) && terrainHeight(b.x,b.y,job.reference) &&
            terrainHeight(c.x,c.y,job.reference) && terrainHeight(d.x,d.y,job.reference)) terrain=true;
        if (!terrain && haveEast && a.x>=4026 && d.x<4057 && a.y>=1727 && d.y<1927 &&
            top-bottom<.25f && terrainHeight(a.x,a.y,job.reference) && terrainHeight(b.x,b.y,job.reference) &&
            terrainHeight(c.x,c.y,job.reference) && terrainHeight(d.x,d.y,job.reference)) terrain=true;
        if (!terrain && job.large && top<job.reference+.90f && top-bottom<.25f) {
            auto l=neighbour(x-1,y),r=neighbour(x+2,y);
            auto n=neighbour(x,y+2),s0=neighbour(x,y-1);
            terrain=(l.valid && r.valid && std::abs(l.z-a.z)<.25f && std::abs(r.z-b.z)<.25f) ||
                    (n.valid && s0.valid && std::abs(n.z-c.z)<.25f && std::abs(s0.z-a.z)<.25f);
        }
        solid[y+1][x+1]=top-bottom<=(slopeZone ? .85f : .38f) && terrain;
    }

    auto sm=std::make_shared<StaticMesh>();
    sm->reference=job.reference;
    sm->brightness=lp.light;
    sm->snowBrightPreset=lp.snowBrightPreset;
    sm->whiteSnowFlag=lp.whiteSnowFlag;
    sm->matchProperFlag=lp.matchProperFlag;
    sm->complete=complete;
    sm->revision=nextMeshRevision.fetch_add(1,std::memory_order_relaxed);

    struct Patch { int start,sub; bool edge; };
    float depths[17][17]{};
    for (int j=0;j<=16;++j) for (int i=0;i<=16;++i) {
        const auto& g=grid[j][i];
        if (g.valid) depths[j][i]=depthAt(job.x+i*.5f,job.y+j*.5f,g.z,g.depth);
    }
    std::vector<Tile::LipSample> lipTable(2048);
    Patch patches[16][16]{};
    for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
        int gx=job.x*2+x, gy=job.y*2+y;
        auto& a=grid[y][x];
        auto& b=grid[y][x+1];
        auto& c=grid[y+1][x];
        auto& d=grid[y+1][x+1];
        if (!solid[y+1][x+1]) continue;
        float fa=depths[y][x],fb=depths[y][x+1],fc=depths[y+1][x],fd=depths[y+1][x+1];
        if (fa+fb+fc+fd==0.f) continue;
        if (gy==1806 && lvWallSpan(gx*.5f+.25f) && std::abs(a.z-9.8222f)<.1f && fc+fd==0.f) continue;
        bool edge=std::max({fa,fb,fc,fd})-std::min({fa,fb,fc,fd})>.0001f;
        int sub=edge ? 2 : 1;
        if (sub>1 && (x==0 || x==15 || y==0 || y==15)) sub=4;
        int side=sub+1;
        int start=int(sm->vertices.size());
        patches[y][x]={start,sub,edge};
        sm->vertices.resize(start+side*side);
        for (int j=0;j<=sub;++j) for (int i=0;i<=sub;++i) {
            int wx=gx*Detail+i*(Detail/sub), wy=gy*Detail+j*(Detail/sub);
            float px=wx*Pitch, py=wy*Pitch;
            float u=float(i)/sub,v=float(j)/sub;
            float z=blend(blend(a.z,b.z,u),blend(c.z,d.z,u),v);
            float fallback=blend(blend(a.depth,b.depth,u),blend(c.depth,d.depth,u),v);
            float lift=0,coverage=fa,depth=0;
            Tile::LipSample* lip=nullptr;
            if (edge) {
                constexpr int span=16*Detail;
                int key=1+(wy-job.y*2*Detail)*(span+1)+(wx-job.x*2*Detail);
                lip=&lipTable[(unsigned(key)*2654435761u)>>21];
                if (lip->key!=key || lip->z!=z || lip->fallback!=fallback) {
                    constexpr float step=.12f;
                    lip->key=key; lip->z=z; lip->fallback=fallback;
                    lip->depth=depthAt(px,py,z,fallback,&lip->lift,&lip->coverage);
                    lip->sx=(depthAt(px+step,py,z,fallback)-depthAt(px-step,py,z,fallback))/(2*step);
                    lip->sy=(depthAt(px,py+step,z,fallback)-depthAt(px,py-step,z,fallback))/(2*step);
                }
                depth=lip->depth; lift=lip->lift; coverage=lip->coverage;
            } else if (sub==1 && !lifted) {
                coverage=depth=depths[y+j][x+i];
            } else depth=lifted ? depthAt(px,py,z,fallback,&lift,&coverage) : fa;
            float height=depth+lift-.004f*saturate(1.f-depth/.008f);
            float sx=2.f*blend(fb-fa,fd-fc,v);
            float sy=2.f*blend(fc-fa,fd-fb,u);
            if (lip) { sx=lip->sx; sy=lip->sy; }
            float diffuse=(lp.lz-lp.lx*sx-lp.ly*sy)/std::sqrt(1.f+sx*sx+sy*sy);
            float shade=lp.light*saturate(.54f+.44f*diffuse);
            int k=start+j*side+i;
            auto* vertex=&sm->vertices[k];
            vertex->v=coverage;
            float margin=saturate(1.f-depth/.16f);
            float variation=.018f*powder(px*.76f,py*.76f)+(.012f+.032f*margin)*powder(px*3.1f,py*3.1f);
            float varMarg=variation-(lp.matchProperFlag?.025f:.035f)*margin;
            if (!lp.whiteSnowFlag) {
                shade*=localAlbedo(variation,margin);
            }
            RwIm3DVertexSetPos(vertex,px,py,z+height);
            packSnowNormal(vertex,sx,sy,0.f,varMarg);
            vertex->u=std::max(0.f,height);
            localTint(vertex,shade);
        }
        auto closeEdge=[&](int first,int stride,float z0,float z1) {
            int bottom=int(sm->vertices.size());
            for (int n=0;n<=sub;++n) {
                auto vertex=sm->vertices[first+n*stride];
                vertex.u=0;
                vertex.objVertex.z=blend(z0,z1,float(n)/sub)-.12f;
                vertex.objNormal={0.f,0.f,-1.f};
                RwIm3DVertexSetRGBA(&vertex,int(115*lp.light),int(124*lp.light),int(138*lp.light),255);
                sm->vertices.push_back(vertex);
                if (n==0) continue;
                int hi=first+n*stride, lo=bottom+n;
                for (int index:{hi-stride,hi,lo,hi-stride,lo,lo-1})
                    sm->indices.push_back(RwImVertexIndex(index));
            }
        };
        if (y==0 || !solid[y][x+1]) closeEdge(start,1,a.z,b.z);
        if (y==15 || !solid[y+2][x+1]) closeEdge(start+sub*side,1,c.z,d.z);
        if (x==0 || !solid[y+1][x]) closeEdge(start,side,a.z,c.z);
        if (x==15 || !solid[y+1][x+2]) closeEdge(start+sub,side,b.z,d.z);
    }

    bool merged[16][16]{};
    if (!lifted) {
        auto flatCell=[&](int x,int y) {
            const auto& p=patches[y][x];
            return !merged[y][x] && p.sub==1 && !p.edge && depths[y][x]>.04f;
        };
        for (int y=0;y<15;++y) for (int x=0;x<15;++x) {
            if (!flatCell(x,y)) continue;
            float z=grid[y][x].z;
            float dx=grid[y][x+1].z-z,dy=grid[y+1][x].z-z;
            auto fits=[&](int i,int j) {
                return std::abs(grid[y+j][x+i].z-(z+i*dx+j*dy))<.015f;
            };
            int width=16-x,w=0,h=0,saved=0;
            for (int j=0;y+j<16 && width>=2;++j) {
                if (!fits(0,j+1)) break;
                int i=0;
                while (i<width && flatCell(x+i,y+j) && fits(i+1,j+1) && (j || fits(i+1,0))) ++i;
                width=i;
                int gain=width*(j+1)-width-(j+1);
                if (gain>saved) { w=width; h=j+1; saved=gain; }
            }
            if (!saved) continue;
            int centre=patches[y+h/2][x+w/2].start;
            auto emit=[&](int a,int b) {
                for (int i:{centre,a,b}) sm->indices.push_back(RwImVertexIndex(i));
            };
            for (int i=x;i<x+w;++i) {
                int bottom=patches[y][i].start,top=patches[y+h-1][i].start;
                emit(bottom,bottom+1);
                emit(top+3,top+2);
            }
            for (int j=y;j<y+h;++j) {
                int left=patches[j][x].start,right=patches[j][x+w-1].start;
                emit(left+2,left);
                emit(right+1,right+3);
                std::fill_n(&merged[j][x],w,true);
            }
        }
    }
    for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
        const auto& patch=patches[y][x];
        int sub=patch.sub;
        if (!sub || merged[y][x]) continue;
        auto stride=[&](int nx,int ny) {
            int other=(nx<0 || nx>=16 || ny<0 || ny>=16) ? 4 : patches[ny][nx].sub;
            return other && other<sub ? sub/other : 1;
        };
        int top=stride(x,y-1),bottom=stride(x,y+1),left=stride(x-1,y),right=stride(x+1,y);
        int side=sub+1;
        auto index=[&](int i,int j) {
            if (!j) i-=i%top;
            else if (j==sub) i+=(sub-i)%bottom;
            if (!i) j-=j%left;
            else if (i==sub) j+=(sub-j)%right;
            return patch.start+j*side+i;
        };
        auto triangle=[&](int a,int b,int c) {
            if (a==b || b==c || c==a) return;
            if (patch.edge && sm->vertices[a].v+sm->vertices[b].v+sm->vertices[c].v<=0) return;
            for (int k:{a,b,c}) sm->indices.push_back(RwImVertexIndex(k));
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
    if (!sm->indices.empty()) {
        std::vector<RwImVertexIndex> remap(sm->vertices.size(),0);
        for (auto i:sm->indices) remap[i]=1;
        int corner[17][17]{};
        for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
            const auto& p=patches[y][x];
            if (p.sub!=1) continue;
            for (int k=0;k<4;++k) {
                int i=p.start+k;
                if (!remap[i]) continue;
                int& first=corner[y+(k>>1)][x+(k&1)];
                if (!first) first=i+1;
                else if (memcmp(&sm->vertices[i],&sm->vertices[first-1],sizeof(RwIm3DVertex))==0)
                    remap[i]=RwImVertexIndex(first+1);
            }
        }
        unsigned used=0;
        for (size_t i=0;i<remap.size();++i) if (remap[i]) {
            if (remap[i]>1) {
                remap[i]=remap[remap[i]-2];
                continue;
            }
            remap[i]=RwImVertexIndex(used);
            sm->vertices[used++]=sm->vertices[i];
        }
        for (auto& i:sm->indices) i=remap[i];
        sm->vertices.resize(used);
        sm->vertices.shrink_to_fit();
        sm->indices.shrink_to_fit();
    } else {
        std::vector<RwIm3DVertex>().swap(sm->vertices);
        std::vector<RwImVertexIndex>().swap(sm->indices);
    }
    res.mesh=std::move(sm);
    return res;
}

void staticWorkerLoop() {
    SurveyReader reader;
    for (;;) {
        StaticJob job{};
        {
            std::unique_lock<std::mutex> lock(workerMtx);
            workerCv.wait(lock,[]{ return workerStop || !workerQueue.empty(); });
            if (workerStop) return;
            // Pop highest priority (lowest priorityScore)
            auto best=std::min_element(workerQueue.begin(),workerQueue.end(),
                [](const StaticJob& a,const StaticJob& b){ return a.priorityScore<b.priorityScore; });
            job=std::move(*best);
            *best=std::move(workerQueue.back());
            workerQueue.pop_back();
        }
        StaticKey key{job.x,job.y,job.level};
        if (job.generation==staticGeneration.load(std::memory_order_acquire)) {
            StaticResult res=buildStaticTileMesh(job,reader);
            std::lock_guard<std::mutex> lock(workerMtx);
            workerInFlight.erase(key);
            if (!workerStop && res.generation==staticGeneration.load(std::memory_order_acquire))
                workerDone.push_back(std::move(res));
        } else {
            std::lock_guard<std::mutex> lock(workerMtx);
            workerInFlight.erase(key);
        }
    }
}

void ensureStaticWorker() {
    if (workerRunning) return;
    workerStop=false;
    workerRunning=true;
    workerThread=std::thread(staticWorkerLoop);
}

void stopStaticWorker() {
    if (!workerRunning) return;
    {
        std::lock_guard<std::mutex> lock(workerMtx);
        workerStop=true;
        workerQueue.clear();
    }
    workerCv.notify_all();
    if (workerThread.joinable()) workerThread.join();
    workerRunning=false;
    workerDone.clear();
    workerInFlight.clear();
}

void attachStaticMesh(Tile& t, const std::shared_ptr<StaticMesh>& sm, unsigned now) {
    sm->lastUse=++staticUseTick;
    t.remoteMesh.reset();
    t.staticMesh=sm;
    t.deformed=false;
    t.roadPreview=false;
    t.coarse=true;
    t.revision=sm->revision;
    t.brightness=sm->brightness;
    t.reference=sm->reference;
    t.checked=sm->complete;
    t.usable=true;
    t.refreshed=now;
    t.touched=false;
    t.cells=0;
    t.pathRange=false;
    t.hasPath=false;
    t.gpu.reset();
    t.lips.reset();
    if (!t.vertices.empty()) std::vector<RwIm3DVertex>().swap(t.vertices);
    if (!t.indices.empty()) std::vector<RwImVertexIndex>().swap(t.indices);
}

bool isInscriptionTile(int x,int y) {
    return (std::abs(x*2*Detail+64-Inscription::X)<120 && std::abs(y*2*Detail+64-Inscription::Y)<96) ||
           (std::abs(x*2*Detail+64-Inscription::CreditX)<140 && std::abs(y*2*Detail+64-Inscription::CreditY)<96);
}

bool tileNeedsDeformation(const Tile& t, float range2, unsigned now) {
    if (t.touched || t.cells!=0) return true;
    const bool hasClean=t.cleanAt!=0;
    auto newer=[&](unsigned ts) {
        return ts && (!hasClean || int(ts-t.cleanAt)>0);
    };
    if (t.dirty && now-t.dirty<lifetime && newer(t.dirty)) return true;
    if (playerTrail(t.x,t.y,now) && newer(localTrail(t.x,t.y).time)) return true;
    const float remLim=RemoteCarRange+26.f;
    if (range2<=remLim*remLim) {
        const auto& rm=remoteTrails[(t.x>>3)&127][(t.y>>3)&127];
        if (rm.time && rm.x==t.x && rm.y==t.y && now-rm.time<lifetime && newer(rm.time)) return true;
    }
    for (const auto& st:stains) {
        if (st.amount && now-st.time<lifetime && newer(st.time) &&
            std::abs(st.x-t.x-4.f)<4.5f && std::abs(st.y-t.y-4.f)<4.5f)
            return true;
    }
    if (isInscriptionTile(t.x,t.y)) return true;
    if (pageCount && range2<=remLim*remLim) {
        int bx=t.x>>1, by=t.y>>1;
        for (int j=-1;j<=4;++j) for (int i=-1;i<=4;++i) {
            int px=bx+i, py=by+j;
            auto slot=pageMap[px&511][py&511];
            while (slot) {
                const auto& pg=pages[slot-1];
                if (pg.x==px && pg.y==py && now-pg.written<lifetime && newer(pg.written)) return true;
                slot=pg.next;
            }
        }
    }
    if (showPaths(t,range2)) {
        for (const auto& z:zones)
            if (pathCrosses(z,t,now) && (!hasClean || !t.cleanPathRange || int(z.pathTime-t.cleanAt)>0))
                return true;
    }
    return false;
}

void enqueueStaticJob(const Tile& t, float reference, bool large, const StaticLightParams& lp,
                      const std::shared_ptr<const std::vector<Zone>>& snap, unsigned gen, float priorityScore) {
    int level=int(std::round(reference*4));
    StaticKey key{t.x,t.y,level};
    if ((!t.survey || !t.usable || t.survey->level!=level) && staticColdMiss.count(key)) return;
    std::lock_guard<std::mutex> lock(workerMtx);
    if (workerInFlight.count(key) || workerQueue.size()>=4096) return;
    workerInFlight.insert(key);
    StaticJob job{};
    job.x=t.x; job.y=t.y; job.level=level;
    job.reference=reference;
    job.large=large;
    job.legacyLV=t.legacyLV;
    if (t.survey && t.usable && t.survey->level==level) {
        job.hasSurvey=true;
        job.survey=*t.survey;
    }
    job.lp=lp;
    job.generation=gen;
    job.zoneSnap=snap;
    job.priorityScore=priorityScore;
    workerQueue.push_back(std::move(job));
    staticWorkerQueuedMax=std::max(staticWorkerQueuedMax,unsigned(workerQueue.size()));
    workerCv.notify_one();
}

void drainStaticWorker(unsigned now, bool updateCount) {
    std::vector<StaticResult> ready;
    {
        std::lock_guard<std::mutex> lock(workerMtx);
        if (workerDone.empty()) return;
        ready.swap(workerDone);
    }
    unsigned curGen=staticGeneration.load(std::memory_order_acquire);
    for (auto& r:ready) {
        if (r.generation!=curGen) continue;
        if (r.coldMiss || !r.mesh) {
            if (r.coldMiss) staticColdMiss.insert(r.key);
            continue;
        }
        staticColdMiss.erase(r.key);
        ++staticWorkerBuilt;
        r.mesh->lastUse=++staticUseTick;
        staticCache[r.key]=r.mesh;
        int id=tileSlot(r.key[0],r.key[1]);
        if (id && size_t(id)<=tiles.size()) {
            auto& t=tiles[id-1];
            if (t.x==r.key[0] && t.y==r.key[1]) {
                if (r.hasSurvey && (!t.survey || t.survey->level!=r.key[2] || (!t.checked && r.complete))) {
                    t.survey=std::make_unique<Survey>(r.survey);
                    t.usable=true;
                    t.checked=r.complete;
                }
                // Keep the worker's survey but do not reset contact timing with a blank mesh.
                if (!t.deformed && !t.remotePending && !t.touched) {
                    if (updateCount) count-=int(t.indexCount());
                    attachStaticMesh(t,r.mesh,now);
                    if (updateCount) count+=int(t.indexCount());
                }
            }
        }
    }
    trimStaticCache();
}

float tileReference(const Tile& tile,bool& large);
void enqueueStripWarmup(float light) {
    unsigned gen=staticGeneration.load(std::memory_order_acquire);
    if (stripWarmed && stripWarmedGen==gen &&
        (gpuSnowLit() || (std::abs(light-stripWarmedLight)<=.035f && stripWarmedPreset==snowBrightness)))
        return;
    if (zones.empty() || !stripSamples) return;
    ensureStaticWorker();
    auto snap=getZonesSnapshot();
    auto lp=captureLightParams(light);
    stripWarmed=true;
    stripWarmedGen=gen;
    stripWarmedLight=light;
    stripWarmedPreset=snowBrightness;
    // Collect unique 8m tiles across the full LV Strip (South Interchange to North LV).
    std::set<std::pair<int,int>> seen;
    for (const auto& z:zones) {
        float ex=z.rx*(z.rectangle?1.f:1.14f), ey=z.ry*(z.rectangle?1.f:1.14f);
        if (z.x+ex<1776 || z.x-ex>2552 || z.y+ey<752 || z.y-ey>2536) continue;
        int x0=int(std::floor(std::max(1776.f,z.x-ex)/8.f))*8;
        int y0=int(std::floor(std::max(752.f,z.y-ey)/8.f))*8;
        int x1=int(std::ceil(std::min(2552.f,z.x+ex)/8.f))*8;
        int y1=int(std::ceil(std::min(2536.f,z.y+ey)/8.f))*8;
        for (int x=x0;x<x1;x+=8) for (int y=y0;y<y1;y+=8) {
            if (!stripRoad(x,y) && !bakedRoad(x,y)) continue;
            if (z.surface && !z.surface->intersects(x-z.x+z.rx,y-z.y+z.ry)) continue;
            seen.insert({x,y});
        }
    }
    // Order core Strip (South Interchange -> mid Strip -> North Strip) first so
    // the highest-traffic corridor is ready immediately.
    std::vector<std::pair<int,int>> ordered(seen.begin(),seen.end());
    std::sort(ordered.begin(),ordered.end(),[](const std::pair<int,int>& a,const std::pair<int,int>& b){
        float da=(a.first+4.f-2056.f)*(a.first+4.f-2056.f)*4.f+(a.second+4.f-1200.f)*(a.second+4.f-1200.f);
        float db=(b.first+4.f-2056.f)*(b.first+4.f-2056.f)*4.f+(b.second+4.f-1200.f)*(b.second+4.f-1200.f);
        return da<db;
    });
    std::lock_guard<std::mutex> lock(workerMtx);
    for (const auto& xy:ordered) {
        if (workerQueue.size()>=3800) break;
        Tile tmp{xy.first,xy.second};
        bool large=false;
        float ref=tileReference(tmp,large);
        int level=int(std::round(ref*4));
        StaticKey key{xy.first,xy.second,level};
        auto it=staticCache.find(key);
        if (it!=staticCache.end() && it->second && staticLightingMatches(*it->second,light)) continue;
        if (staticColdMiss.count(key) || workerInFlight.count(key)) continue;
        workerInFlight.insert(key);
        StaticJob job{};
        job.x=xy.first; job.y=xy.second; job.level=level;
        job.reference=ref;
        job.large=large;
        job.legacyLV=coveredTile(xy.first,xy.second,ref);
        job.lp=lp;
        job.generation=gen;
        job.zoneSnap=snap;
        float dx=xy.first+4.f-2056.f, dy=xy.second+4.f-1200.f;
        job.priorityScore=2e7f+dx*dx*4.f+dy*dy; // Below active visible tiles, runs in spare background time
        workerQueue.push_back(std::move(job));
    }
    staticWorkerQueuedMax=std::max(staticWorkerQueuedMax,unsigned(workerQueue.size()));
    workerCv.notify_one();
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
                out->objNormal={0.f,0.f,0.f};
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
    notifySnow(placeFigure(p,-dir.x,-dir.y,false) ?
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
void processSingleplayerCheats() {
    if (GetModuleHandleA("samp.dll") || CTimer::m_UserPause || SampUtils::IsInputActive())
        return;
    HWND fg=GetForegroundWindow();
    DWORD pid=0;
    if (!fg || (GetWindowThreadProcessId(fg,&pid), pid!=GetCurrentProcessId())) return;
    static char buf[17]{};
    static size_t len=0;
    static bool prev[26]{};
    for (int i=0;i<26;++i) {
        bool down=(GetAsyncKeyState('A'+i)&0x8000)!=0;
        if (down && !prev[i]) {
            char ch=char('A'+i);
            if (len==16) { memmove(buf,buf+1,15); buf[15]=ch; }
            else { buf[len++]=ch; buf[len]=0; }
            auto endsWith=[&](const char* code) {
                size_t n=strlen(code);
                return len>=n && memcmp(buf+len-n,code,n)==0;
            };
            if (endsWith("SNOWADD")) { snowbank("30"); len=0; buf[0]=0; }
            else if (endsWith("SNOWBANK")) { snowbank(selecting ? "end 30" : "start"); len=0; buf[0]=0; }
            else if (endsWith("SNOWUNDO")) { snowbank("undo"); len=0; buf[0]=0; }
            else if (endsWith("SNOWCANCEL")) { snowbank("cancel"); len=0; buf[0]=0; }
            else if (endsWith("SNOWMAN")) { snowman(""); len=0; buf[0]=0; }
            else if (endsWith("SNOWHELP")) { snowbank("help"); len=0; buf[0]=0; }
        }
        prev[i]=down;
    }
}
void streamTiles(float light,unsigned now,bool extra);
void update() {
    if (!configured) initializeSnow();
    static bool queued=false;
    if (!queued) {
        SampUtils::RegisterChatCommand("snowbank",snowbank);
        SampUtils::RegisterChatCommand("snowman",snowman);
        queued=true;
    }
    SampUtils::ProcessChatCommands();
    processSingleplayerCheats();
    static unsigned nextCheck,lastUpdate;
    unsigned now=CTimer::m_snTimeInMilliseconds;
    if (!extras.empty() && int(now-nextCheck)>=0) {
        // Follow the Winter menu only when Proper Shaders supplies this option.
        const int parked=GetPrivateProfileIntA("SnowCoverage","ParkedCars",-1,extras.c_str());
        if ((parked==0 || parked==1) && carSnowEnabled!=(parked!=0)) {
            carSnowEnabled=parked!=0;
            WritePrivateProfileStringA("SnowTrails","CarSnow",parked?"1":"0",iniPath.c_str());
        }
        const bool winterOn = (GetPrivateProfileIntA("SnowCoverage","Enabled",0,extras.c_str())!=0) ||
                              (GetPrivateProfileIntA("Snowfall","Enabled",0,extras.c_str())!=0);
        active=snowEnabled && winterOn;
        nextCheck=now+750;
    }
    auto* player=FindPlayerPed();
    if (!active || !player || CGame::currArea || player->m_nAreaCode) {
        preview.clear();
        if (!tiles.empty()) { tiles.clear(); rescan=true; }
        if (editor.index>=0) finishEdit(false);
        count=0;
        return;
    }
    const bool tick=rescan || now-lastUpdate>=32;
    if (tick) lastUpdate=now;
    count=0;
    auto* car=FindPlayerVehicle();
    CEntity* actor=car ? static_cast<CEntity*>(car) : static_cast<CEntity*>(player);
    if (!actor->m_matrix) return;
    auto p=actor->GetPosition();

    focusX=p.x; focusY=p.y; focusZ=p.z;
    static unsigned lastScan;
    static CVector lastCenter{0,0,0};
    if (tick && (rescan || !lastScan || now-lastScan>500 || std::hypot(p.x-lastCenter.x,p.y-lastCenter.y)>5.f)) {
        rescan=false;
        lastScan=now;
        lastCenter=p;
        struct Candidate { int x,y; float d,rank; bool lv; };
        static std::vector<Candidate> candidates;
        candidates.clear();
        // Window width is below 192 grid squares at the maximum radius.
        static int slots[192][192];
        memset(slots,0,sizeof slots);
        auto slot=[](int x,int y)->int& {return slots[(x/8%192+192)%192][(y/8%192+192)%192];};
        for (auto& zone:zones) {
            float ex=zone.rx*(zone.rectangle?1.f:1.14f),ey=zone.ry*(zone.rectangle?1.f:1.14f);
            float gap=std::hypot(std::max(0.f,std::abs(zone.x-p.x)-ex),std::max(0.f,std::abs(zone.y-p.y)-ey));
            // A quick return across the streaming boundary must not roll a fresh layout.
            if (gap>drawDistance+16.f) {
                if (zone.visited) {
                    if (!zone.pathAwaySince) zone.pathAwaySince=now;
                    if (now-zone.pathAwaySince>=300000u && now-zone.pathTime>=lifetime)
                        zone.visited=false;
                }
                continue;
            }
            zone.pathAwaySince=0;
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
                    if (zone.surface && !zone.surface->intersects(x-zone.x+zone.rx,y-zone.y+zone.ry)) continue;
                    bool lv=coveredTile(x,y,zone.referenceAt(x+4.f,y+4.f));
                    int old=tileSlot(x,y);
                    bool kept=old && size_t(old)<=tiles.size() && tiles[old-1].x==x && tiles[old-1].y==y;
                    candidates.push_back({x,y,d,std::sqrt(d)-(kept?16.f:0.f),lv});
                    id=int(candidates.size());
                }
        }
        // Keep a lightweight continuation of the highway beyond the resident
        // circle. Never displace a nearby tile to admit a distant one.
        constexpr size_t limit=768;
        auto nearer=[](const Candidate& a,const Candidate& b){return a.d<b.d;};
        if (candidates.size()>limit) {
            std::nth_element(candidates.begin(),candidates.begin()+limit,candidates.end(),
                [](const Candidate& a,const Candidate& b){return a.rank<b.rank;});
            auto end=std::remove_if(candidates.begin()+limit,candidates.end(),[](const Candidate& c) {
                if (c.d>510.f*510.f) return true;
                // Include both shoulders and the on/off ramps in the highway window.
                return !bakedRoad(c.x,c.y) && !stripRoad(c.x,c.y);
            });
            candidates.erase(end,candidates.end());
            // Bound additional road meshes independently of placement count.
            // Prefer in-frustum road tiles ahead of distant out-of-frustum tiles.
            if (candidates.size()>2048) {
                auto* cam=RwCameraGetCurrentCamera();
                std::nth_element(candidates.begin()+limit,candidates.begin()+2048,candidates.end(),
                    [&](const Candidate& a,const Candidate& b) {
                        if (cam) {
                            RwSphere sa{{a.x+4.f,a.y+4.f,p.z},18.f}, sb{{b.x+4.f,b.y+4.f,p.z},18.f};
                            bool visA=RwCameraFrustumTestSphere(cam,&sa)!=rwSPHEREOUTSIDE;
                            bool visB=RwCameraFrustumTestSphere(cam,&sb)!=rwSPHEREOUTSIDE;
                            if (visA!=visB) return visA;
                        }
                        return a.rank<b.rank;
                    });
                candidates.resize(2048);
            }
        }
        // Selection above still uses real distances. Only reorder the build
        // queue. Protect the immediate vicinity even when reversing or turning.
        if (auto* camera=RwCameraGetCurrentCamera()) {
            for (auto& c:candidates) if (c.d>40.f*40.f) {
                RwSphere bounds{{c.x+4.f,c.y+4.f,p.z},16.f};
                if (RwCameraFrustumTestSphere(camera,&bounds)==rwSPHEREOUTSIDE) {
                    float order=std::sqrt(c.d)+64.f;
                    c.d=order*order;
                }
            }
        }
        std::sort(candidates.begin(),candidates.end(),nearer);
        memset(slots,0,sizeof slots);
        for (size_t i=0;i<tiles.size();++i) slot(tiles[i].x,tiles[i].y)=int(i+1);
        static std::vector<Tile> next;
        next.reserve(std::max(limit,candidates.size()));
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
        memset(tileSlots,0,sizeof tileSlots);
        for (size_t i=0;i<tiles.size();++i) tileSlot(tiles[i].x,tiles[i].y)=int(i+1);
    }
    float hour=float(CClock::ms_nGameClockHours)+CClock::ms_nGameClockMinutes/60.f;
    float light=snowDayLight(hour);
    if (tick) updateSnowmen(p,light,now);
    else for (const auto& f:figures) count+=int(f.mesh.indices.size());
    if (tiles.empty()) return;
    if (tick) {
        activeCells=0;
        for (const auto& t:tiles) activeCells+=t.cells;
        probeBudget=1350;
        localStamp=true;
        if (car || snowDepth(p.x,p.y,p.z,1.f)>0 || snowDepth(p.x,p.y,p.z-.95f,1.f)>0) imprint(local,actor,car,p,now);
        else local.lastActor=nullptr;
        localStamp=false;
        auto walkStart=Clock::now();
        updateWalkers(player,p,now);
        perf.walkMs+=elapsedMs(walkStart);
        updateCars(car,p,now);
    }

    // Keep recording the same live traffic in both hidden benchmark phases.
    if (bench.phase==4) {
        for (const auto& t:tiles) count+=int(t.indexCount());
        return;
    }

    streamLight=light;
    streamTiles(light,now,false);
}

float tileReference(const Tile& tile,bool& large) {
    auto distance=[&](const Zone& zone) {
        float dx=std::abs(zone.x-tile.x-4.f),dy=std::abs(zone.y-tile.y-4.f);
        return std::max(0.f,dx-zone.rx)+std::max(0.f,dy-zone.ry)+.001f*(dx+dy);
    };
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
    large=std::max(closest->rx,closest->ry)>40.f;
    return reference;
}
void streamTiles(float light,unsigned now,bool extra) {
    ensureStaticWorker();
    drainStaticWorker(now,extra);
    if (!extra) enqueueStripWarmup(light);

    auto* view=RwCameraGetCurrentCamera();
    auto defer=[&](const Tile& t) {
        if (!view || !t.refreshed || now-t.refreshed>=1000u) return false;
        float dx=t.x+4.f-focusX,dy=t.y+4.f-focusY;
        if (dx*dx+dy*dy<24.f*24.f) return false;
        RwSphere bounds{{t.x+4.f,t.y+4.f,t.reference-1.f},18.f};
        return RwCameraFrustumTestSphere(view,&bounds)==rwSPHEREOUTSIDE;
    };

    // Fast path: bind already-cached StaticMesh entries immediately (O(log N), zero CPU rebuild)
    // and enqueue missing static road/corridor tiles to the background worker.
    if (!zones.empty()) {
        auto snap=getZonesSnapshot();
        auto lp=captureLightParams(light);
        unsigned curGen=staticGeneration.load(std::memory_order_acquire);
        int enqueued=0;
        for (auto& t:tiles) {
            float dx=t.x+4.f-focusX, dy=t.y+4.f-focusY;
            float r2=dx*dx+dy*dy;
            // Already has an up-to-date static mesh and doesn't need deformation -> fast skip!
            if (t.staticMesh && !t.deformed && staticLightingMatches(*t.staticMesh,light) &&
                !tileNeedsDeformation(t,r2,now)) {
                t.staticMesh->lastUse=++staticUseTick;
                continue;
            }
            if (tileNeedsDeformation(t,r2,now)) continue;
            bool large=false;
            float ref=t.refreshed ? t.reference : tileReference(t,large);
            int level=int(std::round(ref*4));
            StaticKey key{t.x,t.y,level};
            auto it=staticCache.find(key);
            if (it!=staticCache.end() && it->second) {
                auto& sm=it->second;
                bool lightOk=staticLightingMatches(*sm,light);
                if (t.staticMesh!=sm) {
                    if (extra) count-=int(t.indexCount());
                    attachStaticMesh(t,sm,now);
                    if (extra) count+=int(t.indexCount());
                    ++staticCacheHits;
                }
                if (!lightOk && enqueued<96) {
                    if (!t.refreshed) ref=tileReference(t,large);
                    else { bool tmp=false; tileReference(t,large); }
                    bool inView=!view;
                    if (view) {
                        RwSphere bounds{{t.x+4.f,t.y+4.f,ref-1.f},10.f};
                        inView=RwCameraFrustumTestSphere(view,&bounds)!=rwSPHEREOUTSIDE;
                    }
                    enqueueStaticJob(t,ref,large,lp,snap,curGen,inView ? r2 : r2+1e7f);
                    ++enqueued;
                }
            } else if (enqueued<160 && !staticColdMiss.count(key)) {
                if (!t.refreshed) ref=tileReference(t,large);
                else { tileReference(t,large); }
                bool inView=!view;
                if (view) {
                    RwSphere bounds{{t.x+4.f,t.y+4.f,ref-1.f},10.f};
                    inView=RwCameraFrustumTestSphere(view,&bounds)!=rwSPHEREOUTSIDE;
                }
                enqueueStaticJob(t,ref,large,lp,snap,curGen,inView ? r2 : r2+1e7f);
                ++enqueued;
            }
        }
    }

    // Limit timed refills to the single oldest ready deformed mesh each frame
    // (two only if both are within 45 m) so distant refill ticks never double-spike frame time.
    Tile* overdue[2]{};
    if (!extra) for (auto& t:tiles)
        if (t.refreshed && t.deformed && t.touched && int(now-t.nextChange)>=0 && !defer(t)) {
            if (!overdue[0] || int(t.nextChange-overdue[0]->nextChange)<0) {
                overdue[1]=overdue[0];
                overdue[0]=&t;
            } else if (!overdue[1] || int(t.nextChange-overdue[1]->nextChange)<0) {
                overdue[1]=&t;
            }
        }
    if (overdue[1]) {
        float dx=overdue[1]->x+4.f-focusX, dy=overdue[1]->y+4.f-focusY;
        if (dx*dx+dy*dy>45.f*45.f) overdue[1]=nullptr;
    }

    auto streamStart=Clock::now();
    streamPending=false;
    int reads=8, builds=extra?4:6, roadBuilds=extra?10:16;

    // Temporary 9x9 preview ONLY for truly unready visible road tiles while the background
    // worker catches up or when a cold-cache tile awaits collision raycasts.
    if (!extra && !zones.empty()) {
        int remaining=12;
        for (auto& t:tiles) {
            if (t.refreshed || t.hasMesh()) continue;
            if (!stripRoad(t.x,t.y) && !bakedRoad(t.x,t.y)) continue;
            float dx=t.x+4.f-focusX,dy=t.y+4.f-focusY;
            if (dx*dx+dy*dy>250.f*250.f) continue;
            bool large=false;
            float reference=tileReference(t,large);
            RwSphere bounds{{t.x+4.f,t.y+4.f,reference-1.f},10.f};
            if (view && RwCameraFrustumTestSphere(view,&bounds)==rwSPHEREOUTSIDE) continue;
            if (elapsedMs(streamStart)>=.35) break;
            t.brightness=light;
            rebuild(t,reference,now,light,large,true);
            ++priorityPreviews;
            --roadBuilds;
            if (!--remaining) break;
        }
    }

    SurveyReader reader;
    probeBudget=441;
    int spareSurveys=extra?0:2;
    // Promote nearest missing/incomplete visible tile (within 88 m) or visible roadPreview
    // BEFORE fresh traffic track rebuilds can consume the 1.35 ms frame budget!
    Tile* promote=nullptr;
    if (!extra) for (auto& t:tiles) {
        if (t.legacyLV || t.checked) continue;
        float dx=t.x+4.f-focusX,dy=t.y+4.f-focusY;
        float r2=dx*dx+dy*dy;
        if (r2>88.f*88.f) continue;
        if (!surveyReadyToRetry(t,std::sqrt(r2),now)) continue;
        if (view) {
            RwSphere bounds{{t.x+4.f,t.y+4.f,t.refreshed?t.reference-1.f:focusZ},10.f};
            if (RwCameraFrustumTestSphere(view,&bounds)==rwSPHEREOUTSIDE) continue;
        }
        promote=&t;
        break;
    }
    if (!promote && !extra && view) for (auto& t:tiles) {
        float dx=t.x+4.f-focusX,dy=t.y+4.f-focusY;
        float r2=dx*dx+dy*dy;
        if (!t.roadPreview || r2>160.f*160.f || !t.hasMesh()) continue;
        if (t.survey && !t.usable && (r2>112.f*112.f || !surveyReadyToRetry(t,std::sqrt(r2),now))) continue;
        RwSphere bounds{{t.x+4.f,t.y+4.f,t.reference-1.f},10.f};
        if (RwCameraFrustumTestSphere(view,&bounds)==rwSPHEREOUTSIDE) continue;
        promote=&t;
        break;
    }

    // Spend one existing slot on waiting visible traffic on alternate frames.
    // Missing ground retains priority. Leave the other frames nearest-first.
    Tile* traffic=nullptr;
    if (!extra && !promote && (CTimer::m_FrameCounter&1)) {
        unsigned best=0;
        for (auto& t:tiles) {
            if (!t.remotePending) continue;
            unsigned wait=now-t.remotePending;
            if (wait>=lifetime && now-t.dirty>=lifetime) { t.remotePending=0; continue; }
            if (wait<50 || (t.refreshed && now-t.refreshed<50) || !t.usable) continue;
            float dx=t.x+4.f-focusX,dy=t.y+4.f-focusY;
            float d2=dx*dx+dy*dy;
            if (d2>RemoteCarRange*RemoteCarRange) continue;
            unsigned score=std::min(wait,2000u)+(d2<36.f*36.f?100u:0u);
            if (score<=best) continue;
            RwSphere bounds{{t.x+4.f,t.y+4.f,t.reference-1.f},10.f};
            if (view && RwCameraFrustumTestSphere(view,&bounds)==rwSPHEREOUTSIDE) continue;
            traffic=&t;
            best=score;
        }
        if (traffic) promote=traffic;
    }

    for (size_t idx=0;idx<tiles.size()+(promote?1u:0u);++idx) {
        bool priority=promote && idx==0;
        auto& tile=priority?*promote:tiles[idx-(promote?1u:0u)];
        if (!priority && &tile==promote) continue;
        if (extra) {
            if (!builds && !roadBuilds) break;
            if (tile.refreshed && !tile.roadPreview) continue;
        } else count+=int(tile.indexCount());
        if (!tile.refreshed || (tile.roadPreview &&
            (!tile.retry || int(now-tile.retry)>=0) &&
            std::abs(tile.x+4.f-focusX)<=220.f && std::abs(tile.y+4.f-focusY)<=220.f))
            streamPending=true;
        if (!builds && !roadBuilds) continue;
        float dxFocus=tile.x+4.f-focusX,dyFocus=tile.y+4.f-focusY;
        float range2=dxFocus*dxFocus+dyFocus*dyFocus;
        if (extra && view && range2>36.f*36.f) {
            RwSphere bounds{{tile.x+4.f,tile.y+4.f,focusZ},32.f};
            if (RwCameraFrustumTestSphere(view,&bounds)==rwSPHEREOUTSIDE) continue;
        }

        const bool needsDeform=tileNeedsDeformation(tile,range2,now);
        // Untouched tile with a COMPLETE, up-to-date StaticMesh (or out of survey range)
        // needs ZERO main-thread work! Incomplete static tiles within 88 m fall through
        // so prepareSurvey() can fill their missing edge samples as soon as collision streams.
        if (tile.staticMesh && (tile.checked || range2>=88.f*88.f) && !tile.deformed && !needsDeform && staticLightingMatches(*tile.staticMesh,light)) {
            continue;
        }

        bool coarse=!needsDeform && useCoarse(tile,range2,now);
        bool distantRoad=false;
        // Only use 9x9 roadPreview for genuinely unsurveyed distant tiles (never override a known survey!).
        bool junction=tile.x>=1776 && tile.x<=2112 && tile.y>=776 && tile.y<=912;
        bool stripPreview=stripRoad(tile.x,tile.y) &&
            (!bakedRoad(tile.x,tile.y) || (tile.x>=2024 && tile.x<=2104));
        if (coarse && tile.survey && !tile.usable && range2>112.f*112.f && !tile.legacyLV && (stripPreview || junction))
            distantRoad=true;

        if (extra && tile.refreshed && distantRoad) continue;
        if (!(distantRoad ? roadBuilds : builds)) continue;
        bool changeDetail=tile.refreshed && ((tile.deformed!=needsDeform) || tile.roadPreview!=distantRoad);
        bool changePaths=tile.refreshed && !distantRoad && tile.pathRange!=showPaths(tile,range2);
        if (changePaths && !tile.pathRange && !changeDetail &&
            std::none_of(zones.begin(),zones.end(),[&](const Zone& z){return pathCrosses(z,tile,now);})) {
            tile.pathRange=true;
            changePaths=false;
        }
        if (changePaths && tile.pathRange && !tile.hasPath) {
            tile.pathRange=false;
            changePaths=false;
        }
        const unsigned contactCooldown=range2>45.f*45.f ? 120u : 50u;
        bool contact=(tile.remotePending || int(tile.dirty-tile.refreshed)>0) && (!tile.refreshed || int(now-tile.refreshed)>=static_cast<int>(contactCooldown));
        bool fading=&tile==overdue[0] || &tile==overdue[1];
        bool relight=!gpuSnowLit() && tile.refreshed && std::abs(light-tile.brightness)>.035f;
        float rangeNow=std::sqrt(range2);
        bool canRetry=surveyReadyToRetry(tile,rangeNow,now);
        if (spareSurveys>0 && probeBudget<441 && !tile.legacyLV &&
            ((!tile.usable && range2<120.f*120.f) || (!tile.checked && range2<88.f*88.f)) &&
            canRetry && elapsedMs(streamStart)<.75) {
            probeBudget=441;
            --spareSurveys;
        }
        bool retry=!distantRoad && !tile.legacyLV && !tile.checked && probeBudget>=441 && canRetry;
        if ((contact || changeDetail || changePaths) && !retry && !relight && defer(tile)) {
            ++perf.deferred;
            continue;
        }
        if (!tile.refreshed || changeDetail || changePaths || contact || fading || relight || retry) {
            float range=rangeNow;
            if (!distantRoad && tile.survey && !tile.usable && !canRetry) continue;
            if (!distantRoad && tile.survey && !tile.usable && (range>=120.f || probeBudget<441)) continue;
            if (tile.refreshed && !changeDetail && !changePaths && !contact && !fading && !relight && range>=88.f) continue;
            if (!distantRoad && !tile.survey && !tile.legacyLV && !reads) continue;
            if (elapsedMs(streamStart)>=(extra?.65:1.35)) { builds=roadBuilds=0; continue; }
            if (zones.empty()) break;
            bool large=false;
            float reference=tileReference(tile,large);
            bool readySurvey = distantRoad || prepareSurvey(tile,reference,range,now,reads,reader);
            bool graded=tile.x>=2036 && tile.x+8<=2079 && tile.y>=928 && tile.y+8<=1704;
            if (!readySurvey && coarse && range>(graded?60.f:112.f) && tile.survey && !tile.usable &&
                (stripPreview || junction) &&
                roadBuilds && !tile.refreshed) {
                distantRoad=true;
                readySurvey=true;
            }
            if (readySurvey && (!tile.refreshed || changeDetail || changePaths || contact || fading || relight)) {
                // If this tile is undeformed and we just finished surveying it on main thread,
                // check staticCache first, or build/cache it as a StaticMesh so it persists!
                if (!distantRoad && !needsDeform) {
                    int level=int(std::round(reference*4));
                    StaticKey key{tile.x,tile.y,level};
                    auto it=staticCache.find(key);
                    if (it!=staticCache.end() && it->second && staticLightingMatches(*it->second,light) &&
                        (it->second->complete || (tile.refreshed!=0 && tile.staticMesh!=it->second))) {
                        count-=int(tile.indexCount());
                        attachStaticMesh(tile,it->second,now);
                        count+=int(tile.indexCount());
                        ++staticCacheHits;
                        continue;
                    }
                    // Hand freshly surveyed tile off to StaticWorker if not urgent, or build inline if close/visible!
                    if (range>96.f && !priority) {
                        enqueueStaticJob(tile,reference,large,captureLightParams(light),getZonesSnapshot(),
                            staticGeneration.load(std::memory_order_acquire),range2);
                        continue;
                    }
                }
                if (distantRoad) --roadBuilds;
                else --builds;
                if (!tile.refreshed) ++perf.other;
                else if (contact) ++perf.fresh;
                else if (changeDetail || changePaths) ++perf.detail;
                else if (fading) ++perf.refill;
                else ++perf.other;
                count-=int(tile.indexCount());
                tile.touched=false;
                tile.brightness=light;
                if ((changeDetail && (tile.coarse || tile.staticMesh)) || (needsDeform && !tile.deformed))
                    tile.refreshed=0; // recover unexpired marks from their pages
                double beforeMs=perf.buildMs;
                rebuild(tile,reference,now,light,large,distantRoad);
                if (!distantRoad && tile.remotePending) {
                    if (&tile==traffic) ++perf.remotePriority;
                    perf.remoteWaitMax=std::max(perf.remoteWaitMax,now-tile.remotePending);
                    tile.remotePending=0;
                }
                if (extra) ++extraBuilds;
                if (priority && !distantRoad) ++priorityDetails;
                if (range2>44.f*44.f) {
                    ++perf.farBuilds;
                    perf.farMeshMs+=perf.buildMs-beforeMs;
                }
                tile.touched=tile.touched || tile.cells!=0;
                // If a non-preview rebuild turned out completely clean (e.g. marks expired or static inline build),
                // revert straight back to StaticMesh (reusing cached GPU buffers when present) to free dynamic RAM!
                if (!distantRoad && !tile.touched && tile.cells==0 && !tile.hasPath && !isInscriptionTile(tile.x,tile.y)) {
                    const bool testedPaths=tile.pathRange;
                    int level=int(std::round(reference*4));
                    StaticKey key{tile.x,tile.y,level};
                    staticColdMiss.erase(key);
                    auto it=staticCache.find(key);
                    if (it!=staticCache.end() && it->second && staticLightingMatches(*it->second,light) &&
                        it->second->complete) {
                        attachStaticMesh(tile,it->second,now);
                        ++staticCacheHits;
                    } else {
                        auto sm=std::make_shared<StaticMesh>();
                        sm->vertices=tile.vertices;
                        sm->indices=tile.indices;
                        sm->vertices.shrink_to_fit();
                        sm->indices.shrink_to_fit();
                        sm->reference=tile.reference;
                        sm->brightness=tile.brightness;
                        sm->snowBrightPreset=snowBrightness;
                        sm->whiteSnowFlag=whiteSnow;
                        sm->matchProperFlag=matchProperSnow;
                        sm->complete=tile.checked;
                        sm->revision=tile.revision;
                        sm->lastUse=++staticUseTick;
                        staticCache[key]=sm;
                        attachStaticMesh(tile,sm,now);
                        trimStaticCache();
                    }
                    tile.pathRange=testedPaths;
                    tile.cleanAt=now;
                    tile.cleanPathRange=testedPaths;
                }
                count+=int(tile.indexCount());
            }
        }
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
            float4 snowSun:register(c9);
            float4 snowTint:register(c10);
            float4 snowAlb:register(c11);
            float4 refill:register(c12);
            void main(float4 pos:POSITION0, float3 nrm:NORMAL0, float4 color:COLOR0, float2 info:TEXCOORD0,
                      out float4 clip:POSITION0, out float4 tint:COLOR0, out float3 surface:TEXCOORD0, out float2 world:TEXCOORD1, out float3 wPos:TEXCOORD2) {
                float dp=0;
                [branch] if (info.x < -2.0) {
                    float code=floor(info.y);
                    dp=(floor(-info.x)-132.0)*refill.x/8192.0;
                    info=2.0*frac(float2(-info.x,info.y));
                    float sink=min(.55,info.y*(.30+.39*saturate((info.y-.50)/.12)));
                    pos.z+=dp*sink;
                    info.x+=dp*sink;
                    float2 slopes=float2(floor(code/256.0),frac(code/256.0)*256.0)-128.0;
                    float nz=sqrt(max(.00001,1.0-dot(nrm.xy,nrm.xy)));
                    nrm.xy=normalize(float3(nrm.xy-nz*slopes*(refill.x/192.0),nz)).xy;
                }
                world=pos.xy+min(0,info.y)*pos.z*float2(.71,1.13);
                // Keep the near plane above the snow without moving the game camera.
                float3 delta=pos.xyz-eyeWorld.xyz;
                float clearance=1-smoothstep(.72,1.85,length(delta.xy));
                float height=abs(info.x);
                float drop=min(height,max(0,delta.z+.24))*clearance;
                pos.z-=drop;
                clip=mul(mul(pos,view),proj);
                if (nrm.z>1.5) {
                    float nz=sqrt(max(0.0,1.0-dot(nrm.xy,nrm.xy)));
                    float diffuse=dot(float3(nrm.xy,nz),snowSun.xyz);
                    float sourceTag=floor(nrm.z/1024.0);
                    float pressure=saturate((floor(nrm.z)-1024.0*sourceTag-2.0)*0.001-dp);
                    float varMarg=frac(nrm.z)-0.25;
                    // Coarse triangles interpolate the baked powder over large flat faces.
                    varMarg*=1.0-0.72*snowAlb.z;
                    float shade=snowSun.w*saturate(lerp(0.54+0.44*diffuse-0.18*pressure,
                        0.705+0.22*diffuse-0.105*pressure,snowAlb.z));
                    float alb=lerp((snowAlb.x+varMarg)*snowTint.w,1.0,snowAlb.y);
                    shade*=alb;
                    float stain=saturate((1.0-color.a)*2.55);
                    shade*=(1.0-0.07*stain);
                    float3 stainMul=float3(1.0,1.0-0.18*stain,1.0-0.78*stain);
                    tint=float4(saturate(snowTint.rgb*shade*stainMul),1.0);
                    [branch] if (snowAlb.w>0.5) {
                        float3 tag=sourceTag==1 ? float3(1,.32,.01) :
                            (sourceTag>=4 ? float3(1,1,.02) :
                            (sourceTag==2 ? float3(1,.04,.65) : float3(0,.9,1)));
                        tint.rgb=lerp(tint.rgb,tag,saturate(pressure*24));
                    }
                } else if (nrm.z<-0.5) {
                    tint=float4(float3(115.0/255.0,124.0/255.0,138.0/255.0)*snowSun.w,1.0);
                } else {
                    tint=color;
                }
                surface=float3(height-drop,abs(info.y),1);
                wPos=pos.xyz;
            }
        )";
        const char* source=R"(
            sampler2D shadowTex:register(s0);
            sampler2D noiseTex:register(s1);
            float4 psParams:register(c0);      // xy=1/vp, z=strength, w=mode (0=off,1=3D ped/car,2=PS raw)
            float4 psSun:register(c1);         // xyz=unit vector toward sun, w=contactAO strength
            float4 psPeds[6]:register(c2);     // xyz=ped pelvis pos, w=radius (>0 active)
            float4 psCarsPos[6]:register(c8);  // xy=car pos, zw=halfW, halfL (>0 active)
            float4 psCarsAxis[6]:register(c14);// xy=right.xy, zw=fwd.xy
            float4 psCarsZ[6]:register(c20);    // x=minZ, y=maxZ, z=centerZ, w=0
            float4 psBonesA[12]:register(c26);  // xyz=bone segment start, w=radius (>0 active)
            float4 psBonesB[12]:register(c38);  // xyz=bone segment end, w=end radius
            float4 psCarsNeonL[6]:register(c50);// rgb=left neon, w=neon intensity (>0 active)
            float4 psCarsNeonR[6]:register(c56);// rgb=right neon, w=headlight intensity (>0 active)
            float4 psDiag:register(c62);       // rgb=diag tint, w=blend (0=off)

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
                float2 cell=float2(dot(world,float2(.8,.6)),dot(world,float2(-.6,.8)))*16;
                float footprint=length(fwidth(cell));
                float detail=1-smoothstep(1.2,5.0,footprint);
                float fine=1-smoothstep(.12,1.18,footprint);
                float coarse=tex2D(noiseTex,(world*3.6+float2(7.3,1.9)+0.5)*0.0078125).r-0.5;
                float fineN=tex2D(noiseTex,(cell+0.5)*0.0078125).r-0.5;
                float grain=fineN*fine+coarse*(.42+.42*(1-fine));
                // Blend only the thin ground contact band.
                float lip=1-smoothstep(.008,.045,surface.y);
                float alpha=smoothstep(.002,.036,surface.y+grain*.013*detail*lip);
                alpha*=surface.z;
                clip(alpha-.035);
                snow.rgb*=1+grain*(.038+.10*saturate(1-height*5)+.07*lip)*detail-.025*lip;
                if (psParams.w > 0.5 && psParams.w < 1.5) {
                    float sh = 0.0;
                    float2 dp=wPos.xy-psBonesA[0].xy;
                    [branch] if (psBonesA[0].w>0 && dot(dp,dp)<18.0) {
                        [loop] for (int b = 0; b < 12; ++b) {
                            if (psBonesA[b].w > 0.0) sh = max(sh, evalBoneSeg(wPos, psBonesA[b], psBonesB[b], psSun.xyz));
                        }
                    }
                    // Bound the shadow ray by caster height before evaluating
                    // the soft silhouette or the three oriented box slabs.
                    float reach=length(psSun.xy)/max(psSun.z,.06);
                    [loop] for (int i = 0; i < 6; ++i) {
                        if (psPeds[i].w <= 0.0) break;
                        float2 d=psPeds[i].xy-wPos.xy;
                        float r=1.2+reach*max(0,psPeds[i].z+.9-wPos.z);
                        [branch] if (dot(d,d)<=r*r)
                            sh = max(sh, evalPedShadow(wPos, psPeds[i], psSun.xyz));
                    }
                    [loop] for (int j = 0; j < 6; ++j) {
                        if (psCarsPos[j].w <= 0.0) break;
                        float2 d=psCarsPos[j].xy-wPos.xy;
                        float r=psCarsPos[j].z+psCarsPos[j].w+1+reach*max(0,psCarsZ[j].y-wPos.z);
                        [branch] if (dot(d,d)<=r*r)
                            sh = max(sh, evalCarShadow(wPos, psCarsPos[j], psCarsAxis[j], psCarsZ[j], psSun.xyz));
                    }
                    snow.rgb *= lerp(1.0, 1.0 - psParams.z, saturate(sh));
                } else if (psParams.w > 1.5) {
                    float2 uv=(p.xy+0.5)*psParams.xy;
                    float m=tex2D(shadowTex,uv).r;
                    snow.rgb*=lerp(1.0 - psParams.z, 1.0, saturate(m));
                }
                float3 carLight = 0.0;
                [loop] for (int k = 0; k < 6; ++k) {
                    if (psCarsPos[k].w <= 0.0) break;
                    float hasN = psCarsNeonL[k].w;
                    float hasH = psCarsNeonR[k].w;
                    [branch] if (hasN > 0.01 || hasH > 0.01) {
                        float2 rel = wPos.xy - psCarsPos[k].xy;
                        float maxD2 = (hasH > 0.01) ? 841.0 : 64.0;
                        [branch] if (dot(rel, rel) < maxD2) {
                            float2 lp = float2(dot(rel, psCarsAxis[k].xy), dot(rel, psCarsAxis[k].zw));
                            [branch] if (hasN > 0.01 && abs(wPos.z - psCarsZ[k].z) < 2.2) {
                                float lonMask = 1.0 - smoothstep(psCarsPos[k].w * 0.56, psCarsPos[k].w * 0.78, abs(lp.y));
                                float latOut = max(0.0, abs(lp.x) - psCarsPos[k].z * 0.90);
                                float neonFalloff = exp(-latOut * 5.2) * (1.0 - smoothstep(0.22, 0.40, latOut)) * lonMask;
                                float sideT = saturate(lp.x / max(0.25, psCarsPos[k].z) * 0.5 + 0.5);
                                float3 nCol = lerp(psCarsNeonL[k].rgb, psCarsNeonR[k].rgb, sideT);
                                carLight += nCol * (neonFalloff * hasN * 0.45);
                            }
                            [branch] if (hasH > 0.01 && abs(wPos.z - psCarsZ[k].z) < 3.5) {
                                float fwd = lp.y - psCarsPos[k].w * 0.65;
                                if (fwd > 0.0 && fwd < 24.0) {
                                    float coneHalfW = psCarsPos[k].z * 1.15 + fwd * 0.46;
                                    float lat = saturate(1.0 - smoothstep(coneHalfW * 0.42, coneHalfW, abs(lp.x)));
                                    float lon = pow(max(0.0, 1.0 - fwd / 24.0), 1.55) * smoothstep(0.0, 0.55, fwd);
                                    carLight += float3(1.0, 0.96, 0.86) * (lat * lon * hasH * 0.40);
                                }
                            }
                        }
                    }
                }
                snow.rgb += carLight * (1.0 - 0.45 * saturate(dot(snow.rgb, float3(0.333, 0.333, 0.333))));
                if (psDiag.w > 0.01) snow.rgb = lerp(snow.rgb, psDiag.rgb, psDiag.w);
                return float4(snow.rgb,alpha);
            }
        )";
        const char* plainSource=R"(
            float4 main(float4 snow:COLOR0,float3 surface:TEXCOORD0):COLOR0 {
                float lip=1-smoothstep(.008,.045,surface.y);
                float a=smoothstep(.002,.036,surface.y)*surface.z;
                clip(a-.035);
                snow.rgb*=1-.025*lip;
                return float4(snow.rgb,a);
            }
        )";
        const char* noShadowSource=R"(
            sampler2D noiseTex:register(s1);
            float4 psDiag:register(c62);
            float4 main(float4 snow:COLOR0,float3 surface:TEXCOORD0,float2 world:TEXCOORD1):COLOR0 {
                float height=surface.x;
                float2 cell=float2(dot(world,float2(.8,.6)),dot(world,float2(-.6,.8)))*16;
                float footprint=length(fwidth(cell));
                float detail=1-smoothstep(1.2,5.0,footprint);
                float fine=1-smoothstep(.12,1.18,footprint);
                float coarse=tex2D(noiseTex,(world*3.6+float2(7.3,1.9)+0.5)*0.0078125).r-0.5;
                float fineN=tex2D(noiseTex,(cell+0.5)*0.0078125).r-0.5;
                float grain=fineN*fine+coarse*(.42+.42*(1-fine));
                float lip=1-smoothstep(.008,.045,surface.y);
                float alpha=smoothstep(.002,.036,surface.y+grain*.013*detail*lip)*surface.z;
                clip(alpha-.035);
                snow.rgb*=1+grain*(.038+.10*saturate(1-height*5)+.07*lip)*detail-.025*lip;
                snow.rgb=lerp(snow.rgb,psDiag.rgb,psDiag.w);
                return float4(snow.rgb,alpha);
            }
        )";
        const char* distantMaskSource=R"(
            sampler2D shadowTex:register(s0);
            float4 psParams:register(c0);
            float4 main(float2 p:VPOS,float4 snow:COLOR0,float3 surface:TEXCOORD0):COLOR0 {
                float lip=1-smoothstep(.008,.045,surface.y);
                float a=smoothstep(.002,.036,surface.y)*surface.z;
                clip(a-.035);
                snow.rgb*=1-.025*lip;
                float m=tex2D(shadowTex,(p.xy+0.5)*psParams.xy).r;
                snow.rgb*=lerp(1.0-psParams.z,1.0,saturate(m));
                return float4(snow.rgb,a);
            }
        )";
        const char* nearMaskSource=R"(
            sampler2D shadowTex:register(s0);
            sampler2D noiseTex:register(s1);
            float4 psParams:register(c0);
            float4 psDiag:register(c62);
            float4 main(float2 p:VPOS,float4 snow:COLOR0,float3 surface:TEXCOORD0,float2 world:TEXCOORD1):COLOR0 {
                float height=surface.x;
                float2 cell=float2(dot(world,float2(.8,.6)),dot(world,float2(-.6,.8)))*16;
                float footprint=length(fwidth(cell));
                float detail=1-smoothstep(1.2,5.0,footprint);
                float fine=1-smoothstep(.12,1.18,footprint);
                float coarse=tex2D(noiseTex,(world*3.6+float2(7.3,1.9)+0.5)*0.0078125).r-0.5;
                float fineN=tex2D(noiseTex,(cell+0.5)*0.0078125).r-0.5;
                float grain=fineN*fine+coarse*(.42+.42*(1-fine));
                float lip=1-smoothstep(.008,.045,surface.y);
                float alpha=smoothstep(.002,.036,surface.y+grain*.013*detail*lip)*surface.z;
                clip(alpha-.035);
                snow.rgb*=1+grain*(.038+.10*saturate(1-height*5)+.07*lip)*detail-.025*lip;
                float m=tex2D(shadowTex,(p.xy+0.5)*psParams.xy).r;
                snow.rgb*=lerp(1.0-psParams.z,1.0,saturate(m));
                snow.rgb=lerp(snow.rgb,psDiag.rgb,psDiag.w);
                return float4(snow.rgb,alpha);
            }
        )";
        const char* nearMaskLitSource=R"(
            sampler2D shadowTex:register(s0);
            sampler2D noiseTex:register(s1);
            float4 psParams:register(c0);
            float4 psCarsPos[6]:register(c8);
            float4 psCarsAxis[6]:register(c14);
            float4 psCarsZ[6]:register(c20);
            float4 psCarsNeonL[6]:register(c50);
            float4 psCarsNeonR[6]:register(c56);
            float4 psDiag:register(c62);
            float4 main(float2 p:VPOS,float4 snow:COLOR0,float3 surface:TEXCOORD0,float2 world:TEXCOORD1,float3 wPos:TEXCOORD2):COLOR0 {
                float height=surface.x;
                float2 cell=float2(dot(world,float2(.8,.6)),dot(world,float2(-.6,.8)))*16;
                float footprint=length(fwidth(cell));
                float detail=1-smoothstep(1.2,5.0,footprint);
                float fine=1-smoothstep(.12,1.18,footprint);
                float coarse=tex2D(noiseTex,(world*3.6+float2(7.3,1.9)+0.5)*0.0078125).r-0.5;
                float fineN=tex2D(noiseTex,(cell+0.5)*0.0078125).r-0.5;
                float grain=fineN*fine+coarse*(.42+.42*(1-fine));
                float lip=1-smoothstep(.008,.045,surface.y);
                float alpha=smoothstep(.002,.036,surface.y+grain*.013*detail*lip)*surface.z;
                clip(alpha-.035);
                snow.rgb*=1+grain*(.038+.10*saturate(1-height*5)+.07*lip)*detail-.025*lip;
                float m=tex2D(shadowTex,(p.xy+0.5)*psParams.xy).r;
                snow.rgb*=lerp(1.0-psParams.z,1.0,saturate(m));
                float3 carLight = 0.0;
                [loop] for (int k = 0; k < 6; ++k) {
                    if (psCarsPos[k].w <= 0.0) break;
                    float hasN = psCarsNeonL[k].w;
                    float hasH = psCarsNeonR[k].w;
                    float2 rel = wPos.xy - psCarsPos[k].xy;
                    float maxD2 = (hasH > 0.01) ? 841.0 : 64.0;
                    [branch] if (dot(rel, rel) < maxD2) {
                        float2 lp = float2(dot(rel, psCarsAxis[k].xy), dot(rel, psCarsAxis[k].zw));
                        [branch] if (hasN > 0.01 && abs(wPos.z - psCarsZ[k].z) < 2.2) {
                            float lonMask = 1.0 - smoothstep(psCarsPos[k].w * 0.56, psCarsPos[k].w * 0.78, abs(lp.y));
                            float latOut = max(0.0, abs(lp.x) - psCarsPos[k].z * 0.90);
                            float neonFalloff = exp(-latOut * 5.2) * (1.0 - smoothstep(0.22, 0.40, latOut)) * lonMask;
                            float sideT = saturate(lp.x / max(0.25, psCarsPos[k].z) * 0.5 + 0.5);
                            float3 nCol = lerp(psCarsNeonL[k].rgb, psCarsNeonR[k].rgb, sideT);
                            carLight += nCol * (neonFalloff * hasN * 0.45);
                        }
                        [branch] if (hasH > 0.01 && abs(wPos.z - psCarsZ[k].z) < 3.5) {
                            float fwd = lp.y - psCarsPos[k].w * 0.65;
                            if (fwd > 0.0 && fwd < 24.0) {
                                float coneHalfW = psCarsPos[k].z * 1.15 + fwd * 0.46;
                                float lat = saturate(1.0 - smoothstep(coneHalfW * 0.42, coneHalfW, abs(lp.x)));
                                float lon = pow(max(0.0, 1.0 - fwd / 24.0), 1.55) * smoothstep(0.0, 0.55, fwd);
                                carLight += float3(1.0, 0.96, 0.86) * (lat * lon * hasH * 0.40);
                            }
                        }
                    }
                }
                snow.rgb += carLight * (1.0 - 0.45 * saturate(dot(snow.rgb, float3(0.333, 0.333, 0.333))));
                snow.rgb = lerp(snow.rgb, psDiag.rgb, psDiag.w);
                return float4(snow.rgb,alpha);
            }
        )";
        auto dll=LoadLibraryExW(L"d3dcompiler_47.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        auto compile=dll ? reinterpret_cast<decltype(&D3DCompile)>(GetProcAddress(dll,"D3DCompile")) : nullptr;
        constexpr UINT kOpt3 = 1u << 15;
        auto compilePS=[&](const char* src, IDirect3DPixelShader9** out) {
            ID3DBlob* b=nullptr;
            if (compile && SUCCEEDED(compile(src,strlen(src),nullptr,nullptr,nullptr,"main","ps_3_0",kOpt3,0,&b,nullptr))) {
                dev->CreatePixelShader(static_cast<DWORD*>(b->GetBufferPointer()),out);
            }
            if (b) b->Release();
        };
        compilePS(plainSource,&plainPS);
        compilePS(noShadowSource,&snowNoShadowPS);
        compilePS(distantMaskSource,&snowDistantMaskPS);
        compilePS(nearMaskSource,&snowMaskPS);
        compilePS(nearMaskLitSource,&snowMaskLitPS);
        compilePS(source,&snowPS);
        ID3DBlob* bytes=nullptr;
        if (snowPS && SUCCEEDED(compile(vsSource,strlen(vsSource),nullptr,nullptr,nullptr,"main","vs_3_0",kOpt3,0,&bytes,nullptr))) {
            dev->CreateVertexShader(static_cast<DWORD*>(bytes->GetBufferPointer()),&snowVS);
        }
        if (bytes) bytes->Release();
        if (dll) FreeLibrary(dll);
        if (!snowNoiseTex && SUCCEEDED(dev->CreateTexture(128,128,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&snowNoiseTex,nullptr)) && snowNoiseTex) {
            D3DLOCKED_RECT lr{};
            if (SUCCEEDED(snowNoiseTex->LockRect(0,&lr,nullptr,0))) {
                auto fracf=[](float v){ return v-std::floor(v); };
                for (int y=0;y<128;++y) {
                    auto* row=reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(lr.pBits)+y*lr.Pitch);
                    float b=fracf(float(y)*0.11369f);
                    for (int x=0;x<128;++x) {
                        float a=fracf(float(x)*0.1031f);
                        float n=fracf((a+b+1.7f)*(a*b+2.3f)*13.17f);
                        n=fracf(52.982f*n*(n+1.37f));
                        uint32_t v=static_cast<uint32_t>(std::clamp(int(std::round(n*255.f)),0,255));
                        row[x]=(v<<24)|(v<<16)|(v<<8)|v;
                    }
                }
                snowNoiseTex->UnlockRect(0);
            }
        }
        if (!snowPS || !snowVS || !snowNoiseTex) { maskStatus=-1; return false; }
    }
    if (FAILED(dev->CreateStateBlock(D3DSBT_ALL,&saved))) return false;
    // RenderWare defers state changes. Direct D3D draws bypass that flush.
    static DWORD lastDepthLog=0;
    DWORD now=GetTickCount();
    if (!shaders.module && (!lastDepthLog || now-lastDepthLog>=5000)) {
        lastDepthLog=now;
        DWORD func=0,z=0,bias=0,mode=0;
        dev->GetRenderState(D3DRS_SHADEMODE,&mode);
        dev->GetRenderState(D3DRS_ZFUNC,&func);
        dev->GetRenderState(D3DRS_ZENABLE,&z);
        dev->GetRenderState(D3DRS_DEPTHBIAS,&bias);
        D3DVIEWPORT9 viewport{};
        dev->GetViewport(&viewport);
        IDirect3DSurface9* depth=nullptr;
        D3DSURFACE_DESC desc{};
        if (SUCCEEDED(dev->GetDepthStencilSurface(&depth)) && depth) {
            depth->GetDesc(&desc);
            depth->Release();
        }
        if (auto* file=fopen(logPath.c_str(),"a")) {
            fprintf(file,"Native snow v5 hour=%u light=%.3f incomingShade=%lu MSAA=%u ",
                unsigned(CClock::ms_nGameClockHours),snowDayLight(CClock::ms_nGameClockHours+CClock::ms_nGameClockMinutes/60.f),mode,unsigned(desc.MultiSampleType));
            fprintf(file,"Native depth %ux%u format=%u z=%lu func=%lu bias=%08lX viewportZ=%.4f..%.4f\n",
                desc.Width,desc.Height,unsigned(desc.Format),z,func,bias,viewport.MinZ,viewport.MaxZ);
            fclose(file);
        }
    }
    D3DMATRIX identity{};
    identity._11=identity._22=identity._33=identity._44=1.f;
    dev->SetTransform(D3DTS_WORLD,&identity);
    dev->SetRenderState(D3DRS_LIGHTING,FALSE);
    if (!shaders.module) dev->SetRenderState(D3DRS_SHADEMODE,D3DSHADE_GOURAUD);
    if (!shaders.module) dev->SetRenderState(D3DRS_SRGBWRITEENABLE,FALSE);
    dev->SetRenderState(D3DRS_ZENABLE,TRUE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE,TRUE);
    dev->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
    dev->SetRenderState(D3DRS_DEPTHBIAS,0);
    dev->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS,0);
    dev->SetRenderState(D3DRS_STENCILENABLE,FALSE);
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
    activeShaderMode = activeMode;
    litCarCount = 0;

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
    float psCarsNeonL[6][4]{};
    float psCarsNeonR[6][4]{};
    using GetVehNeonFn = bool(__cdecl*)(const void*, float*, float*, float*);
    static GetVehNeonFn s_getVehNeon = nullptr;
    static DWORD s_lastNeonProbe = 0;
    if (!s_getVehNeon) {
        DWORD nowTick = GetTickCount();
        if (nowTick - s_lastNeonProbe > 2000) {
            s_lastNeonProbe = nowTick;
            if (HMODULE hNeon = GetModuleHandleA("Neon.asi"))
                s_getVehNeon = reinterpret_cast<GetVehNeonFn>(GetProcAddress(hNeon, "Moduri_GetVehicleNeon"));
        }
    }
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
                if (litCarCount < 16) litCarBounds[litCarCount++] = { pelvis.x, pelvis.y, 10.5f * 10.5f };
            } else {
                auto pp = pl->GetPosition();
                psPeds[np][0] = pp.x; psPeds[np][1] = pp.y; psPeds[np][2] = pp.z; psPeds[np][3] = 0.24f;
                float pedReach = 1.2f + (std::hypot(sx, sy) / std::max(sz, 0.06f)) * 2.4f + 6.0f;
                if (litCarCount < 16) litCarBounds[litCarCount++] = { pp.x, pp.y, pedReach * pedReach };
                ++np;
            }
        }
        float pedReach = 1.2f + (std::hypot(sx, sy) / std::max(sz, 0.06f)) * 2.4f + 6.0f;
        if (auto* pool = CPools::ms_pPedPool) {
            for (int i = 0; i < pool->m_nSize && np < 6; ++i) {
                auto* ped = pool->GetAt(i);
                if (!ped || ped == FindPlayerPed() || !ped->m_matrix || !ped->bIsVisible || ped->bInVehicle || ped->m_fHealth <= 0) continue;
                auto pp = ped->GetPosition();
                float dx = pp.x - eyeWorld[0], dy = pp.y - eyeWorld[1];
                if (dx*dx + dy*dy > 45.f * 45.f) continue;
                psPeds[np][0] = pp.x; psPeds[np][1] = pp.y; psPeds[np][2] = pp.z; psPeds[np][3] = 0.25f;
                if (litCarCount < 16) litCarBounds[litCarCount++] = { pp.x, pp.y, pedReach * pedReach };
                ++np;
            }
        }
    }
    {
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
                float lRgb[3]{}, rRgb[3]{}, neonInt = 0.f;
                bool hasNeon = s_getVehNeon && s_getVehNeon(v, lRgb, rRgb, &neonInt) && neonInt > 0.01f;
                bool lightsOn = (v->m_nVehicleSubClass != VEHICLE_BMX) && (v->m_fHealth > 0.f) &&
                                ((v->bLightsOn || v->m_nOverrideLights == 2) && v->m_nOverrideLights != 1);
                if (activeMode != 1 && !hasNeon && !lightsOn) continue;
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
                if (hasNeon) {
                    psCarsNeonL[nc][0] = lRgb[0]; psCarsNeonL[nc][1] = lRgb[1]; psCarsNeonL[nc][2] = lRgb[2]; psCarsNeonL[nc][3] = neonInt;
                    psCarsNeonR[nc][0] = rRgb[0]; psCarsNeonR[nc][1] = rRgb[1]; psCarsNeonR[nc][2] = rRgb[2];
                }
                psCarsNeonR[nc][3] = lightsOn ? 1.f : 0.f;
                if (activeMode == 1 || hasNeon || lightsOn) {
                    float lightRad = lightsOn ? (hl + 24.5f) : (hasNeon ? (hl + 2.5f) : 0.f);
                    float shadowRad = (activeMode == 1)
                        ? (hw + hl + 1.0f + (std::hypot(sx, sy) / std::max(sz, 0.06f)) * std::max(1.5f, zMax - zMin + 1.5f))
                        : 0.f;
                    float rad = std::max(lightRad, shadowRad) + 6.0f;
                    if (litCarCount < 16) litCarBounds[litCarCount++] = { vp3.x, vp3.y, rad * rad };
                }
                ++nc;
            }
        }
    }
    if (snowNoiseTex) {
        dev->SetTexture(1, snowNoiseTex);
        dev->SetSamplerState(1, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
        dev->SetSamplerState(1, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
        dev->SetSamplerState(1, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(1, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(1, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    }
    if (activeMode == 2 && shTex) {
        dev->SetTexture(0, shTex);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    }
    float snowLight=snowDayLight(hour);
    float directSun=shaders.ready ? shaders.sun : 0.f;
    float snowSunConst[4]={
        shaders.ready ? rawSun.x*directSun : .55f,
        shaders.ready ? rawSun.y*directSun : -.36f,
        snowSunZ(),
        snowLight
    };
    float warmthNow=snowWarmth();
    float brightMul=whiteSnow ? 1.f : (snowBrightness==0 ? .78f : snowBrightness==2 ? 1.09f : 1.f);
    float snowTintConst[4]={
        ((matchProperSnow && !whiteSnow) ? (236.f+32.f*warmthNow) : (227.f+38.f*warmthNow))/255.f,
        ((matchProperSnow && !whiteSnow) ? (239.f+12.f*warmthNow) : (237.f+10.f*warmthNow))/255.f,
        ((matchProperSnow && !whiteSnow) ? (243.f-24.f*warmthNow) : (250.f-36.f*warmthNow))/255.f,
        brightMul
    };
    float snowAlbBase=whiteSnow ? 1.f : (matchProperSnow
        ? .88f-.02f*saturate((1.f-snowLight)*2.f)
        : .84f-.065f*saturate((1.f-snowLight)*2.f));
    float snowAlbConst[4]={ snowAlbBase, whiteSnow ? 1.f : 0.f, shaders.module ? 0.f : 1.f, trackDiag ? 1.f : 0.f };
    float psDiagOff[4] = { 0.f, 0.f, 0.f, 0.f };
    IDirect3DPixelShader9* initialPS = (activeMode == 2 && snowMaskPS) ? snowMaskPS : snowPS;
    bool uploadCarConsts = (activeMode != 2 || litCarCount > 0);
    if (FAILED(dev->SetVertexShader(snowVS)) ||
        FAILED(dev->SetVertexShaderConstantF(0,&view._11,4)) ||
        FAILED(dev->SetVertexShaderConstantF(4,&proj._11,4)) ||
        FAILED(dev->SetVertexShaderConstantF(8,eyeWorld,1)) ||
        FAILED(dev->SetVertexShaderConstantF(9,snowSunConst,1)) ||
        FAILED(dev->SetVertexShaderConstantF(10,snowTintConst,1)) ||
        FAILED(dev->SetVertexShaderConstantF(11,snowAlbConst,1)) ||
        FAILED(dev->SetPixelShaderConstantF(0,psParams,1)) ||
        (activeMode == 1 && (
            FAILED(dev->SetPixelShaderConstantF(1,psSun,1)) ||
            FAILED(dev->SetPixelShaderConstantF(2,&psPeds[0][0],6)) ||
            FAILED(dev->SetPixelShaderConstantF(26,&psBonesA[0][0],12)) ||
            FAILED(dev->SetPixelShaderConstantF(38,&psBonesB[0][0],12)))) ||
        (uploadCarConsts && (
            FAILED(dev->SetPixelShaderConstantF(8,&psCarsPos[0][0],6)) ||
            FAILED(dev->SetPixelShaderConstantF(14,&psCarsAxis[0][0],6)) ||
            FAILED(dev->SetPixelShaderConstantF(20,&psCarsZ[0][0],6)) ||
            FAILED(dev->SetPixelShaderConstantF(50,&psCarsNeonL[0][0],6)) ||
            FAILED(dev->SetPixelShaderConstantF(56,&psCarsNeonR[0][0],6)))) ||
        FAILED(dev->SetPixelShaderConstantF(62,psDiagOff,1)) ||
        FAILED(dev->SetFVF(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1)) ||
        FAILED(dev->SetPixelShader(initialPS))) {
        saved->Apply();
        saved->Release();
        saved=nullptr;
        maskStatus=-2;
        return false;
    }
    return true;
}
bool drawBuffers(IDirect3DDevice9* dev,const TerrainBuffers& b,UINT vertices,UINT indices) {
    return SUCCEEDED(dev->SetStreamSource(0,b.vb,0,sizeof(RwIm3DVertex))) &&
           SUCCEEDED(dev->SetIndices(b.ib)) &&
           SUCCEEDED(dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,vertices,0,indices/3));
}
// Upload a section once per revision. Managed buffers also survive a device reset.
bool drawSurveyed(IDirect3DDevice9* dev,Tile& t) {
    const auto& verts=t.meshVerts();
    const auto& inds=t.meshIndices();
    if (verts.empty() || inds.empty()) return false;
    auto& gpuSlot=t.staticMesh ? t.staticMesh->gpu : t.gpu;
    if (!gpuSlot) {
        auto b=std::make_shared<TerrainBuffers>();
        UINT nv=UINT(verts.size()*sizeof(RwIm3DVertex)),ni=UINT(inds.size()*sizeof(RwImVertexIndex));
        if (FAILED(dev->CreateVertexBuffer(nv,D3DUSAGE_WRITEONLY,0,D3DPOOL_MANAGED,&b->vb,nullptr)) ||
            FAILED(dev->CreateIndexBuffer(ni,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_MANAGED,&b->ib,nullptr))) return false;
        void* data=nullptr;
        if (FAILED(b->vb->Lock(0,nv,&data,0))) return false;
        memcpy(data,verts.data(),nv);
        if (FAILED(b->vb->Unlock()) || FAILED(b->ib->Lock(0,ni,&data,0))) return false;
        memcpy(data,inds.data(),ni);
        if (FAILED(b->ib->Unlock())) return false;
        gpuSlot=b;
    }
    return drawBuffers(dev,*gpuSlot,UINT(verts.size()),UINT(inds.size()));
}
void drawDistant(IDirect3DDevice9* dev) {
    if (bench.phase==2 || activeShaderMode!=2) {
        if (plainPS) dev->SetPixelShader(plainPS);
    } else if (snowDistantMaskPS) {
        dev->SetPixelShader(snowDistantMaskPS);
    }
    int uploads=3;
    for (auto it=groundBatches.begin();it!=groundBatches.end();) {
        auto& b=it->second;
        if (b.seen!=callbacks) { it=groundBatches.erase(it); continue; }
        ++it;
        std::array<unsigned,16> revisions{};
        unsigned visible=0,n=0,nv=0,ni=0;
        for (size_t j=0;j<b.members.size();++j) if (auto* t=b.members[j]) {
            revisions[j]=t->revision;
            ++n;
            visible+=t->visible;
            nv+=unsigned(t->meshVerts().size());
            ni+=unsigned(t->meshIndices().size());
        }
        if (revisions!=b.revisions) b.gpu.reset();
        bool submitted=false;
        // Avoid drawing an entire square for a sliver at the screen edge.
        if (visible>=2 && visible*2>=n && nv<=65535) {
            if (b.gpu) submitted=drawBuffers(dev,*b.gpu,b.vertices,b.indices);
            else if (uploads>0) {
                --uploads;
                static Tile scratch{};
                scratch.staticMesh.reset();
                scratch.gpu.reset();
                scratch.vertices.clear();
                scratch.indices.clear();
                scratch.vertices.reserve(nv);
                scratch.indices.reserve(ni);
                for (auto* t:b.members) if (t) {
                    const auto& tv=t->meshVerts();
                    const auto& ti=t->meshIndices();
                    unsigned base=unsigned(scratch.vertices.size());
                    scratch.vertices.insert(scratch.vertices.end(),tv.begin(),tv.end());
                    for (auto i:ti) scratch.indices.push_back(RwImVertexIndex(base+i));
                }
                submitted=drawSurveyed(dev,scratch);
                b.gpu=std::move(scratch.gpu);
                b.vertices=nv; b.indices=ni; b.revisions=revisions;
            }
        }
        if (submitted) {
            ++perf.calls; ++attempts; ++draws;
            perf.batched+=visible; ++perf.groups;
            perf.tris+=ni/3;
        } else for (auto* t:b.members) if (t && t->visible) {
            const auto& tv=t->meshVerts();
            const auto& ti=t->meshIndices();
            ++perf.calls; ++attempts;
            perf.tris+=unsigned(ti.size()/3);
            if (drawSurveyed(dev,*t) || SUCCEEDED(dev->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST,
                0,UINT(tv.size()),UINT(ti.size()/3),ti.data(),
                D3DFMT_INDEX16,tv.data(),sizeof(RwIm3DVertex)))) ++draws;
        }
        b.members.fill(nullptr);
    }
}
// Addon can render several passes per simulation tick. Pair the two hooks
// within a pass, but allow repeated scene-only or effects-only draws.
enum class Pass { None, Scene, Effects };
Pass pendingPass=Pass::None;
void render(Pass pass) {
    if (pass==Pass::Scene) ++sceneCalls; else ++effectsCalls;
    static unsigned lastFrame = ~0u;
    const bool reuse=lastFrame==CTimer::m_FrameCounter;
    if (reuse && pendingPass!=Pass::None && pendingPass!=pass) {
        pendingPass=Pass::None;
        ++pairedCalls;
        return;
    }
    pendingPass=pass;
    shaders.begin();
    lastFrame = CTimer::m_FrameCounter;
    ++callbacks;
    report();
    ++perf.frames;
    const Stats beforeUpdate=perf;
    auto started=Clock::now();
    if (!reuse) update();
    else {
        ++reusedFrames;
        if (active && streamPending && !tiles.empty() && bench.phase!=4)
            streamTiles(streamLight,CTimer::m_snTimeInMilliseconds,true);
    }
    double cost=elapsedMs(started);
    perf.update+=cost;
    perf.worstUpdate=std::max(perf.worstUpdate,cost);
    started=Clock::now();
    if (bench.phase) {
        if (!count || !active) bench.phase=0;
        else bench.advance(beforeUpdate);
    }
    if (!count) { groundBatches.clear(); return; }
    if (bench.phase>=3) return;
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
    if (bench.phase && (!masked || !plainPS)) {
        bench.phase=0;
        SampUtils::AddChatMessage("Snow test cancelled. Shader comparison unavailable.");
    }
    if (masked && bench.phase==2 && plainPS) dev->SetPixelShader(plainPS);
    auto* camera=RwCameraGetCurrentCamera();
    auto isBatchedDistant=[&](const Tile& t) {
        if (diagMode || t.deformed) return false;
        if (t.roadPreview) return true;
        float dx=t.x+4.f-focusX, dy=t.y+4.f-focusY;
        return dx*dx+dy*dy > 56.f*56.f;
    };
    // Collect before submitting so a failed draw can still use the RW fallback.
    if (masked && !diagMode) for (auto& t:tiles) if (t.hasMesh() && isBatchedDistant(t)) {
        int x=t.x>>5,y=t.y>>5;
        auto& b=groundBatches[{x,y}];
        b.seen=callbacks;
        b.members[((t.y>>3)&3)*4+((t.x>>3)&3)]=&t;
        RwSphere bounds{{t.x+4.f,t.y+4.f,t.reference-1.f},8.5f};
        t.visible=!camera || RwCameraFrustumTestSphere(camera,&bounds)!=rwSPHEREOUTSIDE;
    }
    IDirect3DPixelShader9* boundPS=nullptr;
    if (masked && !diagMode) {
        drawDistant(dev);
        if (bench.phase==2) boundPS=plainPS;
    } else if (masked && bench.phase==2) {
        boundPS=plainPS;
    }
    const bool distantSubmitted=masked && !diagMode;
    for (size_t i=0;i<tiles.size()+figures.size();++i) {
        auto& tile=i<tiles.size()?tiles[i]:figures[i-tiles.size()].mesh;
        if (!tile.hasMesh() || (distantSubmitted && i<tiles.size() && isBatchedDistant(tile))) continue;
        if (i>=tiles.size()) {
            auto& base=figures[i-tiles.size()].base;
            if (std::hypot(base.x-focusX,base.y-focusY)>90) continue;
        }
        RwSphere bounds{{tile.x+4.f,tile.y+4.f,tile.reference-1.f},8.5f};
        if (camera && RwCameraFrustumTestSphere(camera,&bounds)==rwSPHEREOUTSIDE) continue;
        const auto& verts=tile.meshVerts();
        const auto& inds=tile.meshIndices();
        ++perf.calls;
        perf.tris+=unsigned(inds.size()/3);
        ++attempts;
        if (masked) {
            if (bench.phase!=2) {
                IDirect3DPixelShader9* wantPS=snowPS;
                bool inBounds=false;
                if (litCarCount>0) {
                    float cx=i<tiles.size()?(tile.x+4.f):figures[i-tiles.size()].base.x;
                    float cy=i<tiles.size()?(tile.y+4.f):figures[i-tiles.size()].base.y;
                    for (int k=0;k<litCarCount;++k) {
                        float dx=cx-litCarBounds[k].x, dy=cy-litCarBounds[k].y;
                        if (dx*dx+dy*dy<=litCarBounds[k].r2) { inBounds=true; break; }
                    }
                }
                if (activeShaderMode==2 && snowMaskPS) {
                    wantPS=(inBounds && snowMaskLitPS) ? snowMaskLitPS : snowMaskPS;
                } else if (snowNoShadowPS) {
                    wantPS=inBounds ? snowPS : snowNoShadowPS;
                }
                if (wantPS!=boundPS) {
                    dev->SetPixelShader(wantPS);
                    boundPS=wantPS;
                }
            }
            if (tile.deformed && tile.refillSpan) {
                float phase[4]={saturate(float(CTimer::m_snTimeInMilliseconds-tile.refreshed)/tile.refillSpan),0,0,0};
                dev->SetVertexShaderConstantF(12,phase,1);
            }
            if (diagMode && i<tiles.size()) {
                float dCol[4]={0.15f,0.95f,0.25f,0.62f}; // Green: complete static surveyed
                if (tile.roadPreview) { dCol[0]=1.0f; dCol[1]=0.15f; dCol[2]=0.15f; } // Red: preview
                else if (tile.deformed) { dCol[0]=0.15f; dCol[1]=0.85f; dCol[2]=1.0f; } // Cyan: deformed
                else if (!tile.checked) { dCol[0]=1.0f; dCol[1]=0.85f; dCol[2]=0.15f; } // Yellow: partial
                dev->SetPixelShaderConstantF(62,dCol,1);
            } else if (diagMode) {
                float dOff[4]={0,0,0,0};
                dev->SetPixelShaderConstantF(62,dOff,1);
            }
            if ((i<tiles.size() || !figures[i-tiles.size()].brokenAt) && drawSurveyed(dev,tile)) { ++draws; continue; }
            if (SUCCEEDED(dev->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST,0,UINT(verts.size()),
                UINT(inds.size()/3),inds.data(),D3DFMT_INDEX16,verts.data(),sizeof(RwIm3DVertex)))) {
                ++draws;
                continue;
            }
            restore->Apply();
            restore->Release();
            restore=nullptr;
            masked=false;
            maskStatus=-3;
        }
        if (!RwIm3DTransform(const_cast<RwIm3DVertex*>(verts.data()),unsigned(verts.size()),nullptr,
                             rwIM3D_VERTEXXYZ|rwIM3D_VERTEXRGBA)) continue;
        if (RwIm3DRenderIndexedPrimitive(rwPRIMTYPETRILIST,const_cast<RwImVertexIndex*>(inds.data()),int(inds.size()))) ++draws;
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
        plugin::Events::shutdownRwEvent += shutdownSnow;
        plugin::Events::initRwEvent += initializeSnow;
        plugin::Events::drawAfterFadeEvent += [] { pendingPass=Pass::None; report(); };
        plugin::Events::drawingEvent += drawBankEditor;
        plugin::Events::gameProcessEvent += report;
        plugin::Events::renderSceneEvent += [] { render(Pass::Scene); };
        plugin::Events::renderEffectsEvent += [] { render(Pass::Effects); };
        plugin::Events::renderEffectsEvent += drawCarSnow;
        plugin::Events::renderEffectsEvent += sprayPass;
        plugin::Events::renderEffectsEvent += drawStreams;
        plugin::Events::renderEffectsEvent += drawTexturePreview;
    }
} snowTrails;
}

extern "C" __declspec(dllexport) bool __cdecl Moduri_SnowTrailsEnabled()
{
    return snowEnabled;
}

extern "C" __declspec(dllexport) int __cdecl Moduri_SnowBrightness()
{
    return configured ? snowBrightness : -1;
}

extern "C" __declspec(dllexport) bool __cdecl Moduri_SetSnowBrightness(int preset)
{
    if (!configured || preset<0 || preset>3) return false;
    if (preset==snowBrightness) return true;
    const char value[]={char('0'+preset),0};
    if (!WritePrivateProfileStringA("SnowTrails","SnowBrightness",value,iniPath.c_str())) return false;
    snowBrightness=preset;
    whiteSnow=preset==3;
    // GPU-lit tiles update immediately on the next frame; only snowmen and the
    // non-shader fallback need a CPU recolour pass.
    if (!gpuSnowLit()) for (auto& tile:tiles) tile.brightness=-10.f;
    for (auto& f:figures) f.mesh.brightness=-10.f;
    return true;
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
