
            sampler2D noiseTex:register(s1);
            float4 psDiag:register(c62);
            float4 main(float4 snow:COLOR0,float3 surface:TEXCOORD0,float2 world:TEXCOORD1,float4 tire:TEXCOORD3,float tireMoment:TEXCOORD4):COLOR0 {
                float2 cell=float2(dot(world,float2(.8,.6)),dot(world,float2(-.6,.8)))*16;
                float footprint=length(fwidth(cell));
                float detail=1-smoothstep(1.2,5.0,footprint);
            #ifdef OPAQUE_SNOW
                float lip=0.0;
                float grainLight=0.0;
                float alpha=1.0;
            #else
                float height=surface.x;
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
                float grainLight=grain*(.038+.10*saturate(1-height*5)+.07*lip)*detail;
            #endif
            #ifndef NO_TREAD
                snow.rgb*=treadShade(tire,world,footprint,tireMoment);
            #endif
                snow.rgb*=evalSnowSurface(world,detail,grainLight,lip,tire.w);
                snow.rgb=lerp(snow.rgb,psDiag.rgb,psDiag.w);
                return float4(snow.rgb,alpha);
            }
        