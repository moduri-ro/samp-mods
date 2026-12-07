// EnhancedGrass HLSL Shaders (vs_3_0 / ps_3_0)

float4x4 uViewProj       : register(c0);  // c0..c3
float4x4 uView           : register(c4);  // c4..c7
float4   uCamPosAndTime  : register(c8);  // xyz = camPos, w = timeSec
float4   uWindParams     : register(c9);  // xy = windDir, z = windStrength, w = fanOut
float4   uFadeParams     : register(c10); // x = fadeStart, y = invFadeRange, z = density, w = maxDist
float4   uInteractParams : register(c11); // x = interactStrength, y = aoStrength, z = colourVar, w = backlight
float4   uLightParams    : register(c12); // x = opacityMul, y = volume, z = brightness, w = clumps
float4   uSunDir         : register(c13); // xyz = sunDir, w = heightVariation
float4   uAmbientCol     : register(c14); // rgb = additive GTA ambient light
float4   uDirCol         : register(c15); // rgb = scene day/night light multiplier
float4   uTramplePts[8]  : register(c16); // c16..c23: xyz = pos, w = radius (<= 0 if inactive)
float4   uSunCol         : register(c24); // rgb = sun backlight color, w = dayNightBalance (0=day..1=night)
float4   uSkyAndTime     : register(c25); // rgb = sky hemisphere light, w = windTime
float4   uWindField      : register(c26); // xy = integrated windScroll, z = gustFreq, w = windMaxDist
float4   uVsFogParams    : register(c27); // x = fogStart, y = invFogRange, z = fogDensity, w = fogMode (0=off,1=linear,2=exp,3=exp2)

struct VS_INPUT
{
    float3 localPos   : POSITION0;  // Stream 0: procedural tuft vertex
    float2 texCoord   : TEXCOORD0;  // Stream 0: u, v (v=1 at root, v=0 at tip)
    float4 posWidth   : TEXCOORD1;  // Stream 1: xyz = root world pos, w = widthScale
    float4 hTiltPhase : TEXCOORD2;  // Stream 1: x = heightScale, yz = slopeTiltXY, w = phase
    float4 seedCol    : COLOR0;     // Stream 1: per-tuft random seed bytes (r=gust, g=hue, b=bright, a=clump)
    float4 tintCol    : COLOR1;     // Stream 1: stream unlit base color & alpha
    float4 extra      : TEXCOORD3;  // Stream 1: x = dayPre, y = normalizedIndex, z = nightPre, w = unused
};

struct VS_OUTPUT
{
    float4 pos          : POSITION;
    float2 texCoord     : TEXCOORD0;
    float3 depthFadeFog : TEXCOORD1; // x = viewDepth, y = distance fade, z = fog keep factor
    float4 color        : TEXCOORD2; // rgb = HDR lit vertex color, a = base opacity
};

// Per-vertex atmospheric fog evaluation (visually identical on 0.6m blades, eliminates PS branching/exp)
float ComputeFogKeep(float depth)
{
    if (uVsFogParams.w <= 0.5f)
        return 1.0f;
    float d = max(depth, 0.0f);
    if (uVsFogParams.w < 1.5f)
        return saturate(1.0f - (d - uVsFogParams.x) * uVsFogParams.y);
    if (uVsFogParams.w < 2.5f)
        return exp(-d * uVsFogParams.z);
    float fd = d * uVsFogParams.z;
    return exp(-(fd * fd));
}

// Lightweight multi-wave harmonic field for natural rolling meadow gusts
float MeadowWave2D(float2 p)
{
    float w1 = sin(p.x * 1.35f + p.y * 0.65f);
    float w2 = cos(p.x * 0.72f - p.y * 1.48f);
    return 0.5f + 0.25f * w1 + 0.25f * w2;
}

