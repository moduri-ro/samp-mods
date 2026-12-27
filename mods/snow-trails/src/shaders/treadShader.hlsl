
            sampler2D scanMap:register(s2);
            float4 scanParams:register(c63);
            float3 evalSnowSurface(float2 world,float detail,float grainLight,float lip,float tireW) {
                float fresh=saturate(scanParams.y);
                // Fresh RGBA = road grain, tire bed, signed side lighting, offset grain.
                float4 powder=tex2D(scanMap,world*lerp(float2(.217,.217),float2(.26,.26),fresh))-128.0/255.0;
                float variation=lerp(dot(powder.rgb,float3(.054,.039,.032)),dot(powder.ra,float2(.175,.038)),fresh);
                float packed=saturate(tireW);
                float shade=variation*(1-.65*packed)-(.028-.023*scanParams.y)*packed;
                // Fresh powder is centered at 128. Fade the grain with distance
                // without shifting the base color relative to distant meshes.
                float3 surface=detail*(shade-(1-fresh)*scanParams.x*float3(.042,.049,.043));
                return 1-.025*lip+lerp(grainLight.xxx,surface,step(0,scanParams.y));
            }
            float3 treadShade(float4 tire,float2 world,float footprint,float tireMoment) {
                float fresh=scanParams.y;

                [branch] if(tire.w<.045 || tire.z<.65 || footprint>1.1+.36*fresh || fresh<0) return 1;
                float2 uv=tire.xy/tire.z;
                // A coherent 6.25 cm grid triangle spans at most 8.84 cm across
                // a wheel. Larger variance indicates competing track centers or axes.
                float variance=tireMoment/tire.z-uv.x*uv.x-.08*uv.y*uv.y;
                float coherence=1-smoothstep(.0026,.0065,variance);
                float axis=floor(uv.y+.5);
                float along=axis<.5 ? world.y : axis<1.5 ? -world.x :
                    (world.y+(axis<2.5 ? -world.x : world.x))*.70710678;
                float x=abs(uv.x);
                float2 pearlUV=float2(.125+.625*clamp(uv.x,-.19,.19),along/2.24);
                float2 freshUV=float2(.5+clamp(uv.x,-.27,.27)*1.65,along/1.16);
                float lod=clamp(log2(max(1,footprint*18))-.92*fresh,0,4);
                float4 stamp=tex2Dlod(scanMap,float4(lerp(pearlUV,freshUV,fresh),0,lod))-128.0/255.0;
                float weight=smoothstep(.045,.65-.28*fresh,tire.w)*smoothstep(.65,.97,tire.z)
                    *(1-smoothstep(.35,1.1+.36*fresh,footprint))*(1-smoothstep(.14+.006*fresh,.18+.034*fresh,x));
                float2 sun=scanParams.zw;
                float crossSun=axis<.5 ? sun.x : axis<1.5 ? sun.y :
                    (sun.x+(axis<2.5 ? sun.y : -sun.y))*.707107;
                // Keep a soft shadow in overhead light. Turn the darker bank away from the sun.
                float side=clamp(.33+1.1*crossSun,-1,1);
                float tone=stamp.g+side*stamp.b;
                float3 track=tone*float3(.66,.62,.56);
                return 1+coherence*weight*lerp(stamp.a*float3(.34,.36,.38),track,fresh);
            }
        