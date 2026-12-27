
            float4 main(float4 snow:COLOR0,float3 surface:TEXCOORD0):COLOR0 {
            #ifdef OPAQUE_SNOW
                return float4(snow.rgb,1.0);
            #else
                float lip=1-smoothstep(.008,.045,surface.y);
                float a=smoothstep(.002,.036,surface.y)*surface.z;
                clip(a-.035);
                snow.rgb*=1-.025*lip;
                return float4(snow.rgb,a);
            #endif
            }
        