VS_OUTPUT main_vs(VS_INPUT input)
{
    VS_OUTPUT o;

    float hFrac = saturate(1.0f - input.texCoord.y);
    float hCurve = hFrac * hFrac;

    float3 worldRoot = input.posWidth.xyz;

    // Fast ~25m organic clump field matching main_far_vs identically (~4 ALU vs 28)
    float clumpApprox = sin(worldRoot.x * 0.25f) * cos(worldRoot.y * 0.25f) * 0.35f + 0.5f;
    float clumpVal = lerp(clumpApprox, input.seedCol.a, 0.35f);

    // Rotate local XY by instance phase
    float s, c;
    sincos(input.hTiltPhase.w, s, c);
    float2 rotXY;
    rotXY.x = input.localPos.x * c - input.localPos.y * s;
    rotXY.y = input.localPos.x * s + input.localPos.y * c;

    // Progressive blade widening at camera distance (unified with main_far_vs across 72m)
    float camRootDist = length(worldRoot - uCamPosAndTime.xyz);
    float distWidthGrow = clamp(1.0f + max(camRootDist - 22.0f, 0.0f) * 0.006f, 1.0f, 1.45f);

    // Fan-out expansion from root to tip + full upright knee-high meadow proportions
    float fanScale = lerp(0.76f, 0.76f + 0.32f * uWindParams.w, hFrac);
    float2 localXY = rotXY * fanScale * input.posWidth.w * distWidthGrow;
    float clumpH = lerp(1.0f, lerp(0.80f, 1.24f, clumpVal), uLightParams.w);
    float hJitter = 1.0f + (input.seedCol.a * 0.85f - 0.42f) * uSunDir.w;
    float bladeZ = input.localPos.z * input.hTiltPhase.x * clumpH * hJitter;

    // Gentle terrain-normal tilt displacement
    float2 bendXY = input.hTiltPhase.yz * (bladeZ * 0.22f);

    // Lightweight multi-wave rolling wind sway fading smoothly to 0 by 160m (uWindField.w)
    float windDistFade = saturate((uWindField.w - camRootDist) / (max(uWindField.w, 1.0f) * 0.35f));
    if (uWindParams.z > 0.0001f && windDistFade > 0.001f)
    {
        float2 sampleA = worldRoot.xy * uWindField.z - uWindField.xy - uWindParams.xy * (hFrac * 0.24f);
        float gustField = MeadowWave2D(sampleA * 2.1f);
        float flutter = sin(uSkyAndTime.w * 2.2f + input.hTiltPhase.w + worldRoot.x * 0.32f + worldRoot.y * 0.25f) * 0.22f;
        float windPush = (0.38f + (gustField - 0.5f) * 1.35f + flutter) * uWindParams.z * windDistFade;

        float2 perpWind = float2(-uWindParams.y, uWindParams.x);
        float crossSway = cos(uSkyAndTime.w * 1.65f + input.hTiltPhase.w * 0.7f - worldRoot.y * 0.28f) * 0.16f;

        float2 totalWind = uWindParams.xy * windPush
                         + perpWind * (crossSway * uWindParams.z * windDistFade);
        bendXY += totalWind * (bladeZ * lerp(hFrac, hCurve, 0.45f));
    }

    // Interactive player / vehicle trample & trail flattening (4 active slots, skipped cleanly beyond 28m)
    float2 tramplePush = float2(0.0f, 0.0f);
    float trampleCrush = 0.0f;
    if (uInteractParams.x > 0.001f && camRootDist < 28.0f)
    {
        [unroll]
        for (int k = 0; k < 4; ++k)
        {
            float rad = uTramplePts[k].w;
            if (rad > 0.01f)
            {
                float2 diff = worldRoot.xy - uTramplePts[k].xy;
                float zDiff = abs(worldRoot.z - uTramplePts[k].z);
                float dist = length(diff) + 0.001f;
                float falloff = saturate(1.0f - dist / rad) * saturate(1.0f - zDiff * 0.35f);
                falloff *= falloff;
                tramplePush += (diff / dist) * (falloff * uInteractParams.x * 0.55f);
                trampleCrush = max(trampleCrush, saturate(falloff * uInteractParams.x * 0.65f));
            }
        }
    }

    bendXY += tramplePush * bladeZ;
    float effectiveBladeZ = bladeZ * lerp(1.0f, 0.25f, trampleCrush * hFrac);

    // True arc-length preservation: horizontal bend pulls the tip gracefully downward instead of stretching vertically
    float bendMag = length(bendXY);
    float maxBend = effectiveBladeZ * 0.90f;
    if (bendMag > maxBend && bendMag > 0.0001f)
    {
        bendXY *= (maxBend / bendMag);
        bendMag = maxBend;
    }
    float bentZ = (effectiveBladeZ > 0.0001f)
        ? max(effectiveBladeZ * 0.15f, sqrt(max(0.0f, effectiveBladeZ * effectiveBladeZ - bendMag * bendMag)))
        : 0.0f;

    localXY += bendXY;
    float localZ = bentZ;

    float3 worldPos = worldRoot + float3(localXY.x, localXY.y, localZ);
    float4 clipPos = mul(float4(worldPos, 1.0f), uViewProj);
    o.pos = clipPos;
    // Trim bottom UV margin cleanly to avoid texture edge seams
    o.texCoord = float2(input.texCoord.x, input.texCoord.y * 0.88f);

    // 3D Tuft hemisphere normal lighting + sky hemisphere + GTA TimeCycle lighting
    float2 radialDir = normalize(rotXY + float2(0.0001f, 0.0001f)) * 0.80f;
    float3 bladeNormal = normalize(float3(radialDir.x * uLightParams.y, radialDir.y * uLightParams.y, 0.60f));
    float halfLambert = saturate(dot(bladeNormal, uSunDir.xyz) * 0.5f + 0.5f);
    float volShade = 1.0f + (halfLambert - 0.5f) * (0.65f * uLightParams.y);
    float skyUp = saturate(bladeNormal.z * 0.5f + 0.5f);

    // GPU Time-of-day prelight blend (enables zero-rebuild instance caching across day/night transitions)
    // Decode packed terrain normal (from GenerateTriangleInstances) for real hillside sun/shadow shading
    float3 terrainN = float3(0.0f, 0.0f, 1.0f);
    if (input.extra.w > 512.0f)
    {
        float code = floor(input.extra.w - 1024.0f + 0.5f);
        float qx = floor(code * (1.0f / 256.0f));
        float qy = code - qx * 256.0f;
        terrainN.x = clamp((qx - 100.0f) * 0.01f, -1.0f, 1.0f);
        terrainN.y = clamp((qy - 100.0f) * 0.01f, -1.0f, 1.0f);
        terrainN.z = sqrt(saturate(1.0f - dot(terrainN.xy, terrainN.xy)));
    }

    float sunElev = saturate((uSunDir.z + 0.08f) * 3.8f);
    float terrainNdotL = dot(terrainN, uSunDir.xyz);
    float slopeSunShade = lerp(1.0f, lerp(0.58f, 1.05f, smoothstep(-0.35f, 0.55f, terrainNdotL)), sunElev * 0.85f);

    float triPrelight = saturate(lerp(input.extra.x, input.extra.z, uSunCol.w) * 1.32f + 0.26f);

    // Moderate double green/yellow bias and cap bright Slot1/plants.dat tints so open fields match darker shoreline banks
    float3 rawTint = input.tintCol.rgb;
    float tintLuma = dot(rawTint, float3(0.299f, 0.587f, 0.114f));
    float cappedLuma = (tintLuma > 0.52f) ? (0.52f + (tintLuma - 0.52f) * 0.42f) : tintLuma;
    float lumaScale = cappedLuma / max(tintLuma, 0.001f);
    float3 balancedTint = lerp(tintLuma.xxx, rawTint, 0.66f) * lumaScale;
    float3 plantTint = balancedTint * triPrelight;

    // Balanced direct sunlight + sky hemisphere ambient so daytime stays rich green like /sett 19 instead of washed pale green
    float3 litTint = plantTint * slopeSunShade;
    float3 directLight = litTint * uDirCol.rgb * (1.24f * volShade);
    float3 ambTint = lerp(float3(1.0f, 1.0f, 1.0f), balancedTint * 1.45f, 0.42f);
    float3 ambFill = (uAmbientCol.rgb * ambTint * 0.92f + plantTint * (uSkyAndTime.rgb * 0.11f)) * (0.45f + 0.55f * skyUp);
    float3 baseCol = (directLight + ambFill) * uLightParams.z;

    // Subtle olive-gold dry clumps (gentle blue modulation so sunlit patches stay organic instead of highlighter yellow)
    float warmPatch = saturate((clumpVal - 0.45f) * 2.50f) * uInteractParams.z * (0.35f + 0.65f * slopeSunShade) * (0.30f + 0.70f * sunElev);
    baseCol = max(baseCol + baseCol * float3(0.07f, 0.01f, -0.09f) * warmPatch, 0.0f);

    float nearDetailFade = 1.0f - saturate((camRootDist - 48.0f) * 0.05f);
    float patchTint = (nearDetailFade > 0.001f) ? MeadowWave2D(worldRoot.xy * 0.22f) : 0.5f;
    float varBri = (lerp(input.seedCol.b, patchTint, 0.35f * nearDetailFade) - 0.5f) * uInteractParams.z;
    float varHue = (input.seedCol.g - 0.5f) * uInteractParams.z;
    baseCol *= (1.0f + varBri * 0.28f);
    baseCol += baseCol * varHue * float3(0.04f, 0.01f, -0.04f);

    // Sun subsurface backlight scattering on golden upper tips
    float3 toCam = worldPos - uCamPosAndTime.xyz;
    float camDist = length(toCam) + 0.001f;
    float3 viewDir = toCam / camDist;

    float sunForward = saturate(dot(viewDir, uSunDir.xyz));
    float backPow = sunForward * sunForward;
    backPow = backPow * backPow * backPow;
    float back = backPow * uInteractParams.w * hFrac;
    baseCol += (uSunCol.rgb * back) * (baseCol * 1.15f + 0.08f);

    // Subtle grazing sun sheen on curved blade silhouettes (only within 68m where blades are large on screen)
    if (nearDetailFade > 0.001f && uSunDir.z > 0.01f)
    {
        float3 V = -viewDir;
        float3 Hsum = uSunDir.xyz + V;
        float HlenSq = dot(Hsum, Hsum);
        float3 H = (HlenSq > 0.0001f) ? (Hsum * rsqrt(HlenSq)) : float3(0.0f, 0.0f, 1.0f);
        float grazing = pow(saturate(1.0f - abs(dot(V, bladeNormal))), 2.5f);
        float specGlint = pow(saturate(dot(H, bladeNormal)), 14.0f);
        float sheen = specGlint * grazing * 0.05f * hFrac * saturate(uSunDir.z * 3.0f) * nearDetailFade;
        baseCol += uSunCol.rgb * sheen;
    }

    // Grounded dark moss root depth -> matching main_far_vs identically across 72m
    float distAOFade = saturate((camRootDist - 50.0f) * (1.0f / 65.0f));
    float aoStrength = saturate(0.50f + uInteractParams.y * 0.45f) * (1.0f - distAOFade * 0.60f);
    float rootGrad = saturate(hFrac * (1.45f - 0.45f * hFrac) * 1.05f);
    float ao = lerp(1.0f - aoStrength, 1.00f, rootGrad);
    baseCol = max(baseCol * ao, 0.0f);

    // Soft highlight shoulder above 0.66 keeps sunny open lawns rich olive instead of washed pale green
    float lum = dot(baseCol, float3(0.299f, 0.587f, 0.114f));
    if (lum > 0.66f)
    {
        float compressed = 0.66f + (lum - 0.66f) / (1.0f + (lum - 0.66f) * 1.80f);
        baseCol *= (compressed / max(lum, 0.001f));
    }
    o.color.rgb = min(baseCol, 0.96f);

    // Distance fade & smooth tuft thinning + per-vertex scene fog
    float distFade = saturate(1.0f - (camRootDist - uFadeParams.x) * uFadeParams.y);
    float thinFade = saturate((distFade - input.extra.y * 0.14f) * 2.8f);
    o.depthFadeFog = float3(clipPos.w, distFade * thinFade, ComputeFogKeep(clipPos.w));
    o.color.a = saturate(input.tintCol.a * uLightParams.x);

    return o;
}

