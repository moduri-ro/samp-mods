texture sTexture;
sampler TextureSampler = sampler_state
{
    Texture = <sTexture>;
    MinFilter = Linear;
    MagFilter = Linear;
    MipFilter = Linear;
    AddressU = Clamp;
    AddressV = Clamp;
};

struct VSInput
{
    float3 Position : POSITION0;
    float4 Color : COLOR0;
    float2 TexCoord : TEXCOORD0;
};

struct PSInput
{
    float4 Position : POSITION0;
    float4 Color : COLOR0;
    float2 TexCoord : TEXCOORD0;
};

float4x4 WorldViewProj : WORLDVIEWPROJ;
float2 RadarSize : RADARSIZE;
float CornerRadius : CORNERRADIUS;

PSInput VertexShaderFunction(VSInput VS)
{
    PSInput PS = (PSInput)0;
    float4 pos = float4(VS.Position, 1.0);
    PS.Position = mul(pos, WorldViewProj);
    PS.Color = VS.Color;
    PS.TexCoord = VS.TexCoord;
    return PS;
}

float sdRoundedBox(float2 p, float2 b, float r)
{
    float2 q = abs(p) - b + float2(r, r);
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

float4 PixelShaderFunction(PSInput PS) : COLOR0
{
    float4 texColor = tex2D(TextureSampler, PS.TexCoord);
    float4 result = texColor * PS.Color;
    if (RadarSize.x > 1.0 && RadarSize.y > 1.0)
    {
        float2 p = (PS.TexCoord - 0.5) * RadarSize;
        float2 b = RadarSize * 0.5;
        float r = (CornerRadius > 0.1) ? CornerRadius : min(RadarSize.x, RadarSize.y) * 0.065;
        r = clamp(r, 6.0, 64.0);
        float dist = sdRoundedBox(p, b, r);
        float alpha = saturate(-dist + 0.5);
        result.a *= alpha;
    }
    return saturate(result);
}

float4 PixelShaderFunctionCircle(PSInput PS) : COLOR0
{
    float2 uv = PS.TexCoord - 0.5;
    float dist = length(uv);
    float edge = 0.4925;
    float smoothness = 0.001;
    float t = saturate((dist - (edge - smoothness)) / (smoothness * 2.0));
    float alpha = 1.0 - (t * t * (3.0 - 2.0 * t));
    float4 texColor = tex2D(TextureSampler, PS.TexCoord);
    float4 result = texColor * PS.Color;
    result.a *= alpha;
    return saturate(result);
}

technique Circle
{
    pass P0
    {
        VertexShader = compile vs_2_0 VertexShaderFunction();
        PixelShader = compile ps_2_0 PixelShaderFunctionCircle();
        ZEnable = false;
        ZWriteEnable = false;
        AlphaBlendEnable = true;
        SrcBlend = SrcAlpha;
        DestBlend = InvSrcAlpha;
        CullMode = None;
        Lighting = false;
        FogEnable = false;
    }
}

technique SimpleTexture
{
    pass P0
    {
        VertexShader = compile vs_2_0 VertexShaderFunction();
        PixelShader = compile ps_2_0 PixelShaderFunction();
        ZEnable = false;
        ZWriteEnable = false;
        AlphaBlendEnable = true;
        SrcBlend = SrcAlpha;
        DestBlend = InvSrcAlpha;
        CullMode = None;
        Lighting = false;
        FogEnable = false;
    }
}
