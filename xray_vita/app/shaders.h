// Cg sources, compiled on the console by libshacccg.suprx and cached afterwards.
// The lighting is that of the game's R1 renderer ("shaders/r1"), without detail
// textures, wind and dynamic lights.
#pragma once

// Every vertex program: matrix rows, so that nothing depends on matrix layout.
static const char kVertexCommon[] = R"(
uniform float4 uWVP[4];
uniform float4 uSun;     // xyz: towards the sun, in the mesh's own space
uniform float4 uFog;     // fog = w * x + y
float4 project(float3 p) {
    float4 q = float4(p, 1);
    return float4(dot(uWVP[0], q), dot(uWVP[1], q), dot(uWVP[2], q), dot(uWVP[3], q));
}
float fog(float4 p) { return saturate(p.w * uFog.x + uFog.y); }
float sunlight(float4 n) { return max(0, dot(n.zyx * 2 - 1, uSun.xyz)); }  // normals are stored BGRA, A is sky light
)";

static const char kLightmapVS[] = R"(
void main(float3 aPosition, float2 aFraction, float4 aNormal, float2 aTexcoord, float2 aLightmap,
          out float4 vPosition : POSITION, out float4 vTexcoord : TEXCOORD0, out float2 vLight : TEXCOORD1) {
    vPosition = project(aPosition);
    vTexcoord = float4((aTexcoord + aFraction) * (32.0 / 32768.0), aLightmap * (1.0 / 32768.0));
    vLight = float2(sunlight(aNormal), fog(vPosition));
}
)";

static const char kVertexVS[] = R"(
uniform float4 uSunColor;
uniform float4 uHemi;
uniform float4 uAmbient;
void main(float3 aPosition, float2 aFraction, float4 aNormal, float4 aColor, float2 aTexcoord,
          out float4 vPosition : POSITION, out float2 vTexcoord : TEXCOORD0, out float4 vLight : TEXCOORD1) {
    vPosition = project(aPosition);
    vTexcoord = (aTexcoord + aFraction) * (32.0 / 32768.0);
    float3 light = aColor.zyx + uHemi.xyz * aNormal.w + uSunColor.xyz * (sunlight(aNormal) * aColor.w) + uAmbient.xyz;
    vLight = float4(light, fog(vPosition));
}
)";

static const char kTreeVS[] = R"(
uniform float4 uSunColor;
uniform float4 uHemi;
uniform float4 uAmbient;
uniform float4 uScale;
uniform float4 uBias;
uniform float4 uTreeSun;
void main(float3 aPosition, float4 aNormal, float2 aTexcoord,
          out float4 vPosition : POSITION, out float2 vTexcoord : TEXCOORD0, out float4 vLight : TEXCOORD1) {
    vPosition = project(aPosition);
    vTexcoord = aTexcoord * (32.0 / 32768.0);
    float base = aNormal.w;
    float diffuse = 0.25 + 0.75 * dot(aNormal.zyx * 2 - 1, uSun.xyz);
    float3 light = uScale.xyz * base + uBias.xyz + uAmbient.xyz
                 + uHemi.xyz * (uScale.w * base + uBias.w)
                 + uSunColor.xyz * (max(0, diffuse) * (base * uTreeSun.x + uTreeSun.y));
    vLight = float4(light, fog(vPosition));
}
)";

static const char kSkyVS[] = R"(
void main(float4 aPosition, float3 aDirection, out float4 vPosition : POSITION, out float3 vDirection : TEXCOORD0) {
    vPosition = aPosition;
    vDirection = aDirection;
}
)";

static const char kSkyFS[] = R"(
uniform float4 uFogColor;
float4 main(float3 vDirection : TEXCOORD0) : COLOR {
    float height = saturate(normalize(vDirection).y * 1.6);
    return float4(lerp(uFogColor.rgb, float3(0.30, 0.43, 0.62), height), 1);
}
)";

