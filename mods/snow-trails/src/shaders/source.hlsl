
            sampler2D noiseTex:register(s1);
            float4 psParams:register(c0);      // xy=1/vp, z=strength, w=mode (0=off,1=3D ped/car,2=PS raw)
            float4 psSun:register(c1);         // xyz=unit vector toward sun, w=contactAO strength
            float4 psPeds[6]:register(c2);     // xyz=ped pelvis pos, w=radius (>0 active)
            float4 psCarsPos[6]:register(c8);  // xy=car pos, zw=halfW, halfL (>0 active)
            float4 psCarsAxis[6]:register(c14);// xy=right.xy, zw=fwd.xy
            float4 psCarsZ[6]:register(c20);    // x=minZ, y=maxZ, z=centerZ, w=bikeRad
            float4 psBonesA[12]:register(c26);  // xyz=bone segment start, w=radius (>0 active)
            float4 psBonesB[12]:register(c38);  // xyz=bone segment end, w=end radius
            float4 psCarsNeonL[6]:register(c50);// rgb=left neon, w=neon intensity (>0 active)
            float4 psCarsNeonR[6]:register(c56);// rgb=right neon, w=headlight intensity (>0 active)
            float4 psExtra:register(c77);       // x=invSunXY2, yz=sunReachXY
            float4 psBoneBox:register(c78);     // xy=minXY, zw=maxXY
            float4 psDiag:register(c62);       // rgb=diag tint, w=blend (0=off)
            float4 psCarsInvLDir[6]:register(c71);

            float evalBoneSeg(float3 wPos, float4 a, float4 b, float3 sunDir) {
                float topZ = max(a.z, b.z);
                if (topZ <= wPos.z + 0.01) return 0.0;
                float ha = max(0.0, a.z - wPos.z);
                float hb = max(0.0, b.z - wPos.z);
                float2 pa = a.xy + psExtra.yz * ha;
                float2 pb = b.xy + psExtra.yz * hb;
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
                float sh = (1.0 - smoothstep(0.12, 0.34, dist2D)) * psSun.w;
                if (psExtra.x <= 0.0) {
                    return max(sh, 1.0 - smoothstep(ped.w * 0.7, ped.w * 1.35, dist2D));
                }
                float t = dot(-dXY, sunDir.xy) * psExtra.x;
                if (t > 0.02 && t < 18.0) {
                    float hitZ = wPos.z + t * sunDir.z;
                    float2 closest = dXY + sunDir.xy * t;
                    float perp = length(closest);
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

            float evalCarShadow(float3 wPos, float4 carPos, float4 axis, float4 carZ, float3 invLDir, float3 sunDir) {
                float2 rel = wPos.xy - carPos.xy;
                float2 lp = float2(dot(rel, axis.xy), dot(rel, axis.zw));
                [branch] if(carZ.w>0) {
                    float2 span=axis.zw*carPos.w*.68;
                    float4 rear=float4(carPos.xy-span,carZ.x+.35,.105);
                    float4 front=float4(carPos.xy+span,carZ.x+.35,.105);
                    float4 seat=float4(carPos.xy-span*.26,carZ.x+.83,carZ.w);
                    float4 bars=float4(carPos.xy+span*.73,carZ.x+1.02,.08);
                    float contact=(1-smoothstep(.04,.31,length(float2(lp.x,max(0,abs(lp.y)-carPos.w*.72)))))*psSun.w;
                    return max(contact,max(evalBoneSeg(wPos,rear,seat,sunDir),
                        max(evalBoneSeg(wPos,seat,bars,sunDir),evalBoneSeg(wPos,bars,front,sunDir))));
                }
                float2 edgeD = abs(lp) - carPos.zw;
                float outside = length(max(edgeD, 0.0));
                float sh = (1.0 - smoothstep(0.0, 0.42, outside)) * (psSun.w * 1.15);
                float3 t0 = (float3(-carPos.zw, carZ.x) - float3(lp, wPos.z)) * invLDir;
                float3 t1 = (float3( carPos.zw, carZ.y) - float3(lp, wPos.z)) * invLDir;
                float3 lo = min(t0, t1);
                float3 hi = max(t0, t1);
                float tmin = max(0.02, max(lo.x, max(lo.y, lo.z)));
                float tmax = min(28.0, min(hi.x, min(hi.y, hi.z)));
                float hitSpan = tmax - tmin;
                if (hitSpan > 0.0) {
                    float soft = 0.14 + 0.025 * tmin;
                    sh = max(sh, smoothstep(0.0, soft, hitSpan));
                }
                return sh;
            }

            float4 main(float4 snow:COLOR0,float3 surface:TEXCOORD0,float2 world:TEXCOORD1,float3 wPos:TEXCOORD2,float4 tire:TEXCOORD3,float tireMoment:TEXCOORD4):COLOR0 {
                float height=surface.x;
                float2 cell=float2(dot(world,float2(.8,.6)),dot(world,float2(-.6,.8)))*16;
                float footprint=length(fwidth(cell));
                float detail=1-smoothstep(1.2,5.0,footprint);
                // Blend only the thin ground contact band.
                float lip=1-smoothstep(.008,.045,surface.y);
                float grain=0.0;
                [branch] if (lip>0.0 || scanParams.y<0.0) {
                    float fine=1-smoothstep(.12,1.18,footprint);
                    float coarse=tex2Dlod(noiseTex,float4((world*3.6+float2(7.3,1.9)+0.5)*0.0078125,0,0)).r-0.5;
                    float fineN=tex2Dlod(noiseTex,float4((cell+0.5)*0.0078125,0,0)).r-0.5;
                    grain=fineN*fine+coarse*(.42+.42*(1-fine));
                }
                float alpha=smoothstep(.002,.036,surface.y+grain*.013*detail*lip)*surface.z;
                clip(alpha-.035);
                snow.rgb*=treadShade(tire,world,footprint,tireMoment);
                float grainLight=grain*(.038+.10*saturate(1-height*5)+.07*lip)*detail;
                snow.rgb*=evalSnowSurface(world,detail,grainLight,lip,tire.w);
                if (psParams.w > 0.5 && psParams.w < 1.5) {
                    float sh = 0.0;
                    [branch] if (psBonesA[0].w>0 && wPos.x>=psBoneBox.x && wPos.x<=psBoneBox.z && wPos.y>=psBoneBox.y && wPos.y<=psBoneBox.w) {
                        [loop] for (int b = 0; b < 12; ++b) {
                            if (psBonesA[b].w > 0.0) sh = max(sh, evalBoneSeg(wPos, psBonesA[b], psBonesB[b], psSun.xyz));
                        }
                    }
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
                            sh = max(sh, evalCarShadow(wPos, psCarsPos[j], psCarsAxis[j], psCarsZ[j], psCarsInvLDir[j].xyz, psSun.xyz));
                    }
                    snow.rgb *= lerp(1.0, 1.0 - psParams.z, saturate(sh));
                }
                float3 carLight = 0.0;
                [loop] for (int k = 0; k < 6; ++k) {
                    if (psCarsPos[k].w <= 0.0) break;
                    float hasN = psCarsNeonL[k].w;
                    float hasH = psCarsNeonR[k].w;
                    if (hasN + hasH <= 0.01) break;
                    float2 rel = wPos.xy - psCarsPos[k].xy;
                    float maxD2 = (hasH > 0.01) ? 841.0 : 64.0;
                    [branch] if (dot(rel, rel) < maxD2) {
                        float2 lp = float2(dot(rel, psCarsAxis[k].xy), dot(rel, psCarsAxis[k].zw));
                        [branch] if (hasN > 0.01 && abs(wPos.z - psCarsZ[k].z) < 2.2 &&
                                     abs(lp.y) < psCarsPos[k].w * 0.78 && abs(lp.x) < psCarsPos[k].z * 0.90 + 0.40) {
                            float lonMask = 1.0 - smoothstep(psCarsPos[k].w * 0.56, psCarsPos[k].w * 0.78, abs(lp.y));
                            float latOut = max(0.0, abs(lp.x) - psCarsPos[k].z * 0.90);
                            float neonFalloff = exp(-latOut * 5.2) * (1.0 - smoothstep(0.22, 0.40, latOut)) * lonMask;
                            float sideT = saturate(lp.x / max(0.25, psCarsPos[k].z) * 0.5 + 0.5);
                            float3 nCol = lerp(psCarsNeonL[k].rgb, psCarsNeonR[k].rgb, sideT);
                            carLight += nCol * (neonFalloff * hasN * 0.45);
                        }
                        float fwd = lp.y - psCarsPos[k].w * 0.65;
                        float coneHalfW = psCarsPos[k].z * 1.15 + fwd * 0.46;
                        [branch] if (hasH > 0.01 && abs(wPos.z - psCarsZ[k].z) < 3.5 &&
                                     fwd > 0.0 && fwd < 24.0 && abs(lp.x) < coneHalfW) {
                            float lat = 1.0 - smoothstep(coneHalfW * 0.42, coneHalfW, abs(lp.x));
                            float u = saturate(1.0 - fwd * 0.0416667);
                            float lon = u * sqrt(u) * smoothstep(0.0, 0.55, fwd);
                            carLight += float3(1.0, 0.96, 0.86) * (lat * lon * hasH * 0.40);
                        }
                    }
                }
                snow.rgb += carLight * (1.0 - 0.45 * saturate(dot(snow.rgb, float3(0.333, 0.333, 0.333))));
                if (psDiag.w > 0.01) snow.rgb = lerp(snow.rgb, psDiag.rgb, psDiag.w);
                return float4(snow.rgb,alpha);
            }
        