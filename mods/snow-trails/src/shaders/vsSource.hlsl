
            row_major float4x4 view:register(c0);
            row_major float4x4 proj:register(c4);
            float4 eyeWorld:register(c8);
            float4 snowSun:register(c9);
            float4 snowTint:register(c10);
            float4 snowAlb:register(c11);
            float4 refill:register(c12);
            float4 material:register(c13);
            void main(float4 pos:POSITION0, float3 nrm:NORMAL0, float4 color:COLOR0, float2 info:TEXCOORD0,
                      out float4 clip:POSITION0, out float4 tint:COLOR0, out float3 surface:TEXCOORD0, out float2 world:TEXCOORD1, out float3 wPos:TEXCOORD2, out float4 tire:TEXCOORD3, out float tireMoment:TEXCOORD4) {
                tire=0; tireMoment=0;
                float codeX=floor(nrm.x*.25+.5);
                nrm.x-=4*codeX;
                float dp=0;
                #ifndef STATIC_GROUND
                [branch] if (info.x<=-2048.0) {
                    float packed=floor(-info.x)-2048;
                    float age=frac(packed/512);
                    float elapsed=packed>=512 ? refill.z : refill.y;
                    float a=saturate(2*(1-age)), b=saturate(2*(1-age-elapsed));
                    float keep=b*b*(3-2*b)/max(.000001,a*a*(3-2*a));
                    // Geometry, normals and tread fade together before tile eviction.
                    keep*=1-smoothstep(100,185,length(pos.xy-eyeWorld.xy));
                    float code=floor(info.y);
                    info=2*frac(float2(-info.x,info.y));
                    float pressurePair=floor(nrm.y*.25+.5);
                    nrm.y-=4*pressurePair;
                    float fromP=floor(pressurePair/256)/255;
                    float toP=frac(pressurePair/256)*256/255;
                    float2 rest=(float2(floor(code/256),frac(code/256)*256)-128)/127;
                    nrm.xy=lerp(rest,nrm.xy,keep);
                    float tag=floor(nrm.z/1024);
                    float disp=(floor(nrm.z)-tag*1024-130)*.001;
                    float faded=max(toP,fromP*keep);
                    float ratio=fromP>toP ? saturate((fromP-faded)/max(.001,fromP-toP)) : 1-keep;
                    float rise=disp*ratio;
                    pos.z+=rise;
                    info.x+=rise;
                    nrm.z=tag*1024+2+frac(nrm.z);
                    dp=-faded;
                } else if (info.x < -2.0) {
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
                #endif
                world=pos.xy+min(0,info.y)*pos.z*float2(.71,1.13);
                // Keep the near plane above the snow without moving the game camera.
                float3 delta=pos.xyz-eyeWorld.xyz;
                float distXY=length(delta.xy);
                float clearance=1-smoothstep(.72,1.85,distXY);
                float height=abs(info.x);
                float drop=min(height,max(0,delta.z+.24))*clearance;
                // GTA SA's distant low-poly LOD road meshes cut chords 15-45 cm above curved hills/bridges.
                // Smoothly lift ground snow beyond 60 m (continuous per-vertex so tile seams never crack).
                float lodLift=(info.y>0.01 ? smoothstep(60.0,115.0,distXY)*0.50*smoothstep(0.02,0.08,info.y) : 0.0);
                pos.z=pos.z-drop+lodLift;

                if (nrm.z>1.5) {
                    float nz=sqrt(max(0.0,1.0-dot(nrm.xy,nrm.xy)));
                    float diffuse=dot(float3(nrm.xy,nz),snowSun.xyz);
                    float sourceTag=floor(nrm.z/1024.0);
                    float pressure=saturate((floor(nrm.z)-1024.0*sourceTag-2.0)*0.001-dp);
                    bool narrow=codeX==128 || codeX==192;
                    [branch] if(!narrow && codeX>0 && codeX<256 && distXY<35 && snowAlb.w<.5) {
                        float deep=smoothstep(.36,.58,info.y);
                        float strength=pressure*(1-smoothstep(12,35,distXY));
                        float axis=floor(codeX/64);
                        float across=(codeX-64*axis-32)*.01;
                        tire=float4(across,axis,1,strength*lerp(1,.70,deep));
                        tireMoment=across*across+.08*axis*axis;
                        pressure-=lerp(.38,.72,material.y)*strength*(1-.65*deep);
                    }
                    // Follow the fading depression without interpolating sole textures.
                    float footShade=(narrow ? .58 : step(255.5,codeX))*smoothstep(.015,.60,pressure);
                    float wall=smoothstep(.48,.65,info.y)*smoothstep(.2,.55,pressure)*saturate((1-nz)*2);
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
                    tint=float4(saturate(snowTint.rgb*shade*stainMul*(1-wall*float3(.055,.032,.008)-footShade*float3(.115,.099,.075))),1.0);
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
                clip=mul(mul(pos,view),proj);
                surface=float3(height-drop,abs(info.y),1);
                wPos=pos.xyz;
            }
        