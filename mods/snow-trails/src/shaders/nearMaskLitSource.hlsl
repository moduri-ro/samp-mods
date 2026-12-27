
            sampler2D shadowTex:register(s0);
            sampler2D noiseTex:register(s1);
            float4 psParams:register(c0);
            float4 psCarsPos[6]:register(c8);
            float4 psCarsAxis[6]:register(c14);
            float4 psCarsZ[6]:register(c20);
            float4 psCarsNeonL[6]:register(c50);
            float4 psCarsNeonR[6]:register(c56);
            float4 psDiag:register(c62);
            float4 main(float2 p:VPOS,float4 snow:COLOR0,float3 surface:TEXCOORD0,float2 world:TEXCOORD1,float3 wPos:TEXCOORD2,float4 tire:TEXCOORD3,float tireMoment:TEXCOORD4):COLOR0 {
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
                snow.rgb*=treadShade(tire,world,footprint,tireMoment);
                float grainLight=grain*(.038+.10*saturate(1-height*5)+.07*lip)*detail;
                snow.rgb*=evalSnowSurface(world,detail,grainLight,lip,tire.w);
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
        