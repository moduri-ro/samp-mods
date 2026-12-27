#define NOMINMAX
#include "plugin.h"
#include <d3d9.h>
#include "CWorld.h"
#include "CStreaming.h"
#include "CGame.h"
#include "CPad.h"
#include "CFont.h"
#include "CSprite2d.h"
#include "CClock.h"
#include "CTimeCycle.h"
#include <chrono>
#include "CTimer.h"
#include "CPlayerPed.h"
#include "FootPivot.h"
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
#include <unordered_map>
#include <unordered_set>
#include <set>
#include <tuple>
#include <fstream>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <utility>
#include <intrin.h>
#include "../../enhanced-grass/src/SampUtils.h"

#include "AngelPose.h"
#include "BallMath.h"
#include "SnowToss.h"
#include "SnowmanLook.h"
namespace SnowAngel { void __cdecl command(const char*); void tick(); bool busy(); void installPose(); }
namespace {
constexpr int Detail = 8;
constexpr float Pitch = .5f / Detail;
constexpr float MinSide=.5f;
constexpr float MaxSide=500.f;
inline int fastFloor(float x) { int i = int(x); return i - (x < float(i)); }
inline int fastRound(float x) { return x >= 0.f ? int(x + 0.5f) : int(x - 0.5f); }
inline bool isSampLoaded() {
    static int state = 0;
    if (!state) state = GetModuleHandleA("samp.dll") ? 1 : -1;
    return state > 0;
}
float elevationLimit(float x,float y) {
    return std::max(4.f,.25f*std::max(x,y));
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
struct CompactSurvey {
    int x,y,level;
    unsigned short h[17][17];
};
static const CompactSurvey northVegasRoads[]={
#include "LvNorthCrossings.inc"
};
static const CompactSurvey downtownRamps[]={
#include "LsRamps.inc"
#include "LsNorthRamps.inc"
#include "LsCparkFloor.inc"
};
struct Zone {
    float x,y,z,rx,ry,depthCm=0;
    int rectangle=0;
    float liftCm=0;
    float slopeX=0,slopeY=0;
    float referenceAt(float px,float py) const {
        // Path nodes sit at pavement level. Terrain tests expect a reference
        // above the pavement. Clamp projection at junctions on steep roads.
        if (rectangle==3) {
            float t=std::clamp((px-x)*ux+(py-y)*uy,-dx,dx);
            return z+t*(slopeX*ux+slopeY*uy)+.95f;
        }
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
    float leftFill=0,rightFill=0;
    const CompactSurvey* ramp=nullptr;
};
struct TerrainBuffers {
    IDirect3DVertexBuffer9* vb=nullptr;
    IDirect3DIndexBuffer9* ib=nullptr;
    UINT vbCap=0, ibCap=0;
    bool dynamic=false;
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
struct StaticKeyHash {
    size_t operator()(const StaticKey& k) const noexcept {
        size_t h = static_cast<size_t>(static_cast<uint32_t>(k[0])) * 73856093u ^
                   static_cast<size_t>(static_cast<uint32_t>(k[1])) * 19349663u ^
                   static_cast<size_t>(static_cast<uint32_t>(k[2])) * 83492791u;
        return h ^ (h >> 16);
    }
};
// Cache only deformable snow above the zone depth. Hard curb clearance
// and elevation offsets must never turn a shallow path into a deep rut.
struct BankGrid {
    unsigned short mm[17][17]{};
    void capture(const float (&ridge)[17][17],const float (&bank)[19][19],const float (&depth)[17][17]) {
        for(int j=0;j<=16;++j) for(int i=0;i<=16;++i)
            mm[j][i]=static_cast<unsigned short>(1000.f*(bank[j+1][i+1]+ridge[j][i]*std::clamp(depth[j][i]/.12f,0.f,1.f))+.5f);
    }
};
struct StaticMesh {
    BankGrid banks;
    std::vector<RwIm3DVertex> vertices;
    std::vector<RwImVertexIndex> indices;
    std::shared_ptr<TerrainBuffers> gpu;
    float reference=0.f;
    float brightness=0.f;
    int snowBrightPreset=1;
    bool whiteSnowFlag=false;
    bool matchProperFlag=true;
    bool complete=false;
    bool farLod=false;
    bool hasFringe=false;
    bool hasTread=false;
    unsigned revision=0;
    unsigned lastUse=0;
};
struct Ground {
    int x, y;
    float z, depth, reference;
    unsigned sampled;
    bool valid;
    bool soft=false;
};
struct Tile {
    struct LipSample {
        int key;
        float z,fallback,depth,lift,coverage,sx,sy;
    };
    int x,y;
    unsigned dirty, refreshed;
    unsigned remotePending=0;
    unsigned localTirePending=0;
    // Cache only the zone-based part of tileReference. Deck overrides run first.
    struct ZoneRef {
        unsigned revision=0;
        float low=0,high=0,target=0,height=0;
        bool multi=false,large=false;
    };
    mutable ZoneRef zoneRef{};
    bool stackedSurvey=false;
    int lowerLevel=0,upperLevel=0;
    std::array<int,4> interchange{};
    // One bit per pressure sample, including the one-sample normal halo.
    static constexpr int Side=16*Detail+3;
    using RemoteMask=std::bitset<Side*Side>;
    std::unique_ptr<RemoteMask> remoteMesh, localMesh;
    std::bitset<256> remoteCells,localCells;
    unsigned stepAt=0,firstBootAt=0;
    bool touched;
    float brightness, reference;
    unsigned cells, nextChange;
    unsigned refillSpan=0;
    // Keep cold grids out of resident scans and move only their pointer on reselection.
    struct TerrainCache {
        bool valid=false;
        float reference=0.f;
        unsigned surveyChecksum=0;
        int surveyLevel=0;
        bool hasSurvey=false;
        unsigned zoneRev=0;
        float roadDepth=0.f, grassDepth=0.f;
        int curbCm=-1;
        Ground grid[17][17]{};
        bool solid[18][18]{};
        float depths[17][17]{};
        float ridgeLift[17][17]{};
        float curbTop[17][17]{};
        float curbBerm[19][19]{};
        float curbAO[17][17]{};
        struct RecGrid {
            float p[65 * 65]{};
            float pH[65 * 66]{};
            float pV[66 * 65]{};
            unsigned char tread[65 * 65]{};
        };
        const void* recSnapPtr = nullptr;
        bool recCell[16][16]{};
        bool hasAnyRec = false;
        std::unique_ptr<RecGrid> recGrid;
        bool varValid = false;
        bool varMatchProper = true;
        std::unique_ptr<float[]> varGrid; // 65*65 static variation-margin table for !edge && !lifted sub<=4
    };
    struct CellSlot {
        enum Flags : uint16_t {
            F_Reusable   = 1u << 0,
            F_Marked     = 1u << 1,
            F_HasLive    = 1u << 2,
            F_HasLocal   = 1u << 3,
            F_HasRemote  = 1u << 4,
            F_HasClock   = 1u << 5,
            F_HasUntimed = 1u << 6,
            F_HasFringe  = 1u << 7,
            F_Preserve   = 1u << 8,
            F_HasTread   = 1u << 9,
        };
        int start = 0;
        unsigned builtAt = 0;
        unsigned minLocalTime = 0;
        unsigned maxLocalTime = 0;
        unsigned minRemoteTime = 0;
        unsigned maxRemoteTime = 0;
        uint16_t flags = 0;
        uint16_t appliedLocalDelta = 0;
        uint16_t appliedRemoteDelta = 0;
        uint8_t sub = 0;
        uint8_t pad = 0;
    };
    struct CellCache {
        bool valid = false;
        bool lifted = false;
        bool matchProper = true;
        bool tireTreadFlag = true;
        bool shadersReady = false;
        unsigned lifetimeMs = 0;
        unsigned remoteLifetimeMs = 0;
        std::vector<RwIm3DVertex> prevVerts;
        CellSlot cells[16][16]{};
        void invalidate() {
            valid = false;
            std::vector<RwIm3DVertex>().swap(prevVerts);
        }
    };
    struct SurfaceState {
        unsigned lastContact[16][16]{};
        unsigned lastFoot[16][16]{};
        std::bitset<256> carGrid;
        uint64_t dirtyCells[4]{ ~0ull, ~0ull, ~0ull, ~0ull };
        BankGrid banks;
        TerrainCache terrain;
        std::unique_ptr<CellCache> cellCache;
        void markAllDirty() {
            dirtyCells[0] = dirtyCells[1] = dirtyCells[2] = dirtyCells[3] = ~0ull;
        }
        void clearDirtyCells() {
            dirtyCells[0] = dirtyCells[1] = dirtyCells[2] = dirtyCells[3] = 0ull;
        }
        void markDirtyRect(int x0, int y0, int x1, int y1) {
            const uint64_t rowBits = ((1ull << (x1 - x0 + 1)) - 1ull) << x0;
            for (int j = y0; j <= y1; ++j)
                dirtyCells[j >> 2] |= rowBits << ((j & 3) << 4);
        }
        bool isCellDirty(int x, int y) const {
            return (dirtyCells[y >> 2] & (1ull << (((y & 3) << 4) + x))) != 0;
        }
    };
    std::unique_ptr<SurfaceState> surface;
    SurfaceState& mutableSurface() {
        if (!surface) surface=std::make_unique<SurfaceState>();
        return *surface;
    }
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
    bool hasFringe=false;
    bool hasTread=false;
    unsigned attempts=0;
    unsigned retry=0;
    float retryRange=9999.f;
    std::unique_ptr<Survey> survey;
    std::shared_ptr<TerrainBuffers> gpu;
    bool gpuDirty=false;
    std::unique_ptr<LipSample[]> lips;
    const std::vector<RwIm3DVertex>& meshVerts() const { return staticMesh ? staticMesh->vertices : vertices; }
    const std::vector<RwImVertexIndex>& meshIndices() const { return staticMesh ? staticMesh->indices : indices; }
    size_t indexCount() const { return meshIndices().size(); }
    bool hasMesh() const { return !meshIndices().empty(); }
    bool isOpaque() const { return staticMesh ? !staticMesh->hasFringe : !hasFringe; }
    bool meshHasTread() const { return staticMesh ? staticMesh->hasTread : hasTread; }
};
std::vector<Zone> zones;
// Automatic corridors never enter the editor, saved zone IDs or undo history.
std::vector<Zone> roadFill;
size_t renderCount() { return zones.size()+roadFill.size(); }
Zone& renderZone(size_t i) { return i<zones.size()?zones[i]:roadFill[i-zones.size()]; }
// Half-metre terrain samples in mm with a one-metre border for normals.
unsigned short farmHeights[533][757];
bool haveFarm=false;
bool farmTile(int x,int y) {
    return haveFarm && x>=-608 && x< -232 && y>=-1536 && y< -1272;
}
float farmHeight(int gx,int gy) {
    if (!haveFarm || gx< -1218 || gx> -462 || gy< -3074 || gy> -2542) return 0.f;
    return farmHeights[gy+3074][gx+1218]*.001f;
}
void loadRoadFill(int ls,int sf,int lv,int walk) {
    roadFill.clear();
    static constexpr short links[][8]={
#include "LsRoads.inc"
    };
    roadFill.reserve(std::size(links));
    std::map<std::pair<int,int>,std::vector<size_t>> walks;
    std::vector<size_t> streets;
    std::vector<bool> lsLink;
    for (const auto& a:links) {
        int cm=!a[6] ? walk : a[7]==1 ? ls : a[7]==2 ? sf : lv;
        if (!cm) continue;
        Zone z{};
        z.x=(a[0]+a[3])/16.f; z.y=(a[1]+a[4])/16.f; z.z=(a[2]+a[5])/16.f;
        float dx=(a[3]-a[0])/8.f, dy=(a[4]-a[1])/8.f, dz=(a[5]-a[2])/8.f;
        float len=std::hypot(dx,dy);
        z.ux=dx/len; z.uy=dy/len; z.dx=len*.5f;
        z.dy=a[6] ? std::clamp(1.72f*a[6]+.85f,3.15f,13.f) : 1.65f;
        // Paired upper carriageways at the LS stack split around a central divider.
        if (a[6]==2 && z.y>-990 && z.y<-840 && z.z>56 &&
            std::abs(z.x-(1672.f+.154f*(z.y+904.f)))<10.f && std::abs(z.uy)>.95f)
            z.dy=7.8f;
        if (a[6]==2 && z.y>=-1190 && z.y<=-980 && z.z>52 &&
            std::abs(z.x-(1622.f+.152f*(z.y+1177.f))-8.f)<12.f && std::abs(z.uy)>.95f)
            z.dy=8.5f;
        // Downtown freeway and curved west approach. Use the same width
        // for the snow mask and the link bounds used by the streaming grid.
        if (a[6]==2 && z.y>=-1792 && z.y<-1186 && z.z>25.f &&
            std::abs(z.uy)>.94f && std::abs(z.x-1602.f)<36.f)
            z.dy=8.5f;
        if (a[6]==2 && z.y>=-1186 && z.y<-997 && z.z>37.f &&
            std::abs(z.uy)>.58f && z.x<1617.f &&
            std::abs(z.x-(z.y>-1062 ? 1574.f-.9f*(z.y+1062.f) :
                1574.f-.35f*(z.y+1062.f)))<12.f)
            z.dy=6.5f;
        z.rx=std::abs(dx)*.5f+z.dy; z.ry=std::abs(dy)*.5f+z.dy;
        z.slopeX=z.ux*dz/len; z.slopeY=z.uy*dz/len;
        z.rectangle=3; z.depthCm=float(cm);
        if (walk && ((a[7]==1 && ls) || (a[7]==3 && lv))) {
            if (a[6]) streets.push_back(roadFill.size());
            else for (int i=int(std::floor((z.x-z.rx)/32));i<=int(std::floor((z.x+z.rx)/32));++i)
                for (int j=int(std::floor((z.y-z.ry)/32));j<=int(std::floor((z.y+z.ry)/32));++j)
                    walks[{i,j}].push_back(roadFill.size());
        }
        lsLink.push_back(a[7]==1);
        roadFill.push_back(z);
    }
    // Match each side separately. Only widen when a parallel footpath at
    // street level runs alongside most of the link. Keep original centerlines.
    for (size_t id:streets) {
        auto& r=roadFill[id];
        // Downtown LS has broad sidewalks with walking lines 10-11 m
        // from the center of a two-lane road. Split that span at the curb.
        const bool wide=lsLink[id];
        float extent=r.dy+(wide ? 7.25f : 4.8f);
        float reach[2][5]{};
        for (int k=0;k<5;++k) {
            float t=(k-2)*.4f*r.dx;
            float x=r.x+t*r.ux,y=r.y+t*r.uy;
            for (int i=int(std::floor((x-extent)/32));i<=int(std::floor((x+extent)/32));++i)
                for (int j=int(std::floor((y-extent)/32));j<=int(std::floor((y+extent)/32));++j) {
                    auto it=walks.find({i,j});
                    if (it==walks.end()) continue;
                    for (size_t wi:it->second) {
                        if (lsLink[wi]!=wide) continue;
                        auto& w=roadFill[wi];
                        if (std::abs(w.ux*r.ux+w.uy*r.uy)<.95f) continue;
                        float u=(x-w.x)*w.ux+(y-w.y)*w.uy;
                        if (std::abs(u)>w.dx+1.f) continue;
                        float px=w.x+u*w.ux,py=w.y+u*w.uy;
                        float tolerance=wide ? .55f+std::min(.45f,2.5f*std::abs(r.slopeX*r.ux+r.slopeY*r.uy)) : .55f;
                        if (std::abs(w.referenceAt(px,py)-r.referenceAt(x,y))>tolerance) continue;
                        float side=(py-y)*r.ux-(px-x)*r.uy;
                        float d=std::abs(side);
                        if (d>extent) continue;
                        if (wide && d>=r.dy-1.f) {
                            // Extend the walking strip on both sides, keeping its
                            // own slope and depth and leaving isolated paths alone.
                            float radius=std::clamp(.65f*(d-r.dy)+.75f,2.65f,4.35f);
                            if (radius>w.dy) {
                                w.rx+=radius-w.dy; w.ry+=radius-w.dy;
                                w.dy=radius;
                            }
                        }
                        if (d<r.dy) continue;
                        float& found=reach[side>0][k];
                        if (!found || d<found) found=d;
                    }
                }
        }
        auto width=[&](float* a) {
            std::sort(a,a+5);
            if (a[2]<=0) return r.dy;
            float offset=wide ? std::clamp(.65f*(a[3]-r.dy)+.75f,2.65f,4.35f)-1.75f : .20f;
            return std::max(r.dy,a[3]-offset);
        };
        r.leftFill=width(reach[1]); r.rightFill=width(reach[0]);
        float pad=std::max(r.leftFill,r.rightFill)-r.dy;
        r.rx+=pad; r.ry+=pad;
    }
    // Use the physical ramp footprint, including splits beyond the lane nodes.
    if (lv) for (const auto& deck:northVegasRoads) {
        Zone zone{deck.x+4.f,deck.y+4.f,deck.level*.25f,4.f,4.f,float(lv),5};
        zone.ramp=&deck;
        roadFill.push_back(zone);
    }
    if (ls) for (const auto& deck:downtownRamps) {
        Zone zone{deck.x+4.f,deck.y+4.f,deck.level*.25f,4.f,4.f,float(ls),5};
        zone.ramp=&deck;
        roadFill.push_back(zone);
    }
    // Ground-level road03_lan2. Keep the low road covered even when
    // adjacent ramp masks win the distant tile selection.
    if (ls) {
        roadFill.push_back(Zone{1526.f,-1036.f,24.5f,18.f,8.f,float(ls),1});
        roadFill.push_back(Zone{1532.f,-1036.f,24.5f,6.5f,6.5f,float(ls),1});
        roadFill.push_back(Zone{1556.f,-1060.f,24.25f,6.5f,6.5f,float(ls),1});
        roadFill.push_back(Zone{1604.f,-1036.f,24.f,12.f,12.f,float(ls),1});
    }
    // The diagonal underpass has no continuous vehicle path in the node data.
    if (ls) {
        static constexpr float ramp[][3]={{1583,-926,39.88f},{1594,-938,36.19f},
            {1605,-950,32.39f},{1616,-962,29.53f},{1627,-974,28.31f},{1632,-980,28.08f},
            {1643,-992,29.54f},{1654,-1004,31.57f},{1665,-1016,34.94f},{1670,-1022,36.53f}};
        for (size_t i=1;i<std::size(ramp);++i) {
            const auto& a=ramp[i-1]; const auto& b=ramp[i];
            float dx=b[0]-a[0],dy=b[1]-a[1],len=std::hypot(dx,dy);
            Zone z{};
            z.x=(a[0]+b[0])*.5f; z.y=(a[1]+b[1])*.5f; z.z=(a[2]+b[2])*.5f;
            z.ux=dx/len; z.uy=dy/len; z.dx=len*.5f; z.dy=8.f;
            z.rx=std::abs(dx)*.5f+z.dy; z.ry=std::abs(dy)*.5f+z.dy;
            z.slopeX=z.ux*(b[2]-a[2])/len; z.slopeY=z.uy*(b[2]-a[2])/len;
            z.rectangle=3; z.depthCm=float(ls);
            roadFill.push_back(z);
        }
    }
    // LS hillside apron below the wall. The editor cannot pick this material.
    // Follow the surveyed grade and overlap the existing banks for a soft seam.
    if (walk) roadFill.push_back(Zone{1465.f,-931.5f,37.05f,10.f,7.5f,
                                      float(walk),1,0.f,.015f,.145f});
    // Type 4 only schedules tiles. The terrain grid supplies the actual surface.
    if (haveFarm) roadFill.push_back(Zone{-420.f,-1404.f,20.f,188.f,132.f,70.f,4});
}
std::vector<std::string> zoneRaw;
std::unordered_map<unsigned, std::string> surfaceRaw;
std::vector<Tile> tiles;
constexpr float FineRadius=48.f,CoarseRadius=60.f;
// Random paths are analytic. Keep them far enough ahead so traces don't pop in up close.
bool ambientTracks=false,trackDiag=false,performanceLog=false;
bool fastTravel=false;
unsigned fastFrames=0,lightFrames=0,batchWrites=0,batchReuses=0;
bool showPaths(const Tile& tile,float range2) {
    if (!ambientTracks) return false;
    // Keep existing paths until their normal exit distance. Only defer new ones.
    float reach=tile.pathRange ? 128.f : (fastTravel ? 56.f : 112.f);
    return range2<=reach*reach;
}
// Group static ground by 64 m world squares (up to 64 tiles). Never keep pointers across scans.
struct GroundBatch {
    unsigned vbBytes=0,ibBytes=0;
    std::array<unsigned,64> revisions{};
    std::array<Tile*,64> members{};
    std::shared_ptr<TerrainBuffers> gpu;
    unsigned vertices=0,indices=0,seen=0;
    int bx=0, by=0;
    float minZ=1e9f, maxZ=-1e9f;
    uint32_t occMask[2]{};
    uint32_t builtMask[2]{};
    bool hasFringe=false;
};
struct BatchKeyHash {
    size_t operator()(const std::pair<int,int>& k) const noexcept {
        size_t h = static_cast<size_t>(static_cast<uint32_t>(k.first)) * 73856093u ^
                   static_cast<size_t>(static_cast<uint32_t>(k.second)) * 19349663u;
        return h ^ (h >> 16);
    }
};
std::unordered_map<std::pair<int,int>,GroundBatch,BatchKeyHash> groundBatches,deckBatches,nearBatches;
// Recycle only buffer storage, never geometry or tile references.
struct FreeGroundBuffer {
    unsigned vb,ib;
    std::shared_ptr<TerrainBuffers> gpu;
};
std::vector<FreeGroundBuffer> freeGround;
unsigned poolHits=0;
void recycleGround(GroundBatch& b) {
    if (!b.gpu) return;
    unsigned bytes=b.vbBytes+b.ibBytes;
    for (const auto& f:freeGround) bytes+=f.vb+f.ib;
    if (freeGround.size()<96 && bytes<=24u*1024*1024)
        freeGround.push_back({b.vbBytes,b.ibBytes,std::move(b.gpu)});
    else b.gpu.reset();
}
void recycleDynamicTile(std::shared_ptr<TerrainBuffers>& gpu) {
    if (!gpu) return;
    if (gpu->dynamic && gpu->vbCap && gpu->ibCap) {
        unsigned bytes=gpu->vbCap+gpu->ibCap;
        for (const auto& f:freeGround) bytes+=f.vb+f.ib;
        if (freeGround.size()<64 && bytes<=16u*1024*1024) {
            freeGround.push_back({gpu->vbCap,gpu->ibCap,std::move(gpu)});
            return;
        }
    }
    gpu.reset();
}
// Direct lookup for contact patches. The active window spans <192 tiles.
int tileSlots[192][192]{};
int& tileSlot(int x,int y) { return tileSlots[(x/8%192+192)%192][(y/8%192+192)%192]; }
struct SnowFigure {
    CVector base;
    float fx,fy;
    bool ambient;
    Tile mesh{};
    unsigned brokenAt=0;
    float ballRadius=0;
    int stage=0; // 0 = instant, 1 = base, 2 = torso, 3 = complete
    float size=1;
    unsigned stackAt=0;
    CVector stackFrom{0,0,0};
    float stackRadius=0;
    BallMath::Spin baseSpin{};
    float baseRadius=0,baseCenterZ=0,layerLift=0;
    int style=SnowLook::Classic;
    SnowLook::Hit hit{};
    unsigned debrisFrame=0;
};
std::vector<SnowFigure> figures;
SnowFigure handFigure{};
bool rescan=true,haveLV=false;
std::string iniPath;
constexpr int CacheSize = 256;
// Compare the uphill rise with the grade on the opposite side. A steady
// incline casts no curb shadow, even when it rises >8 cm per half metre.
template<class Sample>
float curbShadow(Sample& sample,int i,int j,float z) {
    float step=0.f;
    for (int dy=-1;dy<=1;++dy) for (int dx=-1;dx<=1;++dx) {
        if (!dx && !dy) continue;
        auto up=sample(i+dx,j+dy);
        if (!up.valid) continue;
        float rise=up.z-z;
        if (rise<.08f || rise>.42f) continue;
        auto back=sample(i-dx,j-dy);
        if (!back.valid) continue;
        step=std::max(step,rise-std::max(0.f,z-back.z));
    }
    return std::clamp((step-.035f)/.055f,0.f,1.f);
}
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
// One byte per live sample. Four world projections keep the tread fixed
// across stamp, tile and recorded segment boundaries. Zero means no tire.
unsigned char treadMap[PageLimit][1024]{};
bool tireTread=true;
unsigned char treadCode(float rx,float ry,float dx,float dy) {
    const float ax=std::abs(rx),ay=std::abs(ry);
    int dir=ax>2.414214f*ay ? 0 : ay>2.414214f*ax ? 1 : rx*ry>0 ? 2 : 3;
    float cross=(dx*rx+dy*ry)*((dir==1 ? ry : rx)<0 ? -1.f : 1.f);
    return static_cast<unsigned char>(dir*64+std::clamp(int(32.5f+cross*100.f),1,63));
}
struct TrackPage { int x,y; unsigned written; unsigned short next; unsigned localTime=0; };
TrackPage pages[PageLimit]{};
static_assert(sizeof(tracks)+sizeof(pages)<=28u*1024*1024);
unsigned short pageMap[512][512]{};
unsigned tilePageWritten[128][128]{};
unsigned pageCount=0,lifetime,remoteLifetime;
unsigned markLife(const Mark& m) { return m.remote()?remoteLifetime:lifetime; }
float focusX=0,focusY=0,focusZ=0,streamLight=1;
bool streamPending=false;
// Lives outside the resident mesh list so a return trip retains ownership.
struct LocalTrail { int x,y; unsigned time; };
LocalTrail localTrails[128][128]{};
LocalTrail remoteTrails[128][128]{};
constexpr float RemoteCarRange=120.f, RemoteFootRange=90.f;
constexpr float RemoteDetailRange=64.f;
bool localStamp=false;
LocalTrail& localTrail(int x,int y) { return localTrails[(x>>3)&127][(y>>3)&127]; }
bool playerTrail(int x,int y,unsigned now) {
    const auto& t=localTrail(x,y);
    return t.time && t.x==x && t.y==y && now-t.time<lifetime;
}
bool useCoarse(const Tile& t,float distance2,unsigned now) {
    const float radius=t.coarse ? FineRadius : CoarseRadius;
    if (distance2<=radius*radius || playerTrail(t.x,t.y,now)) return false;
    // Record remote vehicles out to 120 m, but only upgrade tiles to fine 6.25 cm
    // deformable geometry within RemoteDetailRange so distant traffic stays batched.
    const float limit=RemoteDetailRange+(t.coarse ? 8.f : 18.f);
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
Mark& trackAt(int x,int y,unsigned now,unsigned char*& tread) {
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
                if (std::abs(t.x+4-(2*victim.x+1))<=5 && std::abs(t.y+4-(2*victim.y+1))<=5) {
                    t.nextChange=now;
                    if (t.surface) t.surface->markAllDirty();
                }
            auto* link=&pageMap[victim.x&511][victim.y&511];
            while (*link && *link!=id+1) link=&pages[*link-1].next;
            if (*link) *link=victim.next;
            std::fill_n(tracks[id],1024,Mark{});
            std::fill_n(treadMap[id],1024,0);
        }
        slot=static_cast<unsigned short>(id+1);
        pages[id]={px,py,now,head};
        head=slot;
    }
    if constexpr (write) {
        pages[slot-1].written=now;
        if (localStamp) pages[slot-1].localTime=now;
        const int bx0=px>>2, by0=py>>2;
        const int bx1=((px&3)==0)?(bx0-1):(((px&3)==3)?(bx0+1):bx0);
        const int by1=((py&3)==0)?(by0-1):(((py&3)==3)?(by0+1):by0);
        tilePageWritten[bx0&127][by0&127]=now;
        if (bx1!=bx0) tilePageWritten[bx1&127][by0&127]=now;
        if (by1!=by0) tilePageWritten[bx0&127][by1&127]=now;
        if (bx1!=bx0 && by1!=by0) tilePageWritten[bx1&127][by1&127]=now;
    }
    tread=&treadMap[slot-1][(y&31)*32+(x&31)];
    return tracks[slot-1][(y&31)*32+(x&31)];
}


int count;
float grass, road;
unsigned activeCells;
using Clock=std::chrono::steady_clock;
double elapsedMs(Clock::time_point start) {
    return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
}
constexpr char perfBuild[]="perf18-" __TIME__;
struct SnowDrawStats {
    enum Bucket { NearStatic, FarGroup, FarSingle, Deformed, Deck, Other, BucketCount };
    struct Count { unsigned calls=0,tris=0; };
    Count buckets[BucketCount]{};
    unsigned up=0,rw=0,managedVB=0,managedIB=0,batchVB=0,batchIB=0;
    void record(Bucket bucket,unsigned triangles) {
        ++buckets[bucket].calls;
        buckets[bucket].tris+=triangles;
    }
    void addDelta(const SnowDrawStats& after,const SnowDrawStats& before) {
        for (int i=0;i<BucketCount;++i) {
            buckets[i].calls+=after.buckets[i].calls-before.buckets[i].calls;
            buckets[i].tris+=after.buckets[i].tris-before.buckets[i].tris;
        }
        up+=after.up-before.up;
        rw+=after.rw-before.rw;
        managedVB+=after.managedVB-before.managedVB;
        managedIB+=after.managedIB-before.managedIB;
        batchVB+=after.batchVB-before.batchVB;
        batchIB+=after.batchIB-before.batchIB;
    }
    void print(FILE* file,double frames) const {
        static constexpr const char* names[BucketCount]={"nearStatic","farGroup","farSingle","deformed","deck","other"};
        unsigned calls=0,tris=0;
        for (int i=0;i<BucketCount;++i) {
            calls+=buckets[i].calls;
            tris+=buckets[i].tris;
            fprintf(file,"%sCallsAvg=%.3f %sTrisAvg=%.1f ",names[i],buckets[i].calls/frames,names[i],buckets[i].tris/frames);
        }
        fprintf(file,"drawnCallsAvg=%.3f drawnTrisAvg=%.1f fallbackDraws=%u upDraws=%u rwDraws=%u managedVB=%u managedIB=%u batchVB=%u batchIB=%u ",
            calls/frames,tris/frames,up+rw,up,rw,managedVB,managedIB,batchVB,batchIB);
    }
};
struct Stats {
    SnowDrawStats submitted{};
    unsigned deckSaved=0,flatSaved=0;
    unsigned cellReuseA=0,cellReuseB=0,cellRebuilt=0,terrainMisses=0;
    unsigned streamPasses=0,refHits=0,refMisses=0,fullSearches=0,surveyCalls=0;
    double workerMs=0,bindMs=0,priorityMs=0,scheduleMs=0,surveyMs=0,collectMs=0,distantMs=0;
    unsigned contactsOnly=0,staticSkips=0;
    double scanMs=0,trimMs=0;
    unsigned remoteLateTiles=0,remoteLateMax=0;
    unsigned queuedTireBuilds=0,queuedTireMaxMs=0;
    unsigned wheelGaps=0,wheelJoins=0,localTireWaitMax=0;
    unsigned closeTrafficBuilds=0,closeTrafficMax=0,closeTrafficOver100=0;
    unsigned remotePriority=0,remoteWaitMax=0,remoteSeeds=0,remoteJumps=0;
    double walkMs,nearCarMs,farCarMs,farMeshMs;
    unsigned farMarks,farBuilds,deferred;
    unsigned fresh, refill, detail, other;
    double gpuTotal=0,gpuPeak=0;
    unsigned gpuSamples=0;
    unsigned idleRefills=0,maxRefillDelay=0,liveReentries=0,clockMeshes=0,blockedReplays=0,staleDecks=0,deckSwaps=0,layerDraws=0,layerMissing=0,layerEmpty=0;
    unsigned landings[2]{},strideFallbacks=0;
    struct DeckSample {
        unsigned count=0;
        float nearest2=220.f*220.f,ref=0,focus=0;
        int x=0,y=0,level=0;
        void record(const Tile& t,int candidate,float d2,float z) {
            ++count;
            if (d2>=nearest2) return;
            nearest2=d2; x=t.x; y=t.y; ref=t.reference; level=candidate; focus=z;
        }
        void print(FILE* file,const char* label) const {
            fprintf(file,"%s=%u ",label,count);
            if (count) fprintf(file,"%sNear=%d,%d@%.2f/%.2f,z%.2f,d%.1f ",label,x,y,ref,level*.25f,focus,std::sqrt(nearest2));
        }
    } overlap,missingDeck,emptyDeck;
    unsigned cacheDrops=0,nearDeckDrops=0;
    unsigned bootMeshes=0,bootMaxMs=0;
    unsigned frames, builds, probes, tris, calls, batched, groups;
    double update, submit, worstUpdate, worstSubmit, buildMs;
} perf{};
bool active;
bool snowEnabled = true;
std::string extras;
std::string logPath,benchLogPath;
unsigned draws, callbacks, attempts, stamps;
unsigned sceneCalls, effectsCalls, pairedCalls, reusedFrames, extraBuilds;
bool configured, whiteSnow, matchProperSnow=true;
bool carSnowEnabled=true, snowSpray=true;
float carSnowMax=.24f;
unsigned carSnowDelayMs=10000;
int snowBrightness=1;
int curbBankCm=22;
int shadowMaskMode=0;
bool diagMode=false;
int filteredPeds=0, maskStatus=0;
unsigned retrySnowAt=0,drawFailures=0;
std::atomic<unsigned> nextMeshRevision{1};
std::atomic<unsigned> staticGeneration{1};
std::unordered_map<StaticKey,std::shared_ptr<StaticMesh>,StaticKeyHash> staticCache;
std::unordered_map<StaticKey,std::shared_ptr<StaticMesh>,StaticKeyHash> staticFarCache;
std::unordered_set<StaticKey,StaticKeyHash> staticColdMiss;
unsigned staticUseTick=0;
unsigned staticCacheHits=0, staticWorkerBuilt=0, staticWorkerQueuedMax=0;
std::mutex cacheFileMutex;
void stopStaticWorker();
void clearStaticGpu();
IDirect3DVertexShader9* snowVS=nullptr;
IDirect3DVertexShader9* groundVS=nullptr;
IDirect3DPixelShader9* snowPS=nullptr;
IDirect3DPixelShader9* snowLight1PS=nullptr;
IDirect3DPixelShader9* snowLight1OpaquePS=nullptr;
IDirect3DPixelShader9* snowHeadlight1PS=nullptr;
IDirect3DPixelShader9* snowHeadlight1OpaquePS=nullptr;
IDirect3DPixelShader9* snowShadow1PS=nullptr;
IDirect3DPixelShader9* snowShadow1OpaquePS=nullptr;
IDirect3DPixelShader9* snowShadowHead1PS=nullptr;
IDirect3DPixelShader9* snowShadowHead1OpaquePS=nullptr;
IDirect3DPixelShader9* snowShadowLight1PS=nullptr;
IDirect3DPixelShader9* snowShadowLight1OpaquePS=nullptr;
IDirect3DPixelShader9* snowLightMultiPS=nullptr;
IDirect3DPixelShader9* snowLightMultiOpaquePS=nullptr;
IDirect3DPixelShader9* snowShadowMultiPS=nullptr;
IDirect3DPixelShader9* snowShadowMultiOpaquePS=nullptr;
IDirect3DPixelShader9* snowShadowLightMultiPS=nullptr;
IDirect3DPixelShader9* snowShadowLightMultiOpaquePS=nullptr;
IDirect3DPixelShader9* snowPed1PS=nullptr;
IDirect3DPixelShader9* snowPed1OpaquePS=nullptr;
IDirect3DPixelShader9* snowPed1Light1PS=nullptr;
IDirect3DPixelShader9* snowPed1Light1OpaquePS=nullptr;
IDirect3DPixelShader9* snowPed1Sh1PS=nullptr;
IDirect3DPixelShader9* snowPed1Sh1OpaquePS=nullptr;
IDirect3DPixelShader9* snowPed1Sh1Light1PS=nullptr;
IDirect3DPixelShader9* snowPed1Sh1Light1OpaquePS=nullptr;
IDirect3DPixelShader9* snowPedMultiShLightPS=nullptr;
IDirect3DPixelShader9* snowPedMultiShLightOpaquePS=nullptr;
IDirect3DPixelShader9* snowBonesPS=nullptr;
IDirect3DPixelShader9* snowBonesOpaquePS=nullptr;
IDirect3DPixelShader9* snowBonesHead1PS=nullptr;
IDirect3DPixelShader9* snowBonesHead1OpaquePS=nullptr;
IDirect3DPixelShader9* snowBonesLight1PS=nullptr;
IDirect3DPixelShader9* snowBonesLight1OpaquePS=nullptr;
IDirect3DPixelShader9* snowBonesSh1PS=nullptr;
IDirect3DPixelShader9* snowBonesSh1OpaquePS=nullptr;
IDirect3DPixelShader9* snowBonesShHead1PS=nullptr;
IDirect3DPixelShader9* snowBonesShHead1OpaquePS=nullptr;
IDirect3DPixelShader9* snowBonesShLight1PS=nullptr;
IDirect3DPixelShader9* snowBonesShLight1OpaquePS=nullptr;
IDirect3DPixelShader9* snowBike1PS=nullptr;
IDirect3DPixelShader9* snowBike1OpaquePS=nullptr;
IDirect3DPixelShader9* snowBike1Light1PS=nullptr;
IDirect3DPixelShader9* snowBike1Light1OpaquePS=nullptr;
IDirect3DPixelShader9* snowBonesBike1PS=nullptr;
IDirect3DPixelShader9* snowBonesBike1OpaquePS=nullptr;
IDirect3DPixelShader9* snowBonesBike1Light1PS=nullptr;
IDirect3DPixelShader9* snowBonesBike1Light1OpaquePS=nullptr;
IDirect3DPixelShader9* snowNoShadowPS=nullptr;
IDirect3DPixelShader9* snowNoShadowOpaquePS=nullptr;
IDirect3DPixelShader9* snowNoShadowStaticPS=nullptr;
IDirect3DPixelShader9* snowNoShadowStaticOpaquePS=nullptr;
IDirect3DPixelShader9* snowMaskPS=nullptr;
IDirect3DPixelShader9* snowMaskLitPS=nullptr;
IDirect3DPixelShader9* snowDistantMaskPS=nullptr;
IDirect3DPixelShader9* plainPS=nullptr;
IDirect3DPixelShader9* plainOpaquePS=nullptr;
IDirect3DTexture9* snowNoiseTex=nullptr;
extern "C" IMAGE_DOS_HEADER __ImageBase;
IDirect3DTexture9* snowPearl=nullptr;
IDirect3DTexture9* snowFresh=nullptr;
IDirect3DStateBlock9* snowSaveBlock=nullptr;
// Keep the persisted IDs stable across the material experiments.
constexpr int Pearl=4, FreshPowder=5;
int materialMode=FreshPowder;

// RGB stores three powder scales. Alpha stores the tire stamp.
static IDirect3DTexture9* loadSnowScan(IDirect3DDevice9* dev,int id,unsigned size) {
    auto mod=reinterpret_cast<HMODULE>(&__ImageBase);
    auto res=FindResourceA(mod,MAKEINTRESOURCEA(id),RT_RCDATA);
    if (!res || SizeofResource(mod,res)!=size*size*4) return nullptr;
    auto bytes=static_cast<const unsigned char*>(LockResource(LoadResource(mod,res)));
    if (!bytes) return nullptr;
    IDirect3DTexture9* tex=nullptr;
    if (FAILED(dev->CreateTexture(size,size,0,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&tex,nullptr))) return nullptr;
    std::vector<unsigned char> mip(size*size);
    for (unsigned level=0,w=size;w;w>>=1,++level) {
        if (level) {
            for (unsigned y=0;y<w;++y)
                for (unsigned x=0;x<w;++x)
                    for (unsigned c=0;c<4;++c) {
                        auto a=bytes+(2*y*2*w+2*x)*4+c;
                        mip[(y*w+x)*4+c]=(a[0]+a[4]+a[8*w]+a[8*w+4]+2)/4;
                    }
            bytes=mip.data();
        }
        D3DLOCKED_RECT lr{};
        if (FAILED(tex->LockRect(level,&lr,nullptr,0))) { tex->Release(); return nullptr; }
        for (unsigned y=0;y<w;++y)
            memcpy(static_cast<unsigned char*>(lr.pBits)+y*lr.Pitch,bytes+y*w*4,w*4);
        tex->UnlockRect(level);
    }
    return tex;
}
int activeShaderMode=0;
struct SnowCarCaster {
    float x,y,rx,ry,fx,fy,hw,hl;
    float zMin,zMax,zCenter;
    float shX0,shX1,shY0,shY1;
    float bikeR2;
    bool hasNeon,lightsOn,isBike;
    float oneConsts[24]; // c64..c69: pos, axis, z, neonL, neonR, invLDir
};
struct SnowPedCaster {
    float x,y,z;
    float shX0,shX1,shY0,shY1;
    float pedConsts[4];  // c70: xyz=pos, w=radius
};
SnowCarCaster carCasters[6]{};
int carCasterCount=0;
SnowPedCaster pedCasters[6]{};
int pedCasterCount=0;
bool hasPlayerBones=false;
float playerBoneX=0.f,playerBoneY=0.f;
float boneBoxX0=0.f,boneBoxY0=0.f,boneBoxX1=0.f,boneBoxY1=0.f;
float sunReachX=0.f,sunReachY=0.f,sunReachLen=0.f;
int litCarCount=0;
// Sparse GPU timings for the local performance log. Never wait for a result.
struct PhaseGpu {
    unsigned valid=0,dropped=0;
    double sum=0;
    double average() const { return valid ? sum/valid : -1.; }
};
struct SnowGpuTimer {
    unsigned run=0,ownerRun=0;
    int ownerPhase=0;
    PhaseGpu samples[7]{};
    void newRun(unsigned id) {
        run=id;
        for (auto& sample:samples) sample={};
    }
    bool outstanding(int phase) const {
        return pending && ownerRun==run && ownerPhase==phase;
    }
    void drop() {
        if (ownerPhase && ownerRun==run) ++samples[ownerPhase].dropped;
    }
    IDirect3DQuery9 *start=nullptr,*stop=nullptr,*freq=nullptr,*disjoint=nullptr;
    DWORD last=0;
    bool pending=false,unsupported=false;
    void reset() {
        if (pending) drop();
        for (auto q : {start,stop,freq,disjoint}) if (q) q->Release();
        start=stop=freq=disjoint=nullptr;
        pending=unsupported=false;
        last=0;
    }
    // Tag at issue, never at readback. A late result can cross a warmup,
    // a hidden phase or a cancelled run. Never flush the render queue.
    void poll() {
        if (!pending) return;
        UINT64 a=0,b=0,hz=0;
        BOOL invalid=TRUE;
        HRESULT hr=disjoint->GetData(&invalid,sizeof invalid,0);
        if (hr==S_OK) hr=freq->GetData(&hz,sizeof hz,0);
        if (hr==S_OK) hr=stop->GetData(&b,sizeof b,0);
        if (hr==S_OK) hr=start->GetData(&a,sizeof a,0);
        if (hr==S_FALSE) return;
        pending=false;
        if (hr!=S_OK || invalid || !hz || b<=a) {
            drop();
            if (FAILED(hr)) unsupported=true;
            return;
        }
        double ms=1000.0*double(b-a)/double(hz);
        ++perf.gpuSamples;
        perf.gpuTotal+=ms;
        perf.gpuPeak=std::max(perf.gpuPeak,ms);
        if (ownerPhase && ownerRun==run) {
            ++samples[ownerPhase].valid;
            samples[ownerPhase].sum+=ms;
        }
    }
    bool begin(IDirect3DDevice9* dev,int measuredPhase) {
        if ((!performanceLog && !measuredPhase) || !dev || unsupported) return false;
        DWORD t=GetTickCount();
        if (t-last<250) return false;
        last=t;
        poll();
        if (pending || unsupported) return false;
        ownerRun=run;
        ownerPhase=measuredPhase;
        if (!start && (FAILED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMP,&start)) ||
            FAILED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMP,&stop)) ||
            FAILED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ,&freq)) ||
            FAILED(dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT,&disjoint)))) {
            drop(); reset(); unsupported=true; return false;
        }
        if (FAILED(disjoint->Issue(D3DISSUE_BEGIN))) { drop(); unsupported=true; return false; }
        if (FAILED(start->Issue(D3DISSUE_END))) {
            disjoint->Issue(D3DISSUE_END); drop(); unsupported=true; return false;
        }
        return true;
    }
    void end() {
        HRESULT a=stop->Issue(D3DISSUE_END);
        HRESULT b=freq->Issue(D3DISSUE_END);
        HRESULT c=disjoint->Issue(D3DISSUE_END);
        pending=SUCCEEDED(a) && SUCCEEDED(b) && SUCCEEDED(c);
        if (!pending) drop();
        unsupported=!pending;
    }
} snowTimer;
void releaseSnowShader() {
    snowTimer.reset();
    if (snowSaveBlock) snowSaveBlock->Release();
    snowSaveBlock=nullptr;
    groundBatches.clear();
    deckBatches.clear();
    nearBatches.clear();
    freeGround.clear();
    clearStaticGpu();
    if (snowFresh) snowFresh->Release();
    snowFresh=nullptr;
    if (snowPearl) snowPearl->Release();
    snowPearl=nullptr;
    if (snowNoiseTex) snowNoiseTex->Release();
    snowNoiseTex=nullptr;
    auto relPS=[](IDirect3DPixelShader9*& p){ if (p) { p->Release(); p=nullptr; } };
    relPS(plainOpaquePS);
    relPS(plainPS);
    relPS(snowDistantMaskPS);
    relPS(snowMaskLitPS);
    relPS(snowMaskPS);
    relPS(snowNoShadowStaticOpaquePS);
    relPS(snowNoShadowStaticPS);
    relPS(snowNoShadowOpaquePS);
    relPS(snowNoShadowPS);
    relPS(snowBonesBike1Light1OpaquePS);
    relPS(snowBonesBike1Light1PS);
    relPS(snowBonesBike1OpaquePS);
    relPS(snowBonesBike1PS);
    relPS(snowBike1Light1OpaquePS);
    relPS(snowBike1Light1PS);
    relPS(snowBike1OpaquePS);
    relPS(snowBike1PS);
    relPS(snowBonesShLight1OpaquePS);
    relPS(snowBonesShLight1PS);
    relPS(snowBonesShHead1OpaquePS);
    relPS(snowBonesShHead1PS);
    relPS(snowBonesSh1OpaquePS);
    relPS(snowBonesSh1PS);
    relPS(snowBonesLight1OpaquePS);
    relPS(snowBonesLight1PS);
    relPS(snowBonesHead1OpaquePS);
    relPS(snowBonesHead1PS);
    relPS(snowBonesOpaquePS);
    relPS(snowBonesPS);
    relPS(snowPedMultiShLightOpaquePS);
    relPS(snowPedMultiShLightPS);
    relPS(snowPed1Sh1Light1OpaquePS);
    relPS(snowPed1Sh1Light1PS);
    relPS(snowPed1Sh1OpaquePS);
    relPS(snowPed1Sh1PS);
    relPS(snowPed1Light1OpaquePS);
    relPS(snowPed1Light1PS);
    relPS(snowPed1OpaquePS);
    relPS(snowPed1PS);
    relPS(snowShadowLightMultiOpaquePS);
    relPS(snowShadowLightMultiPS);
    relPS(snowShadowMultiOpaquePS);
    relPS(snowShadowMultiPS);
    relPS(snowLightMultiOpaquePS);
    relPS(snowLightMultiPS);
    relPS(snowShadowLight1OpaquePS);
    relPS(snowShadowLight1PS);
    relPS(snowShadowHead1OpaquePS);
    relPS(snowShadowHead1PS);
    relPS(snowShadow1OpaquePS);
    relPS(snowShadow1PS);
    relPS(snowHeadlight1OpaquePS);
    relPS(snowHeadlight1PS);
    relPS(snowLight1OpaquePS);
    relPS(snowLight1PS);
    for (auto& tile:tiles) { tile.gpu.reset(); tile.gpuDirty=false; }
    handFigure.mesh.gpu.reset();
    for (auto& f:figures) { f.mesh.gpu.reset(); f.mesh.gpuDirty=false; }
    if (groundVS) groundVS->Release();
    groundVS=nullptr;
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
    staticFarCache.clear();
    staticColdMiss.clear();
}
struct ShaderState {
    using Query=int (__cdecl*)();
    using Strength=float (__cdecl*)();
    using Buffer=void* (__cdecl*)();
    bool enabled=true, ready=false, mask=false;
    HMODULE module=nullptr;
    DWORD lastProbe=0;
    Query version{}, initialized{}, world{}, scene{};
    Strength influence{};
    Buffer shadows{}, normals{};
    int api=0, mode=0, common=-1;
    float sun=0;
    void begin() {
        ready=mask=false;
        sun=0;
        if (!enabled) return;
        HMODULE h=module;
        if (!h) {
            DWORD t=GetTickCount();
            if (lastProbe && t-lastProbe<2000) return;
            lastProbe=t;
            h=GetModuleHandleA("ProperShaders.asi");
            if (!h) return;
        }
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
        mask=(shadowMaskMode==2) ? (shadows && shadows()!=nullptr) : (shadows!=nullptr);
        ready=mode==1;
        if (ready) sun=std::clamp(influence(),0.f,1.f);
        return;
    }
} shaders;
bool otherTracks;
float drawDistance;
unsigned remoteStamps;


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
    // Heal tiny enclosed probe-miss pinholes (<= 5 m^2, e.g. steep concrete divider faces)
    // without altering outer boundaries or large cutouts (buildings/courtyards).
    {
        std::vector<unsigned char> vis(size_t(w)*size_t(h), 0);
        std::vector<int> q;
        for (int y=1;y<h-1;++y) for (int x=1;x<w-1;++x) {
            int start=y*w+x;
            if (d[start] || vis[start]) continue;
            q.clear();
            vis[start]=1;
            q.push_back(start);
            bool touchesBorder=false;
            for (size_t head=0;head<q.size();++head) {
                int cur=q[head];
                int cx=cur%w, cy=cur/w;
                if (cx==0 || cx==w-1 || cy==0 || cy==h-1) touchesBorder=true;
                if (cx>0   && !d[cur-1] && !vis[cur-1]) { vis[cur-1]=1; q.push_back(cur-1); }
                if (cx+1<w && !d[cur+1] && !vis[cur+1]) { vis[cur+1]=1; q.push_back(cur+1); }
                if (cy>0   && !d[cur-w] && !vis[cur-w]) { vis[cur-w]=1; q.push_back(cur-w); }
                if (cy+1<h && !d[cur+w] && !vis[cur+w]) { vis[cur+w]=1; q.push_back(cur+w); }
            }
            if (!touchesBorder && q.size()<=80) {
                for (int idx : q) d[idx]=16;
            }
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
std::string trimAscii(const std::string& s) {
    size_t a=0, b=s.size();
    while (a<b && (s[a]==' ' || s[a]=='\t' || s[a]=='\r' || s[a]=='\n')) ++a;
    while (b>a && (s[b-1]==' ' || s[b-1]=='\t' || s[b-1]=='\r' || s[b-1]=='\n')) --b;
    return s.substr(a, b-a);
}
std::vector<int> zoneBuiltinId;
std::set<int> removedBuiltinIds;
bool saveHeightCache=false;
bool hasCustomZones() {
    for (int bid : zoneBuiltinId) if (bid==0) return true;
    return false;
}
bool loadHeightBlob(const std::string& diskPath,int resId,std::vector<unsigned char>& out,bool& fromDisk);

bool saveZonesAndSurfaces() {
    if (iniPath.empty()) return false;
    std::vector<std::string> kept;
    {
        std::ifstream in(iniPath, std::ios::binary);
        std::string line;
        bool skip=false;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back()=='\r') line.pop_back();
            auto trimmed=trimAscii(line);
            if (trimmed.size()>=2 && trimmed.front()=='[' && trimmed.back()==']') {
                auto sec=trimAscii(trimmed.substr(1, trimmed.size()-2));
                skip = (!_stricmp(sec.c_str(), "Zones") || !_stricmp(sec.c_str(), "Surfaces") || !_stricmp(sec.c_str(), "Removed"));
                if (skip) continue;
            }
            if (!skip) kept.push_back(std::move(line));
        }
    }
    while (!kept.empty() && kept.back().empty()) kept.pop_back();

    // Keep only surface hashes still referenced by active zones (in memory),
    // and write ONLY custom/user-added zones + their surfaces to SnowTrails.ini.
    std::set<unsigned> allActiveShapes;
    std::set<unsigned> customShapes;
    std::vector<size_t> customIdx;
    for (size_t i=0; i<zones.size() && i<zoneRaw.size() && i<zoneBuiltinId.size(); ++i) {
        if (zones[i].shape) allActiveShapes.insert(zones[i].shape);
        if (zoneBuiltinId[i]==0) {
            customIdx.push_back(i);
            if (zones[i].shape) customShapes.insert(zones[i].shape);
        }
    }
    for (auto it=surfaceRaw.begin(); it!=surfaceRaw.end(); ) {
        if (allActiveShapes.find(it->first)==allActiveShapes.end()) it=surfaceRaw.erase(it);
        else ++it;
    }

    std::string out;
    out.reserve(4096 + customIdx.size()*96);
    for (const auto& l : kept) { out+=l; out+="\r\n"; }
    if (!removedBuiltinIds.empty()) {
        if (!kept.empty()) out+="\r\n";
        out+="[Removed]\r\n";
        for (int bid : removedBuiltinIds) {
            out+=std::to_string(bid);
            out+="=1\r\n";
        }
    }
    if (!customIdx.empty()) {
        if (!kept.empty() || !removedBuiltinIds.empty()) out+="\r\n";
        out+="[Zones]\r\n";
        for (size_t k=0; k<customIdx.size(); ++k) {
            out+=std::to_string(k+1);
            out.push_back('=');
            out+=zoneRaw[customIdx[k]];
            out+="\r\n";
        }
    }
    if (!customShapes.empty()) {
        out+="\r\n[Surfaces]\r\n";
        for (unsigned shape : customShapes) {
            auto it=surfaceRaw.find(shape);
            if (it==surfaceRaw.end() || it->second.empty()) continue;
            out+=std::to_string(shape);
            out.push_back('=');
            out+=it->second;
            out+="\r\n";
        }
    }

    std::string tmp=iniPath+".tmp";
    FILE* f=fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok=(fwrite(out.data(), 1, out.size(), f)==out.size()) && (fflush(f)==0);
    if (fclose(f)!=0) ok=false;
    if (!ok) { DeleteFileA(tmp.c_str()); return false; }
    if (!MoveFileExA(tmp.c_str(), iniPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileA(tmp.c_str());
        return false;
    }
    return true;
}
void discardUnusedSurface(unsigned shape) {
    if (!shape) return;
    for (auto& z:zones) if (z.shape==shape) return;
    surfaceRaw.erase(shape);
}
bool missingSurface=false;
bool loadSurface(Zone& z, std::map<std::tuple<unsigned,int,int>, std::shared_ptr<Surface>>& surfCache) {
    if (z.rectangle!=2) return !z.shape;
    if (z.shape) {
        int w=int(std::ceil(z.rx*8))+3, h=int(std::ceil(z.ry*8))+3;
        auto key=std::make_tuple(z.shape, w, h);
        if (auto cit=surfCache.find(key); cit!=surfCache.end()) {
            z.surface=cit->second;
            return true;
        }
        auto it=surfaceRaw.find(z.shape);
        if (it!=surfaceRaw.end() && buildSurface(z, it->second)) {
            surfCache.emplace(key, z.surface);
            return true;
        }
    }
    missingSurface=true;
    return false;
}
void configure() {
    char path[MAX_PATH]{};
    GetModuleFileNameA(reinterpret_cast<HMODULE>(&__ImageBase), path, MAX_PATH);
    std::string ini(path);
    ini = ini.substr(0, ini.find_last_of("\\/") + 1) + "SnowTrails.ini";
    logPath=ini.substr(0,ini.size()-3)+"log";
    benchLogPath=ini.substr(0,ini.size()-4)+"-perf.log";
    iniPath=ini;
    zones.clear();
    zoneRaw.clear();
    zoneBuiltinId.clear();
    removedBuiltinIds.clear();
    surfaceRaw.clear();

    auto parseZoneText = [](const char* data, size_t len,
                            std::vector<std::pair<int, std::string>>& outZones,
                            std::unordered_map<unsigned, std::string>& outSurfaces,
                            std::set<int>* outRemoved) {
        int sec=0; // 0=other, 1=Zones, 2=Surfaces, 3=Removed
        size_t pos=0;
        while (pos<len) {
            size_t eol=pos;
            while (eol<len && data[eol]!='\n') ++eol;
            std::string line(data+pos, eol-pos);
            pos = (eol<len) ? (eol+1) : len;
            if (!line.empty() && line.back()=='\r') line.pop_back();
            auto trimmed=trimAscii(line);
            if (trimmed.empty() || trimmed.front()==';' || trimmed.front()=='#') continue;
            if (trimmed.size()>=2 && trimmed.front()=='[' && trimmed.back()==']') {
                auto name=trimAscii(trimmed.substr(1, trimmed.size()-2));
                if (!_stricmp(name.c_str(), "Zones")) sec=1;
                else if (!_stricmp(name.c_str(), "Surfaces")) sec=2;
                else if (!_stricmp(name.c_str(), "Removed")) sec=3;
                else sec=0;
                continue;
            }
            auto eq=line.find('=');
            if (eq==std::string::npos) continue;
            auto k=trimAscii(line.substr(0, eq));
            auto v=trimAscii(line.substr(eq+1));
            if (k.empty() || v.empty()) continue;
            if (sec==1) {
                char* endp=nullptr;
                long id=strtol(k.c_str(), &endp, 10);
                if (endp && *endp=='\0' && id>0) outZones.emplace_back(int(id), std::move(v));
            } else if (sec==2) {
                char* endp=nullptr;
                unsigned long shape=strtoul(k.c_str(), &endp, 10);
                if (endp && *endp=='\0' && shape!=0) outSurfaces[unsigned(shape)]=std::move(v);
            } else if (sec==3 && outRemoved) {
                char* endp=nullptr;
                long id=strtol(k.c_str(), &endp, 10);
                if (endp && *endp=='\0' && id>0 && v!="0") outRemoved->insert(int(id));
            }
        }
    };

    // 1. Load built-in zones & surfaces embedded in SnowTrails.asi (RCDATA 107).
    std::vector<std::pair<int, std::string>> builtinZones;
    {
        std::vector<unsigned char> zblob;
        bool fromDisk=false;
        if (loadHeightBlob("", 107, zblob, fromDisk) && !zblob.empty()) {
            parseZoneText(reinterpret_cast<const char*>(zblob.data()), zblob.size(), builtinZones, surfaceRaw, nullptr);
        }
    }
    // 2. Overlay any custom zones, surfaces, or removals from SnowTrails.ini.
    std::vector<std::pair<int, std::string>> fileZones;
    {
        std::ifstream in(ini, std::ios::binary);
        if (in) {
            std::string rawFile((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            parseZoneText(rawFile.data(), rawFile.size(), fileZones, surfaceRaw, &removedBuiltinIds);
        }
    }
    std::stable_sort(builtinZones.begin(), builtinZones.end(),
        [](const auto& a, const auto& b){ return a.first < b.first; });
    std::stable_sort(fileZones.begin(), fileZones.end(),
        [](const auto& a, const auto& b){ return a.first < b.first; });

    std::map<std::tuple<unsigned,int,int>, std::shared_ptr<Surface>> surfCache;
    std::set<std::string> loadedRaw;
    zones.reserve(builtinZones.size() + fileZones.size());
    zoneRaw.reserve(builtinZones.size() + fileZones.size());
    zoneBuiltinId.reserve(builtinZones.size() + fileZones.size());
    auto appendZone = [&](int builtinId, std::string&& raw) {
        if (builtinId==0 && loadedRaw.count(raw)) return;
        Zone zone{};
        if (sscanf(raw.c_str(),"%f,%f,%f,%f,%f,%f,%d,%f,%f,%f,%u",&zone.x,&zone.y,&zone.z,&zone.rx,&zone.ry,&zone.depthCm,&zone.rectangle,&zone.liftCm,&zone.slopeX,&zone.slopeY,&zone.shape)>=5 && std::abs(zone.slopeX)<=1.45f && std::abs(zone.slopeY)<=1.45f && std::abs(zone.liftCm)<=20 && zone.depthCm>=0 && zone.depthCm<=120 &&
            std::abs(zone.x)<6000 && std::abs(zone.y)<6000 && std::abs(zone.z)<2000 &&
            zone.rx>=MinSide*.5f && zone.rx<=MaxSide*.5f && zone.ry>=MinSide*.5f && zone.ry<=MaxSide*.5f && loadSurface(zone, surfCache)) {
            loadedRaw.insert(raw);
            zones.push_back(zone);
            zoneRaw.push_back(std::move(raw));
            zoneBuiltinId.push_back(builtinId);
        }
    };
    for (auto& item : builtinZones) {
        if (removedBuiltinIds.count(item.first)) continue;
        appendZone(item.first, std::move(item.second));
    }
    for (auto& item : fileZones) {
        appendZone(0, std::move(item.second));
    }
    configured=true;
    if (auto* file=fopen(logPath.c_str(),"a")) {
        fprintf(file,"SnowTrails 73 embedded heights + embedded zones (%u builtin, %u total) initialized\n",
            unsigned(builtinZones.size()), unsigned(zones.size()));
        fclose(file);
    }
    auto read = [&](const char* key, int fallback) {
        return int(GetPrivateProfileIntA("SnowTrails", key, fallback, ini.c_str()));
    };
    auto fillCm=[&](const char* key,int cm){return std::clamp(read(key,cm),0,60);};
    std::vector<unsigned char> farmBlob;
    bool fromFarmDisk=false;
    haveFarm=loadHeightBlob("",111,farmBlob,fromFarmDisk) && farmBlob.size()==sizeof(farmHeights);
    if (haveFarm) memcpy(farmHeights,farmBlob.data(),sizeof(farmHeights));
    loadRoadFill(fillCm("LSRoadFillCm",30),fillCm("SFRoadFillCm",30),
                 fillCm("LVRoadFillCm",30),fillCm("FootpathFillCm",20));
    saveHeightCache=read("SaveHeightCache",0)!=0;
    curbBankCm=std::clamp(read("CurbBankCm",22), 0, 35);
    drawDistance=float(std::clamp(read("CacheDistance",750),100,750));
    shaders.enabled=read("ProperLighting",1)!=0;
    otherTracks=read("OtherPedTracks",1)!=0;
    int legacy=read("WhiteSnow",0)!=0 ? 3 : 1;
    snowBrightness=read("SnowBrightness",legacy);
    if (snowBrightness<0 || snowBrightness>3) snowBrightness=legacy;
    whiteSnow=snowBrightness==3;
    matchProperSnow=read("MatchProperSnow",1)!=0;
    tireTread=read("TireTread",1)!=0;
    snowSpray=read("SnowSpray",1)!=0;
    carSnowEnabled=read("CarSnow",1)!=0;
    carSnowMax=.01f*std::clamp(read("CarSnowDepthCm",24),1,200);
    carSnowDelayMs=1000u*std::clamp(read("CarSnowDelaySeconds",10),0,120);
    shadowMaskMode=std::clamp(read("ShadowMask",1),0,2);
    grass = std::clamp(read("GrassDepthCm",50), 1, 120) * .01f;
    road = std::clamp(read("RoadDepthCm",50), 1, 120) * .01f;

    lifetime = std::clamp(read("TrackSeconds",30), 2, 600) * 1000;
    remoteLifetime=lifetime*std::clamp(read("RemoteTrackMultiplier",1),1,3);
    ambientTracks = read("RandomTracks",0)!=0;
    performanceLog = read("PerformanceLog",0)!=0;
    materialMode = read("MaterialMode",FreshPowder)==Pearl ? Pearl : FreshPowder;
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
    if (g.sampled && g.x == x && g.y == y && (g.valid ? std::abs(g.reference-z)<2.f : std::abs(g.reference-z)<.25f) &&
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
    if (!CWorld::ProcessVerticalLine({x*.5f,y*.5f,z+2.5f}, z-5.99f, hit, entity,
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
void touch(float x,float y,float ex,float ey,unsigned now,bool foot=false,bool step=false) {
    ++stamps;
    unsigned ageNow=now;
    const float dex=ex+2.f*Pitch, dey=ey+2.f*Pitch;
    for (int tx=int(std::ceil((x-dex)/8))*8-8;tx<=x+dex;tx+=8)
    for (int ty=int(std::ceil((y-dey)/8))*8-8;ty<=y+dey;ty+=8) {
        const bool inCore=std::abs(tx+4.f-x)<=4.f+ex && std::abs(ty+4.f-y)<=4.f+ey;
        if (inCore) {
            if (localStamp) localTrail(tx,ty)={tx,ty,now};
            else remoteTrails[(tx>>3)&127][(ty>>3)&127]={tx,ty,now};
        }
        int id=tileSlot(tx,ty);
        if (!id || size_t(id)>tiles.size()) continue;
        auto& tile=tiles[id-1];
        if (tile.x!=tx || tile.y!=ty) continue;
        if (inCore) {
            // Repeated contacts must not restart the wait for the first unbuilt stamp.
            if (!localStamp && !tile.remotePending) tile.remotePending=now;
            if (localStamp && !foot && !step && (!tile.localTirePending || now-tile.localTirePending>=1000u))
                tile.localTirePending=now;
            tile.dirty=now;
            if (step) tile.stepAt=now;
            if (step && foot && !tile.firstBootAt) tile.firstBootAt=now;
            tile.touched=true;
            tile.cleanAt=0;
            // Include the neighbouring samples used for slope lighting and trench rims.
            int x0=std::max(0,fastFloor((x-tile.x-ex-Pitch)*2));
            int x1=std::min(15,fastFloor((x-tile.x+ex+Pitch)*2));
            int y0=std::max(0,fastFloor((y-tile.y-ey-Pitch)*2));
            int y1=std::min(15,fastFloor((y-tile.y+ey+Pitch)*2));
            if (x0<=x1 && y0<=y1) {
                auto& state=tile.mutableSurface();
                for (int j=y0;j<=y1;++j)
                    for (int i=x0;i<=x1;++i) {
                        state.lastContact[j][i]=ageNow;
                        if (foot) state.lastFoot[j][i]=now;
                    }
                state.markDirtyRect(std::max(0,x0-1),std::max(0,y0-1),std::min(15,x1+1),std::min(15,y1+1));
            }
        } else if (tile.surface && tile.surface->cellCache && tile.surface->cellCache->valid) {
            int hx0=std::max(0,fastFloor((x-tile.x-dex)*2)-1);
            int hx1=std::min(15,fastFloor((x-tile.x+dex)*2)+1);
            int hy0=std::max(0,fastFloor((y-tile.y-dey)*2)-1);
            int hy1=std::min(15,fastFloor((y-tile.y+dey)*2)+1);
            if (hx0<=hx1 && hy0<=hy1) tile.surface->markDirtyRect(hx0,hy0,hx1,hy1);
        }
    }
}

float trackSink(float depth) {
    return std::min(.55f,depth*(.30f+.39f*saturate((depth-.50f)/.12f)));
}
// Code 64 is outside the tire encoder. Zero pressure still means a powder clump.
constexpr unsigned char TrenchCode=64;
float walkingTrenchSink(float depth,float sink) {
    // Leave room under the 895 mm timed refill limit, including surface stain.
    float t=saturate((depth-.50f)/.30f);
    return std::min(.89f,.78f*sink+(.76f*depth-.78f*sink)*t*t*(3.f-2.f*t));
}
float walkingProfile(float r) {
    // A boot-width floor on either side of the centre, then rounded shoulders.
    float t=saturate((1.48f-r)/.91f);
    return t*t*(3.f-2.f*t);
}
float trenchRatio(float depth) {
    float sink=trackSink(depth);
    return sink>0.f ? walkingTrenchSink(depth,sink)/sink : 1.f;
}
float trackProfile(float radius) {
    float t=saturate((1.3f-radius)/1.05f);
    return t*t*(3.f-2.f*t);
}

// Blend a softer tire bed and a rounded powder shoulder into the old deep rut.
// Apply before sampling the slopes so the normal follows the actual surface.
inline void softenTire(float r,float depth,float& push,float& rim) {
    if (!tireTread || depth>=.50f) return;
    float w=saturate((.50f-depth)/.18f);
    float t=saturate((1.22f-r)/1.07f);
    float shoulder=saturate(1.f-std::abs(r-1.11f)/.44f);
    push+=w*(.83f*t*t*(3.f-2.f*t)-push);
    rim+=w*(shoulder*shoulder*(3.f-2.f*shoulder)-rim);
}
// Live wheel stamps and new recorded strokes share the same profiles.
// Codes 128 and 192 are outside the car encoder (low six bits never zero).
constexpr unsigned char Cycle=2, Motor=3;
float wheelRadius(unsigned char kind) {
    return kind==Cycle ? .092f : kind==Motor ? .138f : .22f;
}
unsigned char bikeCode(unsigned char kind) { return kind==Cycle ? 128 : 192; }
void stamp(float x,float y,float z,float rx,float ry,bool tire,unsigned now,bool trench=false,float tireDepth=1.f,bool drag=false,unsigned char bikeKind=0) {
    touch(x,y,.44f,.44f,now,bikeKind || (!tire && !trench),localStamp && !tire);
    unsigned ageNow=now;
    int cx = int(std::round(x/Pitch)), cy = int(std::round(y/Pitch));
    const bool boot=!tire && !trench;
    const bool planted=boot && localStamp;
    const float peak=planted ? .82f : boot ? .68f : bikeKind==Cycle ? .63f : bikeKind==Motor ? .82f : 1.f;
    for (int j=cy-7;j<=cy+7;++j) for (int i=cx-7;i<=cx+7;++i) {
        float dx=i*Pitch-x, dy=j*Pitch-y;
        float a=dx*rx+dy*ry, l=dy*rx-dx*ry;
        float across=a/(drag ? .285f : trench ? .28f : tire ? wheelRadius(bikeKind) : planted ? .129f : .125f);
        float along=l/(drag ? .285f : trench ? .28f : tire ? .21f : planted ? .18f : .205f);
        float radius2=across*across+along*along;
        if (radius2>1.55f*1.55f) continue;
        float radius=std::sqrt(radius2);
        unsigned char* tread=nullptr;
        auto& m=trackAt<true>(i,j,now,tread);
        float old = std::abs(m.height()-z)<.6f ? strength(m,ageNow) : 0.f;
        float profile=drag ? walkingProfile(radius) : trackProfile(radius);
        float edge=saturate(1.f-std::abs(radius-(drag?1.42f:1.2f))*3.f);
        if (boot) {
            // A flatter packed centre stays legible at the 6.25 cm mesh pitch.
            float t=saturate((1.20f-radius)/.78f);
            profile=t*t*(3.f-2.f*t);
        }
        if (tire) softenTire(radius,tireDepth,profile,edge);
        float rim=std::max(old*m.rim(),edge);
        // A weak crossing must neither renew nor erase another driver's deeper groove.
        const bool oldTrench=*tread==TrenchCode && m.pressureByte;
        float prior=old*m.pressure(), incoming=profile*peak;
        if (prior>0 && oldTrench!=drag) {
            if (oldTrench) prior*=trenchRatio(tireDepth);
            else incoming*=trenchRatio(tireDepth);
        }
        // A grazing tire must not re-date a stronger, already fading sample.
        if (prior>incoming) continue;
        const float push=profile*peak;
        if (drag) *tread=push>=.5f/255.f ? TrenchCode : 0;
        else *tread=tire && tireTread ? (bikeKind ? bikeCode(bikeKind) : treadCode(rx,ry,dx,dy)) : (boot ? 1 : 0);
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
        unsigned char* tread=nullptr;
        auto& m=trackAt<true>(i,j,now,tread);
        float old=std::abs(m.height()-z)<.6f ? strength(m,now) : 0.f;
        if (old>0 && *tread==TrenchCode && m.pressureByte) continue;
        float profile=trackProfile(radius);
        float push=std::max(old*m.pressure(),profile*.75f);
        float rim=std::max(old*m.rim(),saturate(1.f-std::abs(radius-1.2f)*3.f));
        *tread=0;
        m=Mark::make(z,push,rim*(1.f-push),now,true);
    }
}

// Evaluate both ends of a mesh update together. A fresh crossing can win
// over an older mark at either end of the interval.
struct PressurePair {
    float current=0, next=0;
};
PressurePair compression(const Mark& m,float z,unsigned now,unsigned& oldest,unsigned span,bool needNext=true) {
    if (std::abs(m.height()-z)>=.5f) return {};
    unsigned age=now-m.time;
    const unsigned duration=markLife(m);
    if (!m.time || age>=duration) return {};
    oldest=std::max(oldest,age);
    float amount=m.pressure()-.09f*m.rim();
    if (!needNext) {
        if (age<=duration/2) return {amount,0.f};
        return {remainingSnowMark(age,duration)*amount,0.f};
    }
    if (age+span<=duration/2) return {amount,amount};
    return {remainingSnowMark(age,duration)*amount,remainingSnowMark(age+span,duration)*amount};
}

float snowDepth(float x,float y,float z,float fallback,float* lift=nullptr,float* coverage=nullptr);
bool nearAnyZone(float px,float py,float pz);
bool gpuSnowLit();
// Small, disconnected piles of displaced powder. Reuse normal rim expiry and
// avoid refreshing any existing tire bed or footprint.
void stopPowder(float x,float y,float z,unsigned now) {
    touch(x,y,.19f,.19f,now,false);
    int cx=int(std::round(x/Pitch)),cy=int(std::round(y/Pitch));
    for (int j=cy-2;j<=cy+2;++j) for (int i=cx-2;i<=cx+2;++i) {
        float dx=i*Pitch-x,dy=j*Pitch-y;
        float falloff=1.f-(dx*dx+dy*dy)/.021f;
        if (falloff<=0) continue;
        unsigned char* tread=nullptr;
        auto& m=trackAt<true>(i,j,now,tread);
        if (m.time && now-m.time<markLife(m) && std::abs(m.height()-z)<.5f &&
            (m.pressureByte || m.rim()>=falloff)) continue;
        // Tire offsets never use zero in the low six bits. Reserve 64 on rim-only samples.
        *tread=64;
        m=Mark::make(z,0.f,falloff,now);
    }
}
struct Walker {
    float walkDistance=0;
    float walkSide=1;
    float leadX=0,leadY=0;
    unsigned footAt[2]{};
    float reach[2]{};
    bool stopArmed=false;
    unsigned brakeAt=0;
    int handle=-1;
    CEntity* lastActor=nullptr;
    CVector last{0,0,0};
    CVector contact[4]{};
    unsigned wheelAt[4]{};
    bool gap[4]{};
    bool down[4]{};
    bool deep=false;
    unsigned previous=0;
    unsigned packedAt=0;
    unsigned animCheck=0;
    float doorAngle[4]{};
    CAutomobile* doorCar=nullptr;
    CVector packedPos{0,0,0}, packedRight{0,0,0};
};
Walker local;
FootPivot localPivot;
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
    float peak=car ? .62f : std::min(.19f,.04f/sink);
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
            unsigned char* tread=nullptr;
            auto& m=trackAt<true>(i,j,now,tread);
            float old=std::abs(m.height()-z)<.5f ? strength(m,age) : 0.f;
            float weight=(1-r)*(1-r)*peak;
            if (weight>=old*m.pressure()) { *tread=0; m=Mark::make(z,weight,0.f,age,false,!localStamp); }
        }
}

constexpr bool singleTrack(eVehicleType type) {
    return type==VEHICLE_BIKE || type==VEHICLE_BMX;
}

constexpr bool isAutomobileBased(eVehicleType type) {
    return type==VEHICLE_AUTOMOBILE || type==VEHICLE_QUAD || type==VEHICLE_MTRUCK || type==VEHICLE_TRAILER;
}

constexpr bool roadVehicle(eVehicleType type) {
    return singleTrack(type) || isAutomobileBased(type);
}

float vehicleHeightAllowance(CVehicle* car) {
    if (!car) return 1.18f;
    float base=1.5f;
    if (car->m_nVehicleSubClass==VEHICLE_MTRUCK) base=3.2f;
    if (auto* c=car->GetColModel()) {
        float chassisDrop=-c->m_boundBox.m_vecMin.z;
        float span=c->m_boundBox.m_vecMax.z-c->m_boundBox.m_vecMin.z;
        base=std::max(base,chassisDrop+1.05f);
        if (span>2.6f) base=std::max(base,2.6f);
    }
    return std::clamp(base,1.5f,4.0f);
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
double parkedMs=0,parkedMaxMs=0;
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
        float sink=walkingTrenchSink(depth,trackSink(depth));
        for(int i=0;i<4;++i) {
            float across=.185f+.033f*i+.018f*rand01();
            float behind=.045f*i+.024f*rand01();
            float inward=-side*(.35f+.32f*rand01());
            float back=.12f+.25f*rand01();
            float h=z-sink*walkingProfile(across/.285f)+.027f;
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

float contactDepth(float x,float y,float z,float depth) {
    if (depth<=0.f) return depth;
    int tx=int(std::floor(x/8.f))*8,ty=int(std::floor(y/8.f))*8;
    int id=tileSlot(tx,ty);
    if (!id || size_t(id)>tiles.size()) return depth;
    const auto& t=tiles[id-1];
    if (t.x!=tx || t.y!=ty) return depth;
    float ref=t.staticMesh ? t.staticMesh->reference : t.reference;
    if (std::abs(z-ref)>5.f) return depth;
    if (!t.staticMesh && !t.surface) return depth;
    const auto& h=(t.staticMesh ? t.staticMesh->banks : t.surface->banks).mm;
    float u=(x-tx)*2.f,v=(y-ty)*2.f;
    int i=std::clamp(int(u),0,15),j=std::clamp(int(v),0,15);
    u-=i; v-=j;
    return depth+.001f*((1-v)*((1-u)*h[j][i]+u*h[j][i+1])+v*((1-u)*h[j+1][i]+u*h[j+1][i+1]));
}

float snowDoorOpening(CAutomobile* car,int d) {
    constexpr int nodes[]={CAR_DOOR_LF,CAR_DOOR_RF,CAR_DOOR_LR,CAR_DOOR_RR};
    if (!car->m_aCarNodes[nodes[d]] || car->m_damageManager.m_anDoorsStatus[d+2]==DAMSTATE_NOTPRESENT)
        return 0.f;
    const auto& door=car->m_doors[d+2];
    float span=door.m_fOpenAngle-door.m_fClosedAngle;
    float angle=door.m_fAngle-door.m_fClosedAngle;
    if (!(std::abs(span)>.1f && std::abs(angle)>.09f)) return 0.f;
    float ratio=angle/span;
    return ratio>.12f && ratio<=1.1f ? std::min(ratio,1.f) : 0.f;
}

void sweepCarDoors(Walker& state,CAutomobile* autoCar,const CVector& p,float gz,float baseDepth,unsigned now) {
    if (!autoCar || autoCar->GetUp().z<=.65f) return;
    auto* col=autoCar->GetColModel();
    float width=col ? std::clamp(col->m_boundBox.m_vecMax.x*.8f,.14f,1.35f) : .76f;
    float axle=col ? std::clamp(col->m_boundBox.m_vecMax.y*.63f,.55f,2.4f) : 1.25f;
    auto right=autoCar->GetRight(), forward=autoCar->GetForward();
    const bool first=state.doorCar!=autoCar;
    state.doorCar=autoCar;
    for (int d=0;d<4;++d) {
        const float ratio=snowDoorOpening(autoCar,d);
        // Establish a baseline on stream-in. A stationary or closing panel
        // cannot clear another patch of snow just because the car stopped.
        if (first || ratio<=state.doorAngle[d]) { state.doorAngle[d]=ratio; continue; }
        if (ratio-state.doorAngle[d]<=.05f) continue;
        auto swing=doorSweep(autoCar,d,ratio,width,axle);
        const float maxLen=d<2 ? 1.35f : 1.05f;
        for (float len=.25f; len<=maxLen+.01f; len+=.25f) {
            float lx=swing.x+swing.side*len*std::sin(swing.angle);
            float ly=swing.y-len*std::cos(swing.angle);
            float sx=p.x+lx*right.x+ly*forward.x;
            float sy=p.y+lx*right.y+ly*forward.y;
            float sd=contactDepth(sx,sy,gz,snowDepth(sx,sy,gz,road));
            if (sd>.40f || (baseDepth>.40f && sd>.25f))
                stamp(sx,sy,gz,right.x,right.y,false,now,true,std::max(sd,baseDepth));
        }
        state.doorAngle[d]=ratio;
    }
}

void imprint(Walker& state,CEntity* actor, CVehicle* car, const CVector& p, unsigned now, bool remote=false) {
    auto& lastActor=state.lastActor;
    auto& last=state.last;

    auto& previous=state.previous;
    float dx=p.x-last.x, dy=p.y-last.y;
    float distance=std::sqrt(dx*dx+dy*dy);
    auto& g=sample(int(std::round(p.x*2)),int(std::round(p.y*2)),p.z,now);
    float lift=0,depth=snowDepth(p.x,p.y,g.z,g.depth,&lift);
    depth=contactDepth(p.x,p.y,g.z,depth);
    const bool sprayHere=localStamp && snowSpray && sprayTest.enabled() && lastActor==actor && distance>.003f &&
        distance<3.f && now-previous>0 && now-previous<200;
    float speed=0;
    if(sprayHere) {
        const auto& velocity=car ? car->m_vecMoveSpeed : static_cast<CPed*>(actor)->m_vecMoveSpeed;
        speed=50.f*std::sqrt(velocity.x*velocity.x+velocity.y*velocity.y);
    }
    bool deep=depth>.5001f;
    const float carClearance=vehicleHeightAllowance(car);
    bool grounded=g.valid && p.z-g.z < carClearance && p.z>=g.z;
    bool continuous=lastActor==actor && now-previous<250 && distance<5.f;
    auto right=actor->GetRight();
    bool pivot=false;
    if (localStamp) {
        const bool eligible=!car && grounded && !deep && depth>.015f && actor->m_pRwClump &&
            static_cast<CPed*>(actor)->bIsStanding && !static_cast<CPed*>(actor)->bIsInTheAir;
        if (!continuous || state.deep!=deep) localPivot={};
        pivot=localPivot.update(p.x,p.y,right.x,right.y,distance,now,eligible);
    }
    if (!car && grounded) checkPee(state,static_cast<CPed*>(actor),g.z,now);
    if (grounded && depth>.30f && !car)
        packSnow(state,p,right,g.z,depth,.10f,.05f,false,now,continuous);
    if (!continuous || (!car && state.deep!=deep)) {
        state.walkDistance=0;
        state.leadX=state.leadY=0;
        state.footAt[0]=state.footAt[1]=0;
        state.reach[0]=state.reach[1]=0;
        for(auto& d:state.down) d=false;
    }
    state.deep=deep;
    if (car) {
        auto forward=car->GetForward();
        auto* col=car->GetColModel();
        float width=col ? std::clamp(col->m_boundBox.m_vecMax.x*.8f,.14f,2.4f) : .76f;
        float axle=col ? std::clamp(col->m_boundBox.m_vecMax.y*.63f,.55f,4.8f) : 1.25f;
        const float maxWheelXY=col
            ? std::clamp(std::hypot(col->m_boundBox.m_vecMax.x,std::max(std::abs(col->m_boundBox.m_vecMin.y),std::abs(col->m_boundBox.m_vecMax.y)))+1.5f,5.f,11.5f)
            : 6.f;
        const float maxWheelZ=std::clamp(carClearance+.8f,2.4f,4.8f);
        auto* autoCar=isAutomobileBased(car->m_nVehicleSubClass) ? static_cast<CAutomobile*>(car) : nullptr;
        const bool bike=singleTrack(car->m_nVehicleSubClass);
        bool leavePowder=false;
        if (!remote && autoCar) {
            if (!continuous || !grounded || car->GetUp().z<.65f) {
                state.stopArmed=false;
                state.brakeAt=0;
            } else {
                const auto& v=car->m_vecMoveSpeed;
                float speed2=2500.f*(v.x*v.x+v.y*v.y);
                if (speed2>3.24f) state.stopArmed=true;
                if (car->m_fBreakPedal>.1f || car->bIsHandbrakeOn) state.brakeAt=now;
                if (state.stopArmed && (speed2<.01f || (speed2<.72f && state.brakeAt && now-state.brakeAt<1250))) {
                    leavePowder=state.brakeAt && now-state.brakeAt<1250;
                    state.stopArmed=false;
                }
            }
        }
        bool packed=false;
        float dbgMaxWD=0.f, dbgWZ=g.z;
        int dbgValid=0;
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
                    const float remoteTol=std::max(1.25f,axle*.55f);
                    if (touching && ex*ex+ey*ey<remoteTol*remoteTol && std::abs(hit.z-p.z)<maxWheelZ) {
                        wheel=hit;
                        valid=true;
                    }
                } else if (std::hypot(hit.x-p.x,hit.y-p.y)<maxWheelXY && std::abs(hit.z-p.z)<maxWheelZ) {
                    wheel=hit;
                    valid=touching;
                }
            }
            float wheelLift=0;
            float wheelDepth=valid ? snowDepth(wheel.x,wheel.y,wheel.z,road,&wheelLift) : 0.f;
            wheelDepth=contactDepth(wheel.x,wheel.y,wheel.z,wheelDepth);
            if (wheelDepth>dbgMaxWD) { dbgMaxWD=wheelDepth; dbgWZ=wheel.z; }
            if (valid) dbgValid|=1<<i;
            if (wheelDepth<=0) {
                // Retain the last real contact across a brief suspension
                // dropout. Never stamp until this wheel touches down again.
                if (!remote && autoCar && !valid && grounded && continuous &&
                    state.down[i] && now-state.wheelAt[i]<=85u && car->GetUp().z>.85f &&
                    std::abs(g.z-state.contact[i].z)<.18f && std::abs(car->m_vecMoveSpeed.z)<.04f) {
                    if (!state.gap[i]) ++perf.wheelGaps;
                    state.gap[i]=true;
                    continue;
                }
                state.gap[i]=false;
                state.down[i]=false;
                continue;
            }
            // Use the same contact that actually made the rut, even on bank entry.
            const float maxD=std::max(depth,wheelDepth);
            if (!packed && autoCar && car->GetUp().z>.65f && maxD>.5001f) {
                packSnow(state,p,right,wheel.z,maxD,
                         std::clamp(width*1.036f,.4f,2.2f),std::clamp(axle*1.1f,.65f,4.8f),true,now,continuous);
                packed=true;
            }
            auto& prev=state.contact[i];
            if (state.gap[i] && state.down[i]) {
                if (now-state.wheelAt[i]>85u || std::abs(prev.z-wheel.z)>.18f ||
                    std::hypot(wheel.x-prev.x,wheel.y-prev.y)>4.f) state.down[i]=false;
                else ++perf.wheelJoins;
            }
            state.gap[i]=false;
            state.wheelAt[i]=now;
            if (!state.down[i]) prev=wheel;
            float dist=std::hypot(wheel.x-prev.x,wheel.y-prev.y);
            if (leavePowder && state.down[i] && dist<.5f && wheelDepth>.04f) {
                // Scatter outside the compressed bed, extending past the rear bumper.
                constexpr float offsets[][2]={{.36f,.09f},{.42f,-.08f},{.35f,-.22f},
                    {.38f,-.56f},{.44f,-.70f},{.34f,-.79f},{.37f,-.97f},{.48f,-1.03f}};
                for (int k=0;k<((i%2) ? 8 : 3);++k) {
                    float lateral=offsets[k][0]*(side<0 ? -1.f : 1.f);
                    float longitudinal=offsets[k][1]+(side<0 ? -.06f : .04f);
                    stopPowder(wheel.x+lateral*right.x+longitudinal*forward.x,
                               wheel.y+lateral*right.y+longitudinal*forward.y,wheel.z,now);
                }
            }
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
                stamp(prev.x+(wheel.x-prev.x)*t,prev.y+(wheel.y-prev.y)*t,prev.z+(wheel.z-prev.z)*t,right.x,right.y,true,now,false,wheelDepth,false,
                      bike ? (car->m_nVehicleSubClass==VEHICLE_BMX ? Cycle : Motor) : 0);
            }
            state.down[i]=true;
            prev=wheel;
        }
        if (autoCar && grounded && std::max(depth,dbgMaxWD)>.40f) {
            sweepCarDoors(state,autoCar,p,g.z,std::max(depth,dbgMaxWD),now);
        }
    } else if (grounded && deep) {
        if (continuous && distance<.035f) { previous=now; return; }
        static float stride=0,footSide=1;
        if(localStamp) {
            if(!continuous) stride=0;
            else if(sprayHere && (stride+=distance)>.62f) {
                stride=0; footSide=-footSide;
                kickSnow(p.x,p.y,g.z+lift+depth,depth,dy/distance,-dx/distance,footSide,speed,false,now);
            }
        }
        // Sweep to the leading leg, including the time until the next sample.
        // Travel direction also handles strafing and backwards running.
        float lx=0,ly=0;
        if (localStamp && continuous && distance<.9f && now!=previous) {
            float advance=std::min(.52f,.10f+distance*55.f/float(now-previous));
            lx=dx*advance/distance;
            ly=dy*advance/distance;
        }
        float sx=dx+lx-state.leadX,sy=dy+ly-state.leadY;
        int steps=continuous ? std::max(1,int(std::ceil(std::hypot(sx,sy)/.065f))) : 1;
        for(int k=1;k<=steps;k++) {
            float t=float(k)/steps;
            stamp(p.x+lx-sx*(1-t),p.y+ly-sy*(1-t),g.z,right.x,right.y,false,now,true,depth,true);
        }
        state.leadX=lx; state.leadY=ly;
    }
    // Place one soft impression per stride. Swinging bones used to stamp repeatedly.
    else if (grounded && continuous && (pivot || distance>.0001f) && distance<1.6f) {
        constexpr float spacing=.59f;
        const bool travelling=distance>.0001f;
        float rx=travelling ? dy/distance : right.x, ry=travelling ? -dx/distance : right.y;
        state.walkDistance+=distance;
        // A stride estimate must never disarm the next real landing.
        // Track the two swing cycles independently, even during short steps.
        bool animated=localStamp && actor->m_pRwClump;
        bool tracked=false;
        if (animated) {
            auto* ped=static_cast<CPed*>(actor);
            for (int side=0;side<2;++side) {
                CVector ankle=p,toe=p;
                ped->GetBonePosition(ankle,side ? BONE_RIGHTANKLE : BONE_LEFTANKLE,true);
                ped->GetBonePosition(toe,side ? BONE_RIGHTFOOT : BONE_LEFTFOOT,true);
                float ax=ankle.x-p.x,ay=ankle.y-p.y;
                float ahead=ay*rx-ax*ry;
                if (!(ax*ax+ay*ay<.81f && ankle.z>=g.z-.20f && ankle.z<g.z+.85f)) continue;
                tracked=true;
                // Wait for the leading shoe to enter the snow, not for the
                // ankle to reach bare pavement. Rearward travel rearms it.
                if (travelling && ahead<-.055f) {
                    state.down[side]=false;
                    state.reach[side]=0;
                }
                float tx=toe.x-ankle.x,ty=toe.y-ankle.y;
                bool validToe=tx*tx+ty*ty<.09f && std::abs(toe.z-ankle.z)<.28f;
                float x=ankle.x+(validToe ? .45f*tx : -.065f*ry);
                float y=ankle.y+(validToe ? .45f*ty : .065f*rx);
                float sole=ankle.z-.10f;
                if(validToe) sole=std::min(sole,toe.z-.04f);
                float surface=g.z+lift+depth;
                // Align the impression with the animated shoe even on turns.
                float bx=rx,by=ry;
                float length2=tx*tx+ty*ty;
                if (validToe && length2>.0025f) {
                    float inv=1.f/std::sqrt(length2);
                    bx=ty*inv;
                    by=-tx*inv;
                }
                // Sample the swing continuously, but commit only one impression.
                // Near full extension the ankle stops gaining on the hips.
                // A low sole can plant earlier on a short or interrupted step.
                float gain=ahead-state.reach[side];
                if (travelling) state.reach[side]=ahead;
                bool extended=ahead>.10f && gain<=.18f*distance;
                bool low=sole<=g.z+.07f && gain<=.5f*distance;
                if (!travelling || state.down[side] || ahead<.025f || sole>surface+.025f ||
                    (state.footAt[side] && now-state.footAt[side]<180) || (!extended && !low)) {
                    // A planted shoe can pivot without a stride. Give a real
                    // landing priority and leave its timers and spray alone.
                    if (pivot && sole<=std::min(surface+.025f,g.z+.105f) &&
                        (!state.footAt[side] || now-state.footAt[side]>=100))
                        stamp(x,y,g.z,bx,by,false,now,false,depth);
                    continue;
                }
                state.down[side]=true;
                state.footAt[side]=now;
                state.walkDistance=0;
                state.walkSide=side ? 1.f : -1.f;
                ++perf.landings[side];
                stamp(x,y,g.z,bx,by,false,now,false,depth);
                if (sprayHere) kickSnow(x,y,g.z+lift+depth,depth,rx,ry,state.walkSide,speed,false,now);
            }
        }
        // Distance-based prints interleaved with real steps produced late
        // marks between landings, especially while running.
        if (tracked) state.walkDistance=0;
        float stride=spacing;
        while (state.walkDistance>=stride) {
            state.walkDistance-=stride;
            state.walkSide=-state.walkSide;
            float offset=.105f*state.walkSide;
            if (localStamp) ++perf.strideFallbacks;
            float behind=state.walkDistance-(localStamp?.16f:0.f);
            float x=p.x+rx*offset+ry*behind;
            float y=p.y+ry*offset-rx*behind;
            stamp(x,y,g.z,rx,ry,false,now,false,depth);
            if (sprayHere) kickSnow(x,y,g.z+lift+depth,depth,rx,ry,state.walkSide,speed,false,now);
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
                !car->bIsVisible) {
                if (car) vehicles[i].lastActor=nullptr;
                continue;
            }
            auto p=car->GetPosition();
            float dx=p.x-origin.x,dy=p.y-origin.y;
            float d2=dx*dx+dy*dy;
            if (d2>RemoteCarRange*RemoteCarRange || (d2>44.f*44.f)!=distant) continue;
            // Parked cars with an open door in deep snow still sweep their door arc (all 4 doors).
            const bool movingTrailer=(car->m_nVehicleSubClass==VEHICLE_TRAILER) && (car->m_pTractor!=nullptr);
            if (!car->m_pDriver && !movingTrailer) {
                if (!distant && car->m_nVehicleSubClass==VEHICLE_AUTOMOBILE && car->IsVisible()) {
                    auto* ac=static_cast<CAutomobile*>(car);
                    bool anyOpen=false;
                    for (int d=0;d<4;++d) if (snowDoorOpening(ac,d)>0.f) { anyOpen=true; break; }
                    auto& state=vehicles[i];
                    int handle=pool->GetRef(car);
                    if (handle!=state.handle) { state=Walker{}; state.handle=handle; }
                    if (anyOpen) {
                        auto& g=sample(int(std::round(p.x*2)),int(std::round(p.y*2)),p.z,now);
                        if (g.valid && p.z-g.z<vehicleHeightAllowance(car) && p.z>=g.z) {
                            float cd=contactDepth(p.x,p.y,g.z,snowDepth(p.x,p.y,g.z,g.depth));
                            if (cd>.40f) sweepCarDoors(state,ac,p,g.z,cd,now);
                        }
                    } else {
                        state.doorCar=ac;
                        for (float& a:state.doorAngle) a=0.f;
                    }
                } else {
                    vehicles[i].lastActor=nullptr;
                }
                continue;
            }
            bool nearby=nearAnyZone(p.x,p.y,p.z);
            const float checkZ=p.z-std::min(vehicleHeightAllowance(car)*.65f,2.2f);
            if (!nearby && (roadFill.empty() || (snowDepth(p.x,p.y,p.z-.6f,.3f)<=0.f && snowDepth(p.x,p.y,checkZ,.3f)<=0.f))) continue;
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
    int scanMode=0;
    std::vector<float> albedo;
    struct Ledge {float x,y,z,weight,opacity=1.f; DoorCut cut{};};
    std::vector<Ledge> ledges;
    struct Sample {float z=-100.f, slope=0;};
    std::vector<Sample> scan;
    RwMatrix inverse{};
    float x0,y0,step;
    struct Point {
        float z=-100.f, slope=0, edge=0, grain=0;
        float offsetX=0,offsetY=0,offsetZ=0,cap=0;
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
    // Filter the accumulation height once, without bridging glass or panel gaps.
    m.scanMode=0;
    for(auto& q:m.points) q.cap=q.edge*q.slope*(.84f+.16f*q.grain);
    std::vector<float> filtered(CW*CH);
    for(int pass=0;pass<2;++pass) {
        for(int k=CW+1;k<CW*(CH-1)-1;++k) {
            auto& q=m.points[k];
            if(q.edge<=.055f) continue;
            float sum=2*q.cap,weight=2;
            for(int d:{-1,1,-CW,CW}) {
                auto& n=m.points[k+d];
                if(n.edge<=0 || std::abs(n.z-q.z)>m.step*.85f) continue;
                sum+=n.cap;
                ++weight;
            }
            filtered[k]=sum/weight;
        }
        for(int k=CW+1;k<CW*(CH-1)-1;++k)
            if(m.points[k].edge>.055f) m.points[k].cap=filtered[k];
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
    return .34f+(shaders.ready ? .66f : .34f)*day;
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
// Keep the original untextured vehicle pass. Sample the road scan in
// vehicle space once per mesh/material, with no influence on coverage.
void updateCarGrain(CarSurface& m) {
    if(m.scanMode==materialMode) return;
    m.scanMode=materialMode;
    m.albedo.assign(CW*CH+m.ledges.size()+m.drift.size(),1.f);
    bool fresh=materialMode==FreshPowder;
    auto mod=reinterpret_cast<HMODULE>(&__ImageBase);
    auto res=FindResourceA(mod,MAKEINTRESOURCEA(fresh?110:109),RT_RCDATA);
    if(!res || SizeofResource(mod,res)!=512*512*4) return;
    auto src=static_cast<const unsigned char*>(LockResource(LoadResource(mod,res)));
    if(!src) return;
    auto sample=[&](float x,float y,float z){
        float scale=512.f*(fresh?.26f:.217f);
        int u=int(std::floor((x+.46f*z)*scale))&511,v=int(std::floor((y+.73f*z)*scale))&511;
        auto a=src+4*(v*512+u);
        float n=fresh ? .175f*(a[2]-128)+.038f*(a[3]-128) :
            .054f*(a[2]-128)+.039f*(a[1]-128)+.032f*(a[0]-128);
        return 1.f+n/255.f;
    };
    for(int k=0;k<CW*CH;++k) if(m.points[k].edge>0)
        m.albedo[k]=sample(m.x0+(k%CW)*m.step,m.y0+(k/CW)*m.step,m.points[k].z);
    size_t i=CW*CH;
    for(const auto& l:m.ledges) m.albedo[i++]=sample(l.x,l.y,l.z);
    for(const auto& d:m.drift) m.albedo[i++]=sample(d.x,d.y,d.z);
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
    constexpr float fullRange=52.f,drawRange=64.f,retainRange=80.f;
    struct SnowCandidate { int index; float dist2; bool moving; };
    static std::vector<SnowCandidate> visible;
    visible.clear();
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
        if(dist2>retainRange*retainRange || std::abs(pos.z-origin.z)>18 || car->GetUp().z<.82f ||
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
        } else if(!shifted && dist2<fullRange*fullRange && snowDepth(pos.x,pos.y,pos.z,road)>.035f) {
            if(state.parkedMs<carSnowDelayMs) state.parkedMs+=elapsed;
            else state.amount=std::min(1.f,state.amount+dt/(90.f+90.f*saturate((carSnowMax-.45f)/1.55f)));
        }
        // Pause outside the growth radius, retaining buildup across the fade zone.
        if(dist2>=drawRange*drawRange) {state.mesh.reset();continue;}
        if(state.amount<=0) {state.mesh.reset();continue;}
        if(car->IsVisible()) visible.push_back({i,dist2,moving});
    }
    // Update accumulation for every car, then spend the existing draw budget
    // on nearest visible cars first, independent of their vehicle pool slots.
    std::sort(visible.begin(),visible.end(),[](const SnowCandidate& a,const SnowCandidate& b) {
        return a.dist2==b.dist2 ? a.index<b.index : a.dist2<b.dist2;
    });
    unsigned drawn=0;
    for(const auto& chosen:visible) {
        if(drawn>=8) break;
        auto& state=carSnowStates[chosen.index];
        auto* car=pool->GetAt(chosen.index);
        if(!car || pool->GetRef(car)!=state.handle || !car->m_pRwClump) continue;
        auto* automobile=static_cast<CAutomobile*>(car);
        float dist2=chosen.dist2;
        bool moving=chosen.moving;
        CVector pos,forward;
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
        updateCarGrain(m);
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
        float warmth=snowWarmth();
        // Keep settled snow opaque. Lower the drift into the ground first,
        // then thin the panel cap. Only the last dusting may be translucent.
        // Leave actual buildup and dent timestamps intact for the return trip.
        float range=saturate((drawRange-std::sqrt(dist2))/(drawRange-fullRange));
        float thickness=range*range*(3.f-2.f*range);
        float film=saturate(range*5.f);
        float fade=film*film*(3.f-2.f*film);
        // Ease in the first fifth, matching both height and growth rate at the join.
        float start=saturate(state.amount*5.f);
        float settled=state.amount*start*start*(3.f-2.f*start)*thickness;
        // Spread the first dusting over several seconds regardless of the depth preset.
        float dust=saturate(state.amount*(5.f+4.f*saturate((carSnowMax-.24f)/1.76f)));
        float depth=settled*carSnowMax;
        float bury=saturate((depth-.45f)/1.55f);
        for(int k=0;k<CW*CH;++k) {
            auto& q=m.points[k];
            if(q.edge<=0) continue;
            float x=m.x0+(k%CW)*m.step+q.offsetX,y=m.y0+(k/CW)*m.step+q.offsetY;
            float profile=q.cap;
            // Keep the dust layer thin until the panel is covered.
            float onset=.16f*(1.f-q.grain)+.06f*(1.f-profile);
            float opacity=saturate((dust-onset)/(1.f-onset));
            opacity=std::max(opacity,saturate(depth/.025f));
            float coverage=opacity*opacity*(3.f-2.f*opacity);
            float dent=std::min(state.amount,carDent(q,now));
            // Sink the perimeter into the panel so there is no open air under the cap.
            float z=q.z+q.offsetZ+(q.edge<=.055f ? -.006f : .002f+std::min(depth,.45f)*(1.f-dent/state.amount)*profile*coverage);
            auto* vert=&verts[k];
            RwIm3DVertexSetPos(vert,pos.x+right.x*x+forward.x*y+up.x*z,
                pos.y+right.y*x+forward.y*y+up.y*z,pos.z+right.z*x+forward.z*y+up.z*z);
            float shade=light*snowAlbedo(light,.025f*(q.grain-.5f),1-q.edge)*(.79f+.21f*profile);
            shade*=1.f-.36f*saturate(dent*carSnowMax/.12f);
            // Thickness tapers at the perimeter. Keep settled snow opaque even on slopes.
            int alpha=int(255*fade*coverage);
            shade=std::min(shade*m.albedo[k],255.f/std::max({236+32*warmth,239+12*warmth,243-24*warmth}));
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
            shade=std::min(shade*m.albedo[nv-1],255.f/std::max({236+32*warmth,239+12*warmth,243-24*warmth}));
            RwIm3DVertexSetRGBA(v,int((236+32*warmth)*shade),int((239+12*warmth)*shade),int((243-24*warmth)*shade),alpha);
        }
        if(bury>0) for(auto& d:m.drift) {
            auto* v=&verts[nv++];
            float dent=d.contact<0?0.f:carDent(m.points[d.contact],now);
            float z=m.baseZ+(d.z-m.baseZ)*bury*(1.f-d.cut.remaining(now))-.42f*dent*bury;
            RwIm3DVertexSetPos(v,pos.x+right.x*d.x+forward.x*d.y+up.x*z,
                pos.y+right.y*d.x+forward.y*d.y+up.y*z,pos.z+right.z*d.x+forward.z*d.y+up.z*z);
            float shade=light*snowAlbedo(light,0,0)*d.shade*(1.f-.28f*dent);
            shade=std::min(shade*m.albedo[nv-1],255.f/std::max({236+32*warmth,239+12*warmth,243-24*warmth}));
            RwIm3DVertexSetRGBA(v,int((236+32*warmth)*shade),int((239+12*warmth)*shade),int((243-24*warmth)*shade),int(255*saturate(bury*6)));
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
std::map<std::array<int,3>,CompactSurvey> bundledSurveys;
std::set<std::pair<int,int>> stackedSurveys;
bool lvBridgeDeck(int x,int y) {
    return x>=1776 && x<=1816 && y>=1704 && y<=1720;
}
// South LV cable bridge. The lower surface uses survey level 45 (11.25 m).
bool cableCrossing(int x,int y) {
    return x>=1752 && x<=1800 && y>=616 && y<=704;
}
// Half-metre samples of the LS interchange, kept separately from the
// parking lots and intermediate ramps at the same XY coordinates.
std::map<std::pair<int,int>,std::array<int,4>> interchangeLevels;
void indexStacks() {
    static const CompactSurvey decks[]={
#include "LsInterchange.inc"
    };
    interchangeLevels.clear();
    for (const auto& deck:decks) {
        auto& levels=interchangeLevels[{deck.x,deck.y}];
        // Only the diagonal underpass occupies slot zero. The freeway
        // descends below 50 m south of the interchange.
        levels[deck.y<-1024 || deck.level>200 || deck.x<1576]=deck.level;
        auto& dst=bundledSurveys[{deck.x,deck.y,deck.level}];
        dst.x=deck.x; dst.y=deck.y; dst.level=deck.level;
        for (int j=0;j<17;++j) for (int i=0;i<17;++i)
            if (deck.h[j][i]) dst.h[j][i]=deck.h[j][i];
    }
    // At this LV crossing the lower road was captured instead of the deck.
    // The central strip has both the road and raised sidewalk at every X.
    // Extend those measured profiles only across missing upper tiles.
    for (int x : {1784,1800,1808}) {
        int level=x==1800 ? 55 : 54;
        auto src=bundledSurveys.find({x,1712,level});
        if (src==bundledSurveys.end()) continue;
        for (int y : {1704,1720}) {
            if (y==1704 && x==1808) continue;
            auto upper=bundledSurveys.lower_bound({x,y,45});
            if (upper!=bundledSurveys.end() && upper->first[0]==x && upper->first[1]==y) continue;
            CompactSurvey deck{x,y,level,{}};
            for (int j=0;j<17;++j) {
                if (y==1720 && j>4) break; // stop before the parapet
                int row=y==1704 && j>=9 ? 0 : 16;
                for (int i=0;i<17;++i) deck.h[j][i]=src->second.h[row][i];
            }
            bundledSurveys.emplace(StaticKey{x,y,level},deck);
        }
    }
    for (const auto& deck:downtownRamps) {
        auto& levels=interchangeLevels[{deck.x,deck.y}];
        int* slot=nullptr;
        for (auto& level:levels) {
            if (level && std::abs(level-deck.level)<16) { slot=&level; break; }
            if (!level && !slot) slot=&level;
        }
        if (!slot) continue;
        *slot=deck.level;
        auto& dst=bundledSurveys[{deck.x,deck.y,deck.level}];
        dst.x=deck.x; dst.y=deck.y; dst.level=deck.level;
        for (int j=0;j<17;++j) for (int i=0;i<17;++i)
            if (deck.h[j][i]) dst.h[j][i]=deck.h[j][i];
    }
    // North & East LV highway crossings (1246,2377; 1471,2451; 1798,2511; plus all other LV road-over-road bridges).
    static const CompactSurvey lvNorthCrossings[]={
#include "LvEastCrossing.inc"
#include "LvAllCrossings.inc"
    };
    auto indexVegas=[&](const auto& surveys) {
    for (const auto& deck:surveys) {
        auto& levels=interchangeLevels[{deck.x,deck.y}];
        int* slot=nullptr;
        for (auto& level:levels) {
            if (level && std::abs(level-deck.level)<16) { slot=&level; break; }
            if (!level && !slot) slot=&level;
        }
        if (!slot) continue;
        *slot=deck.level;
        auto& dst=bundledSurveys[{deck.x,deck.y,deck.level}];
        dst.x=deck.x; dst.y=deck.y; dst.level=deck.level;
        for (int j=0;j<17;++j) for (int i=0;i<17;++i)
            if (deck.h[j][i]) dst.h[j][i]=deck.h[j][i];
    }
    };
    indexVegas(northVegasRoads);
    indexVegas(lvNorthCrossings);
    // Always retain the measured street below the curved approach, even
    // when the upper deck only clips a corner of the ground survey.
    for (int x=1512;x<=1560;x+=8) for (int y=-1064;y<=-1032;y+=8) {
        auto it=bundledSurveys.lower_bound({x,y,94});
        if (it==bundledSurveys.end() || it->first[0]!=x || it->first[1]!=y || it->first[2]>100) continue;
        if (it->second.h[8][8]) interchangeLevels[{x,y}][2]=it->first[2];
    }
    // Keep cpark04_lan2 available independently of the freeway above.
    for (int x=1592;x<=1608;x+=8) for (int y=-1048;y<=-1032;y+=8) {
        if (!bundledSurveys.count({x,y,96})) continue;
        auto& levels=interchangeLevels[{x,y}];
        if (!levels[2]) levels[2]=96;
    }
    stackedSurveys.clear();
    int x=0,y=0,base=0;
    bool first=true;
    for (const auto& entry:bundledSurveys) {
        const auto& k=entry.first;
        if (first || x!=k[0] || y!=k[1]) {
            first=false; x=k[0]; y=k[1]; base=k[2];
        } else if (k[2]-base>(lvBridgeDeck(x,y)?18:18) || (cableCrossing(x,y) && base==45 && k[2]>=64)) stackedSurveys.emplace(x,y);
    }
}
// Only pair surveys with vertically separated samples at the same XY.
void findDeckPair(Tile& t) {
    auto begin=bundledSurveys.lower_bound({t.x,t.y,-32768});
    int best=0;
    for (auto lo=begin;lo!=bundledSurveys.end() && lo->first[0]==t.x && lo->first[1]==t.y;++lo) {
        for (auto hi=std::next(lo);hi!=bundledSurveys.end() && hi->first[0]==t.x && hi->first[1]==t.y;++hi) {
            int delta=hi->first[2]-lo->first[2];
            if (delta<16) continue;
            int hits=0;
            for (int j=0;j<17;++j) for (int i=0;i<17;++i) {
                int a=lo->second.h[j][i]&32767,b=hi->second.h[j][i]&32767;
                if (a && b && delta*250+b-a>=3500) ++hits;
            }
            if (hits>best && hits>=8) {
                best=hits;
                t.lowerLevel=lo->first[2];
                t.upperLevel=hi->first[2];
            }
        }
    }
}
unsigned surveyHits=0;
unsigned priorityPreviews=0;
unsigned priorityDetails=0;
void report() {
    if (!configured) return;
    unsigned now=GetTickCount();
    static unsigned lastReport,lastDrawMs,worstGap;
    if (performanceLog || trackDiag) {
        if (lastDrawMs) worstGap=std::max(worstGap,now-lastDrawMs);
        lastDrawMs=now;
    } else lastDrawMs=worstGap=0;
    if (now-lastReport>=3000) {
        lastReport=now;
        if (!performanceLog && !trackDiag) {
            perf={};
            poolHits=fastFrames=lightFrames=batchWrites=batchReuses=0;
            sprayFrames=sprayDraws=sprayParticles=staticWorkerQueuedMax=0;
            sprayDrawMs=0;
            return;
        }
        auto* player=FindPlayerPed();
        if (auto* file=fopen(logPath.c_str(),"a")) {
            fseek(file,0,SEEK_END);
            if (ftell(file)>1048576 && !freopen(logPath.c_str(),"w",file)) return;
            MEMORYSTATUSEX mem{};
            mem.dwLength=sizeof(mem);
            if (GlobalMemoryStatusEx(&mem))
                fprintf(file,"wallMs=%u maxDrawGapMs=%u freeVirtualMB=%llu freePhysicalMB=%llu commitHeadroomMB=%llu ",
                    now,worstGap,mem.ullAvailVirtual>>20,mem.ullAvailPhys>>20,mem.ullAvailPageFile>>20);
            worstGap=0;
            double frames=std::max(1u,perf.frames);
            IO_COUNTERS io{};
            GetProcessIoCounters(GetCurrentProcess(),&io);
            fprintf(file,"streamKB=%u streamLimitKB=%u modelsPending=%u readKB=%llu parkedAvgMs=%.3f parkedMaxMs=%.3f ",
                CStreaming::ms_memoryUsed>>10,CStreaming::ms_memoryAvailable>>10,
                CStreaming::ms_numModelsRequested,io.ReadTransferCount>>10,parkedMs/frames,parkedMaxMs);
            parkedMs=parkedMaxMs=0;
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
            float nearestLow=9999.f, nearestGap=9999.f;
            int gapX=0, gapY=0, gapUsable=-1;
            unsigned waiting120=0,waiting200=0,missing200=0,interchangePreviews=0,unstarted=0;
            float closestPreview=9999.f;
            unsigned emptyNear=0,wrongDeck=0;
            const Tile* under=nullptr;
            for (const auto& t:tiles) {
                float dx=t.x+4.f-focusX,dy=t.y+4.f-focusY;
                float d2=dx*dx+dy*dy;
                if (dx>-4.f && dx<=4.f && dy>-4.f && dy<=4.f) under=&t;
                if (d2<55.f*55.f && t.refreshed) {
                    if (!t.hasMesh()) ++emptyNear;
                    if (t.stackedSurvey && std::abs(t.reference-focusZ)>6.5f) ++wrongDeck;
                }
                if (camera && d2<120.f*120.f && (t.roadPreview || !t.refreshed)) {
                    RwSphere bounds{{t.x+4.f,t.y+4.f,t.roadPreview?t.reference-1.f:focusZ},10.f};
                    if (RwCameraFrustumTestSphere(camera,&bounds)!=rwSPHEREOUTSIDE) {
                        if (t.roadPreview && t.hasMesh()) {
                            ++visibleLow;
                            nearestLow=std::min(nearestLow,std::sqrt(d2));
                        } else if (!t.refreshed) {
                            ++visibleGaps;
                            float gd=std::sqrt(d2);
                            if (gd<nearestGap) {
                                nearestGap=gd; gapX=t.x; gapY=t.y;
                                gapUsable=t.survey ? (t.usable?1:0) : -1;
                            }
                        }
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
            fprintf(file,"leftSteps=%u rightSteps=%u strideFallbacks=%u ",perf.landings[0],perf.landings[1],perf.strideFallbacks);
            fprintf(file,"bootMeshes=%u bootMaxMs=%u ",perf.bootMeshes,perf.bootMaxMs);
            fprintf(file,"layerDraws=%u layerMissing=%u layerEmpty=%u ",perf.layerDraws,perf.layerMissing,perf.layerEmpty);
            perf.overlap.print(file,"lsOverlap");
            perf.missingDeck.print(file,"lsMissing");
            perf.emptyDeck.print(file,"lsEmpty");
            fprintf(file,"cacheDrops=%u nearDeckDrops=%u ",perf.cacheDrops,perf.nearDeckDrops);
            fprintf(file,"empty55=%u otherDeck55=%u deckSwaps=%u staleDecks=%u focusZ=%.2f ",
                emptyNear,wrongDeck,perf.deckSwaps,perf.staleDecks,focusZ);
            if (under) fprintf(file,"under=%d,%d@%.2f underTris=%u ",under->x,under->y,under->reference,unsigned(under->indexCount()/3));
            fprintf(file,"zones=%u tiles=%u meshKB=%u pending=%u nearPending=%u partial=%u ",
                    unsigned(zones.size()),unsigned(tiles.size()),unsigned(bytes/1024),pending,nearPending,partial);
            fprintf(file,"coarse=%u empty=%u roadLod=%u xy=%.1f,%.1f closePreviews=%u closestPreview=%.1f farPathTiles=%u ",coarse,empty,roadLod,focusX,focusY,closePreviews,roadLod?closestPreview:-1.f,farPathTiles);
            fprintf(file,"groupedAvg=%.1f groupsAvg=%.1f ",perf.batched/frames,perf.groups/frames);
            fprintf(file,"filteredPeds=%d maskPass=%d api=%d world=%d lighting=%d sun=%.3f mask=%d common=%d ",filteredPeds,maskStatus,shaders.api,shaders.mode,shaders.ready,shaders.sun,shaders.mask,shaders.common);
            fprintf(file,"nearPathTiles=%u randomTracks=%d trackDiag=%d ",nearPathTiles,int(ambientTracks),int(trackDiag));
            fprintf(file,"frames=%u cells=%u submittedTrisAvg=%.0f callsAvg=%.1f builds=%u probes=%u buildMsTotal=%.2f updateMsAvg=%.3f updateMsMax=%.3f submitMsAvg=%.3f submitMsMax=%.3f ",
                perf.frames,activeCells,perf.tris/frames,perf.calls/frames,perf.builds,perf.probes,perf.buildMs,
                perf.update/frames,perf.worstUpdate,perf.submit/frames,perf.worstSubmit);
            perf.submitted.print(file,frames);
            fprintf(file,"buildId=%s pid=%lu msPerBuild=%.4f cellReuseA=%u cellReuseB=%u cellRebuilt=%u terrainMisses=%u ",
                perfBuild,GetCurrentProcessId(),perf.buildMs/std::max(1u,perf.builds),
                perf.cellReuseA,perf.cellReuseB,perf.cellRebuilt,perf.terrainMisses);
            fprintf(file,"deckCallsSavedAvg=%.2f flatTrisSavedPerBuild=%.1f ",perf.deckSaved/frames,
                double(perf.flatSaved)/std::max(1u,perf.builds));
            fprintf(file,"streamPasses=%u workerAvgMs=%.4f bindAvgMs=%.4f priorityAvgMs=%.4f scheduleAvgMs=%.4f surveyWithinScheduleAvgMs=%.4f surveyCalls=%u refHits=%u refMisses=%u fullSearches=%u collectAvgMs=%.4f distantAvgMs=%.4f ",
                perf.streamPasses,perf.workerMs/frames,perf.bindMs/frames,perf.priorityMs/frames,
                perf.scheduleMs/frames,perf.surveyMs/frames,perf.surveyCalls,perf.refHits,perf.refMisses,
                perf.fullSearches,perf.collectMs/frames,perf.distantMs/frames);
            fprintf(file,"snowGpuSamples=%u snowGpuAvgMs=%.3f snowGpuMaxMs=%.3f ",perf.gpuSamples,
                perf.gpuTotal/std::max(1u,perf.gpuSamples),perf.gpuPeak);
            DWORD foregroundPid=0;
            GetWindowThreadProcessId(GetForegroundWindow(),&foregroundPid);
            fprintf(file,"focused=%d groundVS=%d blockedReplays=%u ",int(foregroundPid==GetCurrentProcessId()),int(groundVS!=nullptr),perf.blockedReplays);
            fprintf(file,"liveReentries=%u clockMeshes=%u ",perf.liveReentries,perf.clockMeshes);
            fprintf(file,"idleRefills=%u maxRefillDelayMs=%u ",perf.idleRefills,perf.maxRefillDelay);
            fprintf(file,"fresh=%u refill=%u detail=%u other=%u ",perf.fresh,perf.refill,perf.detail,perf.other);
            fprintf(file,"walkMsAvg=%.4f nearCarMsAvg=%.4f farCarMsAvg=%.4f farMarks=%u farBuilds=%u farMeshMsAvg=%.4f deferredTileFrames=%u ",
                    perf.walkMs/frames,perf.nearCarMs/frames,perf.farCarMs/frames,perf.farMarks,
                    perf.farBuilds,perf.farMeshMs/frames,perf.deferred);
            fprintf(file,"remoteSeconds=%u carRange=%.0f footRange=%.0f ",remoteLifetime/1000,RemoteCarRange,RemoteFootRange);
            fprintf(file,"remoteLateTiles=%u remoteLateMaxMs=%u ",perf.remoteLateTiles,perf.remoteLateMax);
            fprintf(file,"queuedTireBuilds=%u queuedTireMaxMs=%u ",perf.queuedTireBuilds,perf.queuedTireMaxMs);
            fprintf(file,"wheelGaps=%u wheelJoins=%u localTireWaitMaxMs=%u ",perf.wheelGaps,perf.wheelJoins,perf.localTireWaitMax);
            fprintf(file,"closeTrafficBuilds=%u closeTrafficMaxMs=%u closeTrafficOver100=%u ",
                perf.closeTrafficBuilds,perf.closeTrafficMax,perf.closeTrafficOver100);
            fprintf(file,"remoteSeeds=%u remoteJumps=%u ",perf.remoteSeeds,perf.remoteJumps);
            fprintf(file,"remotePriority=%u remoteWaitMaxMs=%u ",perf.remotePriority,perf.remoteWaitMax);
            fprintf(file,"sprayDraws=%u/%u sprayAvgParticles=%.1f sprayDrawCpuMsPerFrame=%.4f ",
                sprayDraws,sprayFrames,double(sprayParticles)/std::max(1u,sprayDraws),sprayDrawMs/std::max(1u,sprayFrames));
            fprintf(file,"contactPasses=%u staticSkips=%u scanMsAvg=%.4f trimMsAvg=%.4f ",
                perf.contactsOnly,perf.staticSkips,perf.scanMs/frames,perf.trimMs/frames);
            fprintf(file,"fastFrames=%u lightFrames=%u batchWrites=%u batchReuses=%u ",fastFrames,lightFrames,batchWrites,batchReuses);
            fprintf(file,"poolHits=%u drawFailures=%u ",poolHits,drawFailures);
            poolHits=fastFrames=lightFrames=batchWrites=batchReuses=0;
            sprayFrames=sprayDraws=sprayParticles=0;
            sprayDrawMs=0;
            perf={};
            fprintf(file,"stripSamples=%u stripFull=%u stripPartial=%u ",stripSamples,stripFull,stripPartial);
            fprintf(file,"bundledTiles=%u bundledHits=%u ",unsigned(bundledSurveys.size()),surveyHits);
            fprintf(file,"priorityPreviews=%u unstarted200=%u ",priorityPreviews,unstarted);
            fprintf(file,"priorityDetails=%u camera=%d viewLow120=%u viewGap120=%u nearestViewLow=%.1f ",
                priorityDetails,camera?1:0,visibleLow,visibleGaps,visibleLow?nearestLow:-1.f);
            if (visibleGaps)
                fprintf(file,"nearestGap=%d,%d@%.0fm(u=%d) ",gapX,gapY,nearestGap,gapUsable);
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
        snprintf(entry,sizeof(entry),"%.3f,%.3f,%.2f,%.3f,%.3f,%.1f,%d,%.1f,%.8f,%.8f,%u",z.x,z.y,z.z,z.rx,z.ry,z.depthCm,z.rectangle,z.liftCm,z.slopeX,z.slopeY,z.shape);
        std::string prev=zoneRaw[editor.index];
        int prevBid=zoneBuiltinId[editor.index];
        zoneRaw[editor.index]=entry;
        if (prevBid>0) {
            removedBuiltinIds.insert(prevBid);
            zoneBuiltinId[editor.index]=0;
        }
        if (!saveZonesAndSurfaces()) {
            zoneRaw[editor.index]=std::move(prev);
            if (prevBid>0) {
                removedBuiltinIds.erase(prevBid);
                zoneBuiltinId[editor.index]=prevBid;
            }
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
        x<MinSide ? "Move east or west" : y<MinSide ? "Move north or south" :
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
    CFont::PrintString(left+112*s,top+57*s,"Each side 0.5-500 m");
    CFont::SetColor(status);
    const bool isSamp=isSampLoaded();
    CFont::PrintString(left+112*s,top+82*s,hint ? hint : (isSamp ? "Ready - /snowbank end 70" : "Ready - type SNOWBANK"));
}

bool showingPreview();
static unsigned guideUntil=0;
void drawBankEditor() {
    if (!isSampLoaded() && spNoticeUntil && int(spNoticeUntil-GetTickCount())>0 && !spNotice.empty()) {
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
        static const char* rows[][3]={
            {"","Place snow","Adauga zapada"},
            {"add  /  add preview","Preview the texture under you","Vezi conturul texturii"},
            {"gap [radius]","Preview a bare area, 5-120 m","Vezi zona libera, 5-120 m"},
            {"add 30  /  30","Save preview / current texture, 30 cm","Salveaza selectia / textura, 30 cm"},
            {"start  /  end 20","Mark rectangle corners, 20 cm","Marcheaza colturile, 20 cm"},
            {"10 20 30","Oval 10 x 20 m, 30 cm deep","Oval 10 x 20 m, adancime 30 cm"},
            {"","Edit banks","Modifica zapada"},
            {"edit [id]","Adjust nearest bank or ID","Modifica zona apropiata sau ID"},
            {"depth 30 [id]","Set depth, 1-120 cm","Seteaza adancimea, 1-120 cm"},
            {"edge 3 north","Move edge of ID 3: north, south, east, west","Muta latura ID 3: north, south, east, west"},
            {"cancel","Clear preview or discard edit","Anuleaza selectia sau editarea"},
            {"undo  /  remove","Delete last / nearest bank","Sterge ultima zona / cea apropiata"},
            {"","Tracks and appearance","Urme si aspect"},
            {"rec [percent]","Record at 10-100. Repeat rec to save","Inregistreaza la 10-100. Repeta rec"},
            {"rec status","Show recording details","Detalii despre inregistrare"},
            {"rec cancel  /  rec undo","Cancel / delete last recording","Anuleaza / sterge ultima inregistrare"},
            {"rec clear","Delete ALL local recordings","Sterge TOATE inregistrarile locale"},
            {"cleartracks","Clear tracks on nearest bank","Sterge urmele din zona apropiata"},
            {"randomtracks","Toggle ambient tracks","Comuta urmele aleatorii"},
            {"curbs [cm]","Toggle banks or set 0-35 cm","Comuta troienele sau alege 0-35 cm"},
            {"material","Switch Pearl / Fresh Powder","Schimba Pearl / Fresh Powder"},
            {"shadows off | on | ps","Disable / 3D / shader shadows","Fara umbre / 3D / shader"},
            {"","Terrain and tests","Teren si teste"},
            {"bake  /  bake near","Survey all / 300 m. Repeat to stop","Masoara tot / 300 m. Repeta pentru stop"},
            {"pick  /  pos","Inspect texture / print coordinates","Verifica textura / vezi coordonatele"},
            {"diag  /  trackdiag","Color terrain tiles / track types","Coloreaza terenul / tipurile de urme"},
            {"perf  /  spraytest","Test FPS still / spray in motion","Testeaza FPS pe loc / particule in mers"},
            {"help","Toggle this guide","Arata sau ascunde ghidul"},
            {"/snowman  /  /snowman undo","Build from a ball / remove last","Construieste din bulgari / sterge ultimul"},
            {"/snowthrow","Tap H to drop, hold to throw","Apasa H sau tine apasat pentru aruncare"},
            {"/snowman style","Change nearest snowman's look","Schimba aspectul omului de zapada"},
            {"/snowball  /  /snowball undo","Roll a snowball, C to release","Rostogoleste un bulgare, C pentru oprire"}
        };
        char lang[8]={};
        GetEnvironmentVariableA("MODURI_UI_LANG",lang,sizeof lang);
        const bool ro=!_stricmp(lang,"RO");
        float w=float(RsGlobal.maximumWidth),h=float(RsGlobal.maximumHeight);
        constexpr float panelH=76.f+22.f*std::size(rows);
        float k=std::min(w/1280.f,h/800.f),x=w-676*k,y=(h-panelH*k)*.5f;
        CSprite2d::DrawRect(CRect(x,y,x+652*k,y+panelH*k),CRGBA(13,14,19,242));
        CSprite2d::DrawRect(CRect(x,y,x+3*k,y+panelH*k),CRGBA(255,80,94,255));
        CFont::SetFontStyle(1);
        CFont::SetOrientation(ALIGN_LEFT);
        CFont::SetBackground(false,false);
        CFont::SetProportional(true);
        CFont::SetEdge(0);
        CFont::SetWrapx(w);
        CFont::SetScale(.27f*k,.64f*k);
        CFont::SetColor(CRGBA(255,120,130,255));
        CFont::PrintString(x+18*k,y+10*k,ro ? "/snowbank    Adauga o comanda sau repeta pentru inchidere" : "/snowbank    Append a command below    /snowbank to close");
        if (auto* ped=FindPlayerPed()) {
            auto pos=ped->GetPosition();
            char info[112];
            snprintf(info,sizeof info,"X %.2f    Y %.2f    Z %.2f       Banks %u",pos.x,pos.y,pos.z,unsigned(zones.size()));
            CFont::SetColor(CRGBA(255,255,255,255));
            CFont::PrintString(x+18*k,y+38*k,info);
        }
        float top=y+62*k;
        CFont::SetScale(.25f*k,.57f*k);
        for (auto& row:rows) {
            if (!*row[0]) {
                CFont::SetColor(CRGBA(255,110,122,255));
                CFont::PrintString(x+18*k,top,row[ro?2:1]);
            } else {
                CFont::SetColor(CRGBA(245,245,255,255));
                CFont::PrintString(x+18*k,top,row[0]);
                CFont::SetColor(CRGBA(192,195,212,255));
                CFont::PrintString(x+255*k,top,row[ro?2:1]);
            }
            top+=22*k;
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
            next=i==5 ? std::clamp(next,-20.f,20.f) : i==4 ? std::clamp(next,1.f,120.f) : i>=2 ? std::clamp(next,MinSide*.5f,MaxSide*.5f) : std::clamp(next,-5999.f,5999.f);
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
    if (index<0 || index>=int(zones.size())) return false;
    Zone removedZone=zones[index];
    std::string removedRaw=zoneRaw[index];
    int removedBid=zoneBuiltinId[index];
    std::string savedSurf;
    bool hadSurf=false;
    if (removedZone.shape) {
        if (auto it=surfaceRaw.find(removedZone.shape); it!=surfaceRaw.end()) {
            savedSurf=it->second;
            hadSurf=true;
        }
    }
    if (removedBid>0) removedBuiltinIds.insert(removedBid);
    zones.erase(zones.begin()+index);
    zoneRaw.erase(zoneRaw.begin()+index);
    zoneBuiltinId.erase(zoneBuiltinId.begin()+index);
    if (!saveZonesAndSurfaces()) {
        if (removedBid>0) removedBuiltinIds.erase(removedBid);
        zones.insert(zones.begin()+index, std::move(removedZone));
        zoneRaw.insert(zoneRaw.begin()+index, std::move(removedRaw));
        zoneBuiltinId.insert(zoneBuiltinId.begin()+index, removedBid);
        if (hadSurf) surfaceRaw[removedZone.shape]=std::move(savedSurf);
        return false;
    }
    invalidateBank(removedZone);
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
    if (!diskPath.empty()) if (auto* f=fopen(diskPath.c_str(),"rb")) {
        fseek(f,0,SEEK_END);
        long sz=ftell(f);
        if (sz>0 && sz<=64*1024*1024) {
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
    if (!rawSize || rawSize>64u*1024u*1024u) return false;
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
// Optional read-only measurements. Supports compact STS2 (17x17 byte-split delta)
// and legacy STS1 (21x21 raw), independent of runtime hash slots.
float powder(float x,float y);
// =========================================================================
// Permanent Recorded Tracks (/snowbank rec) - Built-in (RCDATA 108) + Disk
// =========================================================================
struct RecSeg {
    float x0, y0, z0, x1, y1, z1;
    uint16_t strokeId;
    uint8_t strength; // 1..255 -> 0..1
    uint8_t kind;     // 0=car, 1=foot, 2=bicycle, 3=motorcycle
};
struct RecTileSlice {
    uint32_t offset = 0, count = 0;
};
struct RecTrackIndex {
    std::vector<RecSeg> segs;
    std::vector<uint32_t> bucketIds;
    std::unordered_map<uint64_t, RecTileSlice> tileMap;
    static uint64_t tileKey(int tx, int ty) {
        return (uint64_t(uint32_t(tx)) << 32) | uint32_t(ty);
    }
    const RecTileSlice* forTile(int tx, int ty) const {
        if (tileMap.empty()) return nullptr;
        auto it = tileMap.find(tileKey(tx, ty));
        return it == tileMap.end() ? nullptr : &it->second;
    }
    // Include the normal halo in XY. Keep segment order for tread ties and
    // use actual sample height (not the tile reference) for pressure.
    RecTileSlice cellSlice(const RecTileSlice& sl, float cx0, float cy0, float refZ, bool& touched) const {
        static_assert(.35f+Pitch<.45f && .44f+Pitch<.60f);
        RecTileSlice result{};
        touched=false;
        float cx1 = cx0 + .5f, cy1 = cy0 + .5f;
        for (uint32_t k = 0; k < sl.count; ++k) {
            const auto& s = segs[bucketIds[sl.offset + k]];
            float pad = s.kind ? .45f : .60f;
            if (std::max(s.x0, s.x1) + pad < cx0 || std::min(s.x0, s.x1) - pad > cx1 ||
                std::max(s.y0, s.y1) + pad < cy0 || std::min(s.y0, s.y1) - pad > cy1) continue;
            if (!result.count) result.offset=sl.offset+k;
            result.count=sl.offset+k+1-result.offset;
            if (std::min(s.z0, s.z1) - 8.f > refZ || std::max(s.z0, s.z1) + 8.f < refZ) continue;
            touched=true;
        }
        return result;
    }
    float pressureAt(const RecTileSlice& sl, float px, float py, float z,float depth,unsigned char* tread=nullptr) const {
        float bestPush = 0.f, bestRim = 0.f;
        for (uint32_t k = 0; k < sl.count; ++k) {
            const auto& s = segs[bucketIds[sl.offset + k]];
            float pad = s.kind ? .35f : .44f;
            if (px < std::min(s.x0, s.x1) - pad || px > std::max(s.x0, s.x1) + pad ||
                py < std::min(s.y0, s.y1) - pad || py > std::max(s.y0, s.y1) + pad) continue;
            float vx = s.x1 - s.x0, vy = s.y1 - s.y0;
            float len2 = vx * vx + vy * vy;
            if (len2 < 1e-6f) continue;
            float t = saturate(((px - s.x0) * vx + (py - s.y0) * vy) / len2);
            float segZ = s.z0 + t * (s.z1 - s.z0);
            if (std::abs(z - segZ) > .75f) continue;
            float cx = s.x0 + t * vx, cy = s.y0 + t * vy;
            float dxp = px - cx, dyp = py - cy;
            float d2 = dxp * dxp + dyp * dyp;
            const bool isWheel = (s.kind == 0 || s.kind == Cycle || s.kind == Motor);
            if (isWheel) {
                float maxR = 1.55f * (s.kind ? wheelRadius(s.kind) : .24f);
                if (d2 > maxR * maxR) continue;
            } else {
                if (d2 > .45f * .45f) continue;
            }
            float str = float(s.strength) / 255.f;
            // Deterministic world-space wind-drift fade (static -> zero pop-in, zero tile seams):
            // gently drifts ~15-20% of older tracks under fresh snow and softens the rest naturally.
            float driftA = .5f + .5f * powder(px * .038f + float(s.strokeId & 15) * 1.7f,
                                              py * .038f - float((s.strokeId >> 4) & 15) * 1.3f);
            float driftB = .5f + .5f * powder(px * .095f - 4.1f, py * .095f + 7.3f);
            float windMask = saturate((driftA * .72f + driftB * .28f - .24f) / .38f);
            windMask = windMask * windMask * (3.f - 2.f * windMask);
            str *= windMask;
            if (str <= .005f) continue;
            if (isWheel) {
                float d = std::sqrt(d2);
                float tireW = s.kind ? wheelRadius(s.kind) : (str < .50f) ? .24f : .22f;
                float r = d / tireW;
                if (r > 1.55f) continue;
                float push=trackProfile(r);
                float rim=saturate(1.f-std::abs(r-1.2f)*3.f);
                softenTire(r,depth,push,rim);
                push*=str;
                rim*=(1.f-push)*str;
                if (push > bestPush) {
                    bestPush=push;
                    if (tread) {
                        float inv=1.f/std::sqrt(len2);
                        *tread=s.kind ? bikeCode(s.kind) : treadCode(vy*inv,-vx*inv,dxp,dyp);
                    }
                }
                if (rim > bestRim) bestRim = rim;
            } else {
                float len = std::sqrt(len2);
                float ux = vx / len, uy = vy / len;
                float alongWorld = ((px - s.x0) * ux + (py - s.y0) * uy) + float(s.strokeId & 7) * .17f;
                float across = (px - s.x0) * (-uy) + (py - s.y0) * ux;
                int step = fastRound(alongWorld / .59f);
                float dAlong = (alongWorld - step * .59f) / .21f;
                float dAcross = (across - ((step & 1) ? .11f : -.11f)) / .12f;
                float r2 = dAlong * dAlong + dAcross * dAcross;
                if (r2 > 1.55f * 1.55f) continue;
                float r = std::sqrt(r2);
                float push = trackProfile(r) * .60f * str;
                float rim = saturate(1.f - std::abs(r - 1.2f) * 3.f) * (1.f - push) * str;
                if (push > bestPush) { bestPush=push; if (tread) *tread=0; }
                if (rim > bestRim) bestRim = rim;
            }
        }
        return bestPush - .09f * bestRim;
    }
};

std::string tracksPath;
std::vector<RecSeg> builtinRecSegs;
std::vector<RecSeg> userRecSegs;
std::shared_ptr<const RecTrackIndex> recTrackSnap;

struct TrackRecorder {
    bool active = false;
    uint16_t strokeId = 0;
    uint8_t strength = 217; // ~85%
    bool hasPrev[2]{};
    CVector prev[2]{};
    bool isFoot = false;
    float totalDist = 0.f;
    std::vector<RecSeg> pending;
} trackRec;

void rebuildRecTrackSnapshot() {
    if (builtinRecSegs.empty() && userRecSegs.empty()) {
        recTrackSnap.reset();
        return;
    }
    auto idx = std::make_shared<RecTrackIndex>();
    idx->segs.reserve(builtinRecSegs.size() + userRecSegs.size());
    idx->segs.insert(idx->segs.end(), builtinRecSegs.begin(), builtinRecSegs.end());
    idx->segs.insert(idx->segs.end(), userRecSegs.begin(), userRecSegs.end());
    std::unordered_map<uint64_t, std::vector<uint32_t>> temp;
    for (uint32_t i = 0; i < uint32_t(idx->segs.size()); ++i) {
        const auto& s = idx->segs[i];
        float pad = .55f;
        int tx0 = int(std::floor((std::min(s.x0, s.x1) - pad) / 8.f)) * 8;
        int tx1 = int(std::floor((std::max(s.x0, s.x1) + pad) / 8.f)) * 8;
        int ty0 = int(std::floor((std::min(s.y0, s.y1) - pad) / 8.f)) * 8;
        int ty1 = int(std::floor((std::max(s.y0, s.y1) + pad) / 8.f)) * 8;
        for (int ty = ty0; ty <= ty1; ty += 8)
            for (int tx = tx0; tx <= tx1; tx += 8)
                temp[RecTrackIndex::tileKey(tx, ty)].push_back(i);
    }
    size_t total = 0;
    for (const auto& kv : temp) total += kv.second.size();
    idx->bucketIds.reserve(total);
    idx->tileMap.reserve(temp.size() * 2);
    for (const auto& kv : temp) {
        RecTileSlice sl{ uint32_t(idx->bucketIds.size()), uint32_t(kv.second.size()) };
        idx->bucketIds.insert(idx->bucketIds.end(), kv.second.begin(), kv.second.end());
        idx->tileMap.emplace(kv.first, sl);
    }
    recTrackSnap = std::move(idx);
}

bool parseRecTrackBlob(const unsigned char* raw, size_t len, std::vector<RecSeg>& out) {
    if (!raw || len < 12 || memcmp(raw, "STT1", 4) != 0) return false;
    unsigned count = 0, expectedHash = 0;
    memcpy(&count, raw + 4, 4);
    memcpy(&expectedHash, raw + 8, 4);
    if (count > 500000 || len != 12 + size_t(count) * 28) return false;
    unsigned hash = 2166136261u;
    for (size_t i = 12; i < len; ++i) hash = (hash ^ raw[i]) * 16777619u;
    if (hash != expectedHash) return false;
    out.resize(count);
    const unsigned char* p = raw + 12;
    for (unsigned i = 0; i < count; ++i, p += 28) {
        RecSeg s{};
        memcpy(&s.x0, p + 0, 24);
        memcpy(&s.strokeId, p + 24, 2);
        s.strength = p[26];
        s.kind = p[27];
        out[i] = s;
    }
    return true;
}

bool saveUserRecTracks() {
    if (tracksPath.empty()) return false;
    if (userRecSegs.empty()) {
        DeleteFileA(tracksPath.c_str());
        return true;
    }
    std::vector<unsigned char> buf(12 + userRecSegs.size() * 28);
    memcpy(buf.data(), "STT1", 4);
    unsigned count = unsigned(userRecSegs.size());
    memcpy(buf.data() + 4, &count, 4);
    unsigned char* p = buf.data() + 12;
    for (const auto& s : userRecSegs) {
        memcpy(p + 0, &s.x0, 24);
        memcpy(p + 24, &s.strokeId, 2);
        p[26] = s.strength;
        p[27] = s.kind;
        p += 28;
    }
    unsigned hash = 2166136261u;
    for (size_t i = 12; i < buf.size(); ++i) hash = (hash ^ buf[i]) * 16777619u;
    memcpy(buf.data() + 8, &hash, 4);
    std::string tmp = tracksPath + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = (fwrite(buf.data(), 1, buf.size(), f) == buf.size()) && (fflush(f) == 0);
    if (fclose(f) != 0) ok = false;
    if (!ok) { DeleteFileA(tmp.c_str()); return false; }
    if (!MoveFileExA(tmp.c_str(), tracksPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileA(tmp.c_str());
        return false;
    }
    return true;
}

void loadUserRecTracks() {
    userRecSegs.clear();
    if (tracksPath.empty()) return;
    FILE* f = fopen(tracksPath.c_str(), "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz >= 12 && sz <= 32 * 1024 * 1024) {
        std::vector<unsigned char> raw(static_cast<size_t>(sz));
        if (fread(raw.data(), 1, raw.size(), f) == raw.size())
            parseRecTrackBlob(raw.data(), raw.size(), userRecSegs);
    }
    fclose(f);
}

void stepTrackRecorder(CPed* player, CVehicle* car) {
    if (!trackRec.active || !player) return;
    auto pushWheel = [&](int slot, const CVector& pt, uint8_t kind, float minStep) {
        float d = snowDepth(pt.x, pt.y, pt.z, kind ? grass : road);
        if (d <= .015f) {
            trackRec.hasPrev[slot] = false;
            return;
        }
        if (!trackRec.hasPrev[slot]) {
            trackRec.prev[slot] = pt;
            trackRec.hasPrev[slot] = true;
            return;
        }
        float dist = std::hypot(pt.x - trackRec.prev[slot].x, pt.y - trackRec.prev[slot].y);
        if (dist > 4.5f || std::abs(pt.z - trackRec.prev[slot].z) > 2.5f) {
            trackRec.prev[slot] = pt;
            return;
        }
        if (dist >= minStep) {
            RecSeg s{};
            s.x0 = trackRec.prev[slot].x; s.y0 = trackRec.prev[slot].y; s.z0 = trackRec.prev[slot].z;
            s.x1 = pt.x; s.y1 = pt.y; s.z1 = pt.z;
            s.strokeId = trackRec.strokeId;
            s.strength = trackRec.strength;
            s.kind = kind;
            trackRec.pending.push_back(s);
            if (slot == 0) trackRec.totalDist += dist;
            trackRec.prev[slot] = pt;
        }
    };
    if (car && car->m_matrix && roadVehicle(car->m_nVehicleSubClass)) {
        if (trackRec.isFoot) { trackRec.hasPrev[0] = trackRec.hasPrev[1] = false; trackRec.isFoot = false; }
        auto p = car->GetPosition();
        auto right = car->GetRight();
        auto fwd = car->GetForward();
        auto* col = car->GetColModel();
        float width = col ? std::clamp(col->m_boundBox.m_vecMax.x * .8f, .14f, 2.4f) : .76f;
        float axle = col ? std::clamp(col->m_boundBox.m_vecMax.y * .63f, .55f, 4.8f) : 1.25f;
        const float recClearance = vehicleHeightAllowance(car);
        const float maxWheelXY = col
            ? std::clamp(std::hypot(col->m_boundBox.m_vecMax.x, std::max(std::abs(col->m_boundBox.m_vecMin.y), std::abs(col->m_boundBox.m_vecMax.y))) + 1.5f, 5.f, 11.5f)
            : 6.f;
        const float maxWheelZ = std::clamp(recClearance + .8f, 2.4f, 4.8f);
        auto* autoCar = isAutomobileBased(car->m_nVehicleSubClass) ? static_cast<CAutomobile*>(car) : nullptr;
        bool bike = singleTrack(car->m_nVehicleSubClass);
        unsigned now = CTimer::m_snTimeInMilliseconds;
        auto g = sample(int(std::floor(p.x * 2)), int(std::floor(p.y * 2)), p.z, now);
        float baseZ = g.valid ? g.z : p.z - .6f;
        if (bike) {
            CVector w{ p.x - axle * fwd.x, p.y - axle * fwd.y, baseZ };
            pushWheel(0, w, car->m_nVehicleSubClass==VEHICLE_BMX ? Cycle : Motor, .75f);
            trackRec.hasPrev[1] = false;
        } else {
            // Rear-left (wheel idx 1) & rear-right (wheel idx 3) trace exact clean twin tire tracks
            int wIdx[2] = { 1, 3 };
            float sides[2] = { -width, width };
            for (int s = 0; s < 2; ++s) {
                CVector w{ p.x + sides[s] * right.x - axle * fwd.x, p.y + sides[s] * right.y - axle * fwd.y, baseZ };
                bool grounded = car->GetUp().z > .45f;
                if (autoCar) {
                    const auto& hit = autoCar->m_wheelColPoint[wIdx[s]].m_vecPoint;
                    bool touching = autoCar->m_fWheelsSuspensionCompression[wIdx[s]] < 1.f;
                    if (std::hypot(hit.x - p.x, hit.y - p.y) < maxWheelXY && std::abs(hit.z - p.z) < maxWheelZ) {
                        w = hit;
                        grounded = touching || (car->GetUp().z > .65f && std::abs(p.z - baseZ) < recClearance);
                    }
                }
                if (grounded) pushWheel(s, w, 0, .75f);
                else trackRec.hasPrev[s] = false;
            }
        }
    } else if (!car && player->m_matrix) {
        if (!trackRec.isFoot) { trackRec.hasPrev[0] = trackRec.hasPrev[1] = false; trackRec.isFoot = true; }
        auto p = player->GetPosition();
        unsigned now = CTimer::m_snTimeInMilliseconds;
        auto g = sample(int(std::floor(p.x * 2)), int(std::floor(p.y * 2)), p.z, now);
        if (g.valid && p.z - g.z < 1.45f) {
            pushWheel(0, { p.x, p.y, g.z }, 1, .70f);
        } else {
            trackRec.hasPrev[0] = false;
        }
        trackRec.hasPrev[1] = false;
    }
}

void loadBundledSurveys(const unsigned char* raw,size_t len) {
    if (len<12) return;
    unsigned header[3]{};
    memcpy(header,raw,12);
    const unsigned count=header[1];
    if (!count || count>262144) return;
    const unsigned char* data=raw+12;
    const size_t dataLen=len-12;
    unsigned hash=2166136261u;
    for (size_t i=0;i<dataLen;++i) hash=(hash^data[i])*16777619u;
    if (hash!=header[2]) return;
    decltype(bundledSurveys) validated;
    if (!memcmp(header,"STS2",4)) {
        const size_t hdrLen=size_t(count)*6;
        const size_t softLen=size_t(count)*37;
        const size_t dzLen=size_t(count)*289;
        if (dataLen!=hdrLen+softLen+dzLen*2) return;
        const unsigned char* softBase=data+hdrLen;
        const unsigned char* loBase=softBase+softLen;
        const unsigned char* hiBase=loBase+dzLen;
        for (unsigned idx=0; idx<count; ++idx) {
            short h3[3]{};
            memcpy(h3, data+size_t(idx)*6, 6);
            CompactSurvey cs{};
            cs.x=int(h3[0])*8; cs.y=int(h3[1])*8; cs.level=int(h3[2]);
            const unsigned char* sb=softBase+size_t(idx)*37;
            const unsigned char* lb=loBase+size_t(idx)*289;
            const unsigned char* hb=hiBase+size_t(idx)*289;
            int prev=6000;
            for (int k=0; k<289; ++k) {
                unsigned short u=static_cast<unsigned short>(lb[k] | (unsigned(hb[k])<<8));
                unsigned short outV=0;
                if (u!=0x8000u) {
                    int dz=static_cast<short>(u);
                    int val=prev+dz;
                    if (val<10 || val>11000) return;
                    prev=val;
                    unsigned short soft=(sb[k>>3] & (1u<<(k&7))) ? 0x8000u : 0u;
                    outV=static_cast<unsigned short>(val | soft);
                }
                cs.h[k/17][k%17]=outV;
            }
            validated.emplace(std::array<int,3>{cs.x,cs.y,cs.level}, cs);
        }
        bundledSurveys.swap(validated);
        return;
    }
    if (!memcmp(header,"STS1",4)) {
        constexpr size_t stride=12+sizeof(Survey::h);
        if (dataLen!=size_t(count)*stride) return;
        for (size_t i=0;i<dataLen;i+=stride) {
            Survey s{};
            memcpy(&s,data+i,stride);
            if (s.x%8 || s.y%8) return;
            CompactSurvey cs{};
            cs.x=s.x; cs.y=s.y; cs.level=s.level;
            for (int r=0;r<17;++r) for (int c=0;c<17;++c) {
                unsigned short v=s.h[r+2][c+2];
                if (v && ((v&32767)<10 || (v&32767)>11000)) return;
                cs.h[r][c]=v;
            }
            if (!validated.emplace(std::array<int,3>{cs.x,cs.y,cs.level},cs).second) return;
        }
        bundledSurveys.swap(validated);
    }
}
unsigned surveyHash(const Survey& s);
std::map<StaticKey,int> surveyLoggedCount;
std::string surveyLogPath;
// Populate the immutable worker input only before workers start.
void loadLocalSurveys(const std::string& path) {
    surveyLogPath=path;
    FILE* f=fopen(path.c_str(),"rb");
    if (!f) return;
    Survey s{};
    while (fread(&s,sizeof s,1,f)==1) {
        if (s.x%8 || s.y%8 || s.x < -3072 || s.x>3072 || s.y < -3072 || s.y>3072 ||
            s.level < -8192 || s.level>8192 || surveyHash(s)!=s.checksum) continue;
        int valid=0,inner=0;
        for (int j=0;j<21;++j) for (int i=0;i<21;++i) if (s.h[j][i]) {
            ++valid;
            if (i>=2 && i<=18 && j>=2 && j<=18) ++inner;
        }
        if (inner<16) continue;
        StaticKey key{s.x,s.y,s.level};
        auto& count=surveyLoggedCount[key];
        count=std::max(count,valid);
        auto& dst=bundledSurveys[key];
        dst.x=s.x; dst.y=s.y; dst.level=s.level;
        for (int j=0;j<17;++j) for (int i=0;i<17;++i)
            if (!dst.h[j][i]) dst.h[j][i]=s.h[j+2][i+2];
    }
    fclose(f);
}
void loadBase() {
    auto dir=iniPath.substr(0,iniPath.find_last_of("\\/")+1);
    cachePath=dir+"SnowTrails-v1.cache";
    tracksPath=dir+"SnowTrails-tracks.bin";
    std::vector<unsigned char> blob;
    int diskCount=0,resCount=0;
    bool fromDisk=false;
    auto countSrc=[&](bool ok) { if (ok) { if (fromDisk) ++diskCount; else ++resCount; } };
    if (loadHeightBlob(dir+"SA-surveys.height",101,blob,fromDisk)) {
        countSrc(true);
        loadBundledSurveys(blob.data(),blob.size());
        indexStacks();
    }
    loadLocalSurveys(dir+"SnowTrails-surveys.bin");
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
    builtinRecSegs.clear();
    if (loadHeightBlob("",108,blob,fromDisk) && !blob.empty()) {
        countSrc(true);
        parseRecTrackBlob(blob.data(),blob.size(),builtinRecSegs);
    }
    loadUserRecTracks();
    rebuildRecTrackSnapshot();
    if (auto* f=fopen(logPath.c_str(),"a")) {
        fprintf(f,"heights: surveys=%zu recTracks=%zu+%zu strip=%u hwy=%d/%d bridge=%d north=%d/%d lv=%d (embedded=%d disk=%d)\n",
            bundledSurveys.size(),builtinRecSegs.size(),userRecSegs.size(),stripSamples,int(haveHighway),int(haveRamps),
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
    if (float h=farmHeight(x,y)) return h;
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
    if (farmTile(x,y)) return true;
    // Multi-layer crossings must never use single-layer legacyLV mode, otherwise
    // terrainAt() discards the upper bridge survey samples and leaves an empty hole.
    if (interchangeLevels.count({x,y}) || stackedSurveys.count({x,y})) return false;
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
struct Pick { RpAtomic* atomic=nullptr; CVector point; float error=1.6f; RpMaterial* mat=nullptr; int model=-1,surface=-1,triangle=-1; };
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
        || !e || hit.m_vecNormal.z<.55f) return q;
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

bool fitSurfaceChunk(const std::vector<SurfaceTri>& tris, int cm, Zone& z, std::string& data, float& outMinX, float& outMinY, float maxPlanarErr = 1.6f) {
    if (tris.empty() || tris.size() > 256) return false;
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    for (const auto& tri : tris) for (const auto& p : tri) {
        minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
    }
    outMinX = minX; outMinY = minY;
    z = {(minX+maxX)/2, (minY+maxY)/2, 0, (maxX-minX)/2, (maxY-minY)/2, float(cm), 2};
    if (!(z.rx>=MinSide*.5f && z.ry>=MinSide*.5f && z.rx<=MaxSide/2 && z.ry<=MaxSide/2)) return false;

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
    if (std::abs(z.slopeX) > 1.45f || std::abs(z.slopeY) > 1.45f) return false;

    float minErr = 1e9f, maxErr = -1e9f;
    for (const auto& tri : tris) for (const auto& p : tri) {
        float err = p.z - (float(cz) + z.slopeX*(p.x - z.x) + z.slopeY*(p.y - z.y));
        minErr = std::min(minErr, err);
        maxErr = std::max(maxErr, err);
    }
    if (maxErr - minErr > maxPlanarErr) return false;
    // Keep ref at least +1.0 m above the highest convex hill crest (never dipping below road crests).
    z.z = float(cz) + maxErr + 1.0f;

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
        if (std::abs(x*w - y*u) < .001f + .50f*std::hypot(h*w - y*k, x*k - h*u)) continue;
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
            if (!fitSurfaceChunk(b, cm, cz, cdata, cx, cy, k == 8 ? 3.2f : 1.6f)) { ok = false; break; }
            if (cz.surface->inset(q.point.x - cx, q.point.y - cy) > 0) containsPlayer = true;
            cand.push_back({cz, std::move(cdata),b});
        }
        if (ok && !cand.empty() && containsPlayer) {
            out = std::move(cand);
            return true;
        }
    }

    // Recursive 2D BSP split fallback for winding Mulholland S-curves & steep multi-axis hillsides.
    // Always recurse into the half containing the player first so huge hillside meshes never starve the player's side.
    Selection bspOut;
    bool bspHasPlayer = false;
    auto split2D = [&](auto& self, const std::vector<SurfaceTri>& cur, int depth) -> void {
        if (cur.empty() || bspOut.size() >= 48) return;
        Zone cz{}; std::string cdata; float cx = 0, cy = 0;
        if (fitSurfaceChunk(cur, cm, cz, cdata, cx, cy, depth >= 6 ? 4.4f : 1.6f)) {
            if (cz.surface->inset(q.point.x - cx, q.point.y - cy) > 0) bspHasPlayer = true;
            bspOut.push_back({cz, std::move(cdata), cur});
            return;
        }
        if (depth >= 6 || cur.size() <= 2) return;
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (const auto& tri : cur) for (const auto& pt : tri) {
            x0 = std::min(x0, pt.x); x1 = std::max(x1, pt.x);
            y0 = std::min(y0, pt.y); y1 = std::max(y1, pt.y);
        }
        const bool byX = (x1 - x0) >= (y1 - y0);
        const float mid = byX ? (x0 + x1) * .5f : (y0 + y1) * .5f;
        const float pCoord = byX ? q.point.x : q.point.y;
        std::vector<SurfaceTri> left, right;
        left.reserve(cur.size()); right.reserve(cur.size());
        for (const auto& tri : cur) {
            float c = ((byX ? tri[0].x : tri[0].y) + (byX ? tri[1].x : tri[1].y) + (byX ? tri[2].x : tri[2].y)) / 3.f;
            if (c <= mid + 4.f) left.push_back(tri);
            if (c >= mid - 4.f) right.push_back(tri);
        }
        if (left.size() == cur.size() || right.size() == cur.size()) {
            left.clear(); right.clear();
            for (const auto& tri : cur) {
                float c = ((byX ? tri[0].x : tri[0].y) + (byX ? tri[1].x : tri[1].y) + (byX ? tri[2].x : tri[2].y)) / 3.f;
                if (c <= mid) left.push_back(tri); else right.push_back(tri);
            }
        }
        if (left.empty() || right.empty() || left.size() == cur.size() || right.size() == cur.size()) return;
        if (pCoord <= mid) {
            self(self, left, depth + 1);
            self(self, right, depth + 1);
        } else {
            self(self, right, depth + 1);
            self(self, left, depth + 1);
        }
    };
    split2D(split2D, tris, 0);
    if (!bspOut.empty() && bspHasPlayer) {
        out = std::move(bspOut);
        return true;
    }
    if (auto* f = fopen(logPath.c_str(), "a")) {
        fprintf(f, "selectSurfaces FAIL at (%.2f,%.2f,%.2f) model=%d tex=%.32s tris=%u span=(%.1fx%.1f) bsp=%u hasPlayer=%d\n",
            q.point.x, q.point.y, q.point.z, q.model, q.mat->texture->name,
            unsigned(tris.size()), maxX - minX, maxY - minY, unsigned(bspOut.size()), bspHasPlayer ? 1 : 0);
        fclose(f);
    }
    return false;
}
// Auto-detect connected uncovered walkable ground around the player on a 1 m grid,
// dilate 1 m into adjacent snow for seamless blending, merge into clean rectangles,
// and build standard Surface patches for the green 3D preview (/snowbank gap).
bool selectGapPreview(CVector p, int radiusM, Selection& out, int& outBareSqm) {
    out.clear();
    outBareSqm=0;
    const int R=std::clamp(radiusM, 5, 120);
    const int pad=R+2;
    const int W=2*pad+1;
    const float ox=std::floor(p.x), oy=std::floor(p.y);
    struct Cell {
        unsigned char state=0; // 0=unprobed, 1=invalid, 2=covered, 3=bare/thin
        float z=0.f;
    };
    std::vector<Cell> grid(size_t(W)*size_t(W));
    auto at=[&](int ix,int iy)->Cell& { return grid[size_t(iy+pad)*size_t(W)+size_t(ix+pad)]; };
    auto inBounds=[&](int ix,int iy) { return ix>=-pad && ix<=pad && iy>=-pad && iy<=pad; };
    auto probe=[&](int ix,int iy,float refZ)->Cell& {
        Cell& c=at(ix,iy);
        if (c.state) return c;
        float wx=ox+ix+.5f, wy=oy+iy+.5f;
        CColPoint hit{}; CEntity* ent=nullptr;
        if (!CWorld::ProcessVerticalLine({wx,wy,refZ+2.5f}, refZ-4.f, hit, ent,
            true,false,false,false,false,false,nullptr) || hit.m_vecNormal.z<.50f) {
            c.state=1;
            return c;
        }
        c.z=hit.m_vecPoint.z;
        float d=snowDepth(wx,wy,c.z,1.f);
        // Catch both completely bare ground and thin tapered seam gaps (< 12 cm).
        c.state=(d<.12f) ? 3 : 2;
        return c;
    };

    // Find starting bare/thin cell at player position or within 6 m
    int seedX=0, seedY=0;
    bool foundSeed=false;
    float bestDist2=1e9f;
    for (int r=0; r<=6 && !foundSeed; ++r) {
        for (int dy=-r; dy<=r; ++dy) for (int dx=-r; dx<=r; ++dx) {
            if (std::max(std::abs(dx),std::abs(dy))!=r) continue;
            auto& c=probe(dx,dy,p.z);
            if (c.state==3 && std::abs(c.z-(p.z-.95f))<=2.5f) {
                float d2=float(dx*dx+dy*dy);
                if (d2<bestDist2) { bestDist2=d2; seedX=dx; seedY=dy; foundSeed=true; }
            }
        }
    }
    if (!foundSeed) return false;

    // 8-connected BFS + 2 m pinch-point bridging so curved/diagonal narrow road seams
    // are captured all the way down the road in one shot.
    std::vector<unsigned char> bareMask(size_t(W)*size_t(W), 0);
    auto bAt=[&](int ix,int iy)->unsigned char& { return bareMask[size_t(iy+pad)*size_t(W)+size_t(ix+pad)]; };
    std::vector<std::pair<int,int>> q;
    q.reserve(4096);
    bAt(seedX,seedY)=1;
    q.push_back({seedX,seedY});
    for (size_t head=0; head<q.size() && q.size()<4000; ++head) {
        auto [cx,cy]=q[head];
        float cz=at(cx,cy).z;
        for (int dy=-2; dy<=2; ++dy) for (int dx=-2; dx<=2; ++dx) {
            if (!dx && !dy) continue;
            if (dx*dx+dy*dy>5) continue; // 8-connected + knight/2-step bridge across narrow pinch points
            int nx=cx+dx, ny=cy+dy;
            if (nx*nx+ny*ny>R*R || !inBounds(nx,ny) || bAt(nx,ny)) continue;
            auto& nc=probe(nx,ny,cz+1.f);
            float maxDz=(dx*dx+dy*dy<=2) ? .65f : .55f;
            if (nc.state==3 && std::abs(nc.z-cz)<=maxDz) {
                bAt(nx,ny)=1;
                q.push_back({nx,ny});
                if (q.size()>=4000) break;
            }
        }
    }
    outBareSqm=int(q.size());
    if (outBareSqm<1) return false;

    // Dilate 1 m into adjacent walkable ground/snow so edges blend with zero hairline seam
    std::vector<unsigned char> fillMask=bareMask;
    auto fAt=[&](int ix,int iy)->unsigned char& { return fillMask[size_t(iy+pad)*size_t(W)+size_t(ix+pad)]; };
    for (const auto& [cx,cy] : q) {
        float cz=at(cx,cy).z;
        for (int dy=-1; dy<=1; ++dy) for (int dx=-1; dx<=1; ++dx) {
            if (!dx && !dy) continue;
            int nx=cx+dx, ny=cy+dy;
            if (!inBounds(nx,ny) || fAt(nx,ny)) continue;
            auto& nc=probe(nx,ny,cz+1.f);
            if (nc.state>=2 && std::abs(nc.z-cz)<=.45f) fAt(nx,ny)=1;
        }
    }
    // Close 1-cell interior holes caused by steep concrete divider faces (nz < 0.50).
    for (int y=-pad+1; y<=pad-1; ++y) {
        for (int x=-pad+1; x<=pad-1; ++x) {
            if (fAt(x,y)) continue;
            int n4=(fAt(x-1,y)?1:0)+(fAt(x+1,y)?1:0)+(fAt(x,y-1)?1:0)+(fAt(x,y+1)?1:0);
            if (n4>=3) {
                float sumZ=0.f; int cntZ=0;
                if (fAt(x-1,y)) { sumZ+=at(x-1,y).z; ++cntZ; }
                if (fAt(x+1,y)) { sumZ+=at(x+1,y).z; ++cntZ; }
                if (fAt(x,y-1)) { sumZ+=at(x,y-1).z; ++cntZ; }
                if (fAt(x,y+1)) { sumZ+=at(x,y+1).z; ++cntZ; }
                at(x,y).z=cntZ ? sumZ/float(cntZ) : p.z;
                fAt(x,y)=1;
            }
        }
    }

    // Greedy 2D maximal-rectangle decomposition -> low-triangle SurfaceTri list
    std::vector<unsigned char> used(size_t(W)*size_t(W), 0);
    auto uAt=[&](int ix,int iy)->unsigned char& { return used[size_t(iy+pad)*size_t(W)+size_t(ix+pad)]; };
    std::vector<SurfaceTri> tris;
    tris.reserve(256);
    float minX=1e9f, maxX=-1e9f, minY=1e9f, maxY=-1e9f;
    for (int y=-pad; y<=pad; ++y) {
        for (int x=-pad; x<=pad; ++x) {
            if (!fAt(x,y) || uAt(x,y)) continue;
            int x1=x;
            while (x1+1<=pad && fAt(x1+1,y) && !uAt(x1+1,y)) ++x1;
            int y1=y;
            while (y1+1<=pad) {
                bool okRow=true;
                for (int tx=x; tx<=x1; ++tx) if (!fAt(tx,y1+1) || uAt(tx,y1+1)) { okRow=false; break; }
                if (!okRow) break;
                ++y1;
            }
            for (int ty=y; ty<=y1; ++ty) for (int tx=x; tx<=x1; ++tx) uAt(tx,ty)=1;
            float rx0=ox+float(x), rx1=ox+float(x1+1);
            float ry0=oy+float(y), ry1=oy+float(y1+1);
            float z00=at(x,y).z, z10=at(x1,y).z, z01=at(x,y1).z, z11=at(x1,y1).z;
            RwV3d a{rx0,ry0,z00}, b{rx1,ry0,z10}, c{rx1,ry1,z11}, d{rx0,ry1,z01};
            tris.push_back({a,b,c});
            tris.push_back({a,c,d});
            minX=std::min(minX,rx0); maxX=std::max(maxX,rx1);
            minY=std::min(minY,ry0); maxY=std::max(maxY,ry1);
        }
    }
    if (tris.empty()) return false;

    Zone z{}; std::string data; float cx=0, cy=0;
    if (tris.size()<=256 && fitSurfaceChunk(tris, 20, z, data, cx, cy)) {
        out.push_back({z, std::move(data), std::move(tris)});
        return true;
    }

    // Split large/curved gaps into up to 8 chunks along the longer axis
    bool splitX=(maxX-minX)>=(maxY-minY);
    float lo=splitX?minX:minY, hi=splitX?maxX:maxY;
    for (int k=2; k<=8; ++k) {
        std::vector<std::vector<SurfaceTri>> buckets(k);
        float span=(hi-lo)/float(k);
        for (const auto& tri : tris) {
            float mid=((splitX?tri[0].x:tri[0].y)+(splitX?tri[1].x:tri[1].y)+(splitX?tri[2].x:tri[2].y))/3.f;
            for (int idx=0; idx<k; ++idx) {
                float bLo=lo+idx*span-2.f, bHi=lo+(idx+1)*span+2.f;
                if (mid>=bLo && mid<=bHi) buckets[idx].push_back(tri);
            }
        }
        Selection cand;
        bool ok=true;
        for (auto& b : buckets) {
            if (b.empty()) continue;
            Zone cz{}; std::string cdata; float ocx=0, ocy=0;
            if (!fitSurfaceChunk(b, 20, cz, cdata, ocx, ocy)) { ok=false; break; }
            cand.push_back({cz, std::move(cdata), std::move(b)});
        }
        if (ok && !cand.empty()) {
            out=std::move(cand);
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
void drawSelectionPreview() {
    if (!selecting || editor.index>=0 || !active || CGame::currArea) return;
    auto* player=FindPlayerPed();
    if (!player || player->m_nAreaCode) return;
    auto p=player->GetPosition();
    float minX=std::min(corner.x, p.x), maxX=std::max(corner.x, p.x);
    float minY=std::min(corner.y, p.y), maxY=std::max(corner.y, p.y);
    float spanX=maxX-minX, spanY=maxY-minY, spanZ=std::abs(p.z-corner.z);
    bool valid=(spanX>=MinSide && spanX<=MaxSide && spanY>=MinSide && spanY<=MaxSide && spanZ<=elevationLimit(spanX,spanY));

    static struct {
        CVector c0{0,0,0}, p0{0,0,0};
        unsigned lastAt=0;
        int nx=0, ny=0;
        std::vector<CVector> pts;
        float startZ=0.f;
    } cache;
    unsigned now=GetTickCount();
    bool moved = (std::abs(corner.x-cache.c0.x)>.05f || std::abs(corner.y-cache.c0.y)>.05f || std::abs(corner.z-cache.c0.z)>.05f ||
                  std::abs(p.x-cache.p0.x)>.12f || std::abs(p.y-cache.p0.y)>.12f || std::abs(p.z-cache.p0.z)>.12f);
    if (cache.pts.empty() || (moved && now-cache.lastAt>=40u)) {
        cache.c0=corner; cache.p0=p; cache.lastAt=now;
        int nx=std::clamp(int(std::ceil(std::max(spanX, .5f)/2.5f)), 1, 24);
        int ny=std::clamp(int(std::ceil(std::max(spanY, .5f)/2.5f)), 1, 32);
        cache.nx=nx; cache.ny=ny;
        cache.pts.resize(size_t(nx+1)*size_t(ny+1));
        float ddx=p.x-corner.x, ddy=p.y-corner.y;
        float len2=ddx*ddx+ddy*ddy;
        auto probeZ=[&](float wx, float wy, float refZ) {
            CColPoint hit{}; CEntity* ent=nullptr;
            if (CWorld::ProcessVerticalLine({wx,wy,refZ+3.f}, refZ-5.f, hit, ent,
                true,false,false,false,false,false,nullptr)) {
                float lift=0.f;
                float d=snowDepth(wx, wy, hit.m_vecPoint.z, 0.f, &lift);
                return hit.m_vecPoint.z + std::max(.14f, d + lift + .08f);
            }
            return refZ - .85f;
        };
        cache.startZ = probeZ(corner.x, corner.y, corner.z);
        for (int j=0; j<=ny; ++j) {
            float ty = float(j)/float(ny);
            float wy = minY + (maxY-minY)*ty;
            for (int i=0; i<=nx; ++i) {
                float tx = float(i)/float(nx);
                float wx = minX + (maxX-minX)*tx;
                float t = len2>.01f ? std::clamp(((wx-corner.x)*ddx + (wy-corner.y)*ddy)/len2, 0.f, 1.f) : 0.f;
                float refZ = corner.z + (p.z-corner.z)*t;
                cache.pts[size_t(j)*(nx+1)+i] = {wx, wy, probeZ(wx, wy, refZ)};
            }
        }
    }

    const RwRenderState states[]={rwRENDERSTATETEXTURERASTER,rwRENDERSTATEZTESTENABLE,
        rwRENDERSTATEZWRITEENABLE,rwRENDERSTATEVERTEXALPHAENABLE,rwRENDERSTATESRCBLEND,
        rwRENDERSTATEDESTBLEND,rwRENDERSTATECULLMODE,rwRENDERSTATEALPHATESTFUNCTIONREF};
    const int values[]={0,1,0,1,rwBLENDSRCALPHA,rwBLENDINVSRCALPHA,rwCULLMODECULLNONE,0};
    void* saved[8]{};
    for (int i=0;i<8;i++) {
        RwRenderStateGet(states[i],&saved[i]);
        RwRenderStateSet(states[i],reinterpret_cast<void*>(values[i]));
    }

    const int nx=cache.nx, ny=cache.ny;
    const RwUInt8 fR = valid ? 16 : 255, fG = valid ? 230 : 165, fB = valid ? 164 : 64, fA = valid ? 102 : 84;
    const RwUInt8 lR = valid ? 140 : 255, lG = valid ? 255 : 205, lB = valid ? 215 : 110, lA = 245;

    if (spanX>=.15f && spanY>=.15f) {
        static std::vector<RwIm3DVertex> verts;
        static std::vector<RwImVertexIndex> tris;
        verts.resize(cache.pts.size());
        for (size_t k=0; k<cache.pts.size(); ++k) {
            RwIm3DVertexSetPos(&verts[k], cache.pts[k].x, cache.pts[k].y, cache.pts[k].z);
            RwIm3DVertexSetRGBA(&verts[k], fR, fG, fB, fA);
        }
        tris.clear();
        tris.reserve(size_t(nx)*size_t(ny)*6);
        for (int j=0; j<ny; ++j) for (int i=0; i<nx; ++i) {
            RwImVertexIndex a=RwImVertexIndex(j*(nx+1)+i);
            RwImVertexIndex b=RwImVertexIndex(a+1);
            RwImVertexIndex c=RwImVertexIndex(a+nx+1);
            RwImVertexIndex d=RwImVertexIndex(c+1);
            tris.push_back(a); tris.push_back(b); tris.push_back(d);
            tris.push_back(a); tris.push_back(d); tris.push_back(c);
        }
        if (!tris.empty() && RwIm3DTransform(verts.data(), UINT(verts.size()), nullptr, rwIM3D_VERTEXXYZ|rwIM3D_VERTEXRGBA)) {
            RwIm3DRenderIndexedPrimitive(rwPRIMTYPETRILIST, tris.data(), UINT(tris.size()));
            RwIm3DEnd();
        }
        // Crisp outer border lines along ground contour
        for (auto& v : verts) RwIm3DVertexSetRGBA(&v, lR, lG, lB, lA);
        static std::vector<RwImVertexIndex> border;
        border.clear();
        for (int i=0; i<nx; ++i) {
            border.push_back(RwImVertexIndex(i)); border.push_back(RwImVertexIndex(i+1));
            border.push_back(RwImVertexIndex(ny*(nx+1)+i)); border.push_back(RwImVertexIndex(ny*(nx+1)+i+1));
        }
        for (int j=0; j<ny; ++j) {
            border.push_back(RwImVertexIndex(j*(nx+1))); border.push_back(RwImVertexIndex((j+1)*(nx+1)));
            border.push_back(RwImVertexIndex(j*(nx+1)+nx)); border.push_back(RwImVertexIndex((j+1)*(nx+1)+nx));
        }
        if (!border.empty() && RwIm3DTransform(verts.data(), UINT(verts.size()), nullptr, rwIM3D_VERTEXXYZ|rwIM3D_VERTEXRGBA)) {
            RwIm3DRenderIndexedPrimitive(rwPRIMTYPELINELIST, border.data(), UINT(border.size()));
            RwIm3DEnd();
        }
    }

    // White vertical marker at the /snowbank start corner so it is always visible in 3D
    RwIm3DVertex pole[6];
    RwIm3DVertexSetPos(&pole[0], corner.x, corner.y, cache.startZ);
    RwIm3DVertexSetPos(&pole[1], corner.x, corner.y, cache.startZ + 1.6f);
    RwIm3DVertexSetPos(&pole[2], corner.x - .35f, corner.y, cache.startZ + .05f);
    RwIm3DVertexSetPos(&pole[3], corner.x + .35f, corner.y, cache.startZ + .05f);
    RwIm3DVertexSetPos(&pole[4], corner.x, corner.y - .35f, cache.startZ + .05f);
    RwIm3DVertexSetPos(&pole[5], corner.x, corner.y + .35f, cache.startZ + .05f);
    for (int i=0; i<6; ++i) RwIm3DVertexSetRGBA(&pole[i], 255, 255, 255, 245);
    if (RwIm3DTransform(pole, 6, nullptr, rwIM3D_VERTEXXYZ|rwIM3D_VERTEXRGBA)) {
        RwIm3DRenderPrimitive(rwPRIMTYPELINELIST);
        RwIm3DEnd();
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
    if (stain==0.f) {
        if (matchProperSnow && !whiteSnow) {
            int r=std::min(255,int((236+32*warmth)*shade));
            int g=std::min(255,int((239+12*warmth)*shade));
            int b=std::min(255,int((243-24*warmth)*shade));
            RwIm3DVertexSetRGBA(vertex,r,g,b,255);
            return;
        }
        RwIm3DVertexSetRGBA(vertex,int((227+38*warmth)*shade),int((237+10*warmth)*shade),int((250-36*warmth)*shade),255);
        return;
    }
    int a=255-std::clamp(fastRound(stain*100.f),0,100);
    if (matchProperSnow && !whiteSnow) {
        int r=std::min(255,int((236+32*warmth)*shade));
        int g=std::min(255,int((239+12*warmth)*shade*(1-.18f*stain)));
        int b=std::min(255,int((243-24*warmth)*shade*(1-.78f*stain)));
        RwIm3DVertexSetRGBA(vertex,r,g,b,a);
        return;
    }
    RwIm3DVertexSetRGBA(vertex,int((227+38*warmth)*shade),int((237+10*warmth)*shade*(1-.18f*stain)),int((250-36*warmth)*shade*(1-.78f*stain)),a);
}
inline void packSnowNormalInv(RwIm3DVertex* vertex,float sx,float sy,float invLen,float pressure,float varMarg) {
    int pCode=std::clamp(fastRound(pressure*1000.f),0,1000);
    float packedZ=2.f+float(pCode)+std::clamp(varMarg+.25f,.01f,.99f);
    vertex->objNormal={-sx*invLen,-sy*invLen,packedZ};
}
void packSnowNormal(RwIm3DVertex* vertex,float sx,float sy,float pressure,float varMarg) {
    packSnowNormalInv(vertex,sx,sy,1.f/std::sqrt(1.f+sx*sx+sy*sy),pressure,varMarg);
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
void appendLosslessSurvey(const Survey& s) {
    if (surveyLogPath.empty()) {
        auto dir=iniPath.substr(0,iniPath.find_last_of("\\/")+1);
        surveyLogPath=dir+"SnowTrails-surveys.bin";
    }
    int nz=0;
    for (const auto& row:s.h) for (auto v:row) if (v) ++nz;
    if (nz<16) return;
    StaticKey key{s.x,s.y,s.level};
    auto it=surveyLoggedCount.find(key);
    if (it!=surveyLoggedCount.end() && it->second>=nz) return;
    surveyLoggedCount[key]=nz;
    if (auto* f=fopen(surveyLogPath.c_str(),"ab")) {
        fwrite(&s,sizeof s,1,f);
        fclose(f);
    }
}
void saveSurvey(Survey& s) {
    staticColdMiss.erase({s.x,s.y,s.level});
    std::lock_guard<std::mutex> lock(cacheFileMutex);
    s.checksum=surveyHash(s);
    recent(s).remember(s);
    if (!saveHeightCache && !hasCustomZones()) return;
    appendLosslessSurvey(s);
}
bool surveyReadyToRetry(const Tile& t,float range,unsigned now) {
    if (!t.retry || int(now-t.retry)>=0) return true;
    // Retry immediately once the player moves closer to an incomplete or unsurveyed
    // tile that previously missed before GTA SA streamed its collision mesh.
    if (!t.checked && range+14.f<t.retryRange) return true;
    return false;
}
// Merge bundled 17x17 surveys for (s.x, s.y) and reconstruct its 2-cell neighbor halo
// from the 8 adjacent 8m tiles in bundledSurveys (nearest level first within +-6.0 m).
bool stackTile(int x,int y) {
    return y>=-992 && y<=-840 && std::abs(x+4.f-(1672.f+.154f*(y+908.f)))<22.f;
}
bool isMultiLevelTile(int tx,int ty,float& minCovZ,float& maxCovZ);
// These two contiguous LS hillside tiles share an uphill bank. Its high
// reference clipped the downhill samples below the 5.99 m probe range.
// Keep both sides within the vertical ray and use only recaptured centres.
constexpr float hillsideSurveyRef(int x,int y) {
    return x!=1400 ? 0.f : y==-896 ? 43.25f : y==-904 ? 42.5f : 0.f;
}
void bridgeSurveySeams(Survey& s) {
    // Close 1-sample (0.5 m) or 2-sample (1.0 m) GTA SA collision seams between abutting
    // road models (e.g. y = -1672.0..-1671.5 at Santa Maria Beach overpass) where vertical
    // rays slip through a seam while both opposite sides have valid pavement within 250 mm.
    unsigned short filled[21][21]{};
    auto tryAxis = [&](int j, int i, int dj, int di) -> unsigned short {
        // Check 1-sample gap: (-1, +1)
        if (j-dj>=0 && j+dj<21 && i-di>=0 && i+di<21) {
            unsigned short a=s.h[j-dj][i-di], b=s.h[j+dj][i+di];
            int ha=a&32767, hb=b&32767;
            if (ha && hb && std::abs(ha-hb)<=250)
                return static_cast<unsigned short>(((ha+hb)/2) | ((a&b)&32768));
        }
        // Check 2-sample gap: (-1, +2) -> 1/3 interpolation, or (-2, +1) -> 2/3 interpolation
        if (j-dj>=0 && j+2*dj<21 && i-di>=0 && i+2*di<21 && !s.h[j+dj][i+di]) {
            unsigned short a=s.h[j-dj][i-di], b=s.h[j+2*dj][i+2*di];
            int ha=a&32767, hb=b&32767;
            if (ha && hb && std::abs(ha-hb)<=250)
                return static_cast<unsigned short>(((2*ha+hb)/3) | ((a&b)&32768));
        }
        if (j-2*dj>=0 && j+dj<21 && i-2*di>=0 && i+di<21 && !s.h[j-dj][i-di]) {
            unsigned short a=s.h[j-2*dj][i-2*di], b=s.h[j+dj][i+di];
            int ha=a&32767, hb=b&32767;
            if (ha && hb && std::abs(ha-hb)<=250)
                return static_cast<unsigned short>(((ha+2*hb)/3) | ((a&b)&32768));
        }
        return 0;
    };
    for (int j=1; j<20; ++j) for (int i=1; i<20; ++i) {
        if (s.h[j][i]) continue;
        unsigned short v=tryAxis(j,i,1,0);
        if (!v) v=tryAxis(j,i,0,1);
        filled[j][i]=v;
    }
    for (int j=1; j<20; ++j) for (int i=1; i<20; ++i)
        if (filled[j][i]) s.h[j][i]=filled[j][i];
}
bool applyBundledSurvey(Survey& s) {
    if (bundledSurveys.empty()) return false;
    // A previous live survey can contain the underside of a sloping deck.
    // Prefer measured pavement at this exact level, keeping other samples.
    bool centerUsed=false;
    auto levels=interchangeLevels.find({s.x,s.y});
    if (levels!=interchangeLevels.end() && s.level &&
        std::find(levels->second.begin(),levels->second.end(),s.level)!=levels->second.end()) {
        auto it=bundledSurveys.find({s.x,s.y,s.level});
        if (it!=bundledSurveys.end()) {
            for (int j=0;j<17;++j) for (int i=0;i<17;++i)
                if (auto h=it->second.h[j][i]) {
                    s.h[j+2][i+2]=h;
                    centerUsed=true;
                }
        }
    }
    float mlMin=0.f, mlMax=0.f;
    const bool multiLevelHere=isMultiLevelTile(s.x,s.y,mlMin,mlMax);
    auto applyFrom = [&](int tx, int ty) -> bool {
        std::vector<const CompactSurvey*> cands;
        const int tolerance=(tx==s.x && ty==s.y && hillsideSurveyRef(tx,ty)) ? 0 :
            ((stackTile(s.x,s.y) || cableCrossing(s.x,s.y))?8:multiLevelHere?10:interchangeLevels.count({s.x,s.y})?12:24);
        auto it=bundledSurveys.lower_bound({tx,ty,s.level-tolerance});
        for (; it!=bundledSurveys.end() && it->first[0]==tx && it->first[1]==ty && it->first[2]<=s.level+tolerance; ++it)
            cands.push_back(&it->second);
        if (cands.empty()) return false;
        if (cands.size()>1) {
            std::sort(cands.begin(), cands.end(), [&](const CompactSurvey* a, const CompactSurvey* b) {
                return std::abs(a->level - s.level) < std::abs(b->level - s.level);
            });
        }
        const int ox=(tx-s.x)*2, oy=(ty-s.y)*2;
        const int ci0=std::max(0, -2-ox), ci1=std::min(16, 18-ox);
        const int cj0=std::max(0, -2-oy), cj1=std::min(16, 18-oy);
        bool used=false;
        for (const CompactSurvey* src : cands) {
            int deltaMm=(src->level-s.level)*250;
            for (int cj=cj0; cj<=cj1; ++cj) {
                int dstJ=oy+cj+2;
                for (int ci=ci0; ci<=ci1; ++ci) {
                    int dstI=ox+ci+2;
                    if (s.h[dstJ][dstI]) continue;
                    unsigned short sv=src->h[cj][ci];
                    if (!sv) continue;
                    int rel=(int(sv&32767)-6000)+deltaMm;
                    if (rel>=-5990 && rel<=4000) {
                        s.h[dstJ][dstI]=static_cast<unsigned short>((sv&32768)|(rel+6000));
                        used=true;
                    }
                }
            }
        }
        return used;
    };
    centerUsed=applyFrom(s.x, s.y) || centerUsed;
    if (!centerUsed) return false;
    for (int dy=-1; dy<=1; ++dy) for (int dx=-1; dx<=1; ++dx) {
        if (!dx && !dy) continue;
        applyFrom(s.x+dx*8, s.y+dy*8);
    }
    bridgeSurveySeams(s);
    return true;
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
        bool fromBundled=false;
        if (seeded<441 && applyBundledSurvey(s)) {
            ++surveyHits;
            t.usable=true;
            fromBundled=true;
        }
        t.checked=t.usable;
        if (t.usable && !fromBundled) {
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
                    if (mm>=-5990 && mm<=2500) {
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
                    if (mm>=-5990 && mm<=2500) {
                        v=static_cast<unsigned short>(mm+6000+(g.soft?32768:0));
                        ++added;
                    }
                }
            }
            if (v) ++valid;
        }
        if (valid>0 && valid<441) {
            bridgeSurveySeams(s);
            valid=0;
            for (const auto& row:s.h) for (auto v:row) if (v) ++valid;
        }
        t.usable=valid>0;
        t.checked=valid==441;
        if (added && valid>=16) saveSurvey(s);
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
// Diagnostic-only override. Classification is independent of the selected PS.
struct ShaderAudit {
    enum Path { Near, Outer, Ground, Deck, Figure, Paths };
    enum Kind { Plain, Full, Light1, Shadow1, ShLight1, LightM, ShadowM, ShLightM, Ped1, Ped1Lt1, Bones, Bike, NoShadow, Mask, MaskLit, Distant, Unknown, Kinds };
    static bool isShadowOrLight(IDirect3DPixelShader9* p) {
        return p==snowPS || p==snowLight1PS || p==snowLight1OpaquePS ||
               p==snowHeadlight1PS || p==snowHeadlight1OpaquePS ||
               p==snowShadow1PS || p==snowShadow1OpaquePS ||
               p==snowShadowHead1PS || p==snowShadowHead1OpaquePS ||
               p==snowShadowLight1PS || p==snowShadowLight1OpaquePS ||
               p==snowLightMultiPS || p==snowLightMultiOpaquePS ||
               p==snowShadowMultiPS || p==snowShadowMultiOpaquePS ||
               p==snowShadowLightMultiPS || p==snowShadowLightMultiOpaquePS ||
               p==snowPed1PS || p==snowPed1OpaquePS ||
               p==snowPed1Light1PS || p==snowPed1Light1OpaquePS ||
               p==snowPed1Sh1PS || p==snowPed1Sh1OpaquePS ||
               p==snowPed1Sh1Light1PS || p==snowPed1Sh1Light1OpaquePS ||
               p==snowPedMultiShLightPS || p==snowPedMultiShLightOpaquePS ||
               p==snowBonesPS || p==snowBonesOpaquePS ||
               p==snowBonesHead1PS || p==snowBonesHead1OpaquePS ||
               p==snowBonesLight1PS || p==snowBonesLight1OpaquePS ||
               p==snowBonesSh1PS || p==snowBonesSh1OpaquePS ||
               p==snowBonesShHead1PS || p==snowBonesShHead1OpaquePS ||
               p==snowBonesShLight1PS || p==snowBonesShLight1OpaquePS ||
               p==snowBike1PS || p==snowBike1OpaquePS ||
               p==snowBike1Light1PS || p==snowBike1Light1OpaquePS ||
               p==snowBonesBike1PS || p==snowBonesBike1OpaquePS ||
               p==snowBonesBike1Light1PS || p==snowBonesBike1Light1OpaquePS;
    }
    static bool isOpaquePS(IDirect3DPixelShader9* p) {
        return p==plainOpaquePS || p==snowNoShadowOpaquePS || p==snowNoShadowStaticOpaquePS ||
               p==snowLight1OpaquePS || p==snowHeadlight1OpaquePS || p==snowShadow1OpaquePS ||
               p==snowShadowHead1OpaquePS || p==snowShadowLight1OpaquePS ||
               p==snowLightMultiOpaquePS || p==snowShadowMultiOpaquePS || p==snowShadowLightMultiOpaquePS ||
               p==snowPed1OpaquePS || p==snowPed1Light1OpaquePS || p==snowPed1Sh1OpaquePS ||
               p==snowPed1Sh1Light1OpaquePS || p==snowPedMultiShLightOpaquePS ||
               p==snowBonesOpaquePS || p==snowBonesHead1OpaquePS || p==snowBonesLight1OpaquePS ||
               p==snowBonesSh1OpaquePS || p==snowBonesShHead1OpaquePS || p==snowBonesShLight1OpaquePS ||
               p==snowBike1OpaquePS || p==snowBike1Light1OpaquePS ||
               p==snowBonesBike1OpaquePS || p==snowBonesBike1Light1OpaquePS;
    }
    static Kind kind(IDirect3DPixelShader9* p) {
        if (!p) return Unknown;
        if (p==plainPS || p==plainOpaquePS) return Plain;
        if (p==snowPS) return Full;
        if (p==snowLight1PS || p==snowLight1OpaquePS || p==snowHeadlight1PS || p==snowHeadlight1OpaquePS) return Light1;
        if (p==snowShadow1PS || p==snowShadow1OpaquePS) return Shadow1;
        if (p==snowShadowLight1PS || p==snowShadowLight1OpaquePS || p==snowShadowHead1PS || p==snowShadowHead1OpaquePS) return ShLight1;
        if (p==snowLightMultiPS || p==snowLightMultiOpaquePS) return LightM;
        if (p==snowShadowMultiPS || p==snowShadowMultiOpaquePS) return ShadowM;
        if (p==snowShadowLightMultiPS || p==snowShadowLightMultiOpaquePS) return ShLightM;
        if (p==snowPed1PS || p==snowPed1OpaquePS || p==snowPed1Sh1PS || p==snowPed1Sh1OpaquePS) return Ped1;
        if (p==snowPed1Light1PS || p==snowPed1Light1OpaquePS || p==snowPed1Sh1Light1PS || p==snowPed1Sh1Light1OpaquePS ||
            p==snowPedMultiShLightPS || p==snowPedMultiShLightOpaquePS) return Ped1Lt1;
        if (p==snowBonesPS || p==snowBonesOpaquePS || p==snowBonesHead1PS || p==snowBonesHead1OpaquePS ||
            p==snowBonesLight1PS || p==snowBonesLight1OpaquePS || p==snowBonesSh1PS || p==snowBonesSh1OpaquePS ||
            p==snowBonesShHead1PS || p==snowBonesShHead1OpaquePS || p==snowBonesShLight1PS || p==snowBonesShLight1OpaquePS) return Bones;
        if (p==snowBike1PS || p==snowBike1OpaquePS || p==snowBike1Light1PS || p==snowBike1Light1OpaquePS ||
            p==snowBonesBike1PS || p==snowBonesBike1OpaquePS || p==snowBonesBike1Light1PS || p==snowBonesBike1Light1OpaquePS) return Bike;
        if (p==snowNoShadowPS || p==snowNoShadowOpaquePS || p==snowNoShadowStaticPS || p==snowNoShadowStaticOpaquePS) return NoShadow;
        if (p==snowMaskPS) return Mask;
        if (p==snowMaskLitPS) return MaskLit;
        if (p==snowDistantMaskPS) return Distant;
        return Unknown;
    }
    static IDirect3DPixelShader9* selectPS(int phase,Path path,IDirect3DPixelShader9* original) {
        const bool op=isOpaquePS(original);
        if (phase==6 && path==Near && isShadowOrLight(original) && snowNoShadowPS)
            return (op && snowNoShadowOpaquePS) ? snowNoShadowOpaquePS : snowNoShadowPS;
        if (phase==2 || (phase==5 && path==Near))
            return (op && plainOpaquePS) ? plainOpaquePS : plainPS;
        return original;
    }
    unsigned matrix[Paths][Kinds][Kinds]{};
    unsigned fullReason[4]{}; // 0=bike, 1=bones, 2=ped, 3=other
    unsigned draws=0,changed=0,binds=0,switches=0,failures=0,checks=0,mismatches=0;
    unsigned requested=0,effective=0;
    unsigned nearFull=0,nearFullFrames=0;
    bool seenFull=false;
    unsigned viewFirst=0,viewLast=0,viewChanges=0;
    void viewSample(const D3DMATRIX& view,const D3DMATRIX& proj,unsigned frame) {
        // Exact camera/projection fingerprint. Even tiny jitter may change it.
        unsigned key=2166136261u;
        for (auto matrix:{&view,&proj}) {
            auto* bytes=reinterpret_cast<const unsigned char*>(matrix);
            for (size_t i=0;i<sizeof(*matrix);++i) key=(key^bytes[i])*16777619u;
        }
        if (!frame) viewFirst=key;
        else if (viewLast!=key) ++viewChanges;
        viewLast=key;
    }
    IDirect3DPixelShader9* current=nullptr;
    bool sample=false;
    void bound(IDirect3DDevice9* dev,IDirect3DPixelShader9* shader,HRESULT hr) {
        if (FAILED(hr)) { ++failures; return; }
        ++binds;
        if (current && current!=shader) ++switches;
        current=shader;
        if (sample) {
            IDirect3DPixelShader9* check=nullptr;
            ++checks;
            if (FAILED(dev->GetPixelShader(&check)) || check!=shader) ++mismatches;
            if (check) check->Release();
        }
    }
    void beginFrame(IDirect3DDevice9* dev,unsigned frame) {
        seenFull=false;
        requested|=1u<<shadowMaskMode;
        effective|=1u<<activeShaderMode;
        sample=(frame%32u)==0;
        current=nullptr;
        // beginSnowShader already checked the initial SetPixelShader HRESULT.
        IDirect3DPixelShader9* initPS=(activeShaderMode==2 && snowMaskPS) ? snowMaskPS : (snowNoShadowPS ? snowNoShadowPS : snowPS);
        bound(dev,initPS,S_OK);
    }
    void record(Path path,IDirect3DPixelShader9* original) {
        if (path==Near && isShadowOrLight(original)) {
            ++nearFull;
            if (!seenFull) ++nearFullFrames;
            seenFull=true;
        }
        ++matrix[path][kind(original)][kind(current)];
        ++draws;
        if (original!=current) ++changed;
    }
    void print(FILE* f) const {
        static constexpr const char* paths[]={"near","outer","ground","deck","figure"};
        static constexpr const char* kinds[]={"plain","full","light1","shadow1","shLight1","lightM","shadowM","shLightM","ped1","ped1Lt1","bones","bike","noShadow","mask","maskLit","distant","unknown"};
        unsigned nearToNoSh=0;
        for (int k=Full;k<=Bike;++k) nearToNoSh+=matrix[Near][k][NoShadow];
        fprintf(f,"viewFirst=%08X viewLast=%08X viewChanges=%u ",viewFirst,viewLast,viewChanges);
        fprintf(f,"nearFullEligible=%u nearFullFrames=%u nearFullToNoShadow=%u ",
            nearFull,nearFullFrames,nearToNoSh);
        fprintf(f,"requestedModes=%u effectiveModes=%u psBinds=%u psSwitches=%u psFailures=%u psChecks=%u psMismatches=%u psDraws=%u changedDraws=%u ",
            requested,effective,binds,switches,failures,checks,mismatches,draws,changed);
        if (fullReason[0] || fullReason[1] || fullReason[2] || fullReason[3])
            fprintf(f,"fullReason_bike=%u fullReason_bones=%u fullReason_ped=%u fullReason_other=%u ",
                fullReason[0],fullReason[1],fullReason[2],fullReason[3]);
        for (int p=0;p<Paths;++p) for (int a=0;a<Kinds;++a) for (int b=0;b<Kinds;++b)
            if (matrix[p][a][b]) fprintf(f,"ps_%s_%s_to_%s=%u ",paths[p],kinds[a],kinds[b],matrix[p][a][b]);
    }
};
struct SnowBenchmark {
    int phase=0;
    Clock::time_point start{};
    unsigned frames=0;
    double ms[6]{};
    bool isolate=false,missingFull=false;
    unsigned run=0,step=0;
    ShaderAudit audit{};
    bool logFailed=false;
    bool logging() const { return phase && measuring; }
    int phaseAt(unsigned index) const {
        // Keep perf9's phase IDs. Rotate the visible tests to balance first/last bias.
        const int visible[]={1,isolate ? 6 : 5,isolate ? 5 : 2};
        return index<3 ? visible[(run-1+index)%3] : int(index);
    }
    void beginRun() {
        ++run;
        isolate=shadowMaskMode==1;
        missingFull=false;
        step=0;
        phase=phaseAt(step);
        frames=0;
        measuring=logFailed=false;
        snowTimer.newRun(run);
        start=Clock::now();
    }
    bool bind(IDirect3DDevice9* dev,IDirect3DPixelShader9* shader) {
        HRESULT hr=dev->SetPixelShader(shader);
        if (logging()) audit.bound(dev,shader,hr);
        return SUCCEEDED(hr);
    }
    double updates=0,meshes=0,farMeshes=0,farCars=0,nearCars=0;
    double workers=0,binds=0,scans=0,priorities=0,schedules=0;
    unsigned marks=0,builds=0,farBuilds=0,deckSaved=0,focusChanges=0,unfocused=0;
    unsigned freshB=0,refillB=0,detailB=0,otherB=0,clockB=0,slow16=0;
    unsigned phaseLocalWaitMax=0,phaseRemoteWaitMax=0,phaseCloseTrafficMax=0;
    double submits=0;
    SnowDrawStats submitted{};
    std::vector<float> frameTimes{};
    std::unordered_map<uint64_t,unsigned> builtTiles{};
    bool measuring=false,wasFocused=false;
    Clock::time_point measureStart{},prevFrameAt{};
    void noteTileRebuild(int tx,int ty) {
        if (!logging()) return;
        const uint64_t key=(uint64_t(uint32_t(tx))<<32)|uint32_t(ty);
        ++builtTiles[key];
    }
    // Called after submission, including the hidden phases. The rolling log
    // can reset perf between callbacks, so accumulate only this callback's deltas.
    void advance(const Stats& before) {
        if (!phase) return;
        const auto end=Clock::now();
        if (!measuring && elapsedMs(start)<750) return;
        DWORD pid=0;
        GetWindowThreadProcessId(GetForegroundWindow(),&pid);
        const bool focused=pid==GetCurrentProcessId();
        if (!measuring) {
            measureStart=end;
            prevFrameAt=end;
            measuring=true;
            wasFocused=focused;
            updates=meshes=farMeshes=farCars=nearCars=submits=0;
            workers=binds=scans=priorities=schedules=0;
            marks=builds=farBuilds=deckSaved=focusChanges=unfocused=frames=0;
            freshB=refillB=detailB=otherB=clockB=slow16=0;
            phaseLocalWaitMax=phaseRemoteWaitMax=phaseCloseTrafficMax=0;
            frameTimes.clear();
            if (frameTimes.capacity()<1024) frameTimes.reserve(1024);
            builtTiles.clear();
            audit={};
            submitted={};
            return;
        }
        const float dtMs=float(std::chrono::duration<double,std::milli>(end-prevFrameAt).count());
        prevFrameAt=end;
        frameTimes.push_back(dtMs);
        if (dtMs>=16.7f) ++slow16;
        if (focused!=wasFocused) ++focusChanges;
        wasFocused=focused;
        if (!focused) ++unfocused;
        ++frames;
        submitted.addDelta(perf.submitted,before.submitted);
        builds+=perf.builds-before.builds;
        farBuilds+=perf.farBuilds-before.farBuilds;
        freshB+=perf.fresh-before.fresh;
        refillB+=perf.refill-before.refill;
        detailB+=perf.detail-before.detail;
        otherB+=perf.other-before.other;
        clockB+=perf.clockMeshes-before.clockMeshes;
        deckSaved+=perf.deckSaved-before.deckSaved;
        submits+=perf.submit-before.submit;
        updates+=perf.update-before.update;
        meshes+=perf.buildMs-before.buildMs;
        farMeshes+=perf.farMeshMs-before.farMeshMs;
        farCars+=perf.farCarMs-before.farCarMs;
        nearCars+=perf.nearCarMs-before.nearCarMs;
        workers+=perf.workerMs-before.workerMs;
        binds+=perf.bindMs-before.bindMs;
        scans+=perf.scanMs-before.scanMs;
        priorities+=perf.priorityMs-before.priorityMs;
        schedules+=perf.scheduleMs-before.scheduleMs;
        marks+=perf.farMarks-before.farMarks;
        if (perf.localTireWaitMax>before.localTireWaitMax) phaseLocalWaitMax=std::max(phaseLocalWaitMax,perf.localTireWaitMax);
        if (perf.remoteWaitMax>before.remoteWaitMax) phaseRemoteWaitMax=std::max(phaseRemoteWaitMax,perf.remoteWaitMax);
        if (perf.closeTrafficMax>before.closeTrafficMax) phaseCloseTrafficMax=std::max(phaseCloseTrafficMax,perf.closeTrafficMax);
        const double elapsed=std::chrono::duration<double,std::milli>(end-measureStart).count();
        if (elapsed<4000) return;
        ms[phase-1]=elapsed/frames;
        float p95=0.f,p99=0.f,maxFt=0.f;
        if (!frameTimes.empty()) {
            std::sort(frameTimes.begin(),frameTimes.end());
            auto pct=[&](double q){ return frameTimes[std::min(frameTimes.size()-1,size_t(q*double(frameTimes.size()-1)))]; };
            p95=pct(0.95); p99=pct(0.99); maxFt=frameTimes.back();
        }
        unsigned uniqueTiles=unsigned(builtTiles.size()),repeatBuilds=0,maxTileB=0;
        for (const auto& kv : builtTiles) {
            if (kv.second>1) repeatBuilds+=kv.second-1;
            maxTileB=std::max(maxTileB,kv.second);
        }
        if (isolate && (phase==1 || phase==6) && !audit.nearFull) missingFull=true;
        for (int target=0;target<2;++target) {
            auto* f=fopen((target ? logPath : benchLogPath).c_str(),"a");
            if (!f) { if (!target) logFailed=true; continue; }
            const auto& gpu=snowTimer.samples[phase];
            fprintf(f,"run=%u step=%u snowGpuAvgMs=%.4f gpuValid=%u gpuDropped=%u gpuPending=%d gpuUnsupported=%d ",
                run,step+1,gpu.average(),gpu.valid,gpu.dropped,int(snowTimer.outstanding(phase)),int(snowTimer.unsupported));
            audit.print(f);
            fprintf(f,"remoteSeconds=%u buildId=%s pid=%lu wallMs=%lu windowMs=%.2f focused=%d focusChanges=%u unfocusedFrames=%u ",
                remoteLifetime/1000,perfBuild,GetCurrentProcessId(),GetTickCount(),elapsed,int(!unfocused && !focusChanges),focusChanges,unfocused);
            submitted.print(f,frames);
            fprintf(f,"submitMsAvg=%.4f deckCallsSavedAvg=%.2f builds=%u msPerBuild=%.4f farBuilds=%u msPerFarBuild=%.4f deformed=%u ",
                submits/frames,double(deckSaved)/frames,builds,meshes/std::max(1u,builds),farBuilds,farMeshes/std::max(1u,farBuilds),
                unsigned(std::count_if(tiles.begin(),tiles.end(),[](const Tile& t){return t.deformed;})));
            fprintf(f,"fresh=%u refill=%u detail=%u other=%u clockB=%u uniqueTiles=%u repeatBuilds=%u maxTileB=%u workerMs=%.4f bindMs=%.4f scanMs=%.4f prioMs=%.4f schedMs=%.4f p95Ms=%.2f p99Ms=%.2f maxFrameMs=%.2f slow16=%u waitLoc=%u waitRem=%u waitClose=%u ",
                freshB,refillB,detailB,otherB,clockB,uniqueTiles,repeatBuilds,maxTileB,
                workers/frames,binds/frames,scans/frames,priorities/frames,schedules/frames,
                p95,p99,maxFt,slow16,phaseLocalWaitMax,phaseRemoteWaitMax,phaseCloseTrafficMax);
            fprintf(f,"perfPhase=%d xy=%.1f,%.1f frames=%u frameMs=%.3f updateMs=%.4f meshMs=%.4f meshBeyond44mMs=%.4f nearCarMs=%.4f farCarMs=%.4f farMarks=%u\n",
                phase,focusX,focusY,frames,ms[phase-1],updates/frames,meshes/frames,
                farMeshes/frames,nearCars/frames,farCars/frames,marks);
            const bool failed=ferror(f)!=0;
            if ((fclose(f)!=0 || failed) && !target) logFailed=true;
        }
        measuring=false;
        frames=0;
        start=Clock::now();
        if (++step<5) { phase=phaseAt(step); return; }
        phase=0;
        char line[144];
        if (isolate)
            snprintf(line,sizeof line,"SnowTrails ms | normal %.2f | near noShadow %.2f | near plain %.2f | no draw %.2f | no draw/rebuild %.2f",ms[0],ms[5],ms[4],ms[2],ms[3]);
        else
            snprintf(line,sizeof line,"SnowTrails ms | normal %.2f | near plain %.2f | all plain %.2f | no draw %.2f | no draw/rebuild %.2f",ms[0],ms[4],ms[1],ms[2],ms[3]);
        SampUtils::AddChatMessage(line);
        if (missingFull) SampUtils::AddChatMessage("No full shader draws in normal or near noShadow. Repeat near a stationary lit car.");
        if (auto* f=fopen(logPath.c_str(),"a")) { fprintf(f,"%s\n",line); fclose(f); }
        if (auto* f=fopen(benchLogPath.c_str(),"a")) {
            for (int id:{1,5,isolate ? 6 : 2}) {
                const auto& gpu=snowTimer.samples[id];
                fprintf(f,"gpuFinal=%d run=%u pid=%lu buildId=%s snowGpuAvgMs=%.4f gpuValid=%u gpuDropped=%u gpuPending=%d\n",
                    id,run,GetCurrentProcessId(),perfBuild,gpu.average(),gpu.valid,gpu.dropped,int(snowTimer.outstanding(id)));
            }
            const bool failed=ferror(f)!=0;
            if (fclose(f)!=0 || failed) logFailed=true;
        } else logFailed=true;
        if (logFailed) SampUtils::AddChatMessage("SnowTrails: could not save all benchmark rows to SnowTrails-perf.log.");
    }
} bench;
float tileReference(const Tile& tile,bool& large);
struct BakeTile { int x, y; float ref; };
struct BakeCluster { float cx=0, cy=0, cz=0; std::vector<BakeTile> tiles; };
struct AutoBaker {
    bool running=false;
    size_t cursor=0;
    unsigned captured=0, skipped=0, totalTiles=0;
    unsigned lastStepFrame=0;
    CVector returnPos{0,0,0};
    std::vector<BakeCluster> clusters;
} autoBaker;

void startAutoBake(CVector playerPos,bool nearbyOnly) {
    if (autoBaker.running) {
        autoBaker.running=false;
        CStreaming::LoadSceneCollision(&autoBaker.returnPos);
        SampUtils::AddChatMessage("SnowTrails: auto-bake cancelled.");
        return;
    }
    if (!renderCount()) {
        SampUtils::AddChatMessage("SnowTrails: no zones to bake.");
        return;
    }
    std::set<std::pair<int,int>> needed;
    for (size_t id=0;id<renderCount();++id) {
        const auto& z=renderZone(id);
        if (nearbyOnly && (std::abs(z.x-playerPos.x)>z.rx+310 || std::abs(z.y-playerPos.y)>z.ry+310)) continue;
        float ex=z.rx*(z.rectangle?1.f:1.14f), ey=z.ry*(z.rectangle?1.f:1.14f);
        int x0=int(std::floor((z.x-ex)/8.f))*8, y0=int(std::floor((z.y-ey)/8.f))*8;
        int x1=int(std::ceil((z.x+ex)/8.f))*8, y1=int(std::ceil((z.y+ey)/8.f))*8;
        for (int tx=x0; tx<x1; tx+=8) for (int ty=y0; ty<y1; ty+=8) {
            if (!z.rectangle) {
                float ax=std::max(0.f,std::abs(tx+4.f-z.x)-4)/z.rx;
                float ay=std::max(0.f,std::abs(ty+4.f-z.y)-4)/z.ry;
                if (ax*ax+ay*ay>1.3f) continue;
            }
            if (z.surface && !z.surface->intersects(tx-z.x+z.rx, ty-z.y+z.ry)) continue;
            if (nearbyOnly && std::hypot(tx+4.f-playerPos.x,ty+4.f-playerPos.y)>300.f) continue;
            if (z.rectangle==3) {
                float ax=tx+4.f-z.x, ay=ty+4.f-z.y;
                float t=std::clamp(ax*z.ux+ay*z.uy,-z.dx,z.dx);
                if (std::hypot(ax-t*z.ux,ay-t*z.uy)>std::max({z.dy,z.leftFill,z.rightFill})+5.66f) continue;
            }
            needed.insert({tx,ty});
        }
    }
    std::map<std::pair<int,int>, BakeCluster> grid;
    unsigned totalMissing=0;
    for (const auto& xy : needed) {
        Tile tmp{xy.first, xy.second};
        bool large=false;
        float ref=tileReference(tmp, large);
        if (coveredTile(xy.first, xy.second, ref)) continue;
        int level=int(std::round(ref*4));
        int tolerance=hillsideSurveyRef(xy.first,xy.second) ? 0 : (stackTile(xy.first,xy.second)?8:24);
        auto it=bundledSurveys.lower_bound({xy.first, xy.second, level-tolerance});
        bool have=(it!=bundledSurveys.end() && it->first[0]==xy.first && it->first[1]==xy.second && it->first[2]<=level+tolerance);
        if (have) {
            int samples=0;
            for (const auto& row:it->second.h) for (auto v:row) if(v) ++samples;
            if (samples>=265) continue;
        }
        auto& cl=grid[{xy.first>>6, xy.second>>6}];
        cl.tiles.push_back({xy.first, xy.second, ref});
        ++totalMissing;
    }
    if (!totalMissing) {
        SampUtils::AddChatMessage("SnowTrails: No additional surveys needed for this bake.");
        return;
    }
    autoBaker={};
    autoBaker.running=true;
    autoBaker.totalTiles=totalMissing;
    autoBaker.returnPos=playerPos;
    autoBaker.lastStepFrame=CTimer::m_FrameCounter;
    autoBaker.clusters.reserve(grid.size());
    for (auto& kv : grid) {
        auto& cl=kv.second;
        double sx=0, sy=0, sz=0;
        for (const auto& bt : cl.tiles) { sx+=bt.x+4.0; sy+=bt.y+4.0; sz+=bt.ref; }
        double inv=1.0/double(cl.tiles.size());
        cl.cx=float(sx*inv); cl.cy=float(sy*inv); cl.cz=float(sz*inv);
        autoBaker.clusters.push_back(std::move(cl));
    }
    char msg[160];
    snprintf(msg,sizeof msg,"SnowTrails: baking %u missing tiles across %u clusters. Stay still until done.",
        totalMissing, unsigned(autoBaker.clusters.size()));
    SampUtils::AddChatMessage(msg);
    if (auto* f=fopen(logPath.c_str(),"a")) { fprintf(f,"%s\n",msg); fclose(f); }
}

void stepAutoBake() {
    if (!autoBaker.running) return;
    if (CTimer::m_FrameCounter - autoBaker.lastStepFrame < 3) return;
    autoBaker.lastStepFrame=CTimer::m_FrameCounter;
    if (autoBaker.cursor >= autoBaker.clusters.size()) {
        autoBaker.running=false;
        CStreaming::LoadSceneCollision(&autoBaker.returnPos);
        char msg[160];
        snprintf(msg,sizeof msg,"SnowTrails: bake DONE! Captured %u tiles (%u empty). Restart GTA to load surveys.",
            autoBaker.captured, autoBaker.skipped);
        SampUtils::AddChatMessage(msg);
        if (auto* f=fopen(logPath.c_str(),"a")) { fprintf(f,"%s\n",msg); fclose(f); }
        return;
    }
    const auto& cl=autoBaker.clusters[autoBaker.cursor++];
    CVector pos{cl.cx, cl.cy, cl.cz};
    CStreaming::LoadSceneCollision(&pos);
    probeBudget=999999;
    for (const auto& bt : cl.tiles) {
        Survey s{};
        s.x=bt.x; s.y=bt.y; s.level=int(std::round(bt.ref*4));
        int valid=0;
        for (int j=2; j<=18; ++j) for (int i=2; i<=18; ++i) {
            CColPoint hit{};
            CEntity* entity=nullptr;
            float wx=(bt.x*2+i-2)*.5f, wy=(bt.y*2+j-2)*.5f;
            if (!CWorld::ProcessVerticalLine({wx,wy,bt.ref+2.5f}, bt.ref-5.99f, hit, entity,
                true,false,false,false,false,false,nullptr) || hit.m_vecNormal.z<.45f) continue;
            int m=hit.m_nSurfaceTypeB;
            bool soft=(m>=9 && m<=20) || (m>=24 && m<=33) || (m>=74 && m<=82) ||
                      (m>=110 && m<=125) || m==133;
            float rel=hit.m_vecPoint.z-s.level*.25f;
            if (rel>-5.99f && rel<=4.f) {
                s.h[j][i]=static_cast<unsigned short>((soft?32768:0)|(6000+int(std::round(rel*1000.f))));
                ++valid;
            }
        }
        if (valid>=16) {
            std::lock_guard<std::mutex> lock(cacheFileMutex);
            s.checksum=surveyHash(s);
            recent(s).remember(s);
            appendLosslessSurvey(s);
            ++autoBaker.captured;
        } else {
            ++autoBaker.skipped;
        }
    }
    if (autoBaker.cursor==autoBaker.clusters.size() || (autoBaker.cursor%15)==0) {
        char msg[128];
        snprintf(msg,sizeof msg,"SnowTrails bake: %u/%u clusters (%u tiles captured)...",
            unsigned(autoBaker.cursor), unsigned(autoBaker.clusters.size()), autoBaker.captured);
        SampUtils::AddChatMessage(msg);
    }
}

void snowbank(const char* args) {
    if (!args || !*args || !_stricmp(args,"help")) {
        guideUntil=guideUntil?0:GetTickCount()+45000;
        return;
    }
    guideUntil=0;
    if (!_stricmp(args,"bake") || !_stricmp(args,"bake near")) {
        if (auto* ped=FindPlayerPed()) startAutoBake(ped->GetPosition(),!_stricmp(args,"bake near"));
        return;
    }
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
    if (args && !_strnicmp(args,"curbs",5) && (args[5]=='\0' || args[5]==' ')) {
        const char* p=args+5;
        while (*p==' ') ++p;
        if (*p) curbBankCm=std::clamp(atoi(p), 0, 35);
        else curbBankCm=curbBankCm ? 0 : 22;
        char buf[16];
        snprintf(buf,sizeof buf,"%d",curbBankCm);
        WritePrivateProfileStringA("SnowTrails","CurbBankCm",buf,iniPath.c_str());
        invalidateStaticCache();
        for (auto& t:tiles) { t.refreshed=0; t.staticMesh.reset(); }
        char msg[128];
        if (curbBankCm)
            snprintf(msg,sizeof msg,"SnowTrails: curb snowbanks ON (%d cm max). Use /snowbank curbs 0-35 to tune.",curbBankCm);
        else
            snprintf(msg,sizeof msg,"SnowTrails: curb snowbanks OFF.");
        SampUtils::AddChatMessage(msg);
        return;
    }
    if (args && !_stricmp(args,"material")) {
        if (!snowPearl || !snowFresh || maskStatus<0 || !shaders.enabled) {
            SampUtils::AddChatMessage("Snow material unavailable. Enable winter and stand near 3D snow.");
            return;
        }
        materialMode=materialMode==Pearl ? FreshPowder : Pearl;
        char mbuf[8];
        snprintf(mbuf,sizeof mbuf,"%d",materialMode);
        WritePrivateProfileStringA("SnowTrails","MaterialMode",mbuf,iniPath.c_str());
        SampUtils::AddChatMessage(
            materialMode==Pearl ? "Snow material - Pearl" : "Snow material - Fresh Powder");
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
        rescan=true;
        // Re-evaluate only path eligibility. Keep live marks, layout and timestamps intact.
        for (auto& t:tiles) t.cleanPathRange=false;
        SampUtils::AddChatMessage(ambientTracks
            ? "Random tracks ON for this session. Existing tracks keep their age."
            : "Random tracks OFF for this session. Player and vehicle tracks still active.");
        return;
    }
    if (args && !_strnicmp(args,"rec",3) && (args[3]=='\0' || args[3]==' ')) {
        const char* sub = args + 3;
        while (*sub == ' ') ++sub;
        auto refreshRecordedTiles = [&]() {
            rebuildRecTrackSnapshot();
            invalidateStaticCache();
            for (auto& t : tiles) { t.refreshed = 0; t.staticMesh.reset(); }
        };
        if (!_stricmp(sub, "cancel")) {
            if (!trackRec.active) {
                SampUtils::AddChatMessage("SnowTrails: not currently recording.");
                return;
            }
            trackRec = {};
            SampUtils::AddChatMessage("SnowTrails: recording cancelled (nothing saved).");
            return;
        }
        if (!_stricmp(sub, "undo")) {
            if (trackRec.active) {
                trackRec = {};
                SampUtils::AddChatMessage("SnowTrails: cancelled active recording.");
                return;
            }
            if (userRecSegs.empty()) {
                SampUtils::AddChatMessage("SnowTrails: no recorded strokes to undo.");
                return;
            }
            uint16_t lastId = userRecSegs.back().strokeId;
            size_t before = userRecSegs.size();
            userRecSegs.erase(std::remove_if(userRecSegs.begin(), userRecSegs.end(),
                [&](const RecSeg& s) { return s.strokeId == lastId; }), userRecSegs.end());
            saveUserRecTracks();
            refreshRecordedTiles();
            char msg[128];
            snprintf(msg, sizeof msg, "SnowTrails: removed stroke #%u (%zu segs). Remaining: %zu segs.",
                unsigned(lastId), before - userRecSegs.size(), userRecSegs.size());
            SampUtils::AddChatMessage(msg);
            return;
        }
        if (!_stricmp(sub, "clear")) {
            trackRec = {};
            userRecSegs.clear();
            saveUserRecTracks();
            refreshRecordedTiles();
            SampUtils::AddChatMessage("SnowTrails: cleared all recorded strokes from SnowTrails-tracks.bin.");
            return;
        }
        if (!_stricmp(sub, "status")) {
            std::set<uint16_t> strokes;
            for (const auto& s : userRecSegs) strokes.insert(s.strokeId);
            char msg[160];
            snprintf(msg, sizeof msg, "SnowTrails REC: %s | saved=%zu strokes (%zu segs), built-in=%zu segs.",
                trackRec.active ? "RECORDING" : "idle", strokes.size(), userRecSegs.size(), builtinRecSegs.size());
            SampUtils::AddChatMessage(msg);
            return;
        }
        if (trackRec.active) {
            size_t added = trackRec.pending.size();
            float dist = trackRec.totalDist;
            uint16_t sid = trackRec.strokeId;
            if (added > 0) {
                userRecSegs.insert(userRecSegs.end(), trackRec.pending.begin(), trackRec.pending.end());
                saveUserRecTracks();
                refreshRecordedTiles();
                char msg[160];
                snprintf(msg, sizeof msg, "SnowTrails: saved permanent stroke #%u (%zu segs, %.0f m). Use /snowbank rec undo to remove.",
                    unsigned(sid), added, dist);
                SampUtils::AddChatMessage(msg);
            } else {
                SampUtils::AddChatMessage("SnowTrails: recording stopped (no snow driven/walked over).");
            }
            trackRec = {};
            return;
        }
        int pct = *sub ? std::clamp(atoi(sub), 10, 100) : 30;
        uint16_t maxId = 0;
        for (const auto& s : userRecSegs) if (s.strokeId > maxId) maxId = s.strokeId;
        trackRec = {};
        trackRec.active = true;
        trackRec.strokeId = uint16_t(maxId + 1);
        trackRec.strength = uint8_t(std::clamp(int(std::round(pct * 2.55f)), 25, 255));
        char msg[160];
        snprintf(msg, sizeof msg, "SnowTrails: REC ON (stroke #%u, %d%%) - drive or walk on snow, then /snowbank rec to save.",
            unsigned(trackRec.strokeId), pct);
        SampUtils::AddChatMessage(msg);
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
        if (diagMode) { SampUtils::AddChatMessage("Disable snow diagnostics before starting the benchmark."); return; }
        SampUtils::AddChatMessage("Stay still for 24s. Snow hides during the last two phases. Repeat /snowbank perf to cancel.");
        bench.beginRun();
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
        snprintf(status,sizeof(status),"SnowTrails | %u banks | %u/%u sections surveyed | samples at 10 m",unsigned(zones.size()),ready,unsigned(tiles.size()));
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
    if (args && (!_stricmp(args,"remove") || !_stricmp(args,"cleartracks") || !_stricmp(args,"cleartracks all"))) {
        if (!_stricmp(args,"cleartracks all")) {
            for (auto& z:zones) { z.path=0; z.visited=true; }
            for (auto& s:stains) s={};
            for (unsigned id=0;id<pageCount;++id) {
                std::fill_n(tracks[id],1024,Mark{});
                std::fill_n(treadMap[id],1024,0);
            }
            memset(remoteTrails,0,sizeof(remoteTrails));
            memset(localTrails,0,sizeof(localTrails));
            memset(tilePageWritten,0,sizeof(tilePageWritten));
            for (auto& t:tiles) {
                if (t.surface) {
                    memset(t.surface->lastContact,0,sizeof(t.surface->lastContact));
                    memset(t.surface->lastFoot,0,sizeof(t.surface->lastFoot));
                    t.surface->cellCache.reset();
                    t.surface->markAllDirty();
                }
                t.remoteCells.reset();
                t.localCells.reset();
                t.remotePending=0; t.remoteMesh.reset(); t.localMesh.reset(); t.deformed=false;
                t.touched=false; t.cells=0; t.cleanAt=0; t.nextChange=0;
                t.refreshed=0; t.dirty=CTimer::m_snTimeInMilliseconds;
            }
            invalidateStaticCache();
            local=Walker{};
            walkers.clear();
            vehicles.clear();
            SampUtils::AddChatMessage("SnowTrails: ALL local & remote tracks cleared. Snowbanks kept.");
            return;
        }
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
                    float px=(page.x*32+(k&31))*Pitch,py=(page.y*32+(k>>5))*Pitch;
                    if (z.surface && !z.surface->inset(px-z.x+z.rx,py-z.y+z.ry)) continue;
                    if (std::abs(m.height()-z.referenceAt(px,py))>4.f) continue;
                    float x=(px-z.x)/z.rx,y=(py-z.y)/z.ry;
                    if (z.rectangle ? std::max(std::abs(x),std::abs(y))<=1 : x*x+y*y<=1.3f) {
                        m={};
                        treadMap[id][k]=0;
                    }
                }
            }
            const unsigned now=CTimer::m_snTimeInMilliseconds;
            for (auto& t:tiles) {
                float cx=t.x+4.f, cy=t.y+4.f;
                if (std::abs(cx-z.x)>z.rx*1.15f+6.f || std::abs(cy-z.y)>z.ry*1.15f+6.f) continue;
                if (std::abs(t.reference-z.referenceAt(cx,cy))>5.f) continue;
                auto& rm=remoteTrails[(t.x>>3)&127][(t.y>>3)&127];
                if (rm.x==t.x && rm.y==t.y) rm={};
                auto& lm=localTrail(t.x,t.y);
                if (lm.x==t.x && lm.y==t.y) lm={};
                if (t.surface) {
                    memset(t.surface->lastContact,0,sizeof(t.surface->lastContact));
                    memset(t.surface->lastFoot,0,sizeof(t.surface->lastFoot));
                    t.surface->cellCache.reset();
                    t.surface->markAllDirty();
                }
                t.remoteCells.reset();
                t.localCells.reset();
                t.remotePending=0; t.remoteMesh.reset(); t.localMesh.reset(); t.deformed=false;
                t.touched=false; t.cells=0; t.cleanAt=0; t.nextChange=0;
                t.refreshed=0; t.dirty=now;
            }
            invalidateBank(z);
            local=Walker{};
            walkers.clear();
            vehicles.clear();
            SampUtils::AddChatMessage("SnowTrails: local & remote tracks cleared. Snowbank kept.");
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
        if (span<MinSide || span>MaxSide) {
            SampUtils::AddChatMessage("Stand 0.5-500 m from the opposite edge on the selected side.");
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
            SampUtils::AddChatMessage("Texture bank locked to ground. Use /snowbank depth <1-120> to change its depth.");
        } else editor.original=zones[editor.index];
        return;
    }
    if (args && (!_stricmp(args,"depth") || !_strnicmp(args,"depth ",6))) {
        int newCm=0, id=0;
        char extra=0;
        int parsed=args[5] ? sscanf(args+6,"%d %d %c",&newCm,&id,&extra) : 0;
        if (parsed<1 || parsed>2 || newCm<1 || newCm>120 || (parsed==2 && id<1)) {
            SampUtils::AddChatMessage("Use /snowbank depth <1-120 cm> [optional bank id] while standing on it.");
            return;
        }
        auto p=player->GetPosition();
        int idx=(parsed==2) ? (id-1) : nearbyBank(p);
        if (idx<0 || idx>=int(zones.size())) {
            SampUtils::AddChatMessage("Stand on a snowbank first (or pass its bank id).");
            return;
        }
        auto& z=zones[idx];
        float oldDepth=z.depthCm;
        z.depthCm=float(newCm);
        std::string prevRaw=zoneRaw[idx];
        int prevBid=zoneBuiltinId[idx];
        char entry[160];
        snprintf(entry,sizeof(entry),"%.3f,%.3f,%.2f,%.3f,%.3f,%.1f,%d,%.1f,%.8f,%.8f,%u",
            z.x,z.y,z.z,z.rx,z.ry,z.depthCm,z.rectangle,z.liftCm,z.slopeX,z.slopeY,z.shape);
        zoneRaw[idx]=entry;
        if (prevBid>0) {
            removedBuiltinIds.insert(prevBid);
            zoneBuiltinId[idx]=0;
        }
        if (!saveZonesAndSurfaces()) {
            z.depthCm=oldDepth;
            zoneRaw[idx]=std::move(prevRaw);
            if (prevBid>0) {
                removedBuiltinIds.erase(prevBid);
                zoneBuiltinId[idx]=prevBid;
            }
            SampUtils::AddChatMessage("SnowTrails: could not save updated depth.");
            return;
        }
        invalidateStaticCache();
        invalidateBank(z);
        for (auto& t:tiles) { t.refreshed=0; t.staticMesh.reset(); }
        rescan=true;
        char msg[128];
        snprintf(msg,sizeof(msg),"SnowTrails: bank #%d depth %.0f -> %d cm (saved).",idx+1,oldDepth,newCm);
        SampUtils::AddChatMessage(msg);
        return;
    }
    if (args && (!_stricmp(args,"gap") || !_strnicmp(args,"gap ",4))) {
        int rad=50;
        char extra=0;
        if (args[3] && (sscanf(args+4,"%4d %c",&rad,&extra)!=1 || rad<5 || rad>120)) {
            SampUtils::AddChatMessage("Use /snowbank gap [radius 5-120 m] (default 50 m).");
            return;
        }
        Selection gapPatches;
        int bareSqm=0;
        if (!selectGapPreview(player->GetPosition(), rad, gapPatches, bareSqm)) {
            notifySnow("SnowTrails: no uncovered walkable gap found within 6 m (or too steep).");
            return;
        }
        selecting=false;
        preview=std::move(gapPatches);
        char msg[160];
        snprintf(msg,sizeof msg,"Locked gap preview | ~%d m2 | %u section(s) (radius %d m)",bareSqm,unsigned(preview.size()),rad);
        SampUtils::AddChatMessage(msg);
        SampUtils::AddChatMessage("/snowbank add 20 saves here. Use /snowbank gap [radius] to resize or /snowbank cancel to clear.");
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
        if (!removeBank(int(zones.size())-1)) {
            notifySnow("SnowTrails: could not update SnowTrails.ini.");
            return;
        }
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
                notifySnow("No new texture section at this point. Type SNOWBANK to mark a rectangle.");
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
            size_t prevCount=zones.size();
            std::vector<unsigned> addedShapes;
            for (const auto& item : surfacePatches) {
                const auto& sz = item.first;
                char entry[128];
                snprintf(entry,sizeof(entry),"%.3f,%.3f,%.2f,%.3f,%.3f,%d,%d,0,%.8f,%.8f,%u",sz.x,sz.y,sz.z,sz.rx,sz.ry,cm,sz.rectangle,sz.slopeX,sz.slopeY,sz.shape);
                if (sz.shape && surfaceRaw.find(sz.shape)==surfaceRaw.end()) {
                    surfaceRaw[sz.shape]=item.second;
                    addedShapes.push_back(sz.shape);
                }
                zones.push_back(sz);
                zoneRaw.emplace_back(entry);
                zoneBuiltinId.push_back(0);
            }
            if (!saveZonesAndSurfaces()) {
                zones.resize(prevCount);
                zoneRaw.resize(prevCount);
                zoneBuiltinId.resize(prevCount);
                for (unsigned s : addedShapes) discardUnusedSurface(s);
                SampUtils::AddChatMessage("Could not save SnowTrails.ini.");
                return;
            }
            for (size_t i=prevCount; i<zones.size(); ++i) invalidateBank(zones[i]);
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
            if (std::abs(p.z-corner.z)>maxZ || z.rx<MinSide*.5f || z.rx>MaxSide*.5f || z.ry<MinSide*.5f || z.ry>MaxSide*.5f || cm<1 || cm>120) {
                char msg[144];
                snprintf(msg,sizeof(msg),"X %.2f m, Y %.2f m (each 0.5-500), elevation %.2f m (max %.1f), depth %d cm (1-120). First corner kept.",
                         2*z.rx,2*z.ry,std::abs(p.z-corner.z),maxZ,cm);
                notifySnow(msg);
                return;
            }
            if (std::max(z.rx,z.ry)>40.f || std::abs(p.z-corner.z)>1.5f) {
                // Approximate the search height along the diagonal. Ground hits still set the mesh.
                float dx=p.x-corner.x,dy=p.y-corner.y;
                float denom=dx*dx+dy*dy;
                if (denom>.01f) {
                    float gradient=(p.z-corner.z)/denom;
                    z.slopeX=std::clamp(gradient*dx,-.65f,.65f);
                    z.slopeY=std::clamp(gradient*dy,-.65f,.65f);
                }
            }
        } else {
            if (!args || sscanf(args,"%4d %4d %4d %c",&width,&length,&cm,&extra)!=3 ||
                width<1 || width>MaxSide || length<1 || length>MaxSide || cm<1 || cm>120) {
                SampUtils::AddChatMessage("/snowbank [cm] | start | end [cm] | cancel | undo | remove | cleartracks | edit [id] | edge [id] [side] | [width m] [length m] [cm]");
                return;
            }
            z={p.x,p.y,p.z,width*.5f,length*.5f,float(cm)};
        }
        char entry[128];
        snprintf(entry,sizeof(entry),"%.3f,%.3f,%.2f,%.3f,%.3f,%d,%d,0,%.8f,%.8f,%u",z.x,z.y,z.z,z.rx,z.ry,cm,z.rectangle,z.slopeX,z.slopeY,z.shape);
        zones.push_back(z);
        zoneRaw.emplace_back(entry);
        zoneBuiltinId.push_back(0);
        if (!saveZonesAndSurfaces()) {
            zones.pop_back();
            zoneRaw.pop_back();
            zoneBuiltinId.pop_back();
            discardUnusedSurface(z.shape);
            SampUtils::AddChatMessage("Could not save SnowTrails.ini.");
            return;
        }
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
    int i=fastFloor(x), j=fastFloor(y);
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
    float roadDepth=0.f;
    float best=0;
    // Bank edges stop either side of the LV divider. Keep a shallow cap
    // only where both long strips exist, including breaks in the divider.
    bool median=haveHighway && z>4.f && x>=1817.5f && x<=2277.f && y>=841.f && y<=845.f &&
        std::abs(z-highwayHeight(int(std::round(x*2)),int(std::round(y*2)),z))<1.1f;
    float south=0,northEdge=0;
    bool haveEdge=false;
    float edge=0;
    float sRaw1=0,sDepth1=0,sLift1=0;
    float sRaw2=0,sDepth2=0,sLift2=0;
    bool hasSurfaceInside=false;
    unsigned probeSides=0;
    bool opposed=false;
    for (size_t i=0;i<n;++i) {
        const auto& area=local ? *local[i] : zones[i];
        if (area.rectangle==4) continue;
        if (area.ramp) {
            if (std::abs(x-area.x)>4.f || std::abs(y-area.y)>4.f) continue;
            const auto& d=*area.ramp;
            int i=int(std::round((x-d.x)*2)),j=int(std::round((y-d.y)*2));
            unsigned h=d.h[j][i];
            if (h && std::abs(z-(area.z+(int(h)-6000)*.001f))<.32f)
                roadDepth=std::max(roadDepth,.01f*area.depthCm);
            continue;
        }
        if (area.rectangle==3) {
            if (bestTop>0 || std::abs(x-area.x)>area.rx || std::abs(y-area.y)>area.ry) continue;
            float dx=x-area.x,dy=y-area.y;
            float t=std::clamp(dx*area.ux+dy*area.uy,-area.dx,area.dx);
            float grade=area.slopeX*area.ux+area.slopeY*area.uy;
            float tolerance=1.45f+std::min(.95f,std::abs(grade)*2.5f);
            if (std::abs(z-area.z-t*grade)>tolerance) continue;
            dx-=t*area.ux; dy-=t*area.uy;
            float r2=dx*dx+dy*dy;
            float width=area.dy;
            if (area.leftFill>0) {
                float side=dy*area.ux-dx*area.uy;
                float extra=(side>0 ? area.leftFill : area.rightFill)-width;
                width+=extra*saturate(std::abs(side)/area.dy);
            }
            if (r2>=width*width) continue;
            float f=saturate((width-std::sqrt(r2))/.85f);
            roadDepth=std::max(roadDepth,.01f*area.depthCm*f*f*(3-2*f));
            continue;
        }
        if (median && area.rectangle==1 && area.rx>100 && area.ry<3 &&
            std::abs(x-area.x)<area.rx && std::abs(area.referenceAt(x,y)-z)<5) {
            if (area.y<842 && area.y+area.ry>=841.75f) south=area.y+area.ry;
            if (area.y>844 && area.y-area.ry<=844.f) northEdge=area.y-area.ry;
        }
        float dx=(x-area.x)/area.rx, dy=(y-area.y)/area.ry;
        float r=dx*dx+dy*dy;
        float padX=area.surface ? 1.f/area.rx : 0.f, padY=area.surface ? 1.f/area.ry : 0.f;
        if (area.rectangle ? (std::abs(dx)>=1.f+padX || std::abs(dy)>=1.f+padY) : r>1.3f) continue;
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
        float depth=area.depthCm>0 ? area.depthCm*.01f : fallback;
        if (area.surface) {
            float lx=x-area.x+area.rx, ly=y-area.y+area.ry;
            float rawIn=area.surface->inset(lx,ly);
            if (rawIn>0.f) hasSurfaceInside=true;
            float nearIn=rawIn;
            if (nearIn<.75f) {
                float nb=std::max({
                    area.surface->inset(lx-.75f,ly), area.surface->inset(lx+.75f,ly),
                    area.surface->inset(lx,ly-.75f), area.surface->inset(lx,ly+.75f)
                });
                if (nb>nearIn) nearIn=nb;
            }
            if (nearIn>0.f) {
                // A narrow raster seam may fall outside both outlines. Require
                // distinct masks on opposite sides, never a lone outer edge.
                if (!hasSurfaceInside && std::abs(ref-z)<1.5f && area.liftCm==0) {
                    unsigned sides=(area.surface->inset(lx-.375f,ly)>0 ? 1u:0u) |
                                   (area.surface->inset(lx+.375f,ly)>0 ? 2u:0u) |
                                   (area.surface->inset(lx,ly-.375f)>0 ? 4u:0u) |
                                   (area.surface->inset(lx,ly+.375f)>0 ? 8u:0u);
                    if (probeSides & (((sides&5u)<<1)|((sides&10u)>>1))) opposed=true;
                    probeSides|=sides;
                }
                float aLift=area.liftCm*.01f;
                if (nearIn>sRaw1) {
                    sRaw2=sRaw1; sDepth2=sDepth1; sLift2=sLift1;
                    sRaw1=nearIn; sDepth1=depth; sLift1=aLift;
                } else if (nearIn>sRaw2) {
                    sRaw2=nearIn; sDepth2=depth; sLift2=aLift;
                }
            }
            if (std::abs(dx)>=1.f || std::abs(dy)>=1.f) continue;
            inset=rawIn-.5f;
            if (inset<=0) continue;
        }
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
    // Bridge touching Surface zone seams (e.g. adjacent road + shoulder textures)
    // where both polygons shrink inward by 0.5 m and would otherwise carve a bare V-trench.
    if ((hasSurfaceInside || opposed) && sRaw1>0.f && sRaw2>0.f) {
        float seamDepth=std::min(sDepth1,sDepth2);
        float seamLip=std::min(2.f,.42f+seamDepth);
        float overlap=saturate(std::min(sRaw1,sRaw2)/.08f);
        float seamOff=std::min(0.f,edge-.16f)*(1.f-overlap);
        float seamIn=sRaw1+sRaw2-.5f*(1.f-overlap);
        if (seamIn>0.f) {
            float sf=saturate((seamIn+seamOff*(1.f-saturate(seamIn/seamLip)))/seamLip);
            float ss=sf*sf*(3.f-2.f*sf);
            float sRaw=seamDepth*ss*(.58f+.42f*ss);
            float sLift=std::min(sLift1,sLift2);
            float sTop=sRaw+sLift;
            if (sRaw>0.f && sTop>bestTop) {
                bestTop=sTop;
                best=sRaw;
                if (lift) *lift=sLift;
                if (coverage) *coverage=sRaw*std::max(1.f,.04f/seamDepth);
            }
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
    if (haveFarm && x> -608 && x< -232 && y> -1536 && y< -1272) {
        float edgeDist=std::min({x+608.f,-232.f-x,y+1536.f,-1272.f-y});
        float f=edgeDist>=18.f ? 1.f : saturate(edgeDist/(13.f+5.f*powder(x*.048f,y*.048f)));
        float fill=.70f*f*f*(3.f-2.f*f);
        if (fill>bestTop && fill>roadDepth && std::abs(z-farmHeight(int(std::round(x*2)),int(std::round(y*2))))<1.6f) {
            if (lift) *lift=0;
            if (coverage) *coverage=fill;
            return fill;
        }
    }
    if (bestTop<=0 && roadDepth>0) {
        if (coverage) *coverage=roadDepth;
        return roadDepth;
    }
    return best;
}

// 64 m spatial index over zones[] so streamTiles(), tileReference(), depthFor(),
// and rebuild() run in O(1) constant time even with 1,000-5,000+ zones across SA.
struct ZoneGrid {
    unsigned revision=0;
    static constexpr int Cells = 192; // 32 m cells bound the number of nearby paths
    unsigned gen = ~0u;
    size_t count = 0;
    std::vector<uint32_t> buckets[Cells * Cells];

    static int cellOf(float v) {
        return std::clamp(int(std::floor((v + 3072.f) / 32.f)), 0, Cells - 1);
    }
    void ensure() {
        unsigned g = staticGeneration.load(std::memory_order_acquire);
        if (gen == g && count == renderCount()) return;
        ++revision;
        gen = g;
        count = renderCount();
        for (auto& b : buckets) b.clear();
        for (size_t i = 0; i < renderCount(); ++i) {
            const auto& z = renderZone(i);
            float ex = z.rx * (z.rectangle ? 1.f : 1.15f) + 12.f;
            float ey = z.ry * (z.rectangle ? 1.f : 1.15f) + 12.f;
            int x0 = cellOf(z.x - ex), x1 = cellOf(z.x + ex);
            int y0 = cellOf(z.y - ey), y1 = cellOf(z.y + ey);
            for (int cy = y0; cy <= y1; ++cy)
                for (int cx = x0; cx <= x1; ++cx)
                    buckets[cy * Cells + cx].push_back(uint32_t(i));
        }
    }
    const std::vector<uint32_t>& at(float x, float y) {
        ensure();
        return buckets[cellOf(y) * Cells + cellOf(x)];
    }
} zoneGrid;

bool nearAnyZone(float px,float py,float pz) {
    for (uint32_t zi : zoneGrid.at(px,py)) {
        if (zi>=zones.size()) continue;
        const auto& z=zones[zi];
        if (std::abs(px-z.x)<z.rx*1.14f+4 && std::abs(py-z.y)<z.ry*1.14f+4 &&
            std::abs(pz-z.referenceAt(px,py))<4.5f) return true;
    }
    return false;
}

float snowDepth(float x,float y,float z,float fallback,float* lift,float* coverage) {
    const auto& bucket=zoneGrid.at(x,y);
    if (bucket.empty()) {
        if (coverage) *coverage=0;
        if (lift) *lift=0;
        return 0.f;
    }
    if (bucket.size()<=64) {
        const Zone* local[64];
        for (size_t i=0;i<bucket.size();++i) local[i]=&renderZone(bucket[i]);
        return depthFor(x,y,z,fallback,lift,coverage,local,bucket.size());
    }
    std::vector<const Zone*> local;
    local.reserve(bucket.size());
    for (uint32_t zi : bucket) local.push_back(&renderZone(zi));
    return depthFor(x,y,z,fallback,lift,coverage,local.data(),local.size());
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
        if (car && across<0) weight=std::max(weight,.62f*saturate((depth-.50f)/.04f));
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
    static constexpr int AirportX=24792,AirportY=-35746;
    bool credit,airport;
    explicit Inscription(bool second=false,bool terminal=false):credit(second),airport(terminal) {
        if (credit) {
            // Five-column glyphs sampled once into the deformation mask.

            static const unsigned char glyph[][7]={
                {17,27,21,21,17,17,17},{0,0,14,1,15,17,15},{1,1,15,17,17,17,15},
                {0,0,14,17,31,16,14},{16,16,30,17,17,17,30},{0,17,17,17,15,1,14},
                {31,4,4,4,4,4,4},{4,0,12,4,4,4,14},{2,4,8,8,8,4,2},
                {0,0,26,21,21,21,21},{0,0,14,17,17,17,14},{0,0,17,17,17,17,15},
                {0,0,22,25,16,16,16},{0,0,0,0,0,0,4},{8,4,2,2,2,4,8},
                {15,16,16,14,1,1,30},{0,0,30,17,17,17,17},{0,0,17,17,21,21,10}
            };
            auto line=[&](std::initializer_list<int> row,int top) {
                float start=64.f-4.f*float(row.size())+1.3f;
                int col=0;
                for (int letter:row) {
                    float origin=start+8.f*col++;
                    if (letter<0) continue;
                    for (int j=0;j<7;++j) for (int i=0;i<5;++i) {
                        if (!(glyph[letter][j] & (16>>i))) continue;
                        float x=origin+i*1.35f;
                        for (int a=int(x)-1;a<=int(x)+2;++a) for (int b=-1;b<=1;++b) {
                            if (a<0 || a>=129) continue;
                            auto& v=mask[top-2*j+b][a];
                            v=std::max(v,.62f*saturate(1.35f-(x-a)*(x-a)-.75f*b*b));
                        }
                    }
                }
            };
            if (airport) {
                line({15,16,10,17,-1,4,5,-1,6,7,4,7},49);
                line({9,10,2,11,12,7,13,12,10},28);
            } else {
                line({0,1,2,3,-1,4,5},49);
                line({6,7,4,7,-1,8,9,10,2,11,12,7,13,12,10,14},28);
            }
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
        x+=64-(airport?AirportX:credit?CreditX:X); y+=32-(airport?AirportY:credit?CreditY:Y);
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
    static std::vector<const Zone*> nearby;
    nearby.clear();
    if (nearby.capacity()<32) nearby.reserve(32);
    for (uint32_t zi : zoneGrid.at(tile.x+4.f,tile.y+4.f)) {
        const auto& z=renderZone(zi);
        if (std::abs(tile.x+4-z.x)<=z.rx*1.141f+5 && std::abs(tile.y+4-z.y)<=z.ry*1.141f+5)
            nearby.push_back(&z);
    }
    auto depthAt=[&](float x,float y,float z,float fallback,float* lift=nullptr,float* coverage=nullptr) {
        return depthFor(x,y,z,fallback,lift,coverage,nearby.data(),nearby.size());
    };
    bool lifted=false;
    for (const Zone* z : nearby)
        if (z->liftCm!=0) { lifted=true; break; }
    auto started=Clock::now();
    const bool wasDeformed=tile.deformed && tile.refreshed!=0;
    tile.staticMesh.reset();
    tile.gpuDirty=true;
    tile.reference=reference;
    if (tile.deformed && tile.refreshed && int(now-tile.nextChange)>=0)
        perf.maxRefillDelay=std::max(perf.maxRefillDelay,now-tile.nextChange);
    tile.cells=0;
    unsigned ageNow=now;
    tile.nextChange=ageNow+lifetime;
    tile.refillSpan=0;
    float dxFocus=tile.x+4.f-focusX,dyFocus=tile.y+4.f-focusY;
    float range2=dxFocus*dxFocus+dyFocus*dyFocus;
    tile.coarse=useCoarse(tile,range2,now);
    const Mark* blocks[6][6]{};
    const unsigned char* treadBlocks[6][6]{};
    int blockX=(tile.x>>1)-1,blockY=(tile.y>>1)-1;
    // Resolve live track pages BEFORE deciding coarse/lips eviction so tiles at 72-120 m
    // with active remote tracks keep their lip cache and refreshed state across repeat rebuilds.
    constexpr float recoveryRange=RemoteCarRange+26.f;
    if (!distantRoad && pageCount && (!tile.coarse || range2<=recoveryRange*recoveryRange)) {
        bool recover=false;
        for (int j=0;j<6;++j) for (int i=0;i<6;++i) {
            int x=blockX+i,y=blockY+j;
            auto slot=pageMap[x&511][y&511];
            while (slot && (pages[slot-1].x!=x || pages[slot-1].y!=y)) slot=pages[slot-1].next;
            if (!slot || now-pages[slot-1].written>=remoteLifetime) continue;
            blocks[j][i]=tracks[slot-1];
            treadBlocks[j][i]=treadMap[slot-1];
            recover=true;
        }
        if (recover && tile.coarse) {
            tile.coarse=false;
            if (!wasDeformed) tile.refreshed=0;
        }
    }
    if (tile.coarse || !tile.refreshed) tile.lips.reset();
    tile.revision=nextMeshRevision.fetch_add(1,std::memory_order_relaxed);
    tile.roadPreview=distantRoad;
    tile.deformed=!distantRoad;
    if (distantRoad) { tile.remoteMesh.reset(); tile.localMesh.reset(); }
    Tile::RemoteMask nextRemote, nextLocal;
    bool blockedReplay=false;
    std::bitset<256> nextRemoteCells,nextLocalCells,nextCarGrid;
    unsigned lateAge=0;
    unsigned queuedTireAge=0;
    // Remote contacts can enter a mesh while pending or within the defer/cooldown window.
    // Once present, retain them through normal refills. A static replacement
    // or eviction ends continuity even when the pressure pages still exist.
    constexpr unsigned remoteAdmissionMs=1200;
    auto hasSub8Neighbor=[](const Tile::RemoteMask& mask,int rx,int ry) {
        // When a boot upgrades a 12.5 cm (sub=4) groove to 6.25 cm (sub=8),
        // admit only odd/odd interior samples whose 4 even corners were already
        // in the mesh. Never admit an entire 0.5 m cell (which replays old tracks
        // as sharp rectangular blocks).
        if ((rx & 1) == 0 || (ry & 1) == 0) return false;
        const int x0=rx, x1=rx+2, y0=ry, y1=ry+2;
        if (x0<0 || x1>=Tile::Side || y0<0 || y1>=Tile::Side) return false;
        return mask[y0*Tile::Side+x0] || mask[y0*Tile::Side+x1] ||
               mask[y1*Tile::Side+x0] || mask[y1*Tile::Side+x1];
    };
    auto allowSample=[&](const Mark& m,int i,int j) {
        // Only carry forward local samples already present in this mesh.
        // Old pressure pages can survive a clean replacement or eviction.
        if (!m.remote()) {
            if (!m.time || now-m.time>=lifetime) return false;
            if (now-m.time<=600u) return true;
            const int rx=i-tile.x*2*Detail, ry=j-tile.y*2*Detail;
            if (tile.localMesh) {
                if ((*tile.localMesh)[(ry+1)*Tile::Side+(rx+1)]) return true;
                if (hasSub8Neighbor(*tile.localMesh,rx,ry)) return true;
            }
            blockedReplay=true;
            return false;
        }
        const unsigned age=now-m.time;
        if (!m.time || age>=remoteLifetime) return false;
        const int rx=i-tile.x*2*Detail, ry=j-tile.y*2*Detail;
        const int index=(ry+1)*Tile::Side+(rx+1);
        if (age<=remoteAdmissionMs) return true;
        if (tile.remoteMesh) {
            if ((*tile.remoteMesh)[index]) return true;
            if (hasSub8Neighbor(*tile.remoteMesh,rx,ry)) return true;
        }
        // Extend admission for contacts in this tile's pending batch (both feet and tires)
        // so off-screen deferrals never drop pieces of a live remote trail.
        if (tile.remotePending && age<=2000u && age<=(now-tile.remotePending)+250u) {
            queuedTireAge=std::max(queuedTireAge,age);
            return true;
        }
        lateAge=std::max(lateAge,age);
        return false;
    };
    tile.pathRange=!distantRoad && showPaths(tile,range2);
    tile.hasPath=false;
    if (distantRoad) {
        tile.coarse=true;
        tile.hasFringe=false;
        tile.hasTread=false;
        tile.lips.reset();
        tile.vertices.resize(81);
        tile.indices.clear();
        float warmth=snowWarmth();
        float flatLight=light*saturate(.54f+.44f*snowSunZ());
        for (int j=0;j<=8;++j) for (int i=0;i<=8;++i) {
            float x=float(tile.x+i),y=float(tile.y+j);
            float z=reference-1.f,best=1e9f;
            for (size_t n=0;n<nearby.size();++n) {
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
            if (v[k].v<.048f || v[k+1].v<.048f || v[k+9].v<.048f || v[k+10].v<.048f) tile.hasFringe=true;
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
    unsigned newest=~0u,newestRemote=~0u;
    bool clockDriven=false,shortRefill=false;
    const Stain* spots[32];
    int spotCount=0;
    for (const auto& s:stains)
        if (s.amount && ageNow-s.time<lifetime && std::abs(s.x-tile.x-4)<4.5f &&
            std::abs(s.y-tile.y-4)<4.5f && std::abs(s.z-reference)<4)
            spots[spotCount++]=&s;
    static std::vector<const Zone*> paths;
    paths.clear();
    if (paths.capacity()<16) paths.reserve(16);
    if (tile.pathRange) for (uint32_t zi : zoneGrid.at(tile.x+4.f,tile.y+4.f)) {
        const auto& z=renderZone(zi);
        if (pathCrosses(z,tile,ageNow) && std::abs(z.referenceAt(tile.x+4.f,tile.y+4.f)-reference)<4)
            paths.push_back(&z);
    }
    int pathCount=int(paths.size());
    const auto& sun=CTimeCycle::m_VectorToSun[CTimeCycle::m_CurrentStoredValue & 15];
    float direct=shaders.ready ? shaders.sun : 0.f;
    float lx=shaders.ready ? sun.x*direct : .55f;
    float ly=shaders.ready ? sun.y*direct : -.36f;
    float lz=snowSunZ();
    float warmth=snowWarmth();
    tile.vertices.clear();
    tile.indices.clear();
    auto& surfaceState=tile.mutableSurface();
    auto& tc=surfaceState.terrain;
    const bool hasSurv=tile.survey!=nullptr;
    const unsigned survCk=hasSurv ? tile.survey->checksum : 0u;
    const int survLvl=hasSurv ? tile.survey->level : 0;
    const bool terrainHit=tc.valid && tc.reference==reference &&
        tc.hasSurvey==hasSurv && tc.surveyChecksum==survCk && tc.surveyLevel==survLvl &&
        tc.zoneRev==zoneGrid.revision && tc.roadDepth==road && tc.grassDepth==grass &&
        tc.curbCm==curbBankCm;
    auto& grid=tc.grid;
    auto& solid=tc.solid;
    auto& depths=tc.depths;
    auto& ridgeLift=tc.ridgeLift;
    auto& curbTop=tc.curbTop;
    auto& curbBerm=tc.curbBerm;
    auto& curbAO=tc.curbAO;
    if (!terrainHit) {
    ++perf.terrainMisses;
    // Ignore narrow obstacles only when opposite ground samples agree.
    auto terrainAt=[&](int i,int j)->Ground {
        int x=tile.x*2+i,y=tile.y*2+j;
        if (float z=terrainHeight(x,y,reference)) return {x,y,z,road,reference,now,true};
        if (!tile.survey) return {};
        auto& s=*tile.survey;
        unsigned short v=s.h[j+2][i+2];
        return {x,y,s.level*.25f+(int(v&32767)-6000)*.001f,(v&32768)?grass:road,reference,now,v!=0,(v&32768)!=0};
    };
    std::vector<const Zone*> coverZones;
    for (size_t i=0;i<nearby.size();++i) {
        const auto& z=*nearby[i];
        if (std::abs(tile.x+4-z.x)<=z.rx+4 && std::abs(tile.y+4-z.y)<=z.ry+4 &&
            std::abs(z.referenceAt(tile.x+4.f,tile.y+4.f)-reference)<6.5f) {
            coverZones.push_back(&z);
        }
    }
    Ground gridHalo[19][19];
    bool wallRaw[19][19]{};
    for (int j=-1;j<=17;++j) for (int i=-1;i<=17;++i)
        gridHalo[j+1][i+1]=terrainAt(i,j);
    auto repairedAt=[&](int i,int j)->Ground {
        if (i>=-1 && i<=17 && j>=-1 && j<=17) return gridHalo[j+1][i+1];
        return terrainAt(i,j);
    };
    for (int j=-1;j<=17;++j) for (int i=-1;i<=17;++i) {
        auto& center=gridHalo[j+1][i+1];
        int wx=tile.x*2+i, wy=tile.y*2+j;
        if (highwayHeight(wx,wy,reference)) continue;
        Ground left=terrainAt(i-1,j), right=terrainAt(i+1,j);
        Ground front=terrainAt(i,j-1), back=terrainAt(i,j+1);
        if (left.valid && right.valid && front.valid && back.valid) {
            float low=std::min({left.z,right.z,front.z,back.z});
            float high=std::max({left.z,right.z,front.z,back.z});
            float limit=center.valid ? .15f : .35f;
            if (high-low<=limit && (!center.valid || center.z>=high+.38f)) {
                center=left;
                center.x=wx; center.y=wy;
                center.z=(left.z+right.z+front.z+back.z)*.25f;
                continue;
            }
            // Repair isolated single-sample downward pinhole leaks (e.g. a ray slipping
            // through a median/lamp seam down to the ground plane underneath).
            if (center.valid && high-low<=.85f && center.z<=low-.65f) {
                bool fbAxis=std::abs(front.z-back.z)<=std::abs(left.z-right.z);
                center=fbAxis ? front : left;
                center.x=wx; center.y=wy;
                center.z=fbAxis ? (front.z+back.z)*.5f : (left.z+right.z)*.5f;
                continue;
            }
        }
        // Bridge a missing vertical curb-face sample when opposite road/ground sides agree.
        if (!center.valid) {
            if (left.valid && right.valid && std::abs(left.z-right.z)<=.35f) {
                center=left; center.x=wx; center.y=wy; center.z=(left.z+right.z)*.5f;
            } else if (front.valid && back.valid && std::abs(front.z-back.z)<=.35f) {
                center=front; center.x=wx; center.y=wy; center.z=(front.z+back.z)*.5f;
            }
        }
    }
    Ground rawHalo[19][19];
    std::memcpy(rawHalo,gridHalo,sizeof(gridHalo));
    auto rawSample=[&](int i,int j)->Ground {
        if (i>=-1 && i<=17 && j>=-1 && j<=17) return rawHalo[j+1][i+1];
        return terrainAt(i,j);
    };
    (void)repairedAt;
    for (int j=-1;j<=17;++j) for (int i=-1;i<=17;++i) {
        auto& center=gridHalo[j+1][i+1];
        if (!center.valid) continue;
        int wx=tile.x*2+i, wy=tile.y*2+j;
        if (highwayHeight(wx,wy,reference)) continue;
        // Tuck the 1-cell outer rim of vertical walls/hedges/parapets (85-230 cm above adjacent ground)
        // down to ground level so the snow sheet slides cleanly into the wall face and the GPU Z-buffer
        // clips diagonal/curved edges smoothly with zero 0.5 m stair steps.
        // Only wide upper snow-covered terraces (>= 2 cells thick behind the edge) are protected;
        // thin 0.5-1.0 m parapet/retaining walls always tuck even under sloped road zone planes.
        float cLo=1e9f, cHi=-1e9f, cSum=0.f; int cCnt=0; Ground cRef{};
        float aLo=1e9f, aHi=-1e9f, aSum=0.f; int aCnt=0; Ground aRef{};
        bool thinWall=false;
        for (int dj=-1;dj<=1;++dj) for (int di=-1;di<=1;++di) {
            if (!di && !dj) continue;
            Ground nb=rawSample(i+di,j+dj);
            if (!nb.valid) continue;
            if (std::abs(center.z-nb.z)>=.85f) wallRaw[j+1][i+1]=true;
            float drop=center.z-nb.z;
            if (drop<.85f || drop>2.30f) continue;
            aLo=std::min(aLo,nb.z); aHi=std::max(aHi,nb.z); aSum+=nb.z; ++aCnt; aRef=nb;
            if (!di || !dj) {
                cLo=std::min(cLo,nb.z); cHi=std::max(cHi,nb.z); cSum+=nb.z; ++cCnt; cRef=nb;
            }
            int b1i=i-di, b1j=j-dj, b2i=i-di*2, b2j=j-dj*2;
            bool hasBack1=(b1i>=-2 && b1i<=18 && b1j>=-2 && b1j<=18);
            bool hasBack2=(b2i>=-2 && b2i<=18 && b2j>=-2 && b2j<=18);
            if (hasBack1) {
                Ground back1=rawSample(b1i,b1j);
                if (!back1.valid || std::abs(back1.z-center.z)>.45f) thinWall=true;
            }
            if (!thinWall && hasBack2) {
                Ground back2=rawSample(b2i,b2j);
                if (!back2.valid || std::abs(back2.z-center.z)>.45f) thinWall=true;
            }
        }
        if (cCnt==0 && aCnt==0) continue;
        bool upperTerrace=false;
        if (!thinWall) {
            float vx=wx*.5f, vy=wy*.5f;
            for (const Zone* sz : coverZones) {
                if (std::abs(vx-sz->x)<=sz->rx+1.f && std::abs(vy-sz->y)<=sz->ry+1.f) {
                    if (std::abs(sz->referenceAt(vx,vy)-(center.z+1.f))<.75f) { upperTerrace=true; break; }
                }
            }
        }
        if (!upperTerrace) {
            if (cCnt>0 && cHi-cLo<=.45f) {
                center=cRef; center.x=wx; center.y=wy; center.z=cSum/float(cCnt);
            } else if (aCnt>0 && aHi-aLo<=.45f) {
                center=aRef; center.x=wx; center.y=wy; center.z=aSum/float(aCnt);
            }
        }
    }
    for (int j=0;j<=16;++j) for (int i=0;i<=16;++i) grid[j][i]=gridHalo[j+1][i+1];
    // Include a one-cell halo so a continuous bank has no walls at tile seams.
    auto neighbour=[&](int i,int j)->Ground {
        if (i>=-1 && i<=17 && j>=-1 && j<=17) return gridHalo[j+1][i+1];
        return terrainAt(i,j);
    };
    memset(solid,0,sizeof solid);
    for (int y=-1;y<=16;++y) for (int x=-1;x<=16;++x) {
        auto a=neighbour(x,y), b=neighbour(x+1,y);
        auto c=neighbour(x,y+1), d=neighbour(x+1,y+1);
        if (!a.valid || !b.valid || !c.valid || !d.valid) {
            continue;
        }
        float top=std::max({a.z,b.z,c.z,d.z});
        float bottom=std::min({a.z,b.z,c.z,d.z});
        if (farmTile(tile.x,tile.y)) {
            solid[y+1][x+1]=top-bottom<=1.45f;
            continue;
        }
        // The LV median rises ~57 cm per half metre. Collision-only samples
        // cannot distinguish this continuous concrete slope from a wall.
        if (highwayHeight(a.x,a.y,reference) && highwayHeight(b.x,b.y,reference) &&
            highwayHeight(c.x,c.y,reference) && highwayHeight(d.x,d.y,reference)) {
            solid[y+1][x+1]=top-bottom<=1.05f;
            continue;
        }
        // Let any covering hillside or higher bank raise cellRef on its own footprint
        // without pulling cellRef below an adjacent flat road.
        float cellX=tile.x+(x+.5f)*.5f, cellY=tile.y+(y+.5f)*.5f;
        float cellRef=reference;
        bool onSlope=(a.soft || b.soft || c.soft || d.soft);
        for (const Zone* sz : coverZones) {
            if (std::abs(cellX-sz->x)<=sz->rx+.5f && std::abs(cellY-sz->y)<=sz->ry+.5f) {
                bool inside=true;
                if (sz->surface) {
                    float lx=cellX-sz->x+sz->rx, ly=cellY-sz->y+sz->ry;
                    inside = sz->surface->inset(lx,ly)>0.f ||
                             sz->surface->inset(lx-.25f,ly-.25f)>0.f ||
                             sz->surface->inset(lx+.25f,ly+.25f)>0.f;
                }
                if (inside) {
                    if (std::abs(sz->slopeX)>.10f || std::abs(sz->slopeY)>.10f) onSlope=true;
                    float sRef=sz->referenceAt(cellX,cellY);
                    if (sRef>cellRef && sRef-reference<=6.5f) cellRef=sRef;
                }
            }
        }
        bool terrain=top<cellRef-.18f;
        // Allow sloped concrete median/barrier peaks whose base sits on the road below cellRef.
        if (!terrain && top<cellRef+.50f && top-bottom<=.92f && bottom<cellRef-.35f) terrain=true;
        // A verified, continuous slope can rise above the diagonal search plane.
        // The split carriageway rises across the median, above the search plane.
        if (!terrain && bridgeSample(a.x,a.y) && bridgeSample(d.x,d.y) &&
            terrainHeight(a.x,a.y,reference) && terrainHeight(b.x,b.y,reference) &&
            terrainHeight(c.x,c.y,reference) && terrainHeight(d.x,d.y,reference)) terrain=true;
        if (!terrain && haveEast && a.x>=4026 && d.x<4057 && a.y>=1727 && d.y<1927 &&
            top-bottom<.25f && terrainHeight(a.x,a.y,reference) && terrainHeight(b.x,b.y,reference) &&
            terrainHeight(c.x,c.y,reference) && terrainHeight(d.x,d.y,reference)) terrain=true;
        if (!terrain && top<cellRef+1.45f && top-bottom<.30f) {
            auto l=neighbour(x-1,y),r=neighbour(x+2,y);
            auto n=neighbour(x,y+2),s=neighbour(x,y-1);
            bool cont=(l.valid && r.valid && std::abs(l.z-a.z)<.28f && std::abs(r.z-b.z)<.28f) ||
                      (n.valid && s.valid && std::abs(n.z-c.z)<.28f && std::abs(s.z-a.z)<.28f);
            if (cont) {
                bool elevated=false;
                for (int dd=-3; dd<=3 && !elevated; ++dd) {
                    if (x+dd>=-2 && x+dd<=18 && y>=-2 && y<=18) {
                        Ground nb=terrainAt(x+dd,y);
                        if (nb.valid && top-nb.z>=.75f) elevated=true;
                    }
                    if (!elevated && x>=-2 && x<=18 && y+dd>=-2 && y+dd<=18) {
                        Ground nb=terrainAt(x,y+dd);
                        if (nb.valid && top-nb.z>=.75f) elevated=true;
                    }
                }
                if (!elevated) terrain=true;
            }
        }
        bool wallCap=false;
        if (terrain && !onSlope && top-bottom<.25f) {
            auto l=neighbour(x-1,y), r=neighbour(x+2,y);
            auto n=neighbour(x,y+2), s=neighbour(x,y-1);
            wallCap=((l.valid && r.valid && a.z-l.z>.85f && b.z-r.z>.85f) ||
                     (n.valid && s.valid && c.z-n.z>.85f && a.z-s.z>.85f));
        }
        solid[y+1][x+1]=top-bottom<=(onSlope ? 1.05f : .92f) && terrain && !wallCap;
    }
    memset(depths,0,sizeof depths);
    memset(ridgeLift,0,sizeof ridgeLift);
    memset(curbTop,0,sizeof curbTop);
    memset(curbBerm,0,sizeof curbBerm);
    memset(curbAO,0,sizeof curbAO);
    for (int j=0;j<=16;++j) for (int i=0;i<=16;++i) {
        const auto& g=grid[j][i];
        if (g.valid) {
            depths[j][i]=depthAt(tile.x+i*.5f,tile.y+j*.5f,g.z,g.depth);
            curbTop[j][i]=g.z;
            float lo=g.z, hi=g.z;
            for (int dj=-1;dj<=1;++dj) for (int di=-1;di<=1;++di) {
                if (!di && !dj) continue;
                Ground nb=neighbour(i+di,j+dj);
                if (!nb.valid) continue;
                lo=std::min(lo,nb.z); hi=std::max(hi,nb.z);
                float step=nb.z-g.z;
                if (step>=.08f && step<=.42f && nb.z>curbTop[j][i]) curbTop[j][i]=nb.z;
            }
            if (!g.soft && !farmHeight(g.x,g.y) && !wallRaw[j+1][i+1] && hi-lo>.22f && hi-lo<1.35f)
                ridgeLift[j][i]=std::clamp((hi-lo-.22f)*.45f, 0.f, .32f);
        }
    }
    if (curbBankCm>0 && !farmTile(tile.x,tile.y)) {
        const float maxH=curbBankCm*.01f;
        bool edgeUp[19][19]{};
        bool edgeLo[19][19]{};
        for (int j=-1;j<=17;++j) for (int i=-1;i<=17;++i) {
            Ground g=neighbour(i,j);
            if (!g.valid || g.soft) continue;
            bool hasDrop=false, hasRise=false;
            for (int dj=-1;dj<=1;++dj) for (int di=-1;di<=1;++di) {
                if (!di && !dj) continue;
                Ground nb=neighbour(i+di,j+dj);
                if (!nb.valid) continue;
                float s=nb.z-g.z;
                if (s<=-.08f && s>=-.42f) hasDrop=true;
                else if (s>=.08f && s<=.42f) hasRise=true;
            }
            edgeUp[j+1][i+1]=hasDrop && !hasRise;
            edgeLo[j+1][i+1]=hasRise;
            if (i>=0 && i<=16 && j>=0 && j<=16 && hasRise)
                curbAO[j][i]=hasDrop ? curbShadow(neighbour,i,j,g.z) : 1.f;
        }
        for (int j=-1;j<=17;++j) for (int i=-1;i<=17;++i) {
            Ground g=neighbour(i,j);
            if (!g.valid || g.soft) continue;
            // Blend diagonal curb steps across the half-metre lattice.
            float w=0.f;
            for (int dj=-1;dj<=1;++dj) for (int di=-1;di<=1;++di) {
                int ni=i+di+1, nj=j+dj+1;
                if (ni>=0 && ni<19 && nj>=0 && nj<19 && edgeUp[nj][ni])
                    w+=(!di && !dj) ? .48f : (!di || !dj) ? .22f : .09f;
            }
            w=std::min(w,1.f);
            if (edgeLo[j+1][i+1]) w*=.47f;
            if (w<=0.f) continue;
            float wx=tile.x+i*.5f, wy=tile.y+j*.5f;
            float d=(i>=0 && i<=16 && j>=0 && j<=16) ? depths[j][i] : depthAt(wx,wy,g.z,g.depth);
            if (d<=.02f) continue;
            float drift=.57f+.43f*saturate(.57f+.62f*powder(wx*.31f+8.2f,wy*.31f)+.34f*powder(wx*1.37f,wy*1.37f-2.1f));
            curbBerm[j+1][i+1]=w*drift*maxH*saturate(d/.14f);
        }
    }
    surfaceState.banks.capture(ridgeLift,curbBerm,depths);
    tc.valid=true;
    tc.reference=reference;
    tc.hasSurvey=hasSurv;
    tc.surveyChecksum=survCk;
    tc.surveyLevel=survLvl;
    tc.zoneRev=zoneGrid.revision;
    tc.roadDepth=road;
    tc.grassDepth=grass;
    tc.curbCm=curbBankCm;
    }
    struct Patch { int start,sub; bool edge; };
    bool scratchReady=false;
    const auto recIdx=recTrackSnap;
    const RecTileSlice* recorded=recIdx ? recIdx->forTile(tile.x,tile.y) : nullptr;
    const bool recChanged=(!terrainHit || tc.recSnapPtr!=recIdx.get());
    if (recChanged) {
        tc.recSnapPtr=recIdx.get();
        tc.hasAnyRec=false;
        memset(tc.recCell,0,sizeof(tc.recCell));
        tc.recGrid.reset();
        if (recorded) {
            RecTileSlice cellSlices[16][16]{};
            bool needNode[65][65]{};
            for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
                if (!solid[y+1][x+1]) continue;
                bool touched=false;
                cellSlices[y][x]=recIdx->cellSlice(*recorded,(tile.x*2+x)*.5f,(tile.y*2+y)*.5f,reference,touched);
                if (touched) {
                    tc.recCell[y][x]=true;
                    tc.hasAnyRec=true;
                    for (int jj=0;jj<=4;++jj) for (int ii=0;ii<=4;++ii)
                        needNode[y*4+jj][x*4+ii]=true;
                }
            }
            if (tc.hasAnyRec) {
                tc.recGrid=std::make_unique<Tile::TerrainCache::RecGrid>();
                auto* rg=tc.recGrid.get();
                const int baseWx=tile.x*2*Detail, baseWy=tile.y*2*Detail;
                bool needH[65][66]{}, needV[66][65]{};
                for (int ny=0;ny<=64;++ny) for (int nx=0;nx<=64;++nx) {
                    if (!needNode[ny][nx]) continue;
                    needH[ny][nx]=true; needH[ny][nx+1]=true;
                    needV[ny][nx]=true; needV[ny+1][nx]=true;
                }
                auto sampleCellZDepth=[&](int wx,int wy,float& outZ,float& outTD,const RecTileSlice*& outSl) {
                    int rx=std::clamp(wx-baseWx,0,128), ry=std::clamp(wy-baseWy,0,128);
                    int cy=std::min(15,ry>>3), cx=std::min(15,rx>>3);
                    if (!solid[cy+1][cx+1]) {
                        if (cx>0 && solid[cy+1][cx]) { --cx; rx=cx*8+8; }
                        else if (cx<15 && solid[cy+1][cx+2]) { ++cx; rx=cx*8; }
                        else if (cy>0 && solid[cy][cx+1]) { --cy; ry=cy*8+8; }
                        else if (cy<15 && solid[cy+2][cx+1]) { ++cy; ry=cy*8; }
                    }
                    outSl=cellSlices[cy][cx].count ? &cellSlices[cy][cx] : recorded;
                    float u=float(rx-cx*8)*.125f, v=float(ry-cy*8)*.125f;
                    const auto& a=grid[cy][cx]; const auto& b=grid[cy][cx+1];
                    const auto& c=grid[cy+1][cx]; const auto& d=grid[cy+1][cx+1];
                    outZ=blend(blend(a.z,b.z,u),blend(c.z,d.z,u),v);
                    float fa=depths[cy][cx],fb=depths[cy][cx+1],fc=depths[cy+1][cx],fd=depths[cy+1][cx+1];
                    float depth=blend(blend(fa,fb,u),blend(fc,fd,u),v);
                    float rLift=blend(blend(ridgeLift[cy][cx],ridgeLift[cy][cx+1],u),blend(ridgeLift[cy+1][cx],ridgeLift[cy+1][cx+1],u),v)*saturate(depth/.12f);
                    float bermH=curbBankCm>0 ? blend(blend(curbBerm[cy+1][cx+1],curbBerm[cy+1][cx+2],u),blend(curbBerm[cy+2][cx+1],curbBerm[cy+2][cx+2],u),v) : 0.f;
                    outTD=depth+rLift+bermH;
                };
                for (int ny=0;ny<=64;++ny) for (int nx=0;nx<=64;++nx) {
                    if (!needNode[ny][nx]) continue;
                    int wx=baseWx+nx*2, wy=baseWy+ny*2;
                    float z, td; const RecTileSlice* sl;
                    sampleCellZDepth(wx,wy,z,td,sl);
                    unsigned char tcCode=0;
                    int idx=ny*65+nx;
                    rg->p[idx]=recIdx->pressureAt(*sl,wx*Pitch,wy*Pitch,z,td,&tcCode);
                    rg->tread[idx]=tcCode;
                }
                for (int ny=0;ny<=64;++ny) for (int nx=0;nx<=65;++nx) {
                    if (!needH[ny][nx]) continue;
                    int wx=baseWx+nx*2-1, wy=baseWy+ny*2;
                    float z, td; const RecTileSlice* sl;
                    sampleCellZDepth(wx,wy,z,td,sl);
                    rg->pH[ny*66+nx]=recIdx->pressureAt(*sl,wx*Pitch,wy*Pitch,z,td);
                }
                for (int ny=0;ny<=65;++ny) for (int nx=0;nx<=64;++nx) {
                    if (!needV[ny][nx]) continue;
                    int wx=baseWx+nx*2, wy=baseWy+ny*2-1;
                    float z, td; const RecTileSlice* sl;
                    sampleCellZDepth(wx,wy,z,td,sl);
                    rg->pV[ny*65+nx]=recIdx->pressureAt(*sl,wx*Pitch,wy*Pitch,z,td);
                }
            }
        }
    }
    if (!terrainHit || !tc.varValid || tc.varMatchProper!=matchProperSnow) {
        if (!tc.varGrid) tc.varGrid=std::make_unique<float[]>(65*65);
        const float margMul=matchProperSnow?.025f:.035f;
        const int baseWx=tile.x*2*Detail, baseWy=tile.y*2*Detail;
        for (int ny=0;ny<=64;++ny) {
            int cy=std::min(15,ny>>2);
            float v=float(ny-cy*4)*.25f;
            float py=(baseWy+ny*2)*Pitch;
            for (int nx=0;nx<=64;++nx) {
                int cx=std::min(15,nx>>2);
                float u=float(nx-cx*4)*.25f;
                float px=(baseWx+nx*2)*Pitch;
                float depth=blend(blend(depths[cy][cx],depths[cy][cx+1],u),blend(depths[cy+1][cx],depths[cy+1][cx+1],u),v);
                float margin=saturate(1.f-depth/.16f);
                float variation=.018f*powder(px*.76f,py*.76f)+(.012f+.032f*margin)*powder(px*3.1f,py*3.1f);
                tc.varGrid[ny*65+nx]=variation-margMul*margin;
            }
        }
        tc.varValid=true;
        tc.varMatchProper=matchProperSnow;
    }
    tile.hasFringe=false;
    tile.hasTread=false;
    const bool gpuLit=gpuSnowLit();
    const auto* prevCache=surfaceState.cellCache.get();
    const bool canReuseTile=
        wasDeformed && terrainHit && !recChanged && gpuLit && !tile.coarse && span!=0 &&
        !spotCount && !pathCount &&
        prevCache && prevCache->valid &&
        prevCache->lifted==lifted &&
        prevCache->matchProper==matchProperSnow &&
        prevCache->tireTreadFlag==tireTread &&
        prevCache->shadersReady==shaders.ready &&
        prevCache->lifetimeMs==lifetime &&
        prevCache->remoteLifetimeMs==remoteLifetime;
    if (canReuseTile && tile.vertices.capacity()<prevCache->prevVerts.size())
        tile.vertices.reserve(prevCache->prevVerts.size());
    // Seam-safety pre-pass: whenever any cell must rebuild (dirty, crossing half-life,
    // marked-state change, or missing live mask), also force its 4 orthogonal neighbors
    // to rebuild so shared cell edges never separate and tear open holes to the ground.
    bool cellBlocked[16][16]{};
    if (canReuseTile) {
        bool ownRebuild[16][16]{};
        for (int py=0;py<16;++py) for (int px=0;px<16;++px) {
            if (!solid[py+1][px+1]) continue;
            if (surfaceState.isCellDirty(px,py)) { ownRebuild[py][px]=true; continue; }
            const auto& slot=prevCache->cells[py][px];
            const unsigned c=surfaceState.lastContact[py][px];
            const unsigned cLife=tile.remoteMesh && tile.remoteCells[py*16+px] ? remoteLifetime : lifetime;
            const bool cMarked=!tile.coarse && c && (ageNow-c)<cLife;
            if (!(slot.flags & Tile::CellSlot::F_Reusable) ||
                ((slot.flags & Tile::CellSlot::F_Marked)!=0)!=cMarked) {
                ownRebuild[py][px]=true;
                continue;
            }
            if (slot.flags & Tile::CellSlot::F_HasLive) {
                const bool hasMasks=(!(slot.flags & Tile::CellSlot::F_HasLocal) || tile.localMesh!=nullptr) &&
                                    (!(slot.flags & Tile::CellSlot::F_HasRemote) || tile.remoteMesh!=nullptr);
                const unsigned guard=(slot.flags & Tile::CellSlot::F_HasUntimed) ? span : 0u;
                const bool localOk=!(slot.flags & Tile::CellSlot::F_HasLocal) ||
                    (now-slot.minLocalTime+guard<lifetime/2);
                const bool remoteOk=!(slot.flags & Tile::CellSlot::F_HasRemote) ||
                    (now-slot.minRemoteTime+guard<remoteLifetime/2);
                if (!hasMasks || int(now-slot.builtAt)<0 || !localOk || !remoteOk)
                    ownRebuild[py][px]=true;
            }
        }
        for (int py=0;py<16;++py) for (int px=0;px<16;++px) {
            if (!ownRebuild[py][px]) continue;
            cellBlocked[py][px]=true;
            if (px>0)  cellBlocked[py][px-1]=true;
            if (px<15) cellBlocked[py][px+1]=true;
            if (py>0)  cellBlocked[py-1][px]=true;
            if (py<15) cellBlocked[py+1][px]=true;
        }
    }
    Tile::CellSlot nextSlots[16][16]{};
    bool preserve[16][16]{};
    Patch patches[16][16]{};
    int sub1Count=0;
    for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
        int gx=tile.x*2+x, gy=tile.y*2+y;
        auto& a=grid[y][x];
        auto& b=grid[y][x+1];
        auto& c=grid[y+1][x];
        auto& d=grid[y+1][x+1];
        if (!solid[y+1][x+1]) continue;
        unsigned& contact=surfaceState.lastContact[y][x];
        // Tile meshes can be evicted while their tracks are still alive.
        if (!tile.coarse && !tile.refreshed && (!contact || now-contact>=lifetime) && pageCount) {
            contact=0;
            int bx=(gx>>2)-blockX,by=(gy>>2)-blockY;
            bool occupied=blocks[by][bx] || ((gx&3)==3 && blocks[by][bx+1]) ||
                ((gy&3)==3 && blocks[by+1][bx]) ||
                ((gx&3)==3 && (gy&3)==3 && blocks[by+1][bx+1]);
            if (occupied) for (int j=0;j<=Detail;++j) for (int i=0;i<=Detail;++i) {
                int wx=gx*Detail+i,wy=gy*Detail+j;
                const auto* block=blocks[(wy>>5)-blockY][(wx>>5)-blockX];
                if (!block) continue;
                const auto& m=block[(wy&31)*32+(wx&31)];
                if (!m.time || now-m.time>=lifetime || !allowSample(m,wx,wy)) continue;
                if (m.foot()) surfaceState.lastFoot[y][x]=m.time;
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
        bool foot=marked && surfaceState.lastFoot[y][x] && ageNow-surfaceState.lastFoot[y][x]<cellLife;
        // A boot dirties a wider area than the sole. Resampling an existing
        // car groove at double resolution changes interpolated tread width
        // even beside the boot. Keep that cell's original wheel lattice.
        const int cellId=y*16+x;
        const bool keepCarGrid=wasDeformed && tireTread && surfaceState.carGrid[cellId];
        int sub=foot && !keepCarGrid ? Detail : (marked ? 4 : 1);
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
        if (std::abs(gx*Detail+4-Inscription::AirportX)<58 &&
            std::abs(gy*Detail+4-Inscription::AirportY)<26 && std::abs(a.z-12.55f)<1.f) {
            static const Inscription terminal(true,true);
            writing=&terminal;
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
        const bool recordedDetail=tc.recCell[y][x];
        if (recordedDetail) sub=std::max(sub,4);
        if (curbBerm[y+1][x+1]+curbBerm[y+1][x+2]+curbBerm[y+2][x+1]+curbBerm[y+2][x+2]>.01f)
            // Smooth bank interiors are bilinear. Keep full detail at coverage
            // changes, lifted surfaces, tile borders and on stamped tracks.
            sub=std::max(sub,(edge || lifted) ? 4 : 2);
        // Adjacent tiles rebuild independently. Keep their deformed borders at a
        // common resolution even when their distance or track ages differ.
        if (sub>1 && (x==0 || x==15 || y==0 || y==15)) sub=std::max(sub,4);
        if (sub==1) ++sub1Count;
        const bool useRecGrid=recordedDetail && tc.recGrid && !edge && !lifted && sub==4;
        const bool useRecPure=useRecGrid && !marked && !cellPathCount && !writing;
        int side=sub+1;
        int start=int(tile.vertices.size());
        patches[y][x]={start,sub,edge};
        tile.vertices.resize(start+side*side);
        bool canReuseCell=false;
        bool reuseIsB=false;
        if (canReuseTile && !cellBlocked[y][x] && !surfaceState.isCellDirty(x,y) && !writing && !spotMask && !cellPathCount) {
            const auto& slot=prevCache->cells[y][x];
            if ((slot.flags & Tile::CellSlot::F_Reusable) &&
                slot.sub==sub &&
                ((slot.flags & Tile::CellSlot::F_Marked)!=0)==marked &&
                slot.start+side*side<=int(prevCache->prevVerts.size())) {
                if (!(slot.flags & Tile::CellSlot::F_HasLive)) {
                    canReuseCell=true;
                } else if (int(now-slot.builtAt)>=0) {
                    const bool hasMasks=(!(slot.flags & Tile::CellSlot::F_HasLocal) || tile.localMesh!=nullptr) &&
                                        (!(slot.flags & Tile::CellSlot::F_HasRemote) || tile.remoteMesh!=nullptr);
                    const unsigned guard=(slot.flags & Tile::CellSlot::F_HasUntimed) ? span : 0u;
                    const bool localOk=!(slot.flags & Tile::CellSlot::F_HasLocal) ||
                        (now-slot.minLocalTime+guard<lifetime/2);
                    const bool remoteOk=!(slot.flags & Tile::CellSlot::F_HasRemote) ||
                        (now-slot.minRemoteTime+guard<remoteLifetime/2);
                    if (hasMasks && localOk && remoteOk) { canReuseCell=true; reuseIsB=true; }
                }
            }
        }
        if (canReuseCell) {
            nextCarGrid[cellId]=surfaceState.carGrid[cellId];
            if (reuseIsB) ++perf.cellReuseB; else ++perf.cellReuseA;
            const auto& slot=prevCache->cells[y][x];
            const int vertCount=side*side;
            auto* dst=&tile.vertices[start];
            std::memcpy(dst,&prevCache->prevVerts[slot.start],size_t(vertCount)*sizeof(RwIm3DVertex));
            auto& ns=nextSlots[y][x];
            ns=slot;
            ns.start=start;
            if (slot.flags & Tile::CellSlot::F_HasFringe) tile.hasFringe=true;
            if (slot.flags & Tile::CellSlot::F_HasTread) tile.hasTread=true;
            if (slot.flags & Tile::CellSlot::F_Preserve) preserve[y][x]=true;
            if (slot.flags & Tile::CellSlot::F_HasLive) {
                if (slot.flags & Tile::CellSlot::F_HasClock) {
                    clockDriven=true;
                    tile.refillSpan=span;
                    const int wantLocal=int(512.f*float(now-slot.builtAt)/float(lifetime));
                    const int wantRemote=int(512.f*float(now-slot.builtAt)/float(remoteLifetime));
                    const int stepLocal=wantLocal-int(slot.appliedLocalDelta);
                    const int stepRemote=wantRemote-int(slot.appliedRemoteDelta);
                    if (stepLocal!=0 || stepRemote!=0) {
                        for (int k=0;k<vertCount;++k) {
                            if (dst[k].u<=-2048.f) {
                                const int packed=int(-dst[k].u)-2048;
                                const int step=(packed>=512) ? stepRemote : stepLocal;
                                if (step) {
                                    const int curAge=packed & 511;
                                    const int newAge=std::min(511,curAge+step);
                                    dst[k].u-=float(newAge-curAge);
                                }
                            }
                        }
                        ns.appliedLocalDelta=uint16_t(wantLocal);
                        ns.appliedRemoteDelta=uint16_t(wantRemote);
                    }
                }
                if (slot.flags & Tile::CellSlot::F_HasLocal) {
                    oldest=std::max(oldest,now-slot.minLocalTime);
                    if (slot.maxLocalTime) newest=std::min(newest,now-slot.maxLocalTime);
                    nextLocalCells[y*16+x]=true;
                    if (tile.localMesh) {
                        const auto& srcMask=*tile.localMesh;
                        for (int ry=y*8;ry<=y*8+10;++ry) {
                            const int row=ry*Tile::Side+x*8;
                            for (int dx=0;dx<=10;++dx)
                                if (srcMask.test(row+dx)) nextLocal.set(row+dx);
                        }
                    }
                }
                if (slot.flags & Tile::CellSlot::F_HasRemote) {
                    oldestRemote=std::max(oldestRemote,now-slot.minRemoteTime);
                    if (slot.maxRemoteTime) newestRemote=std::min(newestRemote,now-slot.maxRemoteTime);
                    nextRemoteCells[y*16+x]=true;
                    if (tile.remoteMesh) {
                        const auto& srcMask=*tile.remoteMesh;
                        for (int ry=y*8;ry<=y*8+10;++ry) {
                            const int row=ry*Tile::Side+x*8;
                            for (int dx=0;dx<=10;++dx)
                                if (srcMask.test(row+dx)) nextRemote.set(row+dx);
                        }
                    }
                }
            }
        } else {
        ++perf.cellRebuilt;
        RecTileSlice recSlice{};
        if (recordedDetail && !useRecGrid && recorded) {
            bool dummy=false;
            recSlice=recIdx->cellSlice(*recorded,gx*.5f,gy*.5f,reference,dummy);
        }
        bool cellHasLocal=false,cellHasRemote=false,cellHasLive=false;
        bool cellHasClock=false,cellHasShort=false,cellHasUntimed=false;
        bool cellHasFringe=false,cellHasTread=false,cellHasCar=false;
        unsigned cellOldLocal=0,cellOldRemote=0,cellNewLocal=~0u,cellNewRemote=~0u;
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
                static Tile::LipSample scratch[4096];
                if (tile.coarse && !scratchReady) {
                    scratchReady=true;
                    std::fill_n(scratch,4096,Tile::LipSample{});
                }
                if (!tile.coarse && !tile.lips) tile.lips=std::make_unique<Tile::LipSample[]>(4096);
                constexpr int span=16*Detail;
                int key=1+(wy-tile.y*2*Detail)*(span+1)+(wx-tile.x*2*Detail);
                lip=&(tile.coarse?scratch:tile.lips.get())[(unsigned(key)*2654435761u)>>20];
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
            float rLift=blend(blend(ridgeLift[y][x],ridgeLift[y][x+1],u),blend(ridgeLift[y+1][x],ridgeLift[y+1][x+1],u),v)*saturate(depth/.12f);
            float bermH=0.f;
            if (curbBankCm>0)
                bermH=blend(blend(curbBerm[y+1][x+1],curbBerm[y+1][x+2],u),blend(curbBerm[y+2][x+1],curbBerm[y+2][x+2],u),v);
            float bermAO=0.f;
            if (curbBankCm>0) {
                bermAO=blend(blend(curbAO[y][x],curbAO[y][x+1],u),blend(curbAO[y+1][x],curbAO[y+1][x+1],u),v);
            }
            // Shared curb edges must use the same depth even when only one cell
            // samples the detailed mask. Preserve intentional bare boundaries.
            if (bermH>.001f || bermAO>.01f || i==0 || i==sub || j==0 || j==sub) {
                float lower=blend(fa,fb,u), upper=blend(fc,fd,u);
                float support=blend(lower,upper,v);
                float floorD=std::min({fa,fb,fc,fd});
                if (i==0 || i==sub) floorD=i==0 ? std::min(fa,fc) : std::min(fb,fd);
                if (j==0 || j==sub) floorD=j==0 ? std::min(fa,fb) : std::min(fc,fd);
                if ((i==0 || i==sub) && (j==0 || j==sub)) floorD=support;
                if (floorD>.008f) {
                    // Blend across the depth transition instead of cutting down
                    // to the thinner zone in the middle of a raised curb face.
                    depth=support;
                    coverage=std::max(coverage,support);
                }
            }
            float trackDepth=depth+rLift+bermH;
            unsigned sourceTag=0;
            unsigned tireCode=0;
            bool clump=false;
            const Mark* clockMark=nullptr;
            // For real contacts the second sample is the underlying permanent
            // surface. Optional generated paths still use interval interpolation.
            bool timed=span && !writing && !cellPathCount && coverage>.045f &&
                coverage<1.6f && trackDepth<1.6f && trackDepth+lift<1.9f;
            const int cellNx=x*4+i, cellNy=y*4+j;
            const float sink=trackSink(trackDepth);
            float trenchScale=0.f;
            auto pressureAt=[&](int pi,int pj,bool centreSample=false,int recKind=0) {
                const auto* block=blocks[(pj>>5)-blockY][(pi>>5)-blockX];
                PressurePair live{};
                if (block) {
                    const int bIdx=(pj&31)*32+(pi&31);
                    const auto& m=block[bIdx];
                    if (allowSample(m,pi,pj)) {
                        live=compression(m,z,now,m.remote()?oldestRemote:oldest,span,!timed);
                        // Scale before merging tracks and computing slopes. Reuse the
                        // same scale for the centre and adjacent live samples.
                        if (live.current>0.f && sink>0.f &&
                            treadBlocks[(pj>>5)-blockY][(pi>>5)-blockX][bIdx]==TrenchCode) {
                            if (!trenchScale) trenchScale=walkingTrenchSink(trackDepth,sink)/sink;
                            live.current*=trenchScale;
                            live.next*=trenchScale;
                        }
                        if (live.current!=0.f || live.next!=0.f) {
                            cellHasLive=true;
                            unsigned age=now-m.time;
                            if (m.remote()) {
                                cellHasRemote=true;
                                cellOldRemote=std::max(cellOldRemote,age);
                                if (live.current!=0.f) {
                                    newestRemote=std::min(newestRemote,age);
                                    cellNewRemote=std::min(cellNewRemote,age);
                                }
                            } else {
                                cellHasLocal=true;
                                cellOldLocal=std::max(cellOldLocal,age);
                                if (live.current!=0.f) {
                                    newest=std::min(newest,age);
                                    cellNewLocal=std::min(cellNewLocal,age);
                                }
                            }
                        }
                        // Use the centre timestamp, or a neighbour for slope-only vertices.
                        if (live.current!=0.f && (!clockMark || centreSample)) clockMark=&m;
                        if (!m.remote() && live.current!=0.f) {
                            nextLocalCells[y*16+x]=true;
                            nextLocal[(pj-tile.y*2*Detail+1)*Tile::Side+(pi-tile.x*2*Detail+1)]=true;
                        }
                        if (m.remote() && live.current!=0.f) {
                            nextRemoteCells[y*16+x]=true;
                            nextRemote[(pj-tile.y*2*Detail+1)*Tile::Side+(pi-tile.x*2*Detail+1)]=true;
                        }
                    }
                    if (centreSample && live.current<0.f) {
                        clump=!m.foot() && !m.pressureByte &&
                            treadBlocks[(pj>>5)-blockY][(pi>>5)-blockX][bIdx]==64;
                    }
                    if (centreSample && live.current>0.f) {
                        if (tireTread || m.foot()) {
                            tireCode=treadBlocks[(pj>>5)-blockY][(pi>>5)-blockX][bIdx];
                            if (tireCode==TrenchCode) tireCode=0;
                            // Bullet dents use the same fine mesh but have no stamp byte.
                            if (m.foot() && tireCode) tireCode=256;
                        }
                        sourceTag=m.remote()?2u:0u;
                        if (now-m.time>=markLife(m)-std::min(5000u,markLife(m)/5u)) sourceTag+=4;
                    }
                }
                auto merge=[&](float a,float b) {
                    live.current=std::max(live.current,a);
                    live.next=std::max(live.next,b);
                };
                if (writing) {
                    float value=writing->at(pi,pj);
                    if (centreSample && value>live.current) tireCode=0;
                    merge(value,value);
                }
                if (useRecGrid) {
                    const auto* rg=tc.recGrid.get();
                    float value=0.f;
                    unsigned char recCode=0;
                    if (recKind==0) { value=rg->p[cellNy*65+cellNx]; if (centreSample && tireTread) recCode=rg->tread[cellNy*65+cellNx]; }
                    else if (recKind==1) value=rg->pH[cellNy*66+cellNx+1];
                    else if (recKind==2) value=rg->pH[cellNy*66+cellNx];
                    else if (recKind==3) value=rg->pV[(cellNy+1)*65+cellNx];
                    else value=rg->pV[cellNy*65+cellNx];
                    if (centreSample && value>live.current) tireCode=recCode;
                    if (value>0.f) merge(value,value);
                    else if (value<0.f) {
                        if (live.current<=0.f) live.current=std::min(live.current,value);
                        live.next=std::min(live.next,value);
                    }
                } else if (recSlice.count) {
                    unsigned char recCode=0;
                    float value=recIdx->pressureAt(recSlice,pi*Pitch,pj*Pitch,z,trackDepth,
                        centreSample && tireTread ? &recCode : nullptr);
                    if (centreSample && value>live.current) tireCode=recCode;
                    if (value>0.f) merge(value,value);
                    else if (value<0.f) {
                        if (live.current<=0.f) live.current=std::min(live.current,value);
                        live.next=std::min(live.next,value);
                    }
                }
                for (int pn=0;pn<cellPathCount;++pn) {
                    const auto& path=cellPaths[pn];
                    float value=path.profile(pi*Pitch,pj*Pitch,trackDepth);
                    if (centreSample && value*path.fade>std::max(0.f,live.current)) { sourceTag=1; tireCode=0; }
                    merge(value*path.fade,value*path.nextFade);
                }
                return live;
            };
            PressurePair centre{};
            float sx=2.f*blend(fb-fa,fd-fc,v);
            float sy=2.f*blend(fc-fa,fd-fb,u);
            if (lip) { sx=lip->sx; sy=lip->sy; }
            float dsx=0,dsy=0;
            if (useRecPure) {
                const int nx=x*4+i, ny=y*4+j;
                const auto* rg=tc.recGrid.get();
                centre.current=centre.next=rg->p[ny*65+nx];
                if (tireTread) tireCode=rg->tread[ny*65+nx];
                const float scale=sink/(2.f*Pitch);
                sx-=scale*(rg->pH[ny*66+nx+1]-rg->pH[ny*66+nx]);
                sy-=scale*(rg->pV[(ny+1)*65+nx]-rg->pV[ny*65+nx]);
            } else {
                centre=pressureAt(wx,wy,true,0);
                if (sub==1 && (centre.current!=0.f || centre.next!=0.f)) preserve[y][x]=true;
                if (marked || cellPathCount || writing || recordedDetail) {
                    auto east=pressureAt(wx+1,wy,false,1),west=pressureAt(wx-1,wy,false,2);
                    auto north=pressureAt(wx,wy+1,false,3),south=pressureAt(wx,wy-1,false,4);
                    if (!shaders.ready && !writing) {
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
            }
            float pressure=centre.current;
            if (!timed && cellHasLive && (centre.current!=0.f || centre.next!=0.f || dsx!=0.f || dsy!=0.f))
                cellHasUntimed=true;
            if (curbBankCm>0) {
                if (bermH>.001f || bermAO>.01f) {
                    auto bxAt=[&](int ix,int iy){ return (curbBerm[iy+1][ix+2]-curbBerm[iy+1][ix])*2.2f; };
                    auto byAt=[&](int ix,int iy){ return (curbBerm[iy+2][ix+1]-curbBerm[iy][ix+1])*2.2f; };
                    sx-=blend(blend(bxAt(x,y),bxAt(x+1,y),u),blend(bxAt(x,y+1),bxAt(x+1,y+1),u),v);
                    sy-=blend(blend(byAt(x,y),byAt(x+1,y),u),blend(byAt(x,y+1),byAt(x+1,y+1),u),v);
                }
            }
            // Soft crest, local powder flecks and a shaded toe. Never change zone depth.
            float crest=0.f;
            if (bermH>.001f) {
                float fleck=powder(px*5.2f,py*5.2f);
                crest=saturate(bermH/.17f)*(.049f+.055f*fleck);
                bermH*=1.f+.06f*fleck;
            }
            float baseH=depth+lift+rLift+bermH-.004f*saturate(1.f-depth/.008f);
            float cTop=blend(blend(curbTop[y][x],curbTop[y][x+1],u),blend(curbTop[y+1][x],curbTop[y+1][x+1],u),v);
            if (cTop>z && depth>.001f) baseH+=std::max(0.f,(cTop+.03f)-(z+baseH))*saturate(depth/.03f);
            // Maintain clearance even after a wheel presses shallow snow over a curb.
            if (bermH>.001f || bermAO>.01f)
                baseH+=std::max(0.f,cTop+.055f-z-baseH)*saturate(depth/.035f);
            float height=baseH-sink*pressure;
            if (coverage>.035f && cTop>z+.01f)
                height=std::max(height,cTop-z+.018f);
            float invNormLen=1.f/std::sqrt(1.f+sx*sx+sy*sy);
            int k=start+j*side+i;
            auto* vertex=&tile.vertices[k];
            if (coverage>.035f) coverage+=trackDepth-depth;
            if (coverage<.048f) { tile.hasFringe=true; cellHasFringe=true; }
            vertex->v=coverage;
            float varMarg=0.f;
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
            height-=stain*std::clamp((height-.008f)*.3f,0.f,pressure>1.f?.004f:.035f);
            if (gpuLit && !edge && !lifted && sub<=4 && tc.varGrid) {
                const int st=4/sub;
                varMarg=tc.varGrid[(y*4+j*st)*65+(x*4+i*st)]+crest-bermAO*.105f;
            } else {
                float margin=saturate(1.f-depth/.16f);
                float variation=.018f*powder(px*.76f,py*.76f)
                    +(.012f+.032f*margin)*powder(px*3.1f,py*3.1f);
                varMarg=variation-(matchProperSnow?.025f:.035f)*margin+crest-bermAO*.105f;
            }
            RwIm3DVertexSetPos(vertex,px,py,z+height);
            if (clump && pressure<0.f) {
                float mound=saturate(-pressure/.09f);
                varMarg+=mound*(.19f*mound-.102f+.065f*powder(px*13.f,py*13.f));
            }
            packSnowNormalInv(vertex,sx,sy,invNormLen,pressure,varMarg);
            if (tireCode) { tile.hasTread=true; cellHasTread=true; }
            // Car codes have nonzero low six bits. Exclude bikes, boots
            // and trenches so their fine detail remains independent.
            if (tireCode & 63u) cellHasCar=true;
            vertex->objNormal.x+=4.f*tireCode;
            // Pressure codes end at 1002. Tag the winning sample in the unused high bit.
            vertex->objNormal.z+=1024.f*float(sourceTag);
            vertex->u=std::max(0.f,height);
            // The untextured mesh keeps its native stride. Negative U below -2
            // tags refill vertices. Fractional UVs retain height and coverage.
            // Fade to the saved groove, including its normal, without waiting
            // for a CPU rebuild. No change to the mesh stride or index budget.
            if (timed && clockMark && (centre.next!=pressure || dsx!=0 || dsy!=0)) {
                float ax=sx+dsx,ay=sy+dsy;
                float norm=127.f/std::sqrt(1.f+ax*ax+ay*ay);
                int nx=128-fastRound(ax*norm),ny=128-fastRound(ay*norm);
                int ageCode=std::min(511,int(512.f*float(now-clockMark->time)/markLife(*clockMark)));
                // Normal Y carries the resting pressure. Z carries the signed
                // height delta in mm, clamped to the same solid curb as above.
                float restH=baseH-sink*centre.next;
                if (coverage>.035f && cTop>z+.01f) restH=std::max(restH,cTop-z+.018f);
                int delta=std::clamp(fastRound((restH-height)*1000.f),-128,895);
                int from=std::clamp(fastRound(pressure*255.f),0,255);
                int to=std::clamp(fastRound(centre.next*255.f),0,255);
                vertex->objNormal.y+=4.f*float(from*256+to);
                vertex->objNormal.z=2.f+float(delta+128)+float(sourceTag)*1024.f+
                    (vertex->objNormal.z-float(fastFloor(vertex->objNormal.z)));
                vertex->u=-(2048.f+ageCode+(clockMark->remote()?512.f:0.f)+vertex->u*.5f);
                vertex->v=float(nx*256+ny)+coverage*.5f;
                clockDriven=true;
                cellHasClock=true;
                tile.refillSpan=span;
            } else if (span && coverage>.045f && (centre.next!=pressure || dsx!=0 || dsy!=0)) {
                int dp=std::clamp(fastRound((pressure-centre.next)*8192.f),-128,1023);
                int ax=std::clamp(fastRound(dsx*192.f),-128,127);
                int ay=std::clamp(fastRound(dsy*192.f),-128,127);
                if (dp || ax || ay) {
                    vertex->u=-(float(dp+132)+vertex->u*.5f);
                    vertex->v=float((ax+128)*256+ay+128)+coverage*.5f;
                    shortRefill=true;
                    cellHasShort=true;
                    tile.refillSpan=span;
                }
            }
            if (gpuLit) {
                int a=stain==0.f ? 255 : (255-std::clamp(fastRound(stain*100.f),0,100));
                RwIm3DVertexSetRGBA(vertex,255,255,255,a);
            } else {
                float diffuse=(lz-lx*sx-ly*sy)*invNormLen;
                float shade=light*saturate(.54f+.44f*diffuse-.18f*pressure)*(1.f-bermAO*.14f);
                if (!shaders.ready) shade=light*saturate(.705f+.22f*diffuse-.105f*pressure)*(1.f-bermAO*.14f);
                if (!whiteSnow) {
                    float margin=saturate(1.f-depth/.16f);
                    float variation=varMarg+(matchProperSnow?.025f:.035f)*margin-crest+bermAO*.105f;
                    shade*=snowAlbedo(light,variation,margin);
                }
                shade*=1.f-.07f*stain;
                tintSnow(vertex,warmth,shade,stain);
            }
        }
        auto& ns=nextSlots[y][x];
        ns.start=start;
        ns.sub=uint8_t(sub);
        ns.builtAt=now;
        ns.appliedLocalDelta=0;
        ns.appliedRemoteDelta=0;
        ns.minLocalTime=cellHasLocal ? (now-cellOldLocal) : 0u;
        ns.maxLocalTime=(cellHasLocal && cellNewLocal!=~0u) ? (now-cellNewLocal) : 0u;
        ns.minRemoteTime=cellHasRemote ? (now-cellOldRemote) : 0u;
        ns.maxRemoteTime=(cellHasRemote && cellNewRemote!=~0u) ? (now-cellNewRemote) : 0u;
        uint16_t fl=0;
        if (!writing && !spotMask && !cellPathCount && !cellHasShort) fl|=Tile::CellSlot::F_Reusable;
        if (marked) fl|=Tile::CellSlot::F_Marked;
        if (cellHasLive) fl|=Tile::CellSlot::F_HasLive;
        if (cellHasLocal) fl|=Tile::CellSlot::F_HasLocal;
        if (cellHasRemote) fl|=Tile::CellSlot::F_HasRemote;
        if (cellHasClock) fl|=Tile::CellSlot::F_HasClock;
        if (cellHasUntimed) fl|=Tile::CellSlot::F_HasUntimed;
        if (cellHasFringe) fl|=Tile::CellSlot::F_HasFringe;
        if (preserve[y][x]) fl|=Tile::CellSlot::F_Preserve;
        if (cellHasTread) fl|=Tile::CellSlot::F_HasTread;
        nextCarGrid[cellId]=sub==4 && cellHasCar;
        ns.flags=fl;
        }
        auto closeEdge=[&](int first,int stride,float z0,float z1) {
            int bottom=int(tile.vertices.size());
            // Match the surface index collapse on outer tile edges only.
            bool outer=stride==1 ? (first==start ? y==0 : y==15)
                                 : (first==start ? x==0 : x==15);
            int step=outer ? std::max(1,sub/4) : 1;
            for (int n=0;n<=sub;n+=step) {
                auto vertex=tile.vertices[first+n*stride];
                if (vertex.u<-2.f) vertex.v=2.f*(vertex.v-std::floor(vertex.v));
                vertex.u=0;
                vertex.objVertex.z=blend(z0,z1,float(n)/sub)-.12f;
                vertex.objNormal={0.f,0.f,-1.f};
                RwIm3DVertexSetRGBA(&vertex,int(115*light),int(124*light),int(138*light),255);
                tile.vertices.push_back(vertex);
                if (n==0) continue;
                int hi=first+n*stride, lo=bottom+n/step;
                for (int index:{hi-step*stride,hi,lo,hi-step*stride,lo,lo-1})
                    tile.indices.push_back(RwImVertexIndex(index));
            }
        };
        // Seal tile boundaries while neighbouring meshes update on different frames.
        if (y==0 || !solid[y][x+1]) closeEdge(start,1,a.z,b.z);
        if (y==15 || !solid[y+2][x+1]) closeEdge(start+sub*side,1,c.z,d.z);
        if (x==0 || !solid[y+1][x]) closeEdge(start,side,a.z,c.z);
        if (x==15 || !solid[y+1][x+2]) closeEdge(start+sub,side,b.z,d.z);
    }
    if (gpuLit && !tile.coarse && span!=0) {
        if (!surfaceState.cellCache) surfaceState.cellCache=std::make_unique<Tile::CellCache>();
        auto& cc=*surfaceState.cellCache;
        cc.valid=true;
        cc.lifted=lifted;
        cc.matchProper=matchProperSnow;
        cc.tireTreadFlag=tireTread;
        cc.shadersReady=shaders.ready;
        cc.lifetimeMs=lifetime;
        cc.remoteLifetimeMs=remoteLifetime;
        cc.prevVerts.resize(tile.vertices.size());
        if (!tile.vertices.empty())
            std::memcpy(cc.prevVerts.data(),tile.vertices.data(),tile.vertices.size()*sizeof(RwIm3DVertex));
        std::memcpy(cc.cells,nextSlots,sizeof(nextSlots));
        surfaceState.clearDirtyCells();
    } else {
        if (surfaceState.cellCache) surfaceState.cellCache->valid=false;
        surfaceState.markAllDirty();
    }
    // Replace planar interiors with fans, keeping every perimeter sample.
    // This leaves the same seams against the next tile and all banks/holes.
    bool merged[16][16]{};
    bool mergedAny=false;
    const bool simplify=true;
    if (simplify && !lifted && !spotCount) {
        auto flatCell=[&](int x,int y) {
            const auto& p=patches[y][x];
            return !merged[y][x] && !preserve[y][x] && p.sub==1 && !p.edge && depths[y][x]>.04f &&
                   curbTop[y][x]==grid[y][x].z && curbTop[y][x+1]==grid[y][x+1].z &&
                   curbTop[y+1][x]==grid[y+1][x].z && curbTop[y+1][x+1]==grid[y+1][x+1].z &&
                   curbBerm[y+1][x+1]<=.001f && curbBerm[y+1][x+2]<=.001f &&
                   curbBerm[y+2][x+1]<=.001f && curbBerm[y+2][x+2]<=.001f &&
                   curbAO[y][x]<=.01f && curbAO[y][x+1]<=.01f &&
                   curbAO[y+1][x]<=.01f && curbAO[y+1][x+1]<=.01f;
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
            mergedAny=true;
            if (!tile.coarse) perf.flatSaved+=2*saved;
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
            // Round towards the corners opposite the quad diagonal (strides are powers of 2).
            if (!j) i&=~(top-1);
            else if (j==sub) i+=(sub-i)&(bottom-1);
            if (!i) j&=~(left-1);
            else if (i==sub) j+=(sub-j)&(right-1);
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
    if (simplify && !tile.indices.empty() && (mergedAny || sub1Count>=4)) {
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
    if (queuedTireAge) {
        ++perf.queuedTireBuilds;
        perf.queuedTireMaxMs=std::max(perf.queuedTireMaxMs,queuedTireAge);
    }
    if (lateAge) {
        ++perf.remoteLateTiles;
        perf.remoteLateMax=std::max(perf.remoteLateMax,lateAge);
    }
    if (blockedReplay) ++perf.blockedReplays;
    surfaceState.carGrid=nextCarGrid;
    tile.localCells=nextLocalCells;
    if (nextLocal.any()) {
        if (!tile.localMesh) tile.localMesh=std::make_unique<Tile::RemoteMask>();
        *tile.localMesh=nextLocal;
    } else tile.localMesh.reset();
    tile.remoteCells=nextRemoteCells;
    if (nextRemote.any()) {
        if (!tile.remoteMesh) tile.remoteMesh=std::make_unique<Tile::RemoteMask>();
        *tile.remoteMesh=nextRemote;
    } else tile.remoteMesh.reset();
    // A new crossing updates lastContact but older samples in that cell
    // must continue to fill, including samples shared with adjacent tiles.
    if (clockDriven) {
        ++perf.clockMeshes;
        tile.touched=true;
    }
    if (oldestRemote) {
        schedule(oldestRemote,remoteLifetime);
        tile.touched=true;
    }
    if (oldest) {
        schedule(oldest);
        tile.touched=true;
    }
    // Clock-driven tiles animate the full fade curve on GPU (vsSource c12).
    // Only schedule a CPU cleanup rebuild once the active mark group expires so
    // the tile can collapse back to a cached StaticMesh (fresh contacts still
    // trigger immediately via tile.dirty / pending flags).
    if (clockDriven && !shortRefill && !spotCount && !tile.hasPath && !trackDiag) {
        unsigned remLocal  = (newest       != ~0u && newest       < lifetime)       ? (lifetime       - newest)       : ~0u;
        unsigned remRemote = (newestRemote != ~0u && newestRemote < remoteLifetime) ? (remoteLifetime - newestRemote) : ~0u;
        unsigned expiry = std::min(remLocal, remRemote);
        if (expiry != ~0u)
            tile.nextChange = now + std::max(tile.nextChange - now, expiry + 150u);
    }
    if (tile.firstBootAt) {
        ++perf.bootMeshes;
        perf.bootMaxMs=std::max(perf.bootMaxMs,now-tile.firstBootAt);
        tile.firstBootAt=0;
    }
    tile.refreshed=now;
    ++perf.builds;
    bench.noteTileRebuild(tile.x,tile.y);
    perf.buildMs+=elapsedMs(started);
}

// =========================================================================
// Persistent Static Mesh Cache + Background Static Geometry Builder
// =========================================================================
struct StaticLightParams {
    float light=1.f, lx=.55f, ly=-.36f, lz=.75f, warmth=0.f;
    float grassDepth=.5f, roadDepth=.5f;
    int snowBrightPreset=1;
    int curbBankCmFlag=22;
    bool whiteSnowFlag=false, matchProperFlag=true;
};
struct StaticJob {
    int x=0, y=0, level=0;
    float reference=0.f;
    bool large=false, legacyLV=false;
    bool farLod=false;
    bool hasSurvey=false;
    Survey survey{};
    StaticLightParams lp{};
    unsigned generation=0;
    std::shared_ptr<const std::vector<Zone>> zoneSnap;
    std::vector<uint32_t> localIds;
    std::shared_ptr<const RecTrackIndex> recSnap;
    float priorityScore=0.f;
};
struct StaticResult {
    StaticKey key{};
    unsigned generation=0;
    std::shared_ptr<StaticMesh> mesh;
    bool farLod=false;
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
std::unordered_set<StaticKey,StaticKeyHash> workerInFlight;
std::unordered_set<StaticKey,StaticKeyHash> workerFarInFlight;
std::vector<StaticResult> workerDone;
std::shared_ptr<const std::vector<Zone>> zonesSnapshot;
unsigned zonesSnapGen=0;
bool stripWarmed=false;
unsigned stripWarmedGen=0;
float stripWarmedLight=-10.f;
int stripWarmedPreset=-1;
float stripWarmedX=0.f, stripWarmedY=0.f;
constexpr size_t MaxStaticCache=3072;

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
    lp.curbBankCmFlag=curbBankCm;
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
        auto all=std::make_shared<std::vector<Zone>>(zones);
        all->insert(all->end(),roadFill.begin(),roadFill.end());
        zonesSnapshot=all;
        zonesSnapGen=gen;
    }
    return zonesSnapshot;
}

void clearStaticGpu() {
    for (auto& kv:staticCache) if (kv.second) kv.second->gpu.reset();
    for (auto& kv:staticFarCache) if (kv.second) kv.second->gpu.reset();
}

void invalidateStaticCache() {
    staticGeneration.fetch_add(1,std::memory_order_release);
    staticCache.clear();
    staticFarCache.clear();
    staticColdMiss.clear();
    zonesSnapshot.reset();
    stripWarmed=false;
    std::lock_guard<std::mutex> lock(workerMtx);
    workerQueue.clear();
    workerDone.clear();
    workerInFlight.clear();
    workerFarInFlight.clear();
}

void trimStaticCacheMap(std::unordered_map<StaticKey,std::shared_ptr<StaticMesh>,StaticKeyHash>& cache, size_t limit) {
    if (cache.size()<=limit) return;
    auto trimStart=Clock::now();
    struct EvictEntry { int priority; unsigned lastUse; StaticKey key; };
    std::vector<EvictEntry> order;
    order.reserve(cache.size());
    for (const auto& kv:cache) {
        float dx=kv.first[0]+4.f-focusX, dy=kv.first[1]+4.f-focusY;
        float d2=dx*dx+dy*dy;
        int priority=d2<=560.f*560.f ? 1 : 0;
        if (d2<520.f*520.f) {
            int id=tileSlot(kv.first[0],kv.first[1]);
            if (id>0 && size_t(id)<=tiles.size()) {
                const auto& t=tiles[id-1];
                if (t.x==kv.first[0] && t.y==kv.first[1]) {
                    priority=2; // Never evict currently resident tiles ahead of speculative warmup
                    int level=kv.first[2];
                    if (level && t.stackedSurvey &&
                        (level==t.lowerLevel || level==t.upperLevel ||
                         std::find(t.interchange.begin(),t.interchange.end(),level)!=t.interchange.end()))
                        priority=d2<100.f*100.f ? 4 : 3;
                }
            }
        }
        order.push_back({priority, kv.second ? kv.second->lastUse : 0u, kv.first});
    }
    size_t drop=cache.size()-(limit-256);
    if (drop>order.size()) drop=order.size();
    std::nth_element(order.begin(),order.begin()+drop,order.end(),
        [](const EvictEntry& a,const EvictEntry& b){
            if (a.priority!=b.priority) return a.priority<b.priority;
            return a.lastUse<b.lastUse;
        });
    for (size_t i=0;i<drop;++i) {
        auto it=cache.find(order[i].key);
        if (it!=cache.end()) {
            ++perf.cacheDrops;
            if (order[i].priority>=3) ++perf.nearDeckDrops;
            if (it->second) it->second->gpu.reset();
            cache.erase(it);
        }
    }
    perf.trimMs+=elapsedMs(trimStart);
}

void trimStaticCache() {
    trimStaticCacheMap(staticCache, MaxStaticCache);
    trimStaticCacheMap(staticFarCache, MaxStaticCache);
}

// Pure thread-safe static coarse mesh builder (zero GTA SA / D3D9 / mutable global access).
StaticResult buildStaticTileMesh(const StaticJob& job, SurveyReader& reader) {
    StaticResult res{};
    res.key={job.x,job.y,job.level};
    res.generation=job.generation;
    res.farLod=job.farLod;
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
            bool fromBundled=false;
            if (seeded<441 && applyBundledSurvey(s)) {
                usable=true;
                fromBundled=true;
            }
            complete=usable;
            if (usable && !fromBundled) {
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
        if (usable) bridgeSurveySeams(s);
        if (!usable) {
            res.coldMiss=true;
            return res;
        }
        res.hasSurvey=true;
        res.survey=s;
    }
    res.complete=complete;

    std::vector<const Zone*> nearby;
    nearby.reserve(32);
    for (auto id:job.localIds) {
        if (id>=zs.size()) continue;
        const auto& z=zs[id];
        if (std::abs(job.x+4-z.x)<=z.rx*1.141f+5 && std::abs(job.y+4-z.y)<=z.ry*1.141f+5)
            nearby.push_back(&z);
    }
    auto depthAt=[&](float x,float y,float z,float fallback,float* lift=nullptr,float* coverage=nullptr) {
        return depthFor(x,y,z,fallback,lift,coverage,nearby.data(),nearby.size());
    };
    bool lifted=false;
    for (const Zone* z : nearby)
        if (z->liftCm!=0) { lifted=true; break; }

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
        return {gx,gy,s.level*.25f+(int(v&32767)-6000)*.001f,(v&32768)?lp.grassDepth:lp.roadDepth,job.reference,0,v!=0,(v&32768)!=0};
    };
    std::vector<const Zone*> coverZones;
    for (size_t i=0;i<nearby.size();++i) {
        const auto& z=*nearby[i];
        if (std::abs(job.x+4-z.x)<=z.rx+4 && std::abs(job.y+4-z.y)<=z.ry+4 &&
            std::abs(z.referenceAt(job.x+4.f,job.y+4.f)-job.reference)<6.5f) {
            coverZones.push_back(&z);
        }
    }
    Ground gridHalo[19][19];
    bool wallRaw[19][19]{};
    for (int j=-1;j<=17;++j) for (int i=-1;i<=17;++i) gridHalo[j+1][i+1]=terrainAt(i,j);
    for (int j=-1;j<=17;++j) for (int i=-1;i<=17;++i) {
        auto& center=gridHalo[j+1][i+1];
        int wx=job.x*2+i, wy=job.y*2+j;
        if (highwayHeight(wx,wy,job.reference)) continue;
        Ground left=terrainAt(i-1,j), right=terrainAt(i+1,j);
        Ground front=terrainAt(i,j-1), back=terrainAt(i,j+1);
        if (left.valid && right.valid && front.valid && back.valid) {
            float low=std::min({left.z,right.z,front.z,back.z});
            float high=std::max({left.z,right.z,front.z,back.z});
            float limit=center.valid ? .15f : .35f;
            if (high-low<=limit && (!center.valid || center.z>=high+.38f)) {
                center=left;
                center.x=wx; center.y=wy;
                center.z=(left.z+right.z+front.z+back.z)*.25f;
                continue;
            }
            // Repair isolated single-sample downward pinhole leaks (e.g. a ray slipping
            // through a median/lamp seam down to the ground plane underneath).
            if (center.valid && high-low<=.85f && center.z<=low-.65f) {
                bool fbAxis=std::abs(front.z-back.z)<=std::abs(left.z-right.z);
                center=fbAxis ? front : left;
                center.x=wx; center.y=wy;
                center.z=fbAxis ? (front.z+back.z)*.5f : (left.z+right.z)*.5f;
                continue;
            }
        }
        if (!center.valid) {
            if (left.valid && right.valid && std::abs(left.z-right.z)<=.35f) {
                center=left; center.x=wx; center.y=wy; center.z=(left.z+right.z)*.5f;
            } else if (front.valid && back.valid && std::abs(front.z-back.z)<=.35f) {
                center=front; center.x=wx; center.y=wy; center.z=(front.z+back.z)*.5f;
            }
        }
    }
    Ground rawHalo[19][19];
    std::memcpy(rawHalo,gridHalo,sizeof(gridHalo));
    auto rawSample=[&](int i,int j)->Ground {
        if (i>=-1 && i<=17 && j>=-1 && j<=17) return rawHalo[j+1][i+1];
        return terrainAt(i,j);
    };
    for (int j=-1;j<=17;++j) for (int i=-1;i<=17;++i) {
        auto& center=gridHalo[j+1][i+1];
        if (!center.valid) continue;
        int wx=job.x*2+i, wy=job.y*2+j;
        if (highwayHeight(wx,wy,job.reference)) continue;
        float cLo=1e9f, cHi=-1e9f, cSum=0.f; int cCnt=0; Ground cRef{};
        float aLo=1e9f, aHi=-1e9f, aSum=0.f; int aCnt=0; Ground aRef{};
        bool thinWall=false;
        for (int dj=-1;dj<=1;++dj) for (int di=-1;di<=1;++di) {
            if (!di && !dj) continue;
            Ground nb=rawSample(i+di,j+dj);
            if (!nb.valid) continue;
            if (std::abs(center.z-nb.z)>=.85f) wallRaw[j+1][i+1]=true;
            float drop=center.z-nb.z;
            if (drop<.85f || drop>2.30f) continue;
            aLo=std::min(aLo,nb.z); aHi=std::max(aHi,nb.z); aSum+=nb.z; ++aCnt; aRef=nb;
            if (!di || !dj) {
                cLo=std::min(cLo,nb.z); cHi=std::max(cHi,nb.z); cSum+=nb.z; ++cCnt; cRef=nb;
            }
            int b1i=i-di, b1j=j-dj, b2i=i-di*2, b2j=j-dj*2;
            bool hasBack1=(b1i>=-2 && b1i<=18 && b1j>=-2 && b1j<=18);
            bool hasBack2=(b2i>=-2 && b2i<=18 && b2j>=-2 && b2j<=18);
            if (hasBack1) {
                Ground back1=rawSample(b1i,b1j);
                if (!back1.valid || std::abs(back1.z-center.z)>.45f) thinWall=true;
            }
            if (!thinWall && hasBack2) {
                Ground back2=rawSample(b2i,b2j);
                if (!back2.valid || std::abs(back2.z-center.z)>.45f) thinWall=true;
            }
        }
        if (cCnt==0 && aCnt==0) continue;
        bool upperTerrace=false;
        if (!thinWall) {
            float vx=wx*.5f, vy=wy*.5f;
            for (const Zone* sz : coverZones) {
                if (std::abs(vx-sz->x)<=sz->rx+1.f && std::abs(vy-sz->y)<=sz->ry+1.f) {
                    if (std::abs(sz->referenceAt(vx,vy)-(center.z+1.f))<.75f) { upperTerrace=true; break; }
                }
            }
        }
        if (!upperTerrace) {
            if (cCnt>0 && cHi-cLo<=.45f) {
                center=cRef; center.x=wx; center.y=wy; center.z=cSum/float(cCnt);
            } else if (aCnt>0 && aHi-aLo<=.45f) {
                center=aRef; center.x=wx; center.y=wy; center.z=aSum/float(aCnt);
            }
        }
    }
    Ground grid[17][17];
    for (int j=0;j<=16;++j) for (int i=0;i<=16;++i) grid[j][i]=gridHalo[j+1][i+1];
    auto neighbour=[&](int i,int j)->Ground {
        if (i>=-1 && i<=17 && j>=-1 && j<=17) return gridHalo[j+1][i+1];
        return terrainAt(i,j);
    };
    bool solid[18][18]{};
    for (int y=-1;y<=16;++y) for (int x=-1;x<=16;++x) {
        auto a=neighbour(x,y), b=neighbour(x+1,y);
        auto c=neighbour(x,y+1), d=neighbour(x+1,y+1);
        if (!a.valid || !b.valid || !c.valid || !d.valid) continue;
        float top=std::max({a.z,b.z,c.z,d.z});
        float bottom=std::min({a.z,b.z,c.z,d.z});
        if (farmTile(job.x,job.y)) {
            solid[y+1][x+1]=top-bottom<=1.45f;
            continue;
        }
        if (highwayHeight(a.x,a.y,job.reference) && highwayHeight(b.x,b.y,job.reference) &&
            highwayHeight(c.x,c.y,job.reference) && highwayHeight(d.x,d.y,job.reference)) {
            solid[y+1][x+1]=top-bottom<=1.05f;
            continue;
        }
        float cellX=job.x+(x+.5f)*.5f, cellY=job.y+(y+.5f)*.5f;
        float cellRef=job.reference;
        bool onSlope=(a.soft || b.soft || c.soft || d.soft);
        for (const Zone* sz : coverZones) {
            if (std::abs(cellX-sz->x)<=sz->rx+.5f && std::abs(cellY-sz->y)<=sz->ry+.5f) {
                bool inside=true;
                if (sz->surface) {
                    float lx=cellX-sz->x+sz->rx, ly=cellY-sz->y+sz->ry;
                    inside = sz->surface->inset(lx,ly)>0.f ||
                             sz->surface->inset(lx-.25f,ly-.25f)>0.f ||
                             sz->surface->inset(lx+.25f,ly+.25f)>0.f;
                }
                if (inside) {
                    if (std::abs(sz->slopeX)>.10f || std::abs(sz->slopeY)>.10f) onSlope=true;
                    float sRef=sz->referenceAt(cellX,cellY);
                    if (sRef>cellRef && sRef-job.reference<=6.5f) cellRef=sRef;
                }
            }
        }
        bool terrain=top<cellRef-.18f;
        // Allow sloped concrete median/barrier peaks whose base sits on the road below cellRef.
        if (!terrain && top<cellRef+.50f && top-bottom<=.92f && bottom<cellRef-.35f) terrain=true;
        if (!terrain && bridgeSample(a.x,a.y) && bridgeSample(d.x,d.y) &&
            terrainHeight(a.x,a.y,job.reference) && terrainHeight(b.x,b.y,job.reference) &&
            terrainHeight(c.x,c.y,job.reference) && terrainHeight(d.x,d.y,job.reference)) terrain=true;
        if (!terrain && haveEast && a.x>=4026 && d.x<4057 && a.y>=1727 && d.y<1927 &&
            top-bottom<.25f && terrainHeight(a.x,a.y,job.reference) && terrainHeight(b.x,b.y,job.reference) &&
            terrainHeight(c.x,c.y,job.reference) && terrainHeight(d.x,d.y,job.reference)) terrain=true;
        if (!terrain && top<cellRef+1.45f && top-bottom<.30f) {
            auto l=neighbour(x-1,y),r=neighbour(x+2,y);
            auto n=neighbour(x,y+2),s0=neighbour(x,y-1);
            bool cont=(l.valid && r.valid && std::abs(l.z-a.z)<.28f && std::abs(r.z-b.z)<.28f) ||
                      (n.valid && s0.valid && std::abs(n.z-c.z)<.28f && std::abs(s0.z-a.z)<.28f);
            if (cont) {
                bool elevated=false;
                for (int dd=-3; dd<=3 && !elevated; ++dd) {
                    if (x+dd>=-2 && x+dd<=18 && y>=-2 && y<=18) {
                        Ground nb=terrainAt(x+dd,y);
                        if (nb.valid && top-nb.z>=.75f) elevated=true;
                    }
                    if (!elevated && x>=-2 && x<=18 && y+dd>=-2 && y+dd<=18) {
                        Ground nb=terrainAt(x,y+dd);
                        if (nb.valid && top-nb.z>=.75f) elevated=true;
                    }
                }
                if (!elevated) terrain=true;
            }
        }
        bool wallCap=false;
        if (terrain && !onSlope && top-bottom<.25f) {
            auto l=neighbour(x-1,y), r=neighbour(x+2,y);
            auto n=neighbour(x,y+2), s=neighbour(x,y-1);
            wallCap=((l.valid && r.valid && a.z-l.z>.85f && b.z-r.z>.85f) ||
                     (n.valid && s.valid && c.z-n.z>.85f && a.z-s.z>.85f));
        }
        solid[y+1][x+1]=top-bottom<=(onSlope ? 1.05f : .92f) && terrain && !wallCap;
    }

    auto sm=std::make_shared<StaticMesh>();
    sm->reference=job.reference;
    sm->brightness=lp.light;
    sm->snowBrightPreset=lp.snowBrightPreset;
    sm->whiteSnowFlag=lp.whiteSnowFlag;
    sm->matchProperFlag=lp.matchProperFlag;
    sm->complete=complete;
    sm->farLod=job.farLod;
    sm->revision=nextMeshRevision.fetch_add(1,std::memory_order_relaxed);

    struct Patch { int start,sub; bool edge; };
    float depths[17][17]{};
    float ridgeLift[17][17]{};
    float curbTop[17][17]{};
    float curbBerm[19][19]{};
    float curbAO[17][17]{};
    // Distant static snow (> 108 m) omits sub-pixel 12 cm baked track subdivisions so
    // flatCell merging & 32 m groundBatches keep triangle & draw-call counts low.
    const RecTileSlice* recorded=(!job.farLod && job.recSnap) ? job.recSnap->forTile(job.x,job.y) : nullptr;
    for (int j=0;j<=16;++j) for (int i=0;i<=16;++i) {
        const auto& g=grid[j][i];
        if (g.valid) {
            depths[j][i]=depthAt(job.x+i*.5f,job.y+j*.5f,g.z,g.depth);
            curbTop[j][i]=g.z;
            float lo=g.z, hi=g.z;
            for (int dj=-1;dj<=1;++dj) for (int di=-1;di<=1;++di) {
                if (!di && !dj) continue;
                Ground nb=neighbour(i+di,j+dj);
                if (!nb.valid) continue;
                lo=std::min(lo,nb.z); hi=std::max(hi,nb.z);
                float step=nb.z-g.z;
                if (step>=.08f && step<=.42f && nb.z>curbTop[j][i]) curbTop[j][i]=nb.z;
            }
            if (!g.soft && !farmHeight(g.x,g.y) && !wallRaw[j+1][i+1] && hi-lo>.22f && hi-lo<1.35f)
                ridgeLift[j][i]=std::clamp((hi-lo-.22f)*.45f, 0.f, .32f);
        }
    }
    if (lp.curbBankCmFlag>0 && !farmTile(job.x,job.y)) {
        const float maxH=lp.curbBankCmFlag*.01f;
        bool edgeUp[19][19]{};
        bool edgeLo[19][19]{};
        for (int j=-1;j<=17;++j) for (int i=-1;i<=17;++i) {
            Ground g=neighbour(i,j);
            if (!g.valid || g.soft) continue;
            bool hasDrop=false, hasRise=false;
            for (int dj=-1;dj<=1;++dj) for (int di=-1;di<=1;++di) {
                if (!di && !dj) continue;
                Ground nb=neighbour(i+di,j+dj);
                if (!nb.valid) continue;
                float s=nb.z-g.z;
                if (s<=-.08f && s>=-.42f) hasDrop=true;
                else if (s>=.08f && s<=.42f) hasRise=true;
            }
            edgeUp[j+1][i+1]=hasDrop && !hasRise;
            edgeLo[j+1][i+1]=hasRise;
            if (i>=0 && i<=16 && j>=0 && j<=16 && hasRise)
                curbAO[j][i]=hasDrop ? curbShadow(neighbour,i,j,g.z) : 1.f;
        }
        for (int j=-1;j<=17;++j) for (int i=-1;i<=17;++i) {
            Ground g=neighbour(i,j);
            if (!g.valid || g.soft) continue;
            // Blend diagonal curb steps across the half-metre lattice.
            float w=0.f;
            for (int dj=-1;dj<=1;++dj) for (int di=-1;di<=1;++di) {
                int ni=i+di+1, nj=j+dj+1;
                if (ni>=0 && ni<19 && nj>=0 && nj<19 && edgeUp[nj][ni])
                    w+=(!di && !dj) ? .48f : (!di || !dj) ? .22f : .09f;
            }
            w=std::min(w,1.f);
            if (edgeLo[j+1][i+1]) w*=.47f;
            if (w<=0.f) continue;
            float wx=job.x+i*.5f, wy=job.y+j*.5f;
            float d=(i>=0 && i<=16 && j>=0 && j<=16) ? depths[j][i] : depthAt(wx,wy,g.z,g.depth);
            if (d<=.02f) continue;
            float drift=.57f+.43f*saturate(.57f+.62f*powder(wx*.31f+8.2f,wy*.31f)+.34f*powder(wx*1.37f,wy*1.37f-2.1f));
            curbBerm[j+1][i+1]=w*drift*maxH*saturate(d/.14f);
        }
    }
    std::vector<Tile::LipSample> lipTable(2048);
    sm->banks.capture(ridgeLift,curbBerm,depths);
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
        bool recordedDetail=false;
        const auto recSlice=recorded ? job.recSnap->cellSlice(*recorded,gx*.5f,gy*.5f,job.reference,recordedDetail) : RecTileSlice{};
        int sub=1;
        if (!job.farLod) {
            sub=edge ? 2 : 1;
            if (recordedDetail) sub=std::max(sub,4);
            if (curbBerm[y+1][x+1]+curbBerm[y+1][x+2]+curbBerm[y+2][x+1]+curbBerm[y+2][x+2]>.01f)
                // Smooth bank interiors are bilinear. Keep full detail at coverage
                // changes, lifted surfaces, tile borders and on stamped tracks.
                sub=std::max(sub,(edge || lifted) ? 4 : 2);
            if (sub>1 && (x==0 || x==15 || y==0 || y==15)) sub=4;
        }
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
            float rLift=blend(blend(ridgeLift[y][x],ridgeLift[y][x+1],u),blend(ridgeLift[y+1][x],ridgeLift[y+1][x+1],u),v)*saturate(depth/.12f);
            float bermH=(lp.curbBankCmFlag>0) ? blend(blend(curbBerm[y+1][x+1],curbBerm[y+1][x+2],u),blend(curbBerm[y+2][x+1],curbBerm[y+2][x+2],u),v) : 0.f;
            float bermAO=(lp.curbBankCmFlag>0) ? blend(blend(curbAO[y][x],curbAO[y][x+1],u),blend(curbAO[y+1][x],curbAO[y+1][x+1],u),v) : 0.f;
            // Shared curb edges must use the same depth even when only one cell
            // samples the detailed mask. Preserve intentional bare boundaries.
            if (bermH>.001f || bermAO>.01f || i==0 || i==sub || j==0 || j==sub) {
                float lower=blend(fa,fb,u), upper=blend(fc,fd,u);
                float support=blend(lower,upper,v);
                float floorD=std::min({fa,fb,fc,fd});
                if (i==0 || i==sub) floorD=i==0 ? std::min(fa,fc) : std::min(fb,fd);
                if (j==0 || j==sub) floorD=j==0 ? std::min(fa,fb) : std::min(fc,fd);
                if ((i==0 || i==sub) && (j==0 || j==sub)) floorD=support;
                if (floorD>.008f) {
                    // Blend across the depth transition instead of cutting down
                    // to the thinner zone in the middle of a raised curb face.
                    depth=support;
                    coverage=std::max(coverage,support);
                }
            }
            // Soft crest, local powder flecks and a shaded toe. Never change zone depth.
            float trackDepth=depth+rLift+bermH;
            float crest=0.f;
            if (bermH>.001f) {
                float fleck=powder(px*5.2f,py*5.2f);
                crest=saturate(bermH/.17f)*(.049f+.055f*fleck);
                bermH*=1.f+.06f*fleck;
            }
            float baseH=depth+lift+rLift+bermH-.004f*saturate(1.f-depth/.008f);
            float cTop=blend(blend(curbTop[y][x],curbTop[y][x+1],u),blend(curbTop[y+1][x],curbTop[y+1][x+1],u),v);
            if (cTop>z && depth>.001f) baseH+=std::max(0.f,(cTop+.03f)-(z+baseH))*saturate(depth/.03f);
            // Maintain clearance even after a wheel presses shallow snow over a curb.
            if (bermH>.001f || bermAO>.01f)
                baseH+=std::max(0.f,cTop+.055f-z-baseH)*saturate(depth/.035f);
            float sx=2.f*blend(fb-fa,fd-fc,v);
            float sy=2.f*blend(fc-fa,fd-fb,u);
            if (lip) { sx=lip->sx; sy=lip->sy; }
            if (bermH>.001f || bermAO>.01f) {
                auto bxAt=[&](int ix,int iy){ return (curbBerm[iy+1][ix+2]-curbBerm[iy+1][ix])*2.2f; };
                auto byAt=[&](int ix,int iy){ return (curbBerm[iy+2][ix+1]-curbBerm[iy][ix+1])*2.2f; };
                sx-=blend(blend(bxAt(x,y),bxAt(x+1,y),u),blend(bxAt(x,y+1),bxAt(x+1,y+1),u),v);
                sy-=blend(blend(byAt(x,y),byAt(x+1,y),u),blend(byAt(x,y+1),byAt(x+1,y+1),u),v);
            }
            unsigned char tireCode=0;
            float pressure=0.f;
            if (recSlice.count) {
                float sink=trackSink(trackDepth);
                pressure=job.recSnap->pressureAt(recSlice,px,py,z,trackDepth,tireTread ? &tireCode : nullptr);
                if (recordedDetail) {
                    float east=job.recSnap->pressureAt(recSlice,px+Pitch,py,z,trackDepth);
                    float west=job.recSnap->pressureAt(recSlice,px-Pitch,py,z,trackDepth);
                    float north=job.recSnap->pressureAt(recSlice,px,py+Pitch,z,trackDepth);
                    float south=job.recSnap->pressureAt(recSlice,px,py-Pitch,z,trackDepth);
                    float scale=sink/(2*Pitch);
                    sx-=scale*(east-west);
                    sy-=scale*(north-south);
                }
            }
            float height=baseH-trackSink(trackDepth)*pressure;
            if (coverage>.035f && cTop>z+.01f)
                height=std::max(height,cTop-z+.018f);
            float diffuse=(lp.lz-lp.lx*sx-lp.ly*sy)/std::sqrt(1.f+sx*sx+sy*sy);
            float shade=lp.light*saturate(.54f+.44f*diffuse-.18f*pressure)*(1.f-bermAO*.14f);
            int k=start+j*side+i;
            auto* vertex=&sm->vertices[k];
            if (coverage>.035f) coverage+=trackDepth-depth;
            if (coverage<.048f) sm->hasFringe=true;
            vertex->v=coverage;
            float margin=saturate(1.f-depth/.16f);
            float variation=.018f*powder(px*.76f,py*.76f)+(.012f+.032f*margin)*powder(px*3.1f,py*3.1f);
            float varMarg=variation-(lp.matchProperFlag?.025f:.035f)*margin+crest-bermAO*.105f;
            if (!lp.whiteSnowFlag) {
                shade*=localAlbedo(variation,margin);
            }
            RwIm3DVertexSetPos(vertex,px,py,z+height);
            packSnowNormal(vertex,sx,sy,pressure,varMarg);
            if (tireCode) sm->hasTread=true;
            vertex->objNormal.x+=4.f*tireCode;
            vertex->u=std::max(0.f,height);
            localTint(vertex,shade);
        }
        auto closeEdge=[&](int first,int stride,float z0,float z1) {
            int bottom=int(sm->vertices.size());
            // Match the surface index collapse on outer tile edges only.
            bool outer=stride==1 ? (first==start ? y==0 : y==15)
                                 : (first==start ? x==0 : x==15);
            int step=outer ? std::max(1,sub/4) : 1;
            for (int n=0;n<=sub;n+=step) {
                auto vertex=sm->vertices[first+n*stride];
                vertex.u=0;
                vertex.objVertex.z=blend(z0,z1,float(n)/sub)-.12f;
                vertex.objNormal={0.f,0.f,-1.f};
                RwIm3DVertexSetRGBA(&vertex,int(115*lp.light),int(124*lp.light),int(138*lp.light),255);
                sm->vertices.push_back(vertex);
                if (n==0) continue;
                int hi=first+n*stride, lo=bottom+n/step;
                for (int index:{hi-step*stride,hi,lo,hi-step*stride,lo,lo-1})
                    sm->indices.push_back(RwImVertexIndex(index));
            }
        };
        if ((!job.farLod && y==0) || !solid[y][x+1]) closeEdge(start,1,a.z,b.z);
        if ((!job.farLod && y==15) || !solid[y+2][x+1]) closeEdge(start+sub*side,1,c.z,d.z);
        if ((!job.farLod && x==0) || !solid[y+1][x]) closeEdge(start,side,a.z,c.z);
        if ((!job.farLod && x==15) || !solid[y+1][x+2]) closeEdge(start+sub,side,b.z,d.z);
    }

    bool merged[16][16]{};
    if (!lifted) {
        auto flatCell=[&](int x,int y) {
            const auto& p=patches[y][x];
            if (merged[y][x] || p.sub!=1 || p.edge || depths[y][x]<=.04f) return false;
            if (curbBerm[y+1][x+1]>.001f || curbBerm[y+1][x+2]>.001f ||
                curbBerm[y+2][x+1]>.001f || curbBerm[y+2][x+2]>.001f) return false;
            if (job.farLod) return true;
            return curbTop[y][x]==grid[y][x].z && curbTop[y][x+1]==grid[y][x+1].z &&
                   curbTop[y+1][x]==grid[y+1][x].z && curbTop[y+1][x+1]==grid[y+1][x+1].z &&
                   curbAO[y][x]<=.01f && curbAO[y][x+1]<=.01f &&
                   curbAO[y+1][x]<=.01f && curbAO[y+1][x+1]<=.01f;
        };
        const float zTol = job.farLod ? .03f : .015f;
        for (int y=0;y<15;++y) for (int x=0;x<15;++x) {
            if (!flatCell(x,y)) continue;
            float z=grid[y][x].z;
            float dx=grid[y][x+1].z-z,dy=grid[y+1][x].z-z;
            auto fits=[&](int i,int j) {
                return std::abs(grid[y+j][x+i].z-(z+i*dx+j*dy))<zTol;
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
        // Static patches use 1, 2 or 4 subdivisions. Share identical samples
        // across all patch boundaries, retaining discontinuities and skirts.
        int corner[65][65]{};
        for (int y=0;y<16;++y) for (int x=0;x<16;++x) {
            const auto& p=patches[y][x];
            if (!p.sub) continue;
            int step=4/p.sub;
            for (int j=0;j<=p.sub;++j) for (int k=0;k<=p.sub;++k) {
                if (j && j<p.sub && k && k<p.sub) continue;
                int i=p.start+j*(p.sub+1)+k;
                if (!remap[i]) continue;
                int& first=corner[y*4+j*step][x*4+k*step];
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
        if (job.generation==staticGeneration.load(std::memory_order_acquire)) {
            StaticResult res=buildStaticTileMesh(job,reader);
            std::lock_guard<std::mutex> lock(workerMtx);
            // Keep the key reserved until the main thread consumes the result.
            if (!workerStop && res.generation==staticGeneration.load(std::memory_order_acquire))
                workerDone.push_back(std::move(res));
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
    workerFarInFlight.clear();
}

void attachStaticMesh(Tile& t, const std::shared_ptr<StaticMesh>& sm, unsigned now) {
    sm->lastUse=++staticUseTick;
    t.remoteMesh.reset();
    t.localMesh.reset();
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
    recycleDynamicTile(t.gpu);
    t.gpuDirty=false;
    t.lips.reset();
    if (t.surface) {
        memset(t.surface->lastContact,0,sizeof(t.surface->lastContact));
        memset(t.surface->lastFoot,0,sizeof(t.surface->lastFoot));
        t.surface->carGrid.reset();
        t.surface->cellCache.reset();
        t.surface->markAllDirty();
    }
    if (!t.vertices.empty()) std::vector<RwIm3DVertex>().swap(t.vertices);
    if (!t.indices.empty()) std::vector<RwImVertexIndex>().swap(t.indices);
}

bool isInscriptionTile(int x,int y) {
    return (std::abs(x*2*Detail+64-Inscription::AirportX)<124 &&
            std::abs(y*2*Detail+64-Inscription::AirportY)<92) ||
           (std::abs(x*2*Detail+64-Inscription::X)<120 && std::abs(y*2*Detail+64-Inscription::Y)<96) ||
           (std::abs(x*2*Detail+64-Inscription::CreditX)<140 && std::abs(y*2*Detail+64-Inscription::CreditY)<96);
}

bool tileNeedsDeformation(const Tile& t, float range2, unsigned now, bool haveStains) {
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
        if (rm.time && rm.x==t.x && rm.y==t.y && now-rm.time<remoteLifetime && newer(rm.time)) return true;
    }
    if (haveStains) for (const auto& st:stains) {
        if (st.amount && now-st.time<lifetime && newer(st.time) &&
            std::abs(st.x-t.x-4.f)<4.5f && std::abs(st.y-t.y-4.f)<4.5f)
            return true;
    }
    if (isInscriptionTile(t.x,t.y)) return true;
    if (pageCount && range2<=remLim*remLim) {
        const unsigned tw=tilePageWritten[(t.x>>3)&127][(t.y>>3)&127];
        if (tw && now-tw<lifetime && newer(tw)) {
            int bx=t.x>>1, by=t.y>>1;
            // Only interior 2m pages (0..3) own marks on this tile; halo pages
            // (-1, 4) are still sampled during rebuild() for smooth border normals,
            // and touch() already dirties border neighbors when a mark lands near the edge.
            for (int j=0;j<4;++j) for (int i=0;i<4;++i) {
                int px=bx+i, py=by+j;
                auto slot=pageMap[px&511][py&511];
                while (slot) {
                    const auto& pg=pages[slot-1];
                    if (pg.x==px && pg.y==py && now-pg.written<lifetime && newer(pg.written)) return true;
                    slot=pg.next;
                }
            }
        }
    }
    if (showPaths(t,range2)) {
        for (uint32_t zi : zoneGrid.at(t.x+4.f,t.y+4.f)) {
            const auto& z=renderZone(zi);
            if (pathCrosses(z,t,now) && (!hasClean || !t.cleanPathRange || int(z.pathTime-t.cleanAt)>0))
                return true;
        }
    }
    return false;
}

void enqueueStaticJob(const Tile& t, float reference, bool large, const StaticLightParams& lp,
                      const std::shared_ptr<const std::vector<Zone>>& snap, unsigned gen, float priorityScore,
                      bool farLod=false) {
    int level=int(std::round(reference*4));
    StaticKey key{t.x,t.y,level};
    if ((!t.survey || !t.usable || t.survey->level!=level) && staticColdMiss.count(key)) return;
    std::lock_guard<std::mutex> lock(workerMtx);
    auto& inflight=farLod ? workerFarInFlight : workerInFlight;
    if (inflight.count(key) || workerQueue.size()>=4096) return;
    inflight.insert(key);
    StaticJob job{};
    job.x=t.x; job.y=t.y; job.level=level;
    job.reference=reference;
    job.large=large;
    job.legacyLV=t.legacyLV;
    job.farLod=farLod;
    if (t.survey && t.usable && t.survey->level==level) {
        job.hasSurvey=true;
        job.survey=*t.survey;
    }
    job.lp=lp;
    job.generation=gen;
    job.zoneSnap=snap;
    job.localIds=zoneGrid.at(job.x+4.f,job.y+4.f);
    job.recSnap=farLod ? nullptr : recTrackSnap;
    job.priorityScore=priorityScore;
    workerQueue.push_back(std::move(job));
    staticWorkerQueuedMax=std::max(staticWorkerQueuedMax,unsigned(workerQueue.size()));
    workerCv.notify_one();
}

int cachedTileIndexCount = 0;
void drainStaticWorker(unsigned now, bool updateCount) {
    std::vector<StaticResult> ready;
    {
        std::lock_guard<std::mutex> lock(workerMtx);
        if (workerDone.empty()) return;
        ready.swap(workerDone);
        for (const auto& r:ready) (r.farLod ? workerFarInFlight : workerInFlight).erase(r.key);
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
        (r.farLod ? staticFarCache : staticCache)[r.key]=r.mesh;
        int id=tileSlot(r.key[0],r.key[1]);
        if (id && size_t(id)<=tiles.size()) {
            auto& t=tiles[id-1];
            if (t.x==r.key[0] && t.y==r.key[1]) {
                // Jobs are keyed by elevation too. Cache late results, but never
                // apply another deck's survey or mesh to the active road.
                bool large=false;
                float requested=t.refreshed ? t.reference : tileReference(t,large);
                if (int(std::round(requested*4))!=r.key[2]) { ++perf.staleDecks; continue; }
                if (r.mesh->indices.empty() && t.hasMesh()) continue;
                if (r.hasSurvey && (!t.survey || t.survey->level!=r.key[2] || (!t.checked && r.complete))) {
                    t.survey=std::make_unique<Survey>(r.survey);
                    t.usable=true;
                    t.checked=r.complete;
                }
                // Keep the worker's survey but do not reset contact timing with a blank mesh.
                if (!t.deformed && !t.remotePending && !t.touched) {
                    const float dx=t.x+4.f-focusX, dy=t.y+4.f-focusY;
                    const float r2=dx*dx+dy*dy;
                    const bool wantFar=!t.stackedSurvey && (r2>(t.staticMesh && t.staticMesh->farLod ? 56.f*56.f : 64.f*64.f));
                    if (!t.hasMesh() || r.farLod==wantFar) {
                        int prevIdx=int(t.indexCount());
                        attachStaticMesh(t,r.mesh,now);
                        int delta=int(t.indexCount())-prevIdx;
                        cachedTileIndexCount=std::max(0,cachedTileIndexCount+delta);
                        if (updateCount) count+=delta;
                    }
                }
            }
        }
    }
    trimStaticCache();
}

float tileReference(const Tile& tile,bool& large);
void enqueueStripWarmup(float light) {
    unsigned gen=staticGeneration.load(std::memory_order_acquire);
    float moved2=(focusX-stripWarmedX)*(focusX-stripWarmedX)+(focusY-stripWarmedY)*(focusY-stripWarmedY);
    if (stripWarmed && stripWarmedGen==gen && moved2<320.f*320.f &&
        (gpuSnowLit() || (std::abs(light-stripWarmedLight)<=.035f && stripWarmedPreset==snowBrightness)))
        return;
    if (renderCount()==0) return;
    ensureStaticWorker();
    auto snap=getZonesSnapshot();
    auto lp=captureLightParams(light);
    stripWarmed=true;
    stripWarmedGen=gen;
    stripWarmedLight=light;
    stripWarmedPreset=snowBrightness;
    stripWarmedX=focusX;
    stripWarmedY=focusY;
    // Free D3D9 VB/IB handles on distant off-screen meshes (> 560 m) and drop very far
    // meshes (> 1100 m, e.g. LV after teleporting to LS) to protect 32-bit VA space.
    auto pruneFarMap=[&](auto& cache) {
        for (auto it=cache.begin(); it!=cache.end();) {
            float dx=it->first[0]+4.f-focusX, dy=it->first[1]+4.f-focusY;
            float d2=dx*dx+dy*dy;
            if (d2>1100.f*1100.f) {
                if (it->second) it->second->gpu.reset();
                it=cache.erase(it);
            } else {
                if (d2>560.f*560.f && it->second && it->second->gpu) it->second->gpu.reset();
                ++it;
            }
        }
    };
    pruneFarMap(staticCache);
    pruneFarMap(staticFarCache);
    // Warm only within draw range (520 m) so speculative warmup never thrashes the cache.
    constexpr float WarmRadius=520.f;
    std::set<std::pair<int,int>> seen;
    for (const auto& z:zones) {
        float ex=z.rx*(z.rectangle?1.f:1.14f), ey=z.ry*(z.rectangle?1.f:1.14f);
        if (z.x+ex<focusX-WarmRadius || z.x-ex>focusX+WarmRadius ||
            z.y+ey<focusY-WarmRadius || z.y-ey>focusY+WarmRadius) continue;
        int x0=int(std::floor(std::max(focusX-WarmRadius,z.x-ex)/8.f))*8;
        int y0=int(std::floor(std::max(focusY-WarmRadius,z.y-ey)/8.f))*8;
        int x1=int(std::ceil(std::min(focusX+WarmRadius,z.x+ex)/8.f))*8;
        int y1=int(std::ceil(std::min(focusY+WarmRadius,z.y+ey)/8.f))*8;
        for (int x=x0;x<x1;x+=8) for (int y=y0;y<y1;y+=8) {
            float dx=x+4.f-focusX, dy=y+4.f-focusY;
            if (dx*dx+dy*dy>WarmRadius*WarmRadius) continue;
            if (z.surface && !z.surface->intersects(x-z.x+z.rx,y-z.y+z.ry)) continue;
            seen.insert({x,y});
        }
    }
    std::vector<std::pair<int,int>> ordered(seen.begin(),seen.end());
    std::sort(ordered.begin(),ordered.end(),[](const std::pair<int,int>& a,const std::pair<int,int>& b){
        float da=(a.first+4.f-focusX)*(a.first+4.f-focusX)+(a.second+4.f-focusY)*(a.second+4.f-focusY);
        float db=(b.first+4.f-focusX)*(b.first+4.f-focusX)+(b.second+4.f-focusY)*(b.second+4.f-focusY);
        return da<db;
    });
    // Leave room for the 2048 resident tiles in the 2560-entry cache.
    // Active tiles already have a higher-priority enqueue path.
    size_t spare=MaxStaticCache-2048;
    for (const auto& xy:ordered) {
        if (!spare) break;
        int id=tileSlot(xy.first,xy.second);
        if (id && size_t(id)<=tiles.size() && tiles[id-1].x==xy.first && tiles[id-1].y==xy.second) continue;
        --spare;
        Tile tmp{xy.first,xy.second};
        bool large=false;
        float ref=tileReference(tmp,large);
        int level=int(std::round(ref*4));
        StaticKey key{xy.first,xy.second,level};
        float dx=xy.first+4.f-focusX, dy=xy.second+4.f-focusY;
        float d2=dx*dx+dy*dy;
        bool warmFar=(d2>64.f*64.f) && (stackedSurveys.count({xy.first,xy.second})==0);
        auto& dstCache=warmFar ? staticFarCache : staticCache;
        auto it=dstCache.find(key);
        if (it!=dstCache.end() && it->second && staticLightingMatches(*it->second,light)) continue;
        std::lock_guard<std::mutex> lock(workerMtx);
        if (workerQueue.size()>=512) break;
        auto& inflight=warmFar ? workerFarInFlight : workerInFlight;
        if (staticColdMiss.count(key) || inflight.count(key)) continue;
        inflight.insert(key);
        StaticJob job{};
        job.x=xy.first; job.y=xy.second; job.level=level;
        job.reference=ref;
        job.large=large;
        job.legacyLV=coveredTile(xy.first,xy.second,ref);
        job.farLod=warmFar;
        job.lp=lp;
        job.generation=gen;
        job.zoneSnap=snap;
        job.localIds=zoneGrid.at(job.x+4.f,job.y+4.f);
        job.recSnap=warmFar ? nullptr : recTrackSnap;
        job.priorityScore=2e7f+d2; // Below active visible tiles, runs in spare background time
        workerQueue.push_back(std::move(job));
        staticWorkerQueuedMax=std::max(staticWorkerQueuedMax,unsigned(workerQueue.size()));
    }
    workerCv.notify_one();
}

namespace Snowball { void buildShell(SnowFigure&,float,float,float,const BallMath::Spin&); }
// Local +Y faces the viewer who placed the figure. All pieces share one draw.
void buildSnowman(SnowFigure& f,float light,float seconds=0) {
    auto& m=f.mesh;
    m.vertices.clear();
    m.indices.clear();
    m.gpuDirty=true;
    m.brightness=light;
    m.x=int(std::floor(f.base.x))-4;
    m.y=int(std::floor(f.base.y))-4;
    if(f.baseRadius && !f.brokenAt)
        Snowball::buildShell(f,light,f.baseRadius,f.baseCenterZ,f.baseSpin);
    m.reference=f.base.z+1.f+.90f*f.size;
    float warmth=snowWarmth();
    constexpr unsigned coal=0x20202b,berry=0x982738,wood=0x583625,orange=0xed6916;
    const bool handmade=f.style!=SnowLook::Classic;
    const float lean=f.style==SnowLook::Twigs?-.045f:f.style==SnowLook::Wool?.036f:f.style==SnowLook::Cap?-.026f:0;
    const SnowLook::Fall body(2,seconds,f.size,f.hit,f.layerLift),head(3,seconds,f.size,f.hit,f.layerLift);
    const float elapsed=seconds/std::sqrt(f.size);
    const float slump=f.brokenAt?Angel::ease((elapsed-.04f)/.46f):0;
    const float melt=f.brokenAt?1-Angel::ease((seconds-4.2f)/1.8f):1;
    int group=1;
    auto oval=[&](float x,float y,float z,float rx,float ry,float rz,unsigned rgb=0,int n=8,float tilt=0.f) {
        const auto& fall=group==3?head:body;
        if(f.brokenAt && group>=2 && fall.crush>=1) return;
        int start=int(m.vertices.size());
        float c=std::cos(tilt),s=std::sin(tilt);
        const float turn=f.brokenAt && group>=2?fall.tilt:0;
        const float cs=std::cos(turn),sn=std::sin(turn);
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
                float scale=rgb==orange ? 1.f-.8f*v : 1.f+(handmade?(z>1.2f?.055f:.095f):(z>1.2f?.026f:.055f))*grain;
                float side=x+(rx*u*c+rz*w*s)*scale,front=y+ry*v*(rgb ? 1.f : scale);
                float height=z+(rz*w*c-rx*u*s)*scale;
                if(group>=2){
                    float pivot=group==3?1.38f:.90f;
                    side+=lean*(group==3?1.55f:1.f);
                    if(group==3) height+=lean*side*2.7f;
                    height+=f.layerLift;
                    if(f.brokenAt){
                        float lateral=side*f.hit.dx+front*f.hit.dy;
                        float offset=(cs-1)*lateral+sn*(height-pivot);
                        float shrink=1-fall.crush;
                        side=(side+offset*f.hit.dx)*shrink+fall.slide*f.hit.dx;
                        front=(front+offset*f.hit.dy)*shrink+fall.slide*f.hit.dy;
                        height=(pivot+f.layerLift+fall.drop+cs*(height-pivot-f.layerLift)-sn*lateral)*shrink;
                    }
                } else if(group==1 && f.brokenAt){
                    height*=1-.66f*slump;
                    side*=1+.22f*slump; front*=1+.22f*slump;
                }
                if(f.brokenAt) height=std::max(-.035f,height*melt);
                float wx=f.base.x+(f.fy*side+f.fx*front)*f.size,wy=f.base.y+(-f.fx*side+f.fy*front)*f.size;
                float wz=f.base.z+height*f.size;
                auto* out=&m.vertices.emplace_back();
                RwIm3DVertexSetPos(out,wx,wy,wz);
                out->objNormal={0.f,0.f,0.f};
                out->u=0;
                out->v=-1; // Vertical surfaces need height in the grain projection.
                float shade=light*(.84f+.14f*w-.105f*u+.06f*v);
                if (!rgb) {
                    float contact=1.f-.13f*saturate((.27f-(wz-f.base.z)/f.size)*4.f);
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
#include "SnowmanDebris.inc"
    // Lift the arriving ball in an arc and pack it into the new layer.
    auto layer=[&](int stage,float z,float xRadius,float yRadius,float zRadius,int segments){
        if(!f.stackAt || stage!=f.stage){
            oval(0,0,z,xRadius,yRadius,zRadius,0,segments);
            return;
        }
        float t=Angel::ease(seconds/.62f),u=1-t;
        float dx=(f.stackFrom.x-f.base.x)/f.size,dy=(f.stackFrom.y-f.base.y)/f.size;
        float h=(f.stackFrom.z-f.base.z)/f.size-f.layerLift;
        float r=f.stackRadius/f.size;
        oval((dx*f.fy-dy*f.fx)*u,(dx*f.fx+dy*f.fy)*u,
             h*u+z*t+4*t*u*(stage==1?.04f:.53f),
             r*u+xRadius*t,r*u+yRadius*t,r*u+zRadius*t,0,segments);
    };
    if(!f.baseRadius) layer(1,.32f,.49f,.48f,.46f,28);
    else if(f.brokenAt) oval(0,0,.32f+f.layerLift,.49f,.49f,.49f,0,32);
    for (int i=0;i<(handmade?8:11);++i) {
        float a=i*6.2831853f/11,r=.165f+.02f*(i%3);
        if(handmade){
            a=i*2.39996f;
            r=.083f+.034f*(i%4);
        }
        oval(.39f*std::cos(a),.38f*std::sin(a),.025f,r,r,r*.75f,0,8);
    }
    if(f.stage==1) return;
    group=2;
    layer(2,.90f,.37f,.35f,.37f,24);
    if(f.stage==2) return;
    group=3;
    layer(3,1.38f,.272f,.26f,.27f,24);
    if(f.stackAt) return;
    if(handmade){
#include "SnowmanDetails.inc"
        return;
    }
    for (int t:{-1,1}) {
        group=3;
        oval(t*.093f,.24f,1.43f,.032f,.028f,.034f,coal);
        group=2;
        oval(t*.515f,0,.99f,.03f,.03f,.286f,wood,10,t*1.14f);
        oval(t*.66f,0,1.135f,.018f,.018f,.115f,wood,8,t*.22f);
    }
    group=3;
    oval(0,.334f,1.365f,.052f,.13f,.051f,orange,12);
    for (int i=-2;i<=2;++i) oval(i*.049f,.238f-.004f*i*i,1.275f+.009f*i*i,.017f,.018f,.018f,coal);
    group=2;
    for (int i=-1;i<=1;++i) oval(0,.36f-.025f*i*i,.89f+.128f*i,.033f,.027f,.032f,coal);
    oval(0,0,1.168f,.296f,.29f,.097f,berry,20);
    oval(.149f,.319f,.978f,.065f,.048f,.248f,berry,12,-.19f);
    oval(.18f,.323f,.821f,.055f,.044f,.017f,0,10,-.19f);
    group=3;
    oval(0,0,1.583f,.27f,.27f,.19f,berry,16);
    oval(0,0,1.537f,.29f,.29f,.061f,0,20);
    oval(.042f,0,1.783f,.076f,.076f,.074f,0,12);
}

#include "Snowball.inc"
#include "SnowToss.inc"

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
    if(!ambient) figures.back().style=SnowLook::next();
    return true;
}

void snowman(const char* args) {
    if (args && !_stricmp(args,"undo")) {
        for (size_t i=figures.size();i>0;--i) if (!figures[i-1].ambient && !figures[i-1].ballRadius) {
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
    if(args && !_stricmp(args,"style")){
        const auto& p=player->GetPosition();
        SnowFigure* target=nullptr;
        float best=8.f;
        for(auto& f:figures){
            if(f.ballRadius || f.brokenAt || f.ambient || f.stackAt || (f.stage && f.stage!=3)) continue;
            float d=std::hypot(p.x-f.base.x,p.y-f.base.y);
            if(d<best && std::abs(p.z-f.base.z)<3){target=&f;best=d;}
        }
        if(!target){notifySnow("Stand near a completed snowman you built.");return;}
        target->style=(target->style+1)%SnowLook::Count;
        target->mesh.brightness=-10.f;
        char line[96];
        sprintf_s(line,"Snowman: %s. Use /snowman style to cycle.",SnowLook::names[target->style]);
        notifySnow(line);
        return;
    }
    if (args && *args) { SampUtils::AddChatMessage("Use /snowman, /snowman style or /snowman undo."); return; }
    if (Snowball::useForSnowman(player)) return;
    if (std::count_if(figures.begin(),figures.end(),[](auto& f){return !f.ambient && !f.ballRadius;})>=8) {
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
        float range=1.f+.62f*f.size;
        if (f.ballRadius || f.brokenAt || dx*dx+dy*dy>range*range || dx*dir.x+dy*dir.y<.1f) continue;
        for (auto bone:{BONE_LEFTHAND,BONE_RIGHTHAND}) {
            CVector hand=p;
            player->GetBonePosition(hand,bone,false);
            float h=(hand.z-f.base.z)/f.size;
            float reach=h-f.layerLift<.7f?.66f:.55f;
            if (!f.stackAt && h>-.05f && h-f.layerLift<(f.stage==1?.81f:f.stage==2?1.27f:1.78f) &&
                std::hypot(hand.x-f.base.x,hand.y-f.base.y)<reach*f.size) {
                f.brokenAt=now;
                float x=(hand.x-f.base.x)/f.size,y=(hand.y-f.base.y)/f.size;
                float inv=1.f/std::max(.01f,std::hypot(dx,dy));
                f.hit={x*f.fy-y*f.fx,x*f.fx+y*f.fy,h,
                       (dx*f.fy-dy*f.fx)*inv,(dx*f.fx+dy*f.fy)*inv};
                swing=0;
                return;
            }
        }
    }
}

void driveOverSnowmen(CVehicle* car,unsigned now) {
    static CVehicle* previous=nullptr;
    static unsigned when=0;
    static Angel::V last{};
    if(!car || figures.empty() || !car->m_matrix || !roadVehicle(car->m_nVehicleSubClass)){
        previous=nullptr;
        return;
    }
    auto vector=[](const CVector& v){return Angel::V{v.x,v.y,v.z};};
    auto from=last;
    float dt=previous==car ? (now-when)*.001f : 0.f;
    previous=car; when=now; last=vector(car->GetPosition());
    if(!dt || dt>.20f) return;
    auto* col=car->GetColModel();
    if(!col) return;
    const auto& box=col->m_boundBox;
    SnowLook::Drive sweep{from,last,vector(car->GetRight()),vector(car->GetForward()),vector(car->GetUp()),
                          vector(box.m_vecMin),vector(box.m_vecMax)};
    for(auto& f:figures){
        if(f.ballRadius || f.brokenAt) continue;
        SnowLook::Hit hit;
        if(!sweep.impact(vector(f.base),f.size,f.stage,dt,hit,f.layerLift)) continue;
        f.stackAt=0;
        f.brokenAt=now;
        f.hit={hit.x*f.fy-hit.y*f.fx,hit.x*f.fx+hit.y*f.fy,hit.z,
               hit.dx*f.fy-hit.dy*f.fx,hit.dx*f.fx+hit.dy*f.fy,hit.force};
    }
}

void updateSnowmen(CVector p,float light,unsigned now) {
    driveOverSnowmen(FindPlayerVehicle(),now);
    punchSnowman(FindPlayerPed(),p,now);
    figures.erase(std::remove_if(figures.begin(),figures.end(),[&](const auto& f){
        return f.brokenAt && now-f.brokenAt>=6000;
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
        if (f.ballRadius) {
            if (f.mesh.indices.empty() || std::abs(light-f.mesh.brightness)>.035f) Snowball::build(f,light);
        } else if (f.brokenAt) {
            unsigned age=now-f.brokenAt;
            // Hold the settled pile without resubmitting its mesh every tick.
            if(f.debrisFrame<3000 || age>=4200 || std::abs(light-f.mesh.brightness)>.035f){
                buildSnowman(f,light,age*.001f);
                f.debrisFrame=age;
            }
        }
        else if (f.stackAt) {
            unsigned age=now-f.stackAt;
            if(age>=620) f.stackAt=0;
            buildSnowman(f,light,age*.001f);
        }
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
    if (isSampLoaded() || CTimer::m_UserPause || SampUtils::IsInputActive())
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
            else if (endsWith("SNOWANGEL")) { SnowAngel::command(""); len=0; buf[0]=0; }
            else if (endsWith("SNOWTHROW")) { SnowToss::command(""); len=0; buf[0]=0; }
            else if (endsWith("SNOWBALL")) { Snowball::command(""); len=0; buf[0]=0; }
            else if (endsWith("SNOWMAN")) { snowman(""); len=0; buf[0]=0; }
            else if (endsWith("SNOWHELP")) { snowbank("help"); len=0; buf[0]=0; }
        }
        prev[i]=down;
    }
}
void streamTiles(float light,unsigned now,bool extra,bool betweenTicks=false);
void update() {
    if (!configured) initializeSnow();
    static bool queued=false;
    if (!queued) {
        SampUtils::RegisterChatCommand("snowbank",snowbank);
        SampUtils::RegisterChatCommand("snowman",snowman);
        SampUtils::RegisterChatCommand("snowangel",SnowAngel::command);
        SampUtils::RegisterChatCommand("snowball",Snowball::command);
        SampUtils::RegisterChatCommand("snowthrow",SnowToss::command);
        queued=true;
    }
    SampUtils::ProcessChatCommands();
    processSingleplayerCheats();
    stepAutoBake();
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
        nextCheck=now+2000;
    }
    auto* player=FindPlayerPed();
    if (!active || !player || CGame::currArea || player->m_nAreaCode) {
        Snowball::release(); SnowToss::cancel();
        preview.clear();
        if (!tiles.empty()) { tiles.clear(); rescan=true; }
        if (editor.index>=0) finishEdit(false);
        count=0;
        cachedTileIndexCount=0;
        return;
    }
    const bool tick=rescan || now-lastUpdate>=32;
    if (tick) lastUpdate=now;
    count=0;
    auto* car=FindPlayerVehicle();
    CEntity* actor=car ? static_cast<CEntity*>(car) : static_cast<CEntity*>(player);
    if (!actor->m_matrix) return;
    if (trackRec.active) stepTrackRecorder(player,car);
    auto p=actor->GetPosition();

    // Sample displacement so free flight and vehicles use the same hysteresis.
    static unsigned sampleTime=0;
    static float sampleX=0,sampleY=0;
    unsigned dt=now-sampleTime;
    if (dt>=100) {
        float speed=1000.f*std::hypot(p.x-sampleX,p.y-sampleY)/dt;
        static unsigned lastFast=0;
        if (sampleTime && dt<500 && speed>(fastTravel?10.f:16.f)) lastFast=now;
        fastTravel=lastFast && now-lastFast<850;
        sampleX=p.x; sampleY=p.y; sampleTime=now;
    }
    if (fastTravel) ++fastFrames;
    focusX=p.x; focusY=p.y; focusZ=p.z;
    static unsigned lastScan;
    static CVector lastCenter{0,0,0};
    static float lastCamFx=0.f, lastCamFy=0.f;
    bool camTurned=false;
    float curCamFx=0.f, curCamFy=0.f;
    if (auto* cam=RwCameraGetCurrentCamera()) {
        if (auto* frame=RwCameraGetFrame(cam)) {
            const auto& at=RwFrameGetLTM(frame)->at;
            float l=std::hypot(at.x,at.y);
            if (l>1e-4f) {
                curCamFx=at.x/l; curCamFy=at.y/l;
                if (lastScan && (curCamFx*lastCamFx + curCamFy*lastCamFy) < 0.985f) camTurned=true;
            }
        }
    }
    const unsigned scanInterval=(!camTurned && tiles.size()>=128) ? 3000u : 500u;
    const float scanMoveDist=fastTravel ? 16.f : 5.f;
    bool didScan=false;
    if (tick && (rescan || !lastScan || (camTurned && now-lastScan>350) || now-lastScan>scanInterval || std::hypot(p.x-lastCenter.x,p.y-lastCenter.y)>scanMoveDist)) {
        rescan=false;
        didScan=true;
        auto scanStart=Clock::now();
        lastScan=now;
        lastCenter=p;
        lastCamFx=curCamFx; lastCamFy=curCamFy;
        // Resident tiles beyond the nearest 768 are capped at 510 m; never scan 515-750 m when already populated.
        const float effDist=(tiles.size()>=768 && drawDistance>515.f) ? 515.f : drawDistance;
        struct Candidate { int x,y; float d,rank; bool lv,visible=false,live=false; };
        static std::vector<Candidate> candidates;
        candidates.clear();
        // Window width is below 192 grid squares at the maximum radius.
        static int slots[192][192];
        memset(slots,0,sizeof slots);
        auto slot=[](int x,int y)->int& {return slots[(x/8%192+192)%192][(y/8%192+192)%192];};
        auto visitZone=[&](size_t zi) {
            auto& zone=renderZone(zi);
            // Avoid enumerating distant road links that cannot enter the resident set.
            if ((zone.rectangle==3 || zone.ramp) && (std::abs(zone.x-p.x)>zone.rx+515.f ||
                                     std::abs(zone.y-p.y)>zone.ry+515.f)) return;
            float ex=zone.rx*(zone.rectangle?1.f:1.14f),ey=zone.ry*(zone.rectangle?1.f:1.14f);
            float gap=std::hypot(std::max(0.f,std::abs(zone.x-p.x)-ex),std::max(0.f,std::abs(zone.y-p.y)-ey));
            // A quick return across the streaming boundary must not roll a fresh layout.
            if (gap>effDist+16.f) {
                if (zone.visited) {
                    if (!zone.pathAwaySince) zone.pathAwaySince=now;
                    if (now-zone.pathAwaySince>=300000u && now-zone.pathTime>=lifetime)
                        zone.visited=false;
                }
                return;
            }
            zone.pathAwaySince=0;
            if (gap>effDist+6.f) return;
            if (ambientTracks && zone.rectangle<3 && !zone.visited && gap<=140.f) choosePath(zone,now);

            int x0=int(std::floor(std::max(zone.x-ex,p.x-effDist-4)/8))*8;
            int y0=int(std::floor(std::max(zone.y-ey,p.y-effDist-4)/8))*8;
            for(int x=x0;x<std::min(zone.x+ex,p.x+effDist);x+=8)
                for(int y=y0;y<std::min(zone.y+ey,p.y+effDist);y+=8) {
                    float dx=x+4.f-p.x,dy=y+4.f-p.y,d=dx*dx+dy*dy;
                    if (d>effDist*effDist) continue;
                    if (!zone.rectangle) {
                        float ax=std::max(0.f,std::abs(x+4.f-zone.x)-4)/zone.rx;
                        float ay=std::max(0.f,std::abs(y+4.f-zone.y)-4)/zone.ry;
                        if (ax*ax+ay*ay>1.3f) continue;
                    }
                    int& id=slot(x,y);
                    if (id) continue;
                    if (zone.rectangle==3) {
                        float ax=x+4.f-zone.x, ay=y+4.f-zone.y;
                        float t=std::clamp(ax*zone.ux+ay*zone.uy,-zone.dx,zone.dx);
                        if (std::hypot(ax-t*zone.ux,ay-t*zone.uy)>std::max({zone.dy,zone.leftFill,zone.rightFill})+5.66f) continue;
                    }
                    if (zone.surface && !zone.surface->intersects(x-zone.x+zone.rx,y-zone.y+zone.ry)) continue;
                    bool lv=coveredTile(x,y,zone.referenceAt(x+4.f,y+4.f));
                    int old=tileSlot(x,y);
                    bool kept=old && size_t(old)<=tiles.size() && tiles[old-1].x==x && tiles[old-1].y==y;
                    // Do not evict the recently driven stretch on a camera turn.
                    // Keep the existing resident cap and the nearest 768 slots.
                    bool live=d<260.f*260.f && playerTrail(x,y,now);
                    candidates.push_back({x,y,d,std::sqrt(d)-(kept?16.f:0.f),lv,false,live});
                    id=int(candidates.size());
                }
        };
        if (ambientTracks) {
            for (size_t zi=0;zi<renderCount();++zi) visitZone(zi);
        } else {
            zoneGrid.ensure();
            static std::vector<unsigned> seenZone;
            static unsigned scanEpoch=0;
            const size_t rc=renderCount();
            if (seenZone.size()<rc) seenZone.resize(rc,0);
            if (++scanEpoch==0) { std::fill(seenZone.begin(),seenZone.end(),0); scanEpoch=1; }
            const float rad=effDist+16.f;
            int cx0=ZoneGrid::cellOf(p.x-rad), cx1=ZoneGrid::cellOf(p.x+rad);
            int cy0=ZoneGrid::cellOf(p.y-rad), cy1=ZoneGrid::cellOf(p.y+rad);
            for (int cy=cy0;cy<=cy1;++cy) for (int cx=cx0;cx<=cx1;++cx) {
                for (uint32_t zi : zoneGrid.buckets[cy*ZoneGrid::Cells+cx]) {
                    if (seenZone[zi]==scanEpoch) continue;
                    seenZone[zi]=scanEpoch;
                    visitZone(zi);
                }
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
                return c.d>510.f*510.f;
            });
            candidates.erase(end,candidates.end());
            // Bound additional distant tiles independently of placement count.
            // Prefer in-frustum tiles ahead of the camera on ALL roads (not only LV).
            if (candidates.size()>2048) {
                auto* cam=RwCameraGetCurrentCamera();
                // Test each distant candidate once, outside the partition comparator.
                if (cam) for (size_t i=limit;i<candidates.size();++i) {
                    auto& c=candidates[i];
                    RwSphere bounds{{c.x+4.f,c.y+4.f,p.z},18.f};
                    c.visible=RwCameraFrustumTestSphere(cam,&bounds)!=rwSPHEREOUTSIDE;
                }
                std::nth_element(candidates.begin()+limit,candidates.begin()+2048,candidates.end(),
                    [](const Candidate& a,const Candidate& b) {
                        if (a.live!=b.live) return a.live;
                        if (a.visible!=b.visible) return a.visible;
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
        static std::vector<Tile> next;
        next.reserve(std::max(limit,candidates.size()));
        for (const auto& c:candidates) {
            int id=tileSlot(c.x,c.y);
            if (id && size_t(id)<=tiles.size() && tiles[id-1].x==c.x && tiles[id-1].y==c.y && tiles[id-1].legacyLV==c.lv)
                next.push_back(std::move(tiles[id-1]));
            else {
                if (c.live) ++perf.liveReentries;
                next.push_back(Tile{c.x,c.y});
                next.back().legacyLV=c.lv;
                next.back().stackedSurvey=stackedSurveys.count({c.x,c.y})!=0;
                auto& tile=next.back();
                if (tile.stackedSurvey) findDeckPair(tile);
                if (tile.lowerLevel==tile.upperLevel) {
                    float mlMin=0.f, mlMax=0.f;
                    if (isMultiLevelTile(c.x,c.y,mlMin,mlMax)) {
                        auto snapLevel=[&](float targetZ) -> int {
                            int target=int(std::round(targetZ*4.f));
                            auto it=bundledSurveys.lower_bound({c.x,c.y,target-10});
                            int best=target, bestDiff=11;
                            for (; it!=bundledSurveys.end() && it->first[0]==c.x && it->first[1]==c.y && it->first[2]<=target+10; ++it) {
                                int d=std::abs(it->first[2]-target);
                                if (d<bestDiff) { bestDiff=d; best=it->first[2]; }
                            }
                            return best;
                        };
                        int lo=snapLevel(mlMin), hi=snapLevel(mlMax);
                        if (hi-lo>=16) {
                            tile.lowerLevel=lo;
                            tile.upperLevel=hi;
                            tile.stackedSurvey=true;
                        }
                    }
                }
                if (auto it=interchangeLevels.find({c.x,c.y});it!=interchangeLevels.end()) {
                    tile.interchange=it->second;
                    tile.stackedSurvey=true;
                    for (int level:tile.interchange) if (level) {
                        if (std::abs(tile.lowerLevel-level)<16) tile.lowerLevel=0;
                        if (std::abs(tile.upperLevel-level)<16) tile.upperLevel=0;
                    }
                }
            }
        }
        tiles.swap(next);
        next.clear();
        memset(tileSlots,0,sizeof tileSlots);
        cachedTileIndexCount=0;
        for (size_t i=0;i<tiles.size();++i) {
            tileSlot(tiles[i].x,tiles[i].y)=int(i+1);
            cachedTileIndexCount+=int(tiles[i].indexCount());
        }
        perf.scanMs+=elapsedMs(scanStart);
    }
    float hour=float(CClock::ms_nGameClockHours)+CClock::ms_nGameClockMinutes/60.f;
    float light=snowDayLight(hour);
    Snowball::updateBall(player,light,now);
    SnowToss::step(player,light,now);
    if (tick) updateSnowmen(p,light,now);
    else for (const auto& f:figures) count+=int(f.mesh.indices.size());
    if (tiles.empty()) return;
    if (tick) {
        activeCells=0;
        for (const auto& t:tiles) activeCells+=t.cells;
        probeBudget=1350;
    }
    // Sample the local walking pose separately from the world update.
    const unsigned stampsBeforeLocal=stamps;
    if (tick || (!car && !local.deep && !fastTravel && now-local.previous>=8)) {
        localStamp=true;
        if (car || snowDepth(p.x,p.y,p.z,1.f)>0 || snowDepth(p.x,p.y,p.z-.95f,1.f)>0) imprint(local,actor,car,p,now);
        else local.lastActor=nullptr;
        localStamp=false;
    }
    const bool localStamped=(stamps!=stampsBeforeLocal);
    const unsigned stampsBeforeRemote=stamps;
    if (tick) {
        auto walkStart=Clock::now();
        updateWalkers(player,p,now);
        perf.walkMs+=elapsedMs(walkStart);
        updateCars(car,p,now);
    }
    const bool remoteStamped=(stamps!=stampsBeforeRemote);

    // Keep recording the same live traffic in both hidden benchmark phases.
    if (bench.phase==4) {
        count+=cachedTileIndexCount;
        return;
    }

    streamLight=light;
    static bool scanNeedsStream=false;
    // Never stack a full tile rescan with synchronous mesh rebuilds on the same frame,
    // unless a live local or remote contact just stamped.
    if (didScan && cachedTileIndexCount>0 && !localStamped && !remoteStamped) {
        scanNeedsStream=true;
        drainStaticWorker(now,false);
        count+=cachedTileIndexCount;
        return;
    }
    // Between 32 ms world ticks when not fast-travelling and no fresh local step landed,
    // drain completed background static meshes without re-sweeping all 2048 tiles at 140 Hz.
    if (!tick && !fastTravel && !localStamped && !scanNeedsStream) {
        ++lightFrames;
        drainStaticWorker(now,false);
        count+=cachedTileIndexCount;
        return;
    }
    scanNeedsStream=false;
    // At speed a contact tick can dirty several tiles. Let intervening
    // frames drain the player's own fresh tire tracks; remote traffic updates on the 32ms tick.
    if (fastTravel && !tick) {
        for (const auto& t:tiles) {
            if (!t.localTirePending || !t.usable ||
                (t.refreshed && now-t.refreshed<20u)) continue;
            float dx=t.x+4.f-focusX,dy=t.y+4.f-focusY;
            if (dx*dx+dy*dy>45.f*45.f) continue;
            if (now-t.dirty>350u) continue;
            if (dx*dx+dy*dy>=24.f*24.f) {
                RwSphere bounds{{t.x+4.f,t.y+4.f,t.reference-1.f},18.f};
                auto* view=RwCameraGetCurrentCamera();
                if (view && RwCameraFrustumTestSphere(view,&bounds)==rwSPHEREOUTSIDE) continue;
            }
            streamTiles(light,now,false,true);
            return;
        }
        ++lightFrames;
        drainStaticWorker(now,false);
        Tile* due=nullptr;
        for (auto& t:tiles) {
            if (!t.deformed || !t.touched || !t.refreshed || t.remotePending ||
                int(t.dirty-t.refreshed)>0 || int(now-t.nextChange)<0 ||
                (!t.legacyLV && (!t.survey || !t.usable))) continue;
            if (!due || int(t.nextChange-due->nextChange)<0) due=&t;
        }
        if (due) {
            int prevIdx=int(due->indexCount());
            due->touched=false;
            due->brightness=light;
            rebuild(*due,due->reference,now,light,false);
            due->touched=due->touched || due->cells!=0;
            cachedTileIndexCount=std::max(0,cachedTileIndexCount+int(due->indexCount())-prevIdx);
            ++perf.refill;
            ++perf.idleRefills;
        }
        count+=cachedTileIndexCount;
        return;
    }
    streamTiles(light,now,false);
}

bool isMultiLevelTile(int tx,int ty,float& minCovZ,float& maxCovZ) {
    const float cx=tx+4.f, cy=ty+4.f;
    const auto& bucket=zoneGrid.at(cx,cy);
    minCovZ=1e9f;
    maxCovZ=-1e9f;
    int covCount=0;
    for (uint32_t zi : bucket) {
        const auto& z=renderZone(zi);
        if (z.surface) {
            if (std::abs(cx-z.x)>z.rx+2.f || std::abs(cy-z.y)>z.ry+2.f) continue;
            if (!z.surface->intersects(tx-z.x+z.rx,ty-z.y+z.ry)) continue;
            float h=z.referenceAt(cx,cy);
            minCovZ=std::min(minCovZ,h);
            maxCovZ=std::max(maxCovZ,h);
            ++covCount;
        } else if (z.rectangle==3) {
            float ax=cx-z.x, ay=cy-z.y;
            float t=std::clamp(ax*z.ux+ay*z.uy,-z.dx,z.dx);
            float perp=std::max(0.f,std::hypot(ax-t*z.ux,ay-t*z.uy)-z.dy);
            if (perp>4.5f) continue;
            float h=z.referenceAt(cx,cy);
            minCovZ=std::min(minCovZ,h);
            maxCovZ=std::max(maxCovZ,h);
            ++covCount;
        }
    }
    return covCount>=2 && (maxCovZ-minCovZ)>5.0f;
}

float tileReference(const Tile& tile,bool& large) {
    if (tile.x==1528 && tile.y==-1040) { large=false; return 24.5f; }
    if (tile.x==1552 && tile.y==-1064) { large=false; return 24.25f; }
    if (float ref=hillsideSurveyRef(tile.x,tile.y)) { large=false; return ref; }
    if (farmTile(tile.x,tile.y)) { large=true; return farmHeight(tile.x*2+8,tile.y*2+8)+1.f; }
    float cx=tile.x+4.f, cy=tile.y+4.f;
    const auto& bucket=zoneGrid.at(cx,cy);
    // A baked crossing has independent road and deck surveys. Follow the
    // player's elevation across the approach instead of flipping at 55 m.
    for (int level:tile.interchange) if (level && std::abs(level*.25f-focusZ)<4.f) {
        large=true;
        return level*.25f;
    }
    if (tile.stackedSurvey) {
        if (cableCrossing(tile.x,tile.y)) {
            auto upper=bundledSurveys.lower_bound({tile.x,tile.y,64});
            if (upper!=bundledSurveys.end() && upper->first[0]==tile.x &&
                upper->first[1]==tile.y && bundledSurveys.count({tile.x,tile.y,45})) {
                large=true;
                return focusZ>=13.f ? upper->first[2]*.25f : 11.25f;
            }
        }
        if (lvBridgeDeck(tile.x,tile.y) && focusZ>=10.f) {
            auto upper=bundledSurveys.lower_bound({tile.x,tile.y,45});
            if (upper!=bundledSurveys.end() && upper->first[0]==tile.x && upper->first[1]==tile.y) {
                large=true;
                return upper->first[2]*.25f;
            }
        }
        auto it=bundledSurveys.lower_bound({tile.x,tile.y,-32768});
        float best=4.5f,ref=0.f;
        for (;it!=bundledSurveys.end() && it->first[0]==tile.x && it->first[1]==tile.y;++it) {
            float h=it->first[2]*.25f;
            float diff=std::abs(h-focusZ);
            if (diff<best) { best=diff; ref=h; }
        }
        if (best<4.5f) { large=true; return ref; }
        if (tile.refreshed && tile.hasMesh()) { large=true; return tile.reference; }
    }
    // Nearby lower ramps have saved texture masks but the upper deck is a
    // path link. Select its height explicitly unless travelling underneath.
    if (stackTile(tile.x,tile.y)) {
        float nearest=1e6f,deck=0;
        for (auto id:bucket) {
            const auto& z=renderZone(id);
            if (z.rectangle!=3 || z.z<=56 || std::abs(z.uy)<.95f) continue;
            float ax=cx-z.x,ay=cy-z.y;
            float t=std::clamp(ax*z.ux+ay*z.uy,-z.dx,z.dx);
            float d=std::hypot(ax-t*z.ux,ay-t*z.uy);
            if (d<nearest && d<=z.dy+5.66f) { nearest=d; deck=z.referenceAt(cx,cy); }
        }
        if (deck && (focusZ>=deck-4.f || std::hypot(cx-focusX,cy-focusY)>55.f)) {
            large=true;
            return deck;
        }
    }
    // Detect true 2-level overpasses (Surface zones OR road-over-road rect=3 bridges separated by > 5.0 m).
    // Ignore wide rect=1 boxes so split-level hillside lanes (e.g. Zone 302 vs 251) never unload or flip.
    auto& cached=tile.zoneRef;
    const bool valid=cached.revision==zoneGrid.revision && cached.revision!=0;
    if (!valid) cached.multi=isMultiLevelTile(tile.x,tile.y,cached.low,cached.high);
    const bool multiLevel=cached.multi;
    const float minCovZ=cached.low,maxCovZ=cached.high;
    const float dist2Focus = (cx-focusX)*(cx-focusX)+(cy-focusY)*(cy-focusY);
    const float targetZ = (multiLevel && dist2Focus<55.f*55.f && focusZ<minCovZ+3.0f) ? focusZ : maxCovZ;
    if (valid && targetZ==cached.target) {
        ++perf.refHits;
        large=cached.large;
        return cached.height;
    }
    ++perf.refMisses;

    auto distance=[&](const Zone& zone) {
        if (zone.rectangle==4) return 1e30f;
        if (zone.ramp && (std::abs(cx-zone.x)>4 || std::abs(cy-zone.y)>4)) return 1e29f;
        float dx=std::abs(zone.x-cx),dy=std::abs(zone.y-cy);
        float d=std::max(0.f,dx-zone.rx)+std::max(0.f,dy-zone.ry)+.001f*(dx+dy);
        if (zone.surface && !zone.surface->intersects(tile.x-zone.x+zone.rx,tile.y-zone.y+zone.ry))
            d+=1000.f;
        if (multiLevel && d<2.f)
            d += std::abs(zone.referenceAt(cx,cy) - targetZ) * 2.f;
        return d;
    };
    const Zone* closest=nullptr;
    float bestDist=1e30f;
    if (!bucket.empty()) {
        for (uint32_t zi : bucket) {
            const auto& z=renderZone(zi);
            float d=distance(z);
            if (z.rectangle==3) {
                float ax=cx-z.x, ay=cy-z.y;
                float t=std::clamp(ax*z.ux+ay*z.uy,-z.dx,z.dx);
                float perp=std::max(0.f,std::hypot(ax-t*z.ux,ay-t*z.uy)-z.dy);
                d=.25f+perp+.001f*(std::abs(ax)+std::abs(ay));
                if (multiLevel && perp<=6.0f)
                    d += std::abs(z.referenceAt(cx,cy) - targetZ) * 2.f;
            }
            if (d<bestDist) { bestDist=d; closest=&z; }
        }
    }
    if (!closest) {
        ++perf.fullSearches;
        for (const auto& z : zones) {
            float d=distance(z);
            if (z.rectangle==3) {
                float ax=cx-z.x, ay=cy-z.y;
                float t=std::clamp(ax*z.ux+ay*z.uy,-z.dx,z.dx);
                float perp=std::max(0.f,std::hypot(ax-t*z.ux,ay-t*z.uy)-z.dy);
                d=.25f+perp+.001f*(std::abs(ax)+std::abs(ay));
                if (multiLevel && perp<=6.0f)
                    d += std::abs(z.referenceAt(cx,cy) - targetZ) * 2.f;
            }
            if (d<bestDist) { bestDist=d; closest=&z; }
        }
    }
    float reference=closest->referenceAt(cx,cy);
    if (closest->rectangle==3) {
        // Keep the high corner of the 8 m survey inside the collision probe.
        reference+=std::clamp(4.f*(std::abs(closest->slopeX)+std::abs(closest->slopeY))-.8f,0.f,1.3f);
    }
    // A narrow strip can share an 8 m survey with the uphill bank.
    float high=reference;
    for (uint32_t zi : bucket) {
        const auto& bank=renderZone(zi);
        if (bank.rectangle>=3) continue;
        if (std::abs(cx-bank.x)>bank.rx+4 || std::abs(cy-bank.y)>bank.ry+4) continue;
        if (bank.surface && !bank.surface->intersects(tile.x-bank.x+bank.rx,tile.y-bank.y+bank.ry)) continue;
        float h=bank.referenceAt(cx,cy);
        if (h-reference<=6.5f && (!multiLevel || std::abs(h-reference)<=3.5f)) high=std::max(high,h);
    }
    reference=std::max(reference,high-.55f);
    large=std::max(closest->rx,closest->ry)>40.f;
    cached.revision=zoneGrid.revision;
    cached.target=targetZ;
    cached.height=reference;
    cached.large=large;
    return reference;
}
void streamTiles(float light,unsigned now,bool extra,bool betweenTicks) {
    const int tileCountBase=count;
    const auto workerStart=Clock::now();
    ++perf.streamPasses;
    if (betweenTicks) ++perf.contactsOnly;
    ensureStaticWorker();
    drainStaticWorker(now,extra);
    if (!extra) enqueueStripWarmup(light);
    perf.workerMs+=elapsedMs(workerStart);
    const auto bindStart=Clock::now();

    auto* view=RwCameraGetCurrentCamera();
    auto defer=[&](const Tile& t) {
        if (!view || !t.refreshed || now-t.refreshed>=1000u) return false;
        float dx=t.x+4.f-focusX,dy=t.y+4.f-focusY;
        if (dx*dx+dy*dy<24.f*24.f) return false;
        RwSphere bounds{{t.x+4.f,t.y+4.f,t.reference-1.f},18.f};
        return RwCameraFrustumTestSphere(view,&bounds)==rwSPHEREOUTSIDE;
    };

    bool haveStains=false;
    for (const auto& st:stains) if (st.amount && now-st.time<lifetime) { haveStains=true; break; }
    std::array<bool,2048> cleanStatic{};
    std::array<uint8_t,2048> needsDefCache{};
    needsDefCache.fill(255u);
    // Fast path: bind already-cached StaticMesh entries immediately (O(log N), zero CPU rebuild)
    // and enqueue missing static road/corridor tiles to the background worker.
    if (renderCount()!=0) {
        auto snap=getZonesSnapshot();
        auto lp=captureLightParams(light);
        unsigned curGen=staticGeneration.load(std::memory_order_acquire);
        int layerBudget=32;
        int enqueued=0;
        for (auto& t:tiles) {
            float dx=t.x+4.f-focusX, dy=t.y+4.f-focusY;
            float r2=dx*dx+dy*dy;
            // Intervening high-speed frames drain fresh tire marks. Distant,
            // settled single-level ground was checked on the last world tick.
            if (betweenTicks && r2>150.f*150.f && !t.stackedSurvey && t.staticMesh &&
                t.refreshed && !t.deformed && !t.touched && !t.cells &&
                !t.localTirePending && !t.remotePending && int(t.dirty-t.refreshed)<=0) {
                cleanStatic[&t-tiles.data()]=true;
                ++perf.staticSkips;
                continue;
            }
            // Keep both surfaces resident independently of the interaction height.
            if (!extra && t.stackedSurvey && r2<510.f*510.f) {
                for (int level:{t.lowerLevel,t.upperLevel,t.interchange[0],t.interchange[1],t.interchange[2],t.interchange[3]}) {
                    if (!level) continue;
                    StaticKey key{t.x,t.y,level};
                    auto hit=staticCache.find(key);
                    if (hit!=staticCache.end() && hit->second && staticLightingMatches(*hit->second,light)) {
                        hit->second->lastUse=++staticUseTick;
                    } else if (layerBudget && !staticColdMiss.count(key) && !workerInFlight.count(key)) {
                        enqueueStaticJob(t,level*.25f,true,lp,snap,curGen,r2);
                        --layerBudget;
                    }
                }
            }
            const bool cableSwap=t.stackedSurvey && cableCrossing(t.x,t.y) &&
                ((t.reference>=13.f)!=(focusZ>=13.f));
            if (t.refreshed && r2<(t.stackedSurvey ? 180.f*180.f : 55.f*55.f) && (cableSwap || std::abs(t.reference-focusZ)>(lvBridgeDeck(t.x,t.y)?4.f:5.0f))) {
                bool tmp=false;
                float wantRef=tileReference(t,tmp);
                if (std::abs(wantRef-t.reference)>(cableSwap?3.f:4.5f)) {
                    if (t.stackedSurvey && t.hasMesh()) {
                        StaticKey desired{t.x,t.y,int(std::round(wantRef*4))};
                        auto found=staticCache.find(desired);
                        if (found!=staticCache.end() && found->second && !found->second->indices.empty()) {
                            if (extra) count-=int(t.indexCount());
                            t.survey.reset();
                            t.cleanAt=0;
                            attachStaticMesh(t,found->second,now);
                            if (extra) count+=int(t.indexCount());
                            ++perf.deckSwaps;
                        } else if (found==staticCache.end() && !staticColdMiss.count(desired)) {
                            enqueueStaticJob(t,wantRef,tmp,lp,snap,curGen,r2);
                        }
                        continue;
                    }
                    if (extra) count-=int(t.indexCount());
                    t.refreshed=0;
                    t.staticMesh.reset();
                    t.survey.reset();
                    t.usable=false;
                    t.checked=false;
                    t.deformed=false;
                }
            }
            const bool needsDef=tileNeedsDeformation(t,r2,now,haveStains);
            needsDefCache[&t-tiles.data()]=needsDef?1u:0u;
            const bool wantFarLod=!t.stackedSurvey && (r2>(t.staticMesh && t.staticMesh->farLod ? 56.f*56.f : 64.f*64.f));
            // Already has an up-to-date static mesh at desired LOD and doesn't need deformation -> fast skip!
            if (t.staticMesh && !t.deformed && t.staticMesh->farLod==wantFarLod &&
                staticLightingMatches(*t.staticMesh,light) && !needsDef) {
                t.staticMesh->lastUse=++staticUseTick;
                if (t.checked || r2>=88.f*88.f) cleanStatic[&t-tiles.data()]=true;
                continue;
            }
            // If this tile ALREADY has a mesh and needs deformation, leave it for the rebuild loop.
            // If it has NO mesh yet (!t.hasMesh()), attach StaticMesh immediately from staticCache
            // so there is ZERO blank gap while waiting for the deformation/ambient-path rebuild!
            if (needsDef && t.hasMesh()) continue;
            bool large=false;
            bool computedRef=!t.refreshed;
            float ref=t.refreshed ? t.reference : tileReference(t,large);
            int level=int(std::round(ref*4));
            StaticKey key{t.x,t.y,level};
            auto& targetCache=wantFarLod ? staticFarCache : staticCache;
            auto it=targetCache.find(key);
            if (it!=targetCache.end() && it->second) {
                auto& sm=it->second;
                bool lightOk=staticLightingMatches(*sm,light);
                if (t.staticMesh!=sm) {
                    if (extra) count-=int(t.indexCount());
                    attachStaticMesh(t,sm,now);
                    if (extra) count+=int(t.indexCount());
                    ++staticCacheHits;
                }
                if (!lightOk && enqueued<96) {
                    if (!computedRef) { bool tmp=false; tileReference(t,tmp); large=tmp; }
                    bool inView=!view;
                    if (view) {
                        RwSphere bounds{{t.x+4.f,t.y+4.f,ref-1.f},10.f};
                        inView=RwCameraFrustumTestSphere(view,&bounds)!=rwSPHEREOUTSIDE;
                    }
                    enqueueStaticJob(t,ref,large,lp,snap,curGen,inView ? r2 : r2+1e7f,wantFarLod);
                    ++enqueued;
                }
            } else {
                // Keep existing mesh visible while upgrading/downgrading LOD, or fall back to
                // the other LOD cache immediately if this tile has no mesh yet.
                if (!t.hasMesh()) {
                    auto& altCache=wantFarLod ? staticCache : staticFarCache;
                    auto alt=altCache.find(key);
                    if (alt!=altCache.end() && alt->second) {
                        if (extra) count-=int(t.indexCount());
                        attachStaticMesh(t,alt->second,now);
                        if (extra) count+=int(t.indexCount());
                        ++staticCacheHits;
                    }
                }
                if (enqueued<160 && !staticColdMiss.count(key)) {
                    if (!computedRef) tileReference(t,large);
                    bool inView=!view;
                    if (view) {
                        RwSphere bounds{{t.x+4.f,t.y+4.f,ref-1.f},10.f};
                        inView=RwCameraFrustumTestSphere(view,&bounds)!=rwSPHEREOUTSIDE;
                    }
                    enqueueStaticJob(t,ref,large,lp,snap,curGen,inView ? r2 : r2+1e7f,wantFarLod);
                    ++enqueued;
                }
                if (t.staticMesh && !t.deformed && (t.checked || r2>=88.f*88.f))
                    cleanStatic[&t-tiles.data()]=true;
            }
        }
    }

    perf.bindMs+=elapsedMs(bindStart);
    const auto priorityStart=Clock::now();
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
    if (!extra && renderCount()!=0) {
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
    // Spend the normal build budget on the player's landing first.
    if (!extra) for (auto& t:tiles) {
        if (t.stepAt && now-t.stepAt<200 && int(t.stepAt-t.refreshed)>0 &&
            (t.firstBootAt || now-t.refreshed>=16) && (t.usable || t.legacyLV)) {
            promote=&t;
            break;
        }
    }
    if (!extra && !promote) for (auto& t:tiles) {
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

    // Keep a landing first. A visible nearby ped/car on already surveyed snow
    // should rebuild promptly without waiting behind distant survey retries.
    Tile* traffic=nullptr;
    const bool promoteIsLanding=promote && promote->stepAt && now-promote->stepAt<200 && int(promote->stepAt-promote->refreshed)>0;
    if (!extra && !promoteIsLanding) {
        unsigned best=0;
        for (auto& t:tiles) {
            if (t.localTirePending && t.usable && (!t.refreshed || now-t.refreshed>=20u) &&
                now-t.localTirePending<=250u && std::abs(t.x+4.f-focusX)<32.f && std::abs(t.y+4.f-focusY)<32.f) {
                unsigned score=650u+now-t.localTirePending;
                if (score>best) { best=score; traffic=&t; }
                continue;
            }
            if (!t.remotePending) continue;
            unsigned wait=now-t.remotePending;
            if (wait>=lifetime && now-t.dirty>=lifetime) { t.remotePending=0; continue; }
            if (!t.usable) continue;
            float dx=t.x+4.f-focusX,dy=t.y+4.f-focusY;
            float d2=dx*dx+dy*dy;
            if (d2>RemoteCarRange*RemoteCarRange) continue;
            const bool veryClose=d2<=28.f*28.f;
            const bool close=d2<=55.f*55.f;
            if (!close && (promote || !(CTimer::m_FrameCounter&1))) continue;
            if (!veryClose && promote && !(CTimer::m_FrameCounter&1)) continue;
            const unsigned cooldown=veryClose ? 32u : (close ? 65u : 180u);
            if (t.refreshed && now-t.refreshed<cooldown) continue;
            unsigned score=1u+std::min(wait,350u)+(veryClose?550u:close?400u:0u)+(now-t.dirty<80u?100u:0u);
            if (score<=best) continue;
            RwSphere bounds{{t.x+4.f,t.y+4.f,t.reference-1.f},10.f};
            if (view && RwCameraFrustumTestSphere(view,&bounds)==rwSPHEREOUTSIDE) continue;
            traffic=&t;
            best=score;
        }
        if (traffic) promote=traffic;
    }

    perf.priorityMs+=elapsedMs(priorityStart);
    const auto scheduleStart=Clock::now();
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

        const size_t tileIdx=static_cast<size_t>(&tile-tiles.data());
        if (cleanStatic[tileIdx] && tile.staticMesh && !tile.deformed) continue;
        const bool needsDeform=(needsDefCache[tileIdx]!=255u) ? (needsDefCache[tileIdx]!=0u) : tileNeedsDeformation(tile,range2,now,haveStains);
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
        if (changePaths && !tile.pathRange && !changeDetail) {
            const auto& pb=zoneGrid.at(tile.x+4.f,tile.y+4.f);
            if (std::none_of(pb.begin(),pb.end(),[&](uint32_t zi){return pathCrosses(renderZone(zi),tile,now);})) {
                tile.pathRange=true;
                changePaths=false;
            }
        }
        if (changePaths && tile.pathRange && !tile.hasPath) {
            tile.pathRange=false;
            changePaths=false;
        }
        const bool landing=tile.stepAt && now-tile.stepAt<200 && int(tile.stepAt-tile.refreshed)>0;
        const unsigned contactCooldown=tile.firstBootAt ? 0u : landing ? 16u :
            tile.localTirePending ? 20u :
            (tile.remotePending ? (range2<=28.f*28.f ? 32u : range2<=55.f*55.f ? 65u : 180u) :
            (range2>45.f*45.f ? 180u : 50u));
        // Prevent empty StaticMesh tiles (e.g. car on overpass/curb) from bypassing cooldown at 31 Hz.
        if (changeDetail && !tile.deformed && needsDeform && !tile.roadPreview &&
            !tile.firstBootAt && !landing && !tile.localTirePending &&
            tile.cleanAt && int(now-tile.cleanAt)<static_cast<int>(std::max(contactCooldown,250u))) {
            changeDetail=false;
        }
        bool contact=(tile.remotePending || tile.localTirePending || int(tile.dirty-tile.refreshed)>0) && (!tile.refreshed || int(now-tile.refreshed)>=static_cast<int>(contactCooldown));
        bool fading=&tile==overdue[0] || &tile==overdue[1];
        bool relight=!gpuSnowLit() && tile.refreshed && std::abs(light-tile.brightness)>.035f;
        float rangeNow=std::sqrt(range2);
        bool canRetry=surveyReadyToRetry(tile,rangeNow,now);
        if (spareSurveys>0 && probeBudget<441 && !tile.legacyLV &&
            ((!tile.usable && range2<120.f*120.f) || (!tile.checked && range2<88.f*88.f)) &&
            canRetry && elapsedMs(streamStart)<.50) {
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
            if (elapsedMs(streamStart)>=(extra?.55:1.05)) { builds=roadBuilds=0; continue; }
            if (renderCount()==0) break;
            bool large=false;
            float reference=tileReference(tile,large);
            const auto surveyStart=performanceLog ? Clock::now() : Clock::time_point{};
            bool readySurvey = distantRoad || prepareSurvey(tile,reference,range,now,reads,reader);
            if (performanceLog && !distantRoad) {
                ++perf.surveyCalls;
                perf.surveyMs+=elapsedMs(surveyStart);
            }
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
                if (!distantRoad && tile.localTirePending) {
                    perf.localTireWaitMax=std::max(perf.localTireWaitMax,now-tile.localTirePending);
                    tile.localTirePending=0;
                }
                if (!distantRoad && tile.remotePending) {
                    if (range2<=45.f*45.f) {
                        unsigned delay=now-tile.remotePending;
                        ++perf.closeTrafficBuilds;
                        perf.closeTrafficMax=std::max(perf.closeTrafficMax,delay);
                        if (delay>100u) ++perf.closeTrafficOver100;
                    }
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
                        if (tile.surface) sm->banks=tile.surface->banks;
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
                        sm->hasFringe=tile.hasFringe;
                        sm->hasTread=tile.hasTread;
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
    if (!extra) cachedTileIndexCount=std::max(0,count-tileCountBase);
    perf.scheduleMs+=elapsedMs(scheduleStart);
}

bool beginSnowShader(IDirect3DDevice9* dev, IDirect3DStateBlock9*& saved, IDirect3DVertexDeclaration9*& savedDecl) {
    if (!dev || !shaders.enabled) return false;
    // A transient failed draw used to disable all batching until device reset.
    if (maskStatus==-3 || maskStatus==-2) {
        if (int(GetTickCount()-retrySnowAt)<0 || dev->TestCooperativeLevel()!=D3D_OK) return false;
    } else if (maskStatus<0) return false;
    maskStatus=0;
    if (!snowPS) {
        // Precompiled with the original shader model and optimization flags.
        #include "SnowShaders.inc"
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
        if (!snowPearl) snowPearl=loadSnowScan(dev,109,512);
        if (!snowFresh) snowFresh=loadSnowScan(dev,110,512);
        if (!snowPS || !snowVS || !snowNoiseTex) { maskStatus=-1; return false; }
    }
    if (!snowSaveBlock) {
        if (FAILED(dev->BeginStateBlock())) return false;
        static const float zeroConsts[84 * 4]{};
        dev->SetRenderState(D3DRS_LIGHTING,FALSE);
        dev->SetRenderState(D3DRS_SHADEMODE,D3DSHADE_GOURAUD);
        dev->SetRenderState(D3DRS_SRGBWRITEENABLE,FALSE);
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
        for (DWORD s=0;s<3;++s) {
            dev->SetTexture(s,nullptr);
            dev->SetSamplerState(s,D3DSAMP_ADDRESSU,D3DTADDRESS_WRAP);
            dev->SetSamplerState(s,D3DSAMP_ADDRESSV,D3DTADDRESS_WRAP);
            dev->SetSamplerState(s,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);
            dev->SetSamplerState(s,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
            dev->SetSamplerState(s,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
        }
        dev->SetSamplerState(2,D3DSAMP_SRGBTEXTURE,FALSE);
        dev->SetStreamSource(0,nullptr,0,0);
        dev->SetIndices(nullptr);
        dev->SetVertexShader(nullptr);
        dev->SetPixelShader(nullptr);
        dev->SetFVF(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1);
        dev->SetVertexShaderConstantF(0,zeroConsts,14);
        dev->SetPixelShaderConstantF(0,zeroConsts,84);
        if (FAILED(dev->EndStateBlock(&snowSaveBlock)) || !snowSaveBlock) return false;
    }
    savedDecl=nullptr;
    dev->GetVertexDeclaration(&savedDecl);
    if (FAILED(snowSaveBlock->Capture())) {
        if (savedDecl) { savedDecl->Release(); savedDecl=nullptr; }
        return false;
    }
    saved=snowSaveBlock;
    // RenderWare defers state changes. Direct D3D draws bypass that flush.
    static DWORD lastDepthLog=0;
    DWORD now=GetTickCount();
    if (performanceLog && !shaders.ready && (!lastDepthLog || now-lastDepthLog>=5000)) {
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
    dev->SetRenderState(D3DRS_LIGHTING,FALSE);
    if (!shaders.ready) dev->SetRenderState(D3DRS_SHADEMODE,D3DSHADE_GOURAUD);
    if (!shaders.ready) dev->SetRenderState(D3DRS_SRGBWRITEENABLE,FALSE);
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
        if (savedDecl) { dev->SetVertexDeclaration(savedDecl); savedDecl->Release(); savedDecl=nullptr; }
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
    if (bench.logging()) bench.audit.viewSample(view,proj,bench.frames);
    int activeMode = shadowMaskMode;
    if (activeMode == 2 && (!shTex || vp.Width == 0 || vp.Height == 0)) activeMode = 0;
    activeShaderMode = activeMode;
    carCasterCount = 0;
    pedCasterCount = 0;
    hasPlayerBones = false;
    litCarCount = 0;

    const auto& rawSun = CTimeCycle::m_VectorToSun[CTimeCycle::m_CurrentStoredValue & 15];
    float sLen = std::sqrt(rawSun.x*rawSun.x + rawSun.y*rawSun.y + rawSun.z*rawSun.z);
    float sx = sLen > 0.001f ? rawSun.x / sLen : 0.45f;
    float sy = sLen > 0.001f ? rawSun.y / sLen : -0.35f;
    float szRaw = sLen > 0.001f ? rawSun.z / sLen : 0.75f;
    float sz = std::max(0.62f, szRaw);
    float sNorm = std::sqrt(sx*sx + sy*sy + sz*sz);
    sx /= sNorm; sy /= sNorm; sz /= sNorm;
    sunReachX = -sx / std::max(sz, 0.06f);
    sunReachY = -sy / std::max(sz, 0.06f);
    sunReachLen = std::hypot(sx, sy) / std::max(sz, 0.06f);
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
    float sunXY2 = sx * sx + sy * sy;
    float boneInvSz = 1.f / std::max(0.45f, sz);
    float psExtra[4] = { sunXY2 >= 0.0005f ? (1.f / sunXY2) : 0.f, -sx * boneInvSz, -sy * boneInvSz, 0.f };
    float psBoneBox[4] = { 1e9f, 1e9f, -1e9f, -1e9f };
    float psPeds[6][4]{};
    float psCarsPos[6][4]{};
    float psCarsAxis[6][4]{};
    float psCarsZ[6][4]{};
    float psCarsInvLDir[6][4]{};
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
        auto addPedCaster = [&](float px, float py, float pz, float prad) {
            float ox = sunReachX * 1.8f, oy = sunReachY * 1.8f;
            pedCasters[pedCasterCount++] = {
                px, py, pz,
                std::min(px, px + ox) - 0.85f, std::max(px, px + ox) + 0.85f,
                std::min(py, py + oy) - 0.85f, std::max(py, py + oy) + 0.85f,
                { px, py, pz, prad }
            };
        };
        auto* pl = FindPlayerPed();
        if (pl && pl->m_matrix && (!pl->bInVehicle || (pl->m_pVehicle && singleTrack(pl->m_pVehicle->m_nVehicleSubClass)))) {
            if (pl->m_pRwClump) {
                auto bonePos = [&](ePedBones id) -> RwV3d {
                    RwV3d b{};
                    pl->GetBonePosition(b, id, false);
                    return b;
                };
                RwV3d pelvis = bonePos(BONE_PELVIS1);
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
                float groundZ = std::min(lFoot.z, rFoot.z) - 0.35f;
                float bx0 = 1e9f, by0 = 1e9f, bx1 = -1e9f, by1 = -1e9f;
                auto expandBone = [&](const RwV3d& p, float rad) {
                    float h = std::max(0.f, p.z - groundZ);
                    float px0 = p.x, py0 = p.y;
                    float px1 = p.x + psExtra[1] * h, py1 = p.y + psExtra[2] * h;
                    float pad = rad + 0.08f + 0.025f * h;
                    bx0 = std::min(bx0, std::min(px0, px1) - pad);
                    bx1 = std::max(bx1, std::max(px0, px1) + pad);
                    by0 = std::min(by0, std::min(py0, py1) - pad);
                    by1 = std::max(by1, std::max(py0, py1) + pad);
                };
                auto setSeg = [&](int idx, const RwV3d& a, const RwV3d& b, float radA, float radB) {
                    psBonesA[idx][0] = a.x; psBonesA[idx][1] = a.y; psBonesA[idx][2] = a.z; psBonesA[idx][3] = radA;
                    psBonesB[idx][0] = b.x; psBonesB[idx][1] = b.y; psBonesB[idx][2] = b.z; psBonesB[idx][3] = radB;
                    expandBone(a, radA);
                    expandBone(b, radB);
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
                hasPlayerBones = true;
                playerBoneX = pelvis.x;
                playerBoneY = pelvis.y;
                boneBoxX0 = bx0 - 0.15f; boneBoxY0 = by0 - 0.15f;
                boneBoxX1 = bx1 + 0.15f; boneBoxY1 = by1 + 0.15f;
                psBoneBox[0] = boneBoxX0; psBoneBox[1] = boneBoxY0;
                psBoneBox[2] = boneBoxX1; psBoneBox[3] = boneBoxY1;
            } else {
                auto pp = pl->GetPosition();
                psPeds[np][0] = pp.x; psPeds[np][1] = pp.y; psPeds[np][2] = pp.z; psPeds[np][3] = 0.24f;
                addPedCaster(pp.x, pp.y, pp.z, 0.24f);
                ++np;
            }
        }
        if (auto* pool = CPools::ms_pPedPool) {
            for (int i = 0; i < pool->m_nSize && np < 6; ++i) {
                auto* ped = pool->GetAt(i);
                if (!ped || ped == pl || !ped->m_matrix || !ped->bIsVisible || (ped->bInVehicle && (!ped->m_pVehicle || !singleTrack(ped->m_pVehicle->m_nVehicleSubClass))) || ped->m_fHealth <= 0) continue;
                auto pp = ped->GetPosition();
                float dx = pp.x - eyeWorld[0], dy = pp.y - eyeWorld[1];
                if (dx*dx + dy*dy > 45.f * 45.f) continue;
                psPeds[np][0] = pp.x; psPeds[np][1] = pp.y; psPeds[np][2] = pp.z; psPeds[np][3] = 0.25f;
                addPedCaster(pp.x, pp.y, pp.z, 0.25f);
                ++np;
            }
        }
    }
    {
        auto safeInv = [](float v) -> float {
            if (std::fabs(v) > 1e-4f) return 1.f / v;
            return v < 0.f ? -1e6f : 1e6f;
        };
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
            struct ChosenCar {
                CVehicle* v;
                float lRgb[3], rRgb[3], neonInt;
                bool hasNeon, lightsOn;
            };
            ChosenCar chosen[6]{};
            int nChosen = 0;
            for (int i = 0; i < found && nChosen < 6; ++i) {
                auto* v = nearCars[i].v;
                float lRgb[3]{}, rRgb[3]{}, neonInt = 0.f;
                bool hasNeon = s_getVehNeon && s_getVehNeon(v, lRgb, rRgb, &neonInt) && neonInt > 0.01f;
                bool lightsOn = (v->m_nVehicleSubClass != VEHICLE_BMX) && (v->m_fHealth > 0.f) &&
                                ((v->bLightsOn || v->m_nOverrideLights == 2) && v->m_nOverrideLights != 1);
                if (activeMode != 1 && !hasNeon && !lightsOn) continue;
                auto& ch = chosen[nChosen++];
                ch.v = v;
                memcpy(ch.lRgb, lRgb, sizeof(lRgb));
                memcpy(ch.rRgb, rRgb, sizeof(rRgb));
                ch.neonInt = neonInt;
                ch.hasNeon = hasNeon;
                ch.lightsOn = lightsOn;
            }
            // Pack lit cars first so multi-car light shaders can break on the first unlit slot.
            std::stable_partition(chosen, chosen + nChosen, [](const ChosenCar& c){ return c.hasNeon || c.lightsOn; });
            for (int nc = 0; nc < nChosen; ++nc) {
                const auto& ch = chosen[nc];
                auto* v = ch.v;
                auto vp3 = v->GetPosition();
                auto r = v->GetRight(), f = v->GetForward();
                auto* col = v->GetColModel();
                float hw = col ? std::clamp(col->m_boundBox.m_vecMax.x * 0.92f, 0.55f, 1.9f) : 1.0f;
                float hl = col ? std::clamp(col->m_boundBox.m_vecMax.y * 0.94f, 1.0f, 4.2f) : 2.2f;
                float zMin = col ? (vp3.z + col->m_boundBox.m_vecMin.z) : (vp3.z - 0.7f);
                float zMax = col ? (vp3.z + col->m_boundBox.m_vecMax.z * 0.92f) : (vp3.z + 1.1f);
                bool isBike = singleTrack(v->m_nVehicleSubClass);
                float bikeRad = isBike ? (v->m_nVehicleSubClass==VEHICLE_BMX ? .075f : .19f) : 0.f;
                psCarsPos[nc][0] = vp3.x; psCarsPos[nc][1] = vp3.y; psCarsPos[nc][2] = hw; psCarsPos[nc][3] = hl;
                psCarsAxis[nc][0] = r.x; psCarsAxis[nc][1] = r.y; psCarsAxis[nc][2] = f.x; psCarsAxis[nc][3] = f.y;
                psCarsZ[nc][0] = zMin; psCarsZ[nc][1] = zMax; psCarsZ[nc][2] = vp3.z; psCarsZ[nc][3] = bikeRad;
                psCarsInvLDir[nc][0] = safeInv(sx * r.x + sy * r.y);
                psCarsInvLDir[nc][1] = safeInv(sx * f.x + sy * f.y);
                psCarsInvLDir[nc][2] = 1.f / std::max(0.0001f, sz);
                psCarsInvLDir[nc][3] = 0.f;
                if (ch.hasNeon) {
                    psCarsNeonL[nc][0] = ch.lRgb[0]; psCarsNeonL[nc][1] = ch.lRgb[1]; psCarsNeonL[nc][2] = ch.lRgb[2]; psCarsNeonL[nc][3] = ch.neonInt;
                    psCarsNeonR[nc][0] = ch.rRgb[0]; psCarsNeonR[nc][1] = ch.rRgb[1]; psCarsNeonR[nc][2] = ch.rRgb[2];
                }
                psCarsNeonR[nc][3] = ch.lightsOn ? 1.f : 0.f;
                if (ch.hasNeon || ch.lightsOn) ++litCarCount;

                float ex = std::fabs(r.x) * (hw + 0.5f) + std::fabs(f.x) * (hl + 0.5f);
                float ey = std::fabs(r.y) * (hw + 0.5f) + std::fabs(f.y) * (hl + 0.5f);
                float maxDrop = std::max(1.2f, (zMax - zMin) + 0.5f);
                float ox = sunReachX * maxDrop, oy = sunReachY * maxDrop;
                float bikeR = hw + hl + 0.8f + sunReachLen * maxDrop + 0.35f;
                auto& cc = carCasters[carCasterCount++];
                cc.x = vp3.x; cc.y = vp3.y; cc.rx = r.x; cc.ry = r.y; cc.fx = f.x; cc.fy = f.y;
                cc.hw = hw; cc.hl = hl; cc.zMin = zMin; cc.zMax = zMax; cc.zCenter = vp3.z;
                cc.shX0 = std::min(vp3.x - ex, vp3.x - ex + ox) - 0.35f;
                cc.shX1 = std::max(vp3.x + ex, vp3.x + ex + ox) + 0.35f;
                cc.shY0 = std::min(vp3.y - ey, vp3.y - ey + oy) - 0.35f;
                cc.shY1 = std::max(vp3.y + ey, vp3.y + ey + oy) + 0.35f;
                cc.bikeR2 = bikeR * bikeR;
                cc.hasNeon = ch.hasNeon; cc.lightsOn = ch.lightsOn; cc.isBike = isBike;
                memcpy(cc.oneConsts + 0,  psCarsPos[nc],     16);
                memcpy(cc.oneConsts + 4,  psCarsAxis[nc],    16);
                memcpy(cc.oneConsts + 8,  psCarsZ[nc],       16);
                memcpy(cc.oneConsts + 12, psCarsNeonL[nc],   16);
                memcpy(cc.oneConsts + 16, psCarsNeonR[nc],   16);
                memcpy(cc.oneConsts + 20, psCarsInvLDir[nc], 16);
            }
        }
    }
    if (snowNoiseTex) {
        dev->SetTexture(2,(materialMode==FreshPowder && snowFresh) ? snowFresh : (snowPearl ? snowPearl : snowNoiseTex));
        dev->SetSamplerState(2,D3DSAMP_ADDRESSU,D3DTADDRESS_WRAP);
        dev->SetSamplerState(2,D3DSAMP_ADDRESSV,D3DTADDRESS_WRAP);
        dev->SetSamplerState(2,D3DSAMP_SRGBTEXTURE,FALSE);
        dev->SetSamplerState(2,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);
        dev->SetSamplerState(2,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
        dev->SetSamplerState(2,D3DSAMP_MIPFILTER,D3DTEXF_LINEAR);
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
    float snowAlbConst[4]={ snowAlbBase, whiteSnow ? 1.f : 0.f, shaders.ready ? 0.f : 1.f, trackDiag ? 1.f : 0.f };
    bool usePowder=(snowPearl || (materialMode==FreshPowder && snowFresh)) && !trackDiag;
    float scanParams[4]={saturate((snowLight-.50f)*2.f),
        (usePowder && snowFresh && materialMode==FreshPowder) ? 1.f : (usePowder ? 0.f : -1.f),snowSunConst[0],snowSunConst[1]};
    float psDiagOff[4] = { 0.f, 0.f, 0.f, 0.f };
    IDirect3DPixelShader9* initialPS = (activeMode == 2 && snowMaskPS) ? snowMaskPS : (snowNoShadowPS ? snowNoShadowPS : snowPS);
    bool uploadCarConsts = (carCasterCount > 0) && (activeMode != 2 || litCarCount > 0);
    float vsConsts[14][4]{};
    memcpy(vsConsts[0], &view._11, 64);
    memcpy(vsConsts[4], &proj._11, 64);
    memcpy(vsConsts[8], eyeWorld, 16);
    memcpy(vsConsts[9], snowSunConst, 16);
    memcpy(vsConsts[10], snowTintConst, 16);
    memcpy(vsConsts[11], snowAlbConst, 16);
    memcpy(vsConsts[13], scanParams, 16);
    float psHead[2][4];
    memcpy(psHead[0], psParams, 16);
    memcpy(psHead[1], psSun, 16);
    float psTail[2][4];
    memcpy(psTail[0], psDiagOff, 16);
    memcpy(psTail[1], scanParams, 16);
    float psExBox[2][4];
    memcpy(psExBox[0], psExtra, 16);
    memcpy(psExBox[1], psBoneBox, 16);
    const UINT nPedsUp = UINT(std::min(pedCasterCount + 1, 6));
    const UINT nCarsUp = UINT(std::min(carCasterCount + 1, 6));
    if (FAILED(dev->SetVertexShader(snowVS)) ||
        FAILED(dev->SetVertexShaderConstantF(0, &vsConsts[0][0], 14)) ||
        FAILED(dev->SetPixelShaderConstantF(0, &psHead[0][0], activeMode == 1 ? 2 : 1)) ||
        (activeMode == 1 && (
            (pedCasterCount > 0 && FAILED(dev->SetPixelShaderConstantF(2, &psPeds[0][0], nPedsUp))) ||
            (hasPlayerBones && (
                FAILED(dev->SetPixelShaderConstantF(26, &psBonesA[0][0], 12)) ||
                FAILED(dev->SetPixelShaderConstantF(38, &psBonesB[0][0], 12)))) ||
            FAILED(dev->SetPixelShaderConstantF(77, &psExBox[0][0], 2)) ||
            (carCasterCount > 0 && FAILED(dev->SetPixelShaderConstantF(71, &psCarsInvLDir[0][0], nCarsUp))))) ||
        (uploadCarConsts && (
            FAILED(dev->SetPixelShaderConstantF(8, &psCarsPos[0][0], nCarsUp)) ||
            FAILED(dev->SetPixelShaderConstantF(14, &psCarsAxis[0][0], nCarsUp)) ||
            FAILED(dev->SetPixelShaderConstantF(20, &psCarsZ[0][0], nCarsUp)) ||
            FAILED(dev->SetPixelShaderConstantF(50, &psCarsNeonL[0][0], nCarsUp)) ||
            FAILED(dev->SetPixelShaderConstantF(56, &psCarsNeonR[0][0], nCarsUp)))) ||
        FAILED(dev->SetPixelShaderConstantF(62, &psTail[0][0], 2)) ||
        FAILED(dev->SetFVF(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_DIFFUSE|D3DFVF_TEX1)) ||
        FAILED(dev->SetPixelShader(initialPS))) {
        saved->Apply();
        if (savedDecl) { dev->SetVertexDeclaration(savedDecl); savedDecl->Release(); savedDecl=nullptr; }
        saved=nullptr;
        retrySnowAt=GetTickCount()+500;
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
// Static meshes use MANAGED buffers once per cached tile.
// Deformed tiles reuse pooled DYNAMIC/DEFAULT buffers with D3DLOCK_DISCARD so
// rapid track rebuilds avoid per-rebuild D3D9 allocation stalls (cleared on Lost/Reset).
bool drawSurveyed(IDirect3DDevice9* dev,Tile& t) {
    const auto& verts=t.meshVerts();
    const auto& inds=t.meshIndices();
    if (verts.empty() || inds.empty()) return false;
    UINT nv=UINT(verts.size()*sizeof(RwIm3DVertex)),ni=UINT(inds.size()*sizeof(RwImVertexIndex));
    if (t.staticMesh) {
        auto& gpuSlot=t.staticMesh->gpu;
        if (!gpuSlot) {
            auto b=std::make_shared<TerrainBuffers>();
            if (FAILED(dev->CreateVertexBuffer(nv,D3DUSAGE_WRITEONLY,0,D3DPOOL_MANAGED,&b->vb,nullptr))) return false;
            ++perf.submitted.managedVB;
            if (FAILED(dev->CreateIndexBuffer(ni,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_MANAGED,&b->ib,nullptr))) return false;
            ++perf.submitted.managedIB;
            void* data=nullptr;
            if (FAILED(b->vb->Lock(0,nv,&data,0))) return false;
            memcpy(data,verts.data(),nv);
            if (FAILED(b->vb->Unlock()) || FAILED(b->ib->Lock(0,ni,&data,0))) return false;
            memcpy(data,inds.data(),ni);
            if (FAILED(b->ib->Unlock())) return false;
            b->vbCap=nv; b->ibCap=ni; b->dynamic=false;
            gpuSlot=b;
        }
        return drawBuffers(dev,*gpuSlot,UINT(verts.size()),UINT(inds.size()));
    }
    if (!t.gpu || t.gpuDirty) {
        bool reuse=t.gpu && t.gpu->dynamic && nv<=t.gpu->vbCap && ni<=t.gpu->ibCap;
        if (!reuse) {
            recycleDynamicTile(t.gpu);
            size_t best=freeGround.size();
            for (size_t i=0;i<freeGround.size();++i) {
                const auto& f=freeGround[i];
                if (f.vb<nv || f.ib<ni) continue;
                if (best==freeGround.size() || f.vb+f.ib<freeGround[best].vb+freeGround[best].ib) best=i;
            }
            if (best<freeGround.size()) {
                t.gpu=std::move(freeGround[best].gpu);
                freeGround.erase(freeGround.begin()+best);
                ++poolHits;
                reuse=true;
            }
        }
        if (!reuse) {
            auto b=std::make_shared<TerrainBuffers>();
            UINT vc=(nv+16383u)&~16383u, ic=(ni+4095u)&~4095u;
            DWORD usage=D3DUSAGE_WRITEONLY|D3DUSAGE_DYNAMIC;
            if (FAILED(dev->CreateVertexBuffer(vc,usage,0,D3DPOOL_DEFAULT,&b->vb,nullptr))) return false;
            ++perf.submitted.batchVB;
            if (FAILED(dev->CreateIndexBuffer(ic,usage,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&b->ib,nullptr))) return false;
            ++perf.submitted.batchIB;
            b->vbCap=vc; b->ibCap=ic; b->dynamic=true;
            t.gpu=b;
        }
        void* data=nullptr;
        if (FAILED(t.gpu->vb->Lock(0,nv,&data,D3DLOCK_DISCARD))) return false;
        memcpy(data,verts.data(),nv);
        if (FAILED(t.gpu->vb->Unlock()) || FAILED(t.gpu->ib->Lock(0,ni,&data,D3DLOCK_DISCARD))) return false;
        memcpy(data,inds.data(),ni);
        if (FAILED(t.gpu->ib->Unlock())) return false;
        t.gpuDirty=false;
    }
    return drawBuffers(dev,*t.gpu,UINT(verts.size()),UINT(inds.size()));
}
// Ground batches are destroyed by releaseSnowShader on device loss/reset.
// DISCARD allows the driver to finish the previous draw without a CPU wait.
bool uploadGroundBatch(IDirect3DDevice9* dev,GroundBatch& b,const Tile& src) {
    UINT vb=UINT(src.vertices.size()*sizeof(RwIm3DVertex));
    UINT ib=UINT(src.indices.size()*sizeof(RwImVertexIndex));
    if (!vb || !ib) return false;
    bool reuse=b.gpu && vb<=b.vbBytes && ib<=b.ibBytes;
    if (!reuse) {
        recycleGround(b);
        size_t best=freeGround.size();
        for (size_t i=0;i<freeGround.size();++i) {
            const auto& f=freeGround[i];
            if (f.vb<vb || f.ib<ib) continue;
            if (best==freeGround.size() || f.vb+f.ib<freeGround[best].vb+freeGround[best].ib) best=i;
        }
        if (best<freeGround.size()) {
            b.vbBytes=freeGround[best].vb; b.ibBytes=freeGround[best].ib;
            b.gpu=std::move(freeGround[best].gpu);
            freeGround.erase(freeGround.begin()+best);
            ++poolHits;
            reuse=true;
        }
    }
    if (!reuse) {
        auto buf=std::make_shared<TerrainBuffers>();
        UINT vc=(vb+32767u)&~32767u,ic=(ib+8191u)&~8191u;
        DWORD usage=D3DUSAGE_WRITEONLY|D3DUSAGE_DYNAMIC;
        if (FAILED(dev->CreateVertexBuffer(vc,usage,0,D3DPOOL_DEFAULT,&buf->vb,nullptr))) return false;
        ++perf.submitted.batchVB;
        if (FAILED(dev->CreateIndexBuffer(ic,usage,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&buf->ib,nullptr))) return false;
        ++perf.submitted.batchIB;
        buf->vbCap=vc; buf->ibCap=ic; buf->dynamic=true;
        b.gpu=buf; b.vbBytes=vc; b.ibBytes=ic;
    }
    void* dst=nullptr;
    if (FAILED(b.gpu->vb->Lock(0,vb,&dst,D3DLOCK_DISCARD))) return false;
    memcpy(dst,src.vertices.data(),vb);
    if (FAILED(b.gpu->vb->Unlock()) || FAILED(b.gpu->ib->Lock(0,ib,&dst,D3DLOCK_DISCARD))) return false;
    memcpy(dst,src.indices.data(),ib);
    if (FAILED(b.gpu->ib->Unlock())) return false;
    ++batchWrites;
    if (reuse) ++batchReuses;
    return true;
}
void drawDistant(IDirect3DDevice9* dev,RwCamera* camera,IDirect3DPixelShader9* overridePS,bool isNearBatch,bool* blendState,IDirect3DPixelShader9*& curBound) {
    auto& batches=isNearBatch ? nearBatches : (overridePS ? deckBatches : groundBatches);
    const auto path=isNearBatch ? ShaderAudit::Near : (overridePS ? ShaderAudit::Deck : ShaderAudit::Ground);
    auto* baseOriginal=overridePS ? overridePS : (activeShaderMode!=2 ? plainPS : snowDistantMaskPS);
    const bool isGround=!isNearBatch && !overridePS;
    auto ensureBlend=[&](bool want) {
        if (!blendState || *blendState!=want) {
            dev->SetRenderState(D3DRS_ALPHABLENDENABLE,want ? TRUE : FALSE);
            if (blendState) *blendState=want;
        }
    };
    auto forEachOcc=[](const uint32_t mask[2],auto&& fn) {
        for (int w=0;w<2;++w) {
            unsigned long m=mask[w];
            while (m) {
                unsigned long bit=0;
                _BitScanForward(&bit,m);
                m&=(m-1);
                fn(w*32+int(bit));
            }
        }
    };
    auto clearSlots=[&](GroundBatch& b) {
        forEachOcc(b.occMask,[&](int j){ b.members[j]=nullptr; });
        b.occMask[0]=b.occMask[1]=0u;
        b.minZ=1e9f; b.maxZ=-1e9f;
    };
    struct PendingBatch {
        GroundBatch* b;
        unsigned n;
        int vis;
        bool dirty;
        bool forceStale;
    };
    static std::vector<PendingBatch> opaqueList, fringeList;
    opaqueList.clear(); fringeList.clear();
    if (opaqueList.capacity()<128) opaqueList.reserve(128);
    if (fringeList.capacity()<128) fringeList.reserve(128);
    for (auto it=batches.begin();it!=batches.end();) {
        auto& b=it->second;
        if (b.seen!=callbacks) { recycleGround(b); it=batches.erase(it); continue; }
        ++it;
        if (!(b.occMask[0] | b.occMask[1])) continue;
        int vis=rwSPHEREINSIDE;
        if (isGround && camera) {
            RwSphere bs{{float((b.bx<<6)+32),float((b.by<<6)+32),.5f*(b.minZ+b.maxZ)-1.f},
                        std::hypot(45.26f,.5f*(b.maxZ-b.minZ))+8.5f};
            vis=RwCameraFrustumTestSphere(camera,&bs);
            if (vis==rwSPHEREOUTSIDE) { clearSlots(b); continue; }
        }
        unsigned n=0;
        bool batchFringe=false;
        bool dirty=!b.gpu || b.occMask[0]!=b.builtMask[0] || b.occMask[1]!=b.builtMask[1];
        bool anyVis=(vis==rwSPHEREINSIDE);
        forEachOcc(b.occMask,[&](int j){
            Tile* t=b.members[j];
            if (!t) return;
            ++n;
            if (!t->isOpaque()) batchFringe=true;
            if (!dirty && t->revision!=b.revisions[j]) dirty=true;
            if (!anyVis) {
                RwSphere ts{{t->x+4.f,t->y+4.f,t->reference-1.f},8.5f};
                if (RwCameraFrustumTestSphere(camera,&ts)!=rwSPHEREOUTSIDE) anyVis=true;
            }
        });
        if (!anyVis) { clearSlots(b); continue; }
        (batchFringe ? fringeList : opaqueList).push_back({&b,n,vis,dirty,false});
    }
    int uploads=isNearBatch ? 8 : (overridePS ? 2 : 12);
    int uploadBytes=(isNearBatch ? 3072 : (overridePS ? 512 : 3072))*1024;
    auto* opaqueOriginal=baseOriginal;
    if (baseOriginal==plainPS && plainOpaquePS) opaqueOriginal=plainOpaquePS;
    else if (baseOriginal==snowNoShadowPS && snowNoShadowOpaquePS) opaqueOriginal=snowNoShadowOpaquePS;
    else if (baseOriginal==snowNoShadowStaticPS && snowNoShadowStaticOpaquePS) opaqueOriginal=snowNoShadowStaticOpaquePS;
    auto runPass=[&](std::vector<PendingBatch>& list,bool isFringePass) {
        if (list.empty()) return;
        auto* original=isFringePass ? baseOriginal : opaqueOriginal;
        auto* selected=ShaderAudit::selectPS(bench.phase,path,original);
        if (selected && selected!=curBound) { bench.bind(dev,selected); curBound=selected; }
        ensureBlend(!ShaderAudit::isOpaquePS(selected));
        for (const auto& pb : list) {
            auto& b=*pb.b;
            bool submitted=false;
            unsigned drawIndices=0;
            if (pb.forceStale) {
                if (b.gpu && b.vertices && b.indices && drawBuffers(dev,*b.gpu,b.vertices,b.indices)) {
                    submitted=true;
                    drawIndices=b.indices;
                }
            } else if (!pb.dirty) {
                if (drawBuffers(dev,*b.gpu,b.vertices,b.indices)) {
                    submitted=true;
                    drawIndices=b.indices;
                }
            } else {
                unsigned nv=0,ni=0;
                forEachOcc(b.occMask,[&](int j){
                    if (auto* t=b.members[j]) {
                        nv+=unsigned(t->meshVerts().size());
                        ni+=unsigned(t->meshIndices().size());
                    }
                });
                if (nv<=65535) {
                    if (uploads>0 && uploadBytes>0) {
                        --uploads;
                        uploadBytes-=int(nv*sizeof(RwIm3DVertex)+ni*sizeof(RwImVertexIndex));
                        static Tile scratch{};
                        scratch.staticMesh.reset();
                        scratch.gpu.reset();
                        scratch.vertices.clear();
                        scratch.indices.clear();
                        scratch.vertices.reserve(nv);
                        scratch.indices.reserve(ni);
                        forEachOcc(b.occMask,[&](int j){
                            if (auto* t=b.members[j]) {
                                const auto& tv=t->meshVerts();
                                const auto& ti=t->meshIndices();
                                unsigned base=unsigned(scratch.vertices.size());
                                scratch.vertices.insert(scratch.vertices.end(),tv.begin(),tv.end());
                                for (auto idx:ti) scratch.indices.push_back(RwImVertexIndex(base+idx));
                            }
                        });
                        if (uploadGroundBatch(dev,b,scratch)) {
                            b.vertices=nv; b.indices=ni;
                            b.hasFringe=isFringePass;
                            b.builtMask[0]=b.occMask[0]; b.builtMask[1]=b.occMask[1];
                            forEachOcc(b.occMask,[&](int j){
                                if (auto* t=b.members[j]) b.revisions[j]=t->revision;
                            });
                            if (drawBuffers(dev,*b.gpu,nv,ni)) {
                                submitted=true;
                                drawIndices=ni;
                            }
                        } else {
                            b.gpu.reset();
                            b.builtMask[0]=b.builtMask[1]=0u;
                        }
                    } else if (b.gpu && b.vertices && b.indices &&
                               ((b.builtMask[0] & ~b.occMask[0]) | (b.builtMask[1] & ~b.occMask[1])) == 0u) {
                        // Throttled: only reuse stale buffer if NO tile was removed from this batch
                        // (removing a tile means it became deformed or moved to drawQueue, so a stale
                        // batch would draw flat snow on top of live tracks and flicker).
                        if (!isFringePass && b.hasFringe) {
                            fringeList.push_back({&b,pb.n,pb.vis,true,true});
                            continue;
                        }
                        if (drawBuffers(dev,*b.gpu,b.vertices,b.indices)) {
                            submitted=true;
                            drawIndices=b.indices;
                        }
                    }
                }
            }
            if (submitted) {
                ++perf.calls; ++attempts; ++draws;
                if (!isNearBatch && overridePS) perf.deckSaved+=pb.n-1;
                else if (!isNearBatch) { perf.batched+=pb.n; ++perf.groups; }
                perf.tris+=drawIndices/3;
                if (bench.logging()) bench.audit.record(path,original);
                perf.submitted.record(isNearBatch ? SnowDrawStats::NearStatic : (overridePS ? SnowDrawStats::Deck : SnowDrawStats::FarGroup),drawIndices/3);
            } else forEachOcc(b.occMask,[&](int j){
                Tile* t=b.members[j];
                if (!t) return;
                if (isGround && pb.vis==rwSPHEREBOUNDARY && camera) {
                    RwSphere ts{{t->x+4.f,t->y+4.f,t->reference-1.f},8.5f};
                    if (RwCameraFrustumTestSphere(camera,&ts)==rwSPHEREOUTSIDE) return;
                }
                const auto& tv=t->meshVerts();
                const auto& ti=t->meshIndices();
                ++perf.calls; ++attempts;
                perf.tris+=unsigned(ti.size()/3);
                const bool hasExistingGpu=(t->staticMesh && t->staticMesh->gpu) || (!t->staticMesh && t->gpu && !t->gpuDirty);
                if (!hasExistingGpu || !drawSurveyed(dev,*t)) {
                    if (FAILED(dev->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST,0,UINT(tv.size()),UINT(ti.size()/3),
                        ti.data(),D3DFMT_INDEX16,tv.data(),sizeof(RwIm3DVertex)))) return;
                    ++perf.submitted.up;
                }
                if (bench.logging()) bench.audit.record(path,original);
                perf.submitted.record(isNearBatch ? SnowDrawStats::NearStatic : (overridePS ? SnowDrawStats::Deck : SnowDrawStats::FarSingle),unsigned(ti.size()/3));
                ++draws;
            });
            clearSlots(b);
        }
    };
    runPass(opaqueList,false);
    runPass(fringeList,true);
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
    if (bench.phase && (!count || !active)) bench.phase=0;
    if (!count) { groundBatches.clear(); deckBatches.clear(); nearBatches.clear(); freeGround.clear(); return; }
    if (bench.phase) snowTimer.poll();
    if (bench.phase==3 || bench.phase==4) { bench.advance(beforeUpdate); return; }
    auto* dev=static_cast<IDirect3DDevice9*>(RwD3D9GetCurrentD3DDevice());
    IDirect3DStateBlock9* restore=nullptr;
    IDirect3DVertexDeclaration9* savedDecl=nullptr;
    bool masked=beginSnowShader(dev,restore,savedDecl);
    const RwRenderState states[]={rwRENDERSTATETEXTURERASTER,rwRENDERSTATEZTESTENABLE,
        rwRENDERSTATEZWRITEENABLE,rwRENDERSTATEVERTEXALPHAENABLE,rwRENDERSTATESRCBLEND,
        rwRENDERSTATEDESTBLEND,rwRENDERSTATECULLMODE,rwRENDERSTATEFOGENABLE};
    const int values[]={0,1,1,1,rwBLENDSRCALPHA,rwBLENDINVSRCALPHA,rwCULLMODECULLNONE,0};
    void* alphaRef=nullptr;
    void* saved[8]{};
    bool savedRwStates=false;
    auto enterRwFallback=[&]() {
        if (savedRwStates) return;
        savedRwStates=true;
        RwRenderStateGet(rwRENDERSTATEALPHATESTFUNCTIONREF,&alphaRef);
        RwRenderStateSet(rwRENDERSTATEALPHATESTFUNCTIONREF,nullptr);
        for (int i=0;i<8;++i) {
            RwRenderStateGet(states[i],&saved[i]);
            RwRenderStateSet(states[i],reinterpret_cast<void*>(values[i]));
        }
    };
    if (!masked) enterRwFallback();
    const bool timingSnow=masked && snowTimer.begin(dev,bench.logging() ? bench.phase : 0);
    if (bench.phase && (!masked || !plainPS || (bench.isolate && (!snowNoShadowPS || activeShaderMode!=1)))) {
        bench.phase=0;
        SampUtils::AddChatMessage("Snow test cancelled. Shader comparison unavailable.");
    }
    if (masked && bench.logging()) bench.audit.beginFrame(dev,bench.frames);
    if (masked && bench.phase==2 && plainPS) bench.bind(dev,plainPS);
    auto* camera=RwCameraGetCurrentCamera();
    auto isBatchedDistant=[&](const Tile& t) {
        if (diagMode || t.deformed) return false;
        if (t.roadPreview) return true;
        float dx=t.x+4.f-focusX, dy=t.y+4.f-focusY;
        return dx*dx+dy*dy > 56.f*56.f;
    };
    IDirect3DPixelShader9* boundPS=nullptr;
    int boundOneCar=-1;
    int boundOneLtCar=-1;
    int boundOnePed=-1;
    bool blendOn=true;
    struct QueuedDraw {
        Tile* primary;
        std::shared_ptr<StaticMesh> deckMesh;
        IDirect3DPixelShader9* wantPS;
        IDirect3DPixelShader9* original;
        ShaderAudit::Path path;
        SnowDrawStats::Bucket bucket;
        int8_t oneCarIdx;
        int8_t oneLtCarIdx;
        int8_t onePedIdx;
        bool isOpaque;
        bool isTile;
        bool canSurvey;
        bool isDeformed;
        bool isPreview;
        bool isChecked;
        unsigned refillSpan;
        unsigned refreshed;
    };
    static std::vector<QueuedDraw> drawQueue;
    drawQueue.clear();
    if (drawQueue.capacity() < 512) drawQueue.reserve(512);
    const bool distantSubmitted=masked && !diagMode;
    if (distantSubmitted) {
        const auto collectStart=Clock::now();
        struct Slot { unsigned epoch; int x,y; GroundBatch* batch; };
        static Slot slots[32][32]{};
        static unsigned collectEpoch=0;
        if (++collectEpoch==0) { memset(slots,0,sizeof(slots)); collectEpoch=1; }
        for (auto& t:tiles) if (isBatchedDistant(t) && t.hasMesh()) {
            int x=t.x>>6,y=t.y>>6;
            auto& slot=slots[x&31][y&31];
            if (slot.epoch!=collectEpoch || slot.x!=x || slot.y!=y)
                slot={collectEpoch,x,y,&groundBatches[{x,y}]};
            auto& b=*slot.batch;
            b.seen=callbacks;
            b.bx=x; b.by=y;
            if (t.reference<b.minZ) b.minZ=t.reference;
            if (t.reference>b.maxZ) b.maxZ=t.reference;
            int idx=((t.y>>3)&7)*8+((t.x>>3)&7);
            b.members[idx]=&t;
            b.occMask[idx>>5]|=(1u<<(idx&31));
        }
        perf.collectMs+=elapsedMs(collectStart);
    } else if (masked && bench.phase==2) {
        boundPS=bench.logging() ? bench.audit.current : plainPS;
    }
    static std::array<Tile,128> deckTiles{};
    size_t deckCount=0;
    IDirect3DPixelShader9* deckPS=nullptr;
    size_t nearBatchCount=0;
    IDirect3DPixelShader9* nearPS=nullptr;
    auto flushBatches=[&]() {
        if (!boundPS && bench.logging()) boundPS=bench.audit.current;
        if (nearBatchCount) {
            bool simple=groundVS && SUCCEEDED(dev->SetVertexShader(groundVS));
            drawDistant(dev,camera,nearPS,true,&blendOn,boundPS);
            if (simple) dev->SetVertexShader(snowVS);
            nearBatchCount=0;
        } else if (!nearBatches.empty()) {
            for (auto& pair:nearBatches) recycleGround(pair.second);
            nearBatches.clear();
        }
        if (deckCount) {
            bool simple=groundVS && SUCCEEDED(dev->SetVertexShader(groundVS));
            drawDistant(dev,camera,deckPS,false,&blendOn,boundPS);
            if (simple) dev->SetVertexShader(snowVS);
            while (deckCount) deckTiles[--deckCount].staticMesh.reset();
        } else if (!deckBatches.empty()) {
            for (auto& pair:deckBatches) recycleGround(pair.second);
            deckBatches.clear();
        }
        if (distantSubmitted) {
            const auto distantStart=Clock::now();
            bool simple=groundVS && SUCCEEDED(dev->SetVertexShader(groundVS));
            drawDistant(dev,camera,nullptr,false,&blendOn,boundPS);
            perf.distantMs+=elapsedMs(distantStart);
            if (simple) dev->SetVertexShader(snowVS);
        }
    };
    auto figureAt=[&](size_t i) -> SnowFigure& {size_t n=i-tiles.size();return n==figures.size()?handFigure:figures[n];};
    for (size_t i=0;i<tiles.size()+figures.size()+size_t(SnowToss::hand.visible);++i) {
        auto& primary=i<tiles.size()?tiles[i]:figureAt(i).mesh;
        // The active layer still owns deformation. Draw the other surveyed deck
        // through the normal shader and fallback paths, with its own frustum test.
        bool multi=primary.interchange[0] || primary.interchange[1] || primary.interchange[2] || primary.interchange[3];
        int layers=i>=tiles.size()?0:multi?6:primary.lowerLevel!=primary.upperLevel?2:0;
        for (int pass=layers;pass>=0;--pass) {
        static Tile layer{};
        layer.staticMesh.reset();
        if (pass) {
            int level=pass>2?primary.interchange[pass-3]:pass==2?primary.upperLevel:primary.lowerLevel;
            if (!level) continue;
            bool upper=primary.reference*8.f>=primary.lowerLevel+primary.upperLevel;
            float dx=primary.x+4.f-focusX,dy=primary.y+4.f-focusY;
            if (dx*dx+dy*dy>=510.f*510.f) continue;
            // Survey references can differ even when both meshes follow the
            // same pavement. Give the active, deformable surface priority.
            if (primary.hasMesh() && (multi ? std::abs(primary.reference-level*.25f)<3.5f : upper==(pass==2))) {
                if (multi && int(std::round(primary.reference*4))!=level)
                    perf.overlap.record(primary,level,dx*dx+dy*dy,focusZ);
                continue;
            }
            RwSphere probe{{primary.x+4.f,primary.y+4.f,level*.25f-1.f},8.5f};
            if (camera && RwCameraFrustumTestSphere(camera,&probe)==rwSPHEREOUTSIDE) continue;
            auto hit=staticCache.find({primary.x,primary.y,level});
            if (hit==staticCache.end() || !hit->second) {
                if (multi) perf.missingDeck.record(primary,level,dx*dx+dy*dy,focusZ);
                ++perf.layerMissing; continue;
            }
            if (hit->second->indices.empty()) {
                if (multi) perf.emptyDeck.record(primary,level,dx*dx+dy*dy,focusZ);
                ++perf.layerEmpty; continue;
            }
            layer.x=primary.x; layer.y=primary.y;
            layer.staticMesh=hit->second;
            layer.reference=hit->second->reference;
            layer.checked=hit->second->complete;
            ++perf.layerDraws;
        }
        auto& tile=pass?layer:primary;
        if (!tile.hasMesh() || (!pass && distantSubmitted && i<tiles.size() && isBatchedDistant(tile))) continue;
        if (i>=tiles.size()) {
            auto& base=figureAt(i).base;
            if (std::hypot(base.x-focusX,base.y-focusY)>90) continue;
        }
        RwSphere bounds{{tile.x+4.f,tile.y+4.f,tile.reference-1.f},8.5f};
        if(i>=tiles.size()){
            const auto& figure=figureAt(i);
            if(figure.brokenAt) bounds.radius=std::max(bounds.radius,4.f*figure.size);
        }
        if (camera && RwCameraFrustumTestSphere(camera,&bounds)==rwSPHEREOUTSIDE) continue;
        const auto& verts=tile.meshVerts();
        const auto& inds=tile.meshIndices();
        ++perf.calls;
        perf.tris+=unsigned(inds.size()/3);
        const auto bucket=pass ? SnowDrawStats::Deck : i>=tiles.size() ? SnowDrawStats::Other :
            tile.deformed ? SnowDrawStats::Deformed : isBatchedDistant(tile) ? SnowDrawStats::FarSingle : SnowDrawStats::NearStatic;
        auto path=pass ? ShaderAudit::Deck : i>=tiles.size() ? ShaderAudit::Figure : ShaderAudit::Outer;
        IDirect3DPixelShader9* original=nullptr;
        if (bench.phase && path==ShaderAudit::Outer && !tile.roadPreview) {
            float dx=tile.x+4.f-focusX,dy=tile.y+4.f-focusY;
            if (dx*dx+dy*dy<=56.f*56.f) path=ShaderAudit::Near;
        }
        auto recordDraw=[&]() {
            if (bench.logging()) bench.audit.record(path,original);
            ++draws;
            perf.submitted.record(bucket,unsigned(inds.size()/3));
        };
        ++attempts;
        if (masked) {
            // Determine eligibility with the production shader in both phases.
            // Substitute the simple shader only after choosing the deck group.
            IDirect3DPixelShader9* wantPS=snowPS;
            int oneCarIdx=-1;
            int oneLtCarIdx=-1;
            int onePedIdx=-1;
            const bool tileOpaque=(i>=tiles.size()) ? true : tile.isOpaque();
            auto pickOp=[&](IDirect3DPixelShader9* fr, IDirect3DPixelShader9* op) {
                return (tileOpaque && op) ? op : fr;
            };
            {
                float cx=i<tiles.size()?(tile.x+4.f):figureAt(i).base.x;
                float cy=i<tiles.size()?(tile.y+4.f):figureAt(i).base.y;
                float tz=i<tiles.size()?tile.reference:figureAt(i).base.z;
                float h=i<tiles.size()?4.25f:4.5f;
                float tx0=cx-h,tx1=cx+h,ty0=cy-h,ty1=cy+h;
                auto aabbDist2=[&](float px,float py) {
                    float dx=std::max(0.f,std::fabs(cx-px)-h);
                    float dy=std::max(0.f,std::fabs(cy-py)-h);
                    return dx*dx+dy*dy;
                };
                bool needBones=false;
                unsigned bikeMask=0,pedMask=0,shMask=0,headMask=0,neonMask=0;
                const float r2Focus=(cx-focusX)*(cx-focusX)+(cy-focusY)*(cy-focusY);
                if (r2Focus<=95.f*95.f) {
                    if (activeShaderMode==1) {
                        if (hasPlayerBones && tx0<=boneBoxX1 && tx1>=boneBoxX0 && ty0<=boneBoxY1 && ty1>=boneBoxY0) needBones=true;
                        for (int p=0;p<pedCasterCount;++p) {
                            const auto& pc=pedCasters[p];
                            bool pHit=(tx0<=pc.shX1 && tx1>=pc.shX0 && ty0<=pc.shY1 && ty1>=pc.shY0);
                            if (!pHit && tz<pc.z-0.9f) {
                                float r=1.35f+sunReachLen*std::max(0.f,pc.z+1.2f-(tz-1.5f));
                                pHit=aabbDist2(pc.x,pc.y)<=r*r;
                            }
                            if (pHit) pedMask|=(1u<<p);
                        }
                    }
                    for (int c=0;c<carCasterCount;++c) {
                        const auto& cc=carCasters[c];
                        if (activeShaderMode==1) {
                            bool shHit=(tx0<=cc.shX1 && tx1>=cc.shX0 && ty0<=cc.shY1 && ty1>=cc.shY0);
                            if (!shHit && tz<cc.zMin-0.5f) {
                                float drop=std::min(28.f,cc.zMax-(tz-1.0f));
                                float r=cc.hw+cc.hl+1.0f+sunReachLen*std::max(0.f,drop);
                                shHit=aabbDist2(cc.x,cc.y)<=r*r;
                            }
                            if (shHit) {
                                if (cc.isBike) bikeMask|=(1u<<c);
                                else shMask|=(1u<<c);
                            } else if (cc.isBike && aabbDist2(cc.x,cc.y)<=cc.bikeR2) {
                                bikeMask|=(1u<<c);
                            }
                        }
                        if (cc.hasNeon || cc.lightsOn) {
                            float dx=cx-cc.x,dy=cy-cc.y;
                            float lx=dx*cc.rx+dy*cc.ry;
                            float ly=dx*cc.fx+dy*cc.fy;
                            float hx=(std::fabs(cc.rx)+std::fabs(cc.ry))*h;
                            float hy=(std::fabs(cc.fx)+std::fabs(cc.fy))*h;
                            if (cc.hasNeon && std::fabs(lx)-hx<=cc.hw+0.55f && std::fabs(ly)-hy<=cc.hl*0.85f+0.25f) {
                                neonMask|=(1u<<c);
                            }
                            if (cc.lightsOn) {
                                float fwdMin=cc.hl*0.65f;
                                if (ly+hy>fwdMin-0.25f && ly-hy<fwdMin+24.25f) {
                                    float maxFwd=std::min(24.f,(ly+hy)-fwdMin);
                                    float maxConeW=cc.hw*1.15f+std::max(0.f,maxFwd)*0.46f+0.25f;
                                    if (std::fabs(lx)-hx<maxConeW) headMask|=(1u<<c);
                                }
                            }
                        }
                    }
                }
                const unsigned ltMask=headMask|neonMask;
                auto firstBit=[](unsigned m) -> int {
                    int idx=0;
                    while (m>1u) { m>>=1; ++idx; }
                    return idx;
                };
                const bool oneSh=(shMask!=0) && ((shMask&(shMask-1u))==0);
                const bool oneLt=(ltMask!=0) && ((ltMask&(ltMask-1u))==0);
                const bool oneBike=(bikeMask!=0) && ((bikeMask&(bikeMask-1u))==0);
                const bool headOnlyLt=oneLt && (neonMask==0);
                const bool inBounds=needBones || bikeMask!=0 || pedMask!=0 || shMask!=0 || ltMask!=0;
                if (activeShaderMode==2 && snowMaskPS) {
                    wantPS=(ltMask && snowMaskLitPS) ? snowMaskLitPS : snowMaskPS;
                } else if (snowNoShadowPS) {
                    if (!inBounds) {
                        if (!diagMode && r2Focus>56.f*56.f && plainPS) {
                            wantPS=pickOp(plainPS,plainOpaquePS);
                        } else if (!tile.deformed && !tile.meshHasTread() && snowNoShadowStaticPS) {
                            wantPS=pickOp(snowNoShadowStaticPS,snowNoShadowStaticOpaquePS);
                        } else {
                            wantPS=pickOp(snowNoShadowPS,snowNoShadowOpaquePS);
                        }
                    } else if (bikeMask!=0) {
                        if (oneBike && pedMask==0 && shMask==0) {
                            if (!needBones) {
                                if (ltMask==0 && snowBike1PS) {
                                    wantPS=pickOp(snowBike1PS,snowBike1OpaquePS);
                                    oneCarIdx=firstBit(bikeMask);
                                } else if (oneLt && snowBike1Light1PS) {
                                    wantPS=pickOp(snowBike1Light1PS,snowBike1Light1OpaquePS);
                                    oneCarIdx=firstBit(bikeMask);
                                    oneLtCarIdx=firstBit(ltMask);
                                } else wantPS=snowPS;
                            } else {
                                if (ltMask==0 && snowBonesBike1PS) {
                                    wantPS=pickOp(snowBonesBike1PS,snowBonesBike1OpaquePS);
                                    oneCarIdx=firstBit(bikeMask);
                                } else if (oneLt && snowBonesBike1Light1PS) {
                                    wantPS=pickOp(snowBonesBike1Light1PS,snowBonesBike1Light1OpaquePS);
                                    oneCarIdx=firstBit(bikeMask);
                                    oneLtCarIdx=firstBit(ltMask);
                                } else wantPS=snowPS;
                            }
                        } else {
                            wantPS=snowPS;
                        }
                    } else if (needBones) {
                        if (pedMask==0) {
                            if (shMask==0 && ltMask==0 && snowBonesPS) {
                                wantPS=pickOp(snowBonesPS,snowBonesOpaquePS);
                            } else if (shMask==0 && headOnlyLt && snowBonesHead1PS) {
                                wantPS=pickOp(snowBonesHead1PS,snowBonesHead1OpaquePS);
                                oneLtCarIdx=firstBit(ltMask);
                            } else if (shMask==0 && oneLt && snowBonesLight1PS) {
                                wantPS=pickOp(snowBonesLight1PS,snowBonesLight1OpaquePS);
                                oneLtCarIdx=firstBit(ltMask);
                            } else if (oneSh && ltMask==0 && snowBonesSh1PS) {
                                wantPS=pickOp(snowBonesSh1PS,snowBonesSh1OpaquePS);
                                oneCarIdx=firstBit(shMask);
                            } else if (oneSh && headOnlyLt && snowBonesShHead1PS) {
                                wantPS=pickOp(snowBonesShHead1PS,snowBonesShHead1OpaquePS);
                                oneCarIdx=firstBit(shMask);
                                oneLtCarIdx=firstBit(ltMask);
                            } else if (oneSh && oneLt && snowBonesShLight1PS) {
                                wantPS=pickOp(snowBonesShLight1PS,snowBonesShLight1OpaquePS);
                                oneCarIdx=firstBit(shMask);
                                oneLtCarIdx=firstBit(ltMask);
                            } else {
                                wantPS=snowPS;
                            }
                        } else {
                            wantPS=snowPS;
                        }
                    } else if (pedMask!=0) {
                        const bool onePed=(pedMask&(pedMask-1u))==0;
                        if (onePed && shMask==0 && ltMask==0 && snowPed1PS) {
                            wantPS=pickOp(snowPed1PS,snowPed1OpaquePS);
                            onePedIdx=firstBit(pedMask);
                        } else if (onePed && shMask==0 && oneLt && snowPed1Light1PS) {
                            wantPS=pickOp(snowPed1Light1PS,snowPed1Light1OpaquePS);
                            onePedIdx=firstBit(pedMask);
                            oneLtCarIdx=firstBit(ltMask);
                        } else if (onePed && oneSh && ltMask==0 && snowPed1Sh1PS) {
                            wantPS=pickOp(snowPed1Sh1PS,snowPed1Sh1OpaquePS);
                            onePedIdx=firstBit(pedMask);
                            oneCarIdx=firstBit(shMask);
                        } else if (onePed && oneSh && oneLt && snowPed1Sh1Light1PS) {
                            wantPS=pickOp(snowPed1Sh1Light1PS,snowPed1Sh1Light1OpaquePS);
                            onePedIdx=firstBit(pedMask);
                            oneCarIdx=firstBit(shMask);
                            oneLtCarIdx=firstBit(ltMask);
                        } else if (snowPedMultiShLightPS) {
                            wantPS=pickOp(snowPedMultiShLightPS,snowPedMultiShLightOpaquePS);
                        } else {
                            wantPS=snowPS;
                        }
                    } else if (shMask==0) {
                        if (headOnlyLt && snowHeadlight1PS) { wantPS=pickOp(snowHeadlight1PS,snowHeadlight1OpaquePS); oneLtCarIdx=firstBit(ltMask); }
                        else if (oneLt && snowLight1PS) { wantPS=pickOp(snowLight1PS,snowLight1OpaquePS); oneLtCarIdx=firstBit(ltMask); }
                        else if (snowLightMultiPS) wantPS=pickOp(snowLightMultiPS,snowLightMultiOpaquePS);
                        else wantPS=snowPS;
                    } else if (ltMask==0) {
                        if (oneSh && snowShadow1PS) { wantPS=pickOp(snowShadow1PS,snowShadow1OpaquePS); oneCarIdx=firstBit(shMask); }
                        else if (snowShadowMultiPS) wantPS=pickOp(snowShadowMultiPS,snowShadowMultiOpaquePS);
                        else wantPS=snowPS;
                    } else {
                        if (oneSh && headOnlyLt && snowShadowHead1PS) {
                            wantPS=pickOp(snowShadowHead1PS,snowShadowHead1OpaquePS);
                            oneCarIdx=firstBit(shMask); oneLtCarIdx=firstBit(ltMask);
                        } else if (oneSh && oneLt && snowShadowLight1PS) {
                            wantPS=pickOp(snowShadowLight1PS,snowShadowLight1OpaquePS);
                            oneCarIdx=firstBit(shMask); oneLtCarIdx=firstBit(ltMask);
                        } else if (snowShadowLightMultiPS) wantPS=pickOp(snowShadowLightMultiPS,snowShadowLightMultiOpaquePS);
                        else wantPS=snowPS;
                    }
                    if (wantPS==snowPS && bench.logging()) {
                        const int reason=bikeMask ? 0 : (needBones ? 1 : (pedMask ? 2 : 3));
                        ++bench.audit.fullReason[reason];
                    }
                }
                // Reuse the shadow-aware distant shader beyond headlight range.
                if (fastTravel && !tile.deformed && !diagMode && !inBounds && i<tiles.size() &&
                    activeShaderMode==2 && snowDistantMaskPS && r2Focus>34.f*34.f) {
                    wantPS=snowDistantMaskPS;
                }
                if (pass && !diagMode && !inBounds && wantPS && (!deckPS || wantPS==deckPS || (ShaderAudit::kind(wantPS)==ShaderAudit::kind(deckPS))) &&
                    deckCount<deckTiles.size()) {
                    auto* baseDeckPS=(wantPS==plainOpaquePS) ? plainPS : (wantPS==snowNoShadowStaticOpaquePS ? snowNoShadowStaticPS : (wantPS==snowNoShadowOpaquePS ? snowNoShadowPS : wantPS));
                    if (!deckPS || deckPS==baseDeckPS) {
                        auto& group=deckBatches[{(tile.x>>6)*8+pass,tile.y>>6}];
                        int slotIdx=((tile.y>>3)&7)*8+((tile.x>>3)&7);
                        auto& entry=group.members[slotIdx];
                        if (!entry) {
                            auto& copy=deckTiles[deckCount++];
                            copy.staticMesh=tile.staticMesh;
                            copy.revision=tile.staticMesh->revision;
                            copy.visible=true;
                            entry=&copy;
                            group.occMask[slotIdx>>5]|=(1u<<(slotIdx&31));
                            group.seen=callbacks;
                            deckPS=baseDeckPS;
                            --perf.calls; --attempts;
                            perf.tris-=unsigned(inds.size()/3);
                            continue;
                        }
                    }
                }
                if (!pass && i<tiles.size() && !tile.deformed && tile.staticMesh && !diagMode &&
                    !inBounds && wantPS) {
                    auto* baseNearPS=(wantPS==plainOpaquePS) ? plainPS : (wantPS==snowNoShadowStaticOpaquePS ? snowNoShadowStaticPS : (wantPS==snowNoShadowOpaquePS ? snowNoShadowPS : wantPS));
                    if (!nearPS || nearPS==baseNearPS) {
                        // 64 m squares (max 64 tiles) consolidate near static snow into 2-4 batches.
                        auto& group=nearBatches[{tile.x>>6,tile.y>>6}];
                        int slotIdx=((tile.y>>3)&7)*8+((tile.x>>3)&7);
                        auto& entry=group.members[slotIdx];
                        if (!entry) {
                            primary.visible=true;
                            entry=&primary;
                            group.occMask[slotIdx>>5]|=(1u<<(slotIdx&31));
                            group.seen=callbacks;
                            nearPS=baseNearPS;
                            ++nearBatchCount;
                            --perf.calls; --attempts;
                            perf.tris-=unsigned(inds.size()/3);
                            continue;
                        }
                    }
                }
                original=wantPS;
                wantPS=ShaderAudit::selectPS(bench.phase,path,original);
            }
            drawQueue.push_back({
                pass ? nullptr : &primary,
                pass ? tile.staticMesh : nullptr,
                wantPS,
                original,
                path,
                bucket,
                int8_t(oneCarIdx),
                int8_t(oneLtCarIdx),
                int8_t(onePedIdx),
                ShaderAudit::isOpaquePS(wantPS),
                i<tiles.size(),
                i<tiles.size() || !figureAt(i).brokenAt,
                tile.deformed,
                tile.roadPreview,
                tile.checked,
                tile.refillSpan,
                tile.refreshed
            });
            continue;
        }
        if (!RwIm3DTransform(const_cast<RwIm3DVertex*>(verts.data()),unsigned(verts.size()),nullptr,
                             rwIM3D_VERTEXXYZ|rwIM3D_VERTEXRGBA)) continue;
        if (RwIm3DRenderIndexedPrimitive(rwPRIMTYPETRILIST,const_cast<RwImVertexIndex*>(inds.data()),int(inds.size()))) {
            ++perf.submitted.rw;
            recordDraw();
        }
        RwIm3DEnd();
        }
    }
    if (masked && !drawQueue.empty()) {
        std::sort(drawQueue.begin(), drawQueue.end(), [](const QueuedDraw& a, const QueuedDraw& b) {
            if (a.isOpaque != b.isOpaque) return a.isOpaque > b.isOpaque;
            if (a.wantPS != b.wantPS) return a.wantPS < b.wantPS;
            if (a.oneCarIdx != b.oneCarIdx) return a.oneCarIdx < b.oneCarIdx;
            if (a.oneLtCarIdx != b.oneLtCarIdx) return a.oneLtCarIdx < b.oneLtCarIdx;
            return a.onePedIdx < b.onePedIdx;
        });
        if (!boundPS) {
            boundPS = bench.logging() ? bench.audit.current : nullptr;
        }
        const unsigned nowMs = CTimer::m_snTimeInMilliseconds;
        const float invLife = 1.f / float(lifetime);
        const float invRemLife = 1.f / float(remoteLifetime);
        unsigned lastRefreshed = ~0u, lastRefillSpan = ~0u;
        for (const auto& qd : drawQueue) {
            static Tile deckTile{};
            Tile* drawTile = qd.primary;
            if (qd.deckMesh) {
                deckTile.staticMesh = qd.deckMesh;
                drawTile = &deckTile;
            }
            const auto& verts = drawTile->meshVerts();
            const auto& inds = drawTile->meshIndices();
            auto recordQueued = [&]() {
                if (bench.logging()) bench.audit.record(qd.path, qd.original);
                ++draws;
                perf.submitted.record(qd.bucket, unsigned(inds.size()/3));
            };
            if (masked) {
                const bool wantBlend = !qd.isOpaque;
                if (wantBlend != blendOn) {
                    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, wantBlend ? TRUE : FALSE);
                    blendOn = wantBlend;
                }
                if (qd.wantPS != boundPS) {
                    const bool ok = bench.bind(dev, qd.wantPS);
                    boundPS = (ok || !bench.phase) ? qd.wantPS : nullptr;
                }
                if (qd.oneCarIdx >= 0 && boundOneCar != qd.oneCarIdx) {
                    dev->SetPixelShaderConstantF(64, carCasters[qd.oneCarIdx].oneConsts, 6);
                    boundOneCar = qd.oneCarIdx;
                }
                if (qd.oneLtCarIdx >= 0 && boundOneLtCar != qd.oneLtCarIdx) {
                    dev->SetPixelShaderConstantF(79, carCasters[qd.oneLtCarIdx].oneConsts, 5);
                    boundOneLtCar = qd.oneLtCarIdx;
                }
                if (qd.onePedIdx >= 0 && boundOnePed != qd.onePedIdx) {
                    dev->SetPixelShaderConstantF(70, pedCasters[qd.onePedIdx].pedConsts, 1);
                    boundOnePed = qd.onePedIdx;
                }
                if (qd.isDeformed && qd.refillSpan && (qd.refreshed != lastRefreshed || qd.refillSpan != lastRefillSpan)) {
                    float elapsed = float(nowMs - qd.refreshed);
                    float phase[4] = { saturate(elapsed / float(qd.refillSpan)), elapsed * invLife, elapsed * invRemLife, 0 };
                    dev->SetVertexShaderConstantF(12, phase, 1);
                    lastRefreshed = qd.refreshed;
                    lastRefillSpan = qd.refillSpan;
                }
                if (diagMode && qd.isTile) {
                    float dCol[4]={0.15f,0.95f,0.25f,0.62f};
                    if (qd.isPreview) { dCol[0]=1.0f; dCol[1]=0.15f; dCol[2]=0.15f; }
                    else if (qd.isDeformed) { dCol[0]=0.15f; dCol[1]=0.85f; dCol[2]=1.0f; }
                    else if (!qd.isChecked) { dCol[0]=1.0f; dCol[1]=0.85f; dCol[2]=0.15f; }
                    dev->SetPixelShaderConstantF(62, dCol, 1);
                } else if (diagMode) {
                    float dOff[4]={0,0,0,0};
                    dev->SetPixelShaderConstantF(62, dOff, 1);
                }
                if (qd.canSurvey && drawSurveyed(dev, *drawTile)) {
                    recordQueued();
                    if (qd.deckMesh) deckTile.staticMesh.reset();
                    continue;
                }
                if (SUCCEEDED(dev->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST, 0, UINT(verts.size()),
                    UINT(inds.size()/3), inds.data(), D3DFMT_INDEX16, verts.data(), sizeof(RwIm3DVertex)))) {
                    ++perf.submitted.up;
                    recordQueued();
                    if (qd.deckMesh) deckTile.staticMesh.reset();
                    continue;
                }
                flushBatches();
                if (bench.phase) {
                    bench.phase=0;
                    SampUtils::AddChatMessage("Snow test cancelled. Snow shader draw failed.");
                }
                dev->SetStreamSource(0,nullptr,0,0);
                dev->SetIndices(nullptr);
                dev->SetTexture(0,nullptr);
                dev->SetTexture(1,nullptr);
                dev->SetTexture(2,nullptr);
                restore->Apply();
                if (savedDecl) { dev->SetVertexDeclaration(savedDecl); savedDecl->Release(); savedDecl=nullptr; }
                restore=nullptr;
                *reinterpret_cast<unsigned*>(0x8E2440)=0xFFFFFFFFu;
                *reinterpret_cast<void**>(0x8E2444)=reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
                *reinterpret_cast<void**>(0x8E2448)=reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
                *reinterpret_cast<void**>(0x8E244C)=reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
                *reinterpret_cast<void**>(0x8E2450)=reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
                enterRwFallback();
                masked=false;
                retrySnowAt=GetTickCount()+250;
                ++drawFailures;
                maskStatus=-3;
            }
            if (RwIm3DTransform(const_cast<RwIm3DVertex*>(verts.data()), unsigned(verts.size()), nullptr,
                                rwIM3D_VERTEXXYZ|rwIM3D_VERTEXRGBA)) {
                if (RwIm3DRenderIndexedPrimitive(rwPRIMTYPETRILIST, const_cast<RwImVertexIndex*>(inds.data()), int(inds.size()))) {
                    ++perf.submitted.rw;
                    recordQueued();
                }
                RwIm3DEnd();
            }
            if (qd.deckMesh) deckTile.staticMesh.reset();
        }
    }
    drawQueue.clear();
    if (masked) flushBatches();
    if (timingSnow) snowTimer.end();
    if (restore) {
        dev->SetStreamSource(0,nullptr,0,0);
        dev->SetIndices(nullptr);
        dev->SetTexture(0,nullptr);
        dev->SetTexture(1,nullptr);
        dev->SetTexture(2,nullptr);
        restore->Apply();
        if (savedDecl) { dev->SetVertexDeclaration(savedDecl); savedDecl->Release(); savedDecl=nullptr; }
        *reinterpret_cast<unsigned*>(0x8E2440)=0xFFFFFFFFu;
        *reinterpret_cast<void**>(0x8E2444)=reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2448)=reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E244C)=reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
        *reinterpret_cast<void**>(0x8E2450)=reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
    }
    if (savedRwStates) {
        for (int i=7;i>=0;--i) RwRenderStateSet(states[i],saved[i]);
        RwRenderStateSet(rwRENDERSTATEALPHATESTFUNCTIONREF,alphaRef);
    }
    cost=elapsedMs(started);
    perf.submit+=cost;
    perf.worstSubmit=std::max(perf.worstSubmit,cost);
    if (bench.phase) bench.advance(beforeUpdate);
}

struct SnowTrails {
    SnowTrails() {
        plugin::Events::d3dLostEvent += releaseSnowShader;
        plugin::Events::d3dResetEvent += releaseSnowShader;
        plugin::Events::shutdownRwEvent += shutdownSnow;
        plugin::Events::initRwEvent += initializeSnow;
        plugin::Events::drawAfterFadeEvent += [] { pendingPass=Pass::None; report(); };
        plugin::Events::drawingEvent += drawBankEditor;
        plugin::Events::drawingEvent += SnowAngel::tick;
        plugin::Events::gameProcessEvent += report;
        plugin::Events::renderSceneEvent += [] { render(Pass::Scene); };
        plugin::Events::renderEffectsEvent += [] { render(Pass::Effects); };
        plugin::Events::renderEffectsEvent += [] {
            if (!performanceLog) { drawCarSnow(); return; }
            auto begin=Clock::now();
            drawCarSnow();
            double elapsed=elapsedMs(begin);
            parkedMs+=elapsed;
            parkedMaxMs=std::max(parkedMaxMs,elapsed);
        };
        plugin::Events::renderEffectsEvent += sprayPass;
        plugin::Events::renderEffectsEvent += drawStreams;
        plugin::Events::renderEffectsEvent += drawTexturePreview;
        plugin::Events::renderEffectsEvent += drawSelectionPreview;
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

#include "AngelContact.inc"
#include "SnowAngel.inc"