sampler2D GrassSampler : register(s0);
float4 uPsTint    : register(c0); // x = opacityMul, y = wetSpec, z = unused, w = unused
float4 uFogColor  : register(c1); // rgb = fog color

struct PS_INPUT
{
    float2 texCoord     : TEXCOORD0;
    float3 depthFadeFog : TEXCOORD1;
    float4 color        : TEXCOORD2;
};

float4 main_ps(PS_INPUT input, float2 vpos : VPOS) : COLOR0
{
    float4 tex = tex2D(GrassSampler, input.texCoord);

    // Boost thin hairline stem alpha and preserve mipmap coverage at distance (unified with main_far_ps)
    float nearSharpBoost = lerp(1.55f, 2.35f, saturate((input.depthFadeFog.x - 20.0f) * 0.008f));
    float alpha = saturate(tex.a * nearSharpBoost) * input.color.a;
    clip(alpha - 0.11f);

    // Screen-space dither fade-out at distance
    float fade = input.depthFadeFog.y;
    if (fade < 0.999f)
    {
        float dither = frac(52.982918f * frac(dot(vpos, float2(0.06711056f, 0.00583715f))));
        clip(fade - dither * 0.998f - 0.001f);
    }

    float3 col = tex.rgb * input.color.rgb;
    float hFrac = saturate(1.0f - input.texCoord.y);
    col += tex.rgb * (uPsTint.y * hFrac * 0.18f);
    col = lerp(uFogColor.rgb, col, input.depthFadeFog.z);

    return float4(col, saturate(alpha));
}

