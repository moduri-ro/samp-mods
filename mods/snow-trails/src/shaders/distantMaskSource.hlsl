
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
        