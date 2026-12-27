
            sampler2D shadowTex:register(s0);
            sampler2D noiseTex:register(s1);
            float4 psParams:register(c0);
            float4 psDiag:register(c62);
            float4 main(float2 p:VPOS,float4 snow:COLOR0,float3 surface:TEXCOORD0,float2 world:TEXCOORD1,float4 tire:TEXCOORD3,float tireMoment:TEXCOORD4):COLOR0 {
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
                snow.rgb=lerp(snow.rgb,psDiag.rgb,psDiag.w);
                return float4(snow.rgb,alpha);
            }
        