// =============================================================================
// Lightweight Far-Grass Shaders (Mid-Far 72m..150m & Ultra-Far 150m..maxDist)
// =============================================================================
VS_OUTPUT main_far_vs(VS_INPUT input)
{
    VS_OUTPUT o;

    float hFrac = saturate(1.0f - input.texCoord.y);
    float hCurve = hFrac * hFrac;

    float3 worldRoot = input.posWidth.xyz;

    // Cheap ~25m trigonometric clump variation (replaces 2D noise hashing)
    float clumpApprox = sin(worldRoot.x * 0.25f) * cos(worldRoot.y * 0.25f) * 0.35f + 0.5f;
    float clumpVal = lerp(clumpApprox, input.seedCol.a, 0.35f);

    float s, c;
    sincos(input.hTiltPhase.w, s, c);
    float2 rotXY;
    rotXY.x = input.localPos.x * c - input.localPos.y * s;
    rotXY.y = input.localPos.x * s + input.localPos.y * c;

    float3 toRoot = worldRoot - uCamPosAndTime.xyz;
    float camRootDist = length(toRoot);

    // Gentle blade width grow at distance (unified with main_vs across 72m)
    float distWidthGrow = clamp(1.0f + max(camRootDist - 22.0f, 0.0f) * 0.006f, 1.0f, 1.45f);

    float fanScale = lerp(0.76f, 0.76f + 0.32f * uWindParams.w, hFrac);
    float2 localXY = rotXY * fanScale * input.posWidth.w * distWidthGrow;

    float clumpH = lerp(1.0f, lerp(0.80f, 1.24f, clumpVal), uLightParams.w);
    float hJitter = 1.0f + (input.seedCol.a * 0.85f - 0.42f) * uSunDir.w;
    float bladeZ = input.localPos.z * input.hTiltPhase.x * clumpH * hJitter;

    // Ultra-far grass (160m+) is calm and stationary (matches main_vs windDistFade reaching 0 at 160m)
    float2 bendXY = input.hTiltPhase.yz * (bladeZ * 0.22f);

    // Sqrt-free arc-length drop approximation
    float bendSq = dot(bendXY, bendXY);
    float invMaxSq = 1.0f / max(bladeZ * bladeZ * 1.45f, 0.001f);
    float localZ = bladeZ * saturate(1.0f - bendSq * invMaxSq * 0.42f);

    localXY += bendXY;
    float3 worldPos = worldRoot + float3(localXY.x, localXY.y, localZ);
    float4 clipPos = mul(float4(worldPos, 1.0f), uViewProj);
    o.pos = clipPos;

    o.texCoord = float2(input.texCoord.x, input.texCoord.y * 0.88f);

    // Matching hemisphere normal & hillside sun/shadow lighting
    float2 radialDir = normalize(rotXY + float2(0.0001f, 0.0001f)) * 0.80f;
    float3 bladeNormal = normalize(float3(radialDir.x * uLightParams.y, radialDir.y * uLightParams.y, 0.60f));
    float halfLambert = saturate(dot(bladeNormal, uSunDir.xyz) * 0.5f + 0.5f);
    float volShade = 1.0f + (halfLambert - 0.5f) * (0.65f * uLightParams.y);
    float skyUp = saturate(bladeNormal.z * 0.5f + 0.5f);

    float3 terrainN = float3(0.0f, 0.0f, 1.0f);
    if (input.extra.w > 512.0f)
    {
        float code = floor(input.extra.w - 1024.0f + 0.5f);
        float qx = floor(code * (1.0f / 256.0f));
        float qy = code - qx * 256.0f;
        terrainN.x = clamp((qx - 100.0f) * 0.01f, -1.0f, 1.0f);
        terrainN.y = clamp((qy - 100.0f) * 0.01f, -1.0f, 1.0f);
        terrainN.z = sqrt(saturate(1.0f - dot(terrainN.xy, terrainN.xy)));
    }

    float sunElev = saturate((uSunDir.z + 0.08f) * 3.8f);
    float terrainNdotL = dot(terrainN, uSunDir.xyz);
    float slopeSunShade = lerp(1.0f, lerp(0.58f, 1.05f, smoothstep(-0.35f, 0.55f, terrainNdotL)), sunElev * 0.85f);

    float triPrelight = saturate(lerp(input.extra.x, input.extra.z, uSunCol.w) * 1.32f + 0.26f);

    float3 rawTint = input.tintCol.rgb;
    float tintLuma = dot(rawTint, float3(0.299f, 0.587f, 0.114f));
    float cappedLuma = (tintLuma > 0.52f) ? (0.52f + (tintLuma - 0.52f) * 0.42f) : tintLuma;
    float lumaScale = cappedLuma / max(tintLuma, 0.001f);
    float3 balancedTint = lerp(tintLuma.xxx, rawTint, 0.66f) * lumaScale;
    float3 plantTint = balancedTint * triPrelight;

    float3 litTint = plantTint * slopeSunShade;
    float3 directLight = litTint * uDirCol.rgb * (1.24f * volShade);
    float3 ambTint = lerp(float3(1.0f, 1.0f, 1.0f), balancedTint * 1.45f, 0.42f);
    float3 ambFill = (uAmbientCol.rgb * ambTint * 0.92f + plantTint * (uSkyAndTime.rgb * 0.11f)) * (0.45f + 0.55f * skyUp);
    float3 baseCol = (directLight + ambFill) * uLightParams.z;

    float warmPatch = saturate((clumpVal - 0.45f) * 2.50f) * uInteractParams.z * (0.35f + 0.65f * slopeSunShade) * (0.30f + 0.70f * sunElev);
    baseCol = max(baseCol + baseCol * float3(0.07f, 0.01f, -0.09f) * warmPatch, 0.0f);

    float varBri = (input.seedCol.b - 0.5f) * uInteractParams.z;
    float varHue = (input.seedCol.g - 0.5f) * uInteractParams.z;
    baseCol *= (1.0f + varBri * 0.28f);
    baseCol += baseCol * varHue * float3(0.04f, 0.01f, -0.04f);

    // Backlight scattering
    float3 viewDir = toRoot / max(camRootDist, 0.001f);
    float sunForward = saturate(dot(viewDir, uSunDir.xyz));
    float backPow = sunForward * sunForward;
    backPow = backPow * backPow * backPow;
    float back = backPow * uInteractParams.w * hFrac;
    baseCol += (uSunCol.rgb * back) * (baseCol * 1.15f + 0.08f);

    // Smoothly lift root AO at distance so horizontal view of distant meadows maintains full sunlit brightness without dark root shadow
    float distAOFade = saturate((camRootDist - 50.0f) * (1.0f / 65.0f));
    float aoStrength = saturate(0.50f + uInteractParams.y * 0.45f) * (1.0f - distAOFade * 0.60f);
    float rootGrad = saturate(hFrac * (1.45f - 0.45f * hFrac) * 1.05f);
    float ao = lerp(1.0f - aoStrength, 1.00f, rootGrad);
    baseCol = max(baseCol * ao, 0.0f);

    float lum = dot(baseCol, float3(0.299f, 0.587f, 0.114f));
    if (lum > 0.66f)
    {
        float compressed = 0.66f + (lum - 0.66f) / (1.0f + (lum - 0.66f) * 1.80f);
        baseCol *= (compressed / max(lum, 0.001f));
    }
    o.color.rgb = min(baseCol, 0.96f);

    float distFade = saturate(1.0f - (camRootDist - uFadeParams.x) * uFadeParams.y);
    float thinFade = saturate((distFade - input.extra.y * 0.14f) * 2.8f);
    o.depthFadeFog = float3(clipPos.w, distFade * thinFade, ComputeFogKeep(clipPos.w));
    o.color.a = saturate(input.tintCol.a * uLightParams.x);

    return o;
}

float4 main_far_ps(PS_INPUT input, float2 vpos : VPOS) : COLOR0
{
    float4 tex = tex2D(GrassSampler, input.texCoord);

    // Preserve upper blade tips at distance with matching 0.11 alpha clip (unified with main_ps)
    float sharpBoost = lerp(1.55f, 2.35f, saturate((input.depthFadeFog.x - 20.0f) * 0.008f));
    float alpha = saturate(tex.a * sharpBoost) * input.color.a;
    clip(alpha - 0.11f);

    float fade = input.depthFadeFog.y;
    if (fade < 0.999f)
    {
        float dither = frac(52.982918f * frac(dot(vpos, float2(0.06711056f, 0.00583715f))));
        clip(fade - dither * 0.998f - 0.001f);
    }

    float3 col = lerp(uFogColor.rgb, tex.rgb * input.color.rgb, input.depthFadeFog.z);
    return float4(col, saturate(alpha));
}