// Billboards blend between the two views nearest to the camera's direction.
static const char kLodVS[] = R"(
void main(float3 aPosition, float4 aTexcoord, float4 aColor, float4 aFactors,
          out float4 vPosition : POSITION, out float4 vTexcoord : TEXCOORD0, out float4 vColor : TEXCOORD1,
          out float4 vFactors : TEXCOORD2) {
    vPosition = project(aPosition);
    vTexcoord = aTexcoord;
    vColor = aColor;
    vFactors = float4(aFactors.xyz, fog(vPosition));
}
)";

static const char kFragmentCommon[] = R"(
uniform float4 uFogColor;
float4 finish(float3 light, float4 base, float f) {
#ifdef CUTOUT
    if (base.a < 0.5) discard;
#endif
    return float4(lerp(light * base.rgb * 2, uFogColor.rgb, f), base.a);
}
)";

static const char kLightmapFS[] = R"(
uniform float4 uSunColor;
uniform float4 uHemi;
uniform float4 uAmbient;
float4 main(float4 vTexcoord : TEXCOORD0, float2 vLight : TEXCOORD1, uniform sampler2D uBase : TEXUNIT0,
            uniform sampler2D uLight : TEXUNIT1, uniform sampler2D uSky : TEXUNIT2) : COLOR {
    float4 base = tex2D(uBase, vTexcoord.xy);
    float4 lamp = tex2D(uLight, vTexcoord.zw);
    float3 sky = tex2D(uSky, vTexcoord.zw).rgb;
    float3 light = uAmbient.rgb + lamp.rgb + uSunColor.rgb * (vLight.x * lamp.a) + uHemi.rgb * dot(sky, float3(1.0 / 3.0));
    return finish(light, base, vLight.y);
}
)";

static const char kTerrainFS[] = R"(
uniform float4 uSunColor;
uniform float4 uHemi;
uniform float4 uAmbient;
float4 main(float4 vTexcoord : TEXCOORD0, float2 vLight : TEXCOORD1, uniform sampler2D uBase : TEXUNIT0,
            uniform sampler2D uLight : TEXUNIT1) : COLOR {
    float4 base = tex2D(uBase, vTexcoord.xy);
    float4 lamp = tex2D(uLight, vTexcoord.xy);
    float3 light = uAmbient.rgb + lamp.rgb + uSunColor.rgb * (vLight.x * lamp.a) + uHemi.rgb * base.a;
    return finish(light, float4(base.rgb, 1), vLight.y);
}
)";

static const char kVertexFS[] = R"(
float4 main(float2 vTexcoord : TEXCOORD0, float4 vLight : TEXCOORD1, uniform sampler2D uBase : TEXUNIT0) : COLOR {
    return finish(vLight.rgb, tex2D(uBase, vTexcoord), vLight.w);
}
)";

static const char kUnlitFS[] = R"(
float4 main(float2 vTexcoord : TEXCOORD0, float4 vLight : TEXCOORD1, uniform sampler2D uBase : TEXUNIT0) : COLOR {
    float4 base = tex2D(uBase, vTexcoord);
#ifdef ADD
    return float4(base.rgb * (0.4 * (1 - vLight.w)), 0);
#else
    return finish(float3(0.5), base, vLight.w);
#endif
}
)";

static const char kLodFS[] = R"(
uniform float4 uSunColor;
uniform float4 uHemi;
uniform float4 uAmbient;
float4 main(float4 vTexcoord : TEXCOORD0, float4 vColor : TEXCOORD1, float4 vFactors : TEXCOORD2,
            uniform sampler2D uBase : TEXUNIT0, uniform sampler2D uSky : TEXUNIT1) : COLOR {
    float4 base = tex2D(uBase, vTexcoord.xy), second = tex2D(uBase, vTexcoord.zw);
    float sky = tex2D(uSky, vTexcoord.xy).r, sky2 = tex2D(uSky, vTexcoord.zw).r;
    base += (second - base) * vFactors.x;
    sky += (sky2 - sky) * vFactors.x;
    base.a *= vFactors.z;
    float3 light = (vColor.rgb + uHemi.rgb * (vColor.a * sky) + uSunColor.rgb * (0.7 * vFactors.y) + uAmbient.rgb) * 0.775;
    return finish(light, base, vFactors.w);
}
)";
