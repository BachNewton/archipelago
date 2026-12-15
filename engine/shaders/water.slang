// Draws water: a level surface around the camera, raised into waves by the wind, over everything
// else drawn. It reflects the sky, more at a glancing angle (Fresnel), and the sun glints in it;
// light going in is absorbed and scattered, so what's under it shows through the shallows,
// dimmed by color, and fades with depth into the water's own color. Where the water is only a few
// centimeters deep, along the shore, it foams.
//
// It blends with two outputs (dual-source blending): the light it sends toward the camera, added,
// and how much of what's behind it still shows, by color, multiplied.

#include "frame.slang"
#include "air.slang"

[[vk::binding(0, 0)]] ConstantBuffer<Frame> frame;
[[vk::binding(1, 0)]] Sampler2DShadow shadowMap;
[[vk::binding(4, 0)]] Sampler2D transmittance;
[[vk::binding(5, 0)]] Sampler2D skyView;
[[vk::binding(6, 0)]] StructuredBuffer<Lighting> lighting;

// One wave: a Gerstner wave, whose crests sharpen as its points move in circles.
struct Wave {
    float4 shape;   // xy: the way it travels, across the water; z: wavenumber, radians a meter; w: height, meters
    float4 motion;  // x: radians a second; y: phase; z: how sharp its crests, 0 to 1; w: 1 if it moves the surface, 0 for a shorter wave only shading it
};
// The renderer's WaterData matches it.
struct WaterData {
    float4 surface;     // x: level; y: time, seconds; z: meters from the camera that the surface moves up to; w: wave count
    float4 absorption;  // rgb, per meter
    float4 scattering;  // rgb, per meter
    float4 ground;      // xy: the height map's corner; z: its size, meters; w: 1 with a height map
    float4 placement;   // xy: where the rings around the camera are centered, in x and z
    Wave waves[40];
};
[[vk::binding(0, 1)]] ConstantBuffer<WaterData> water;
[[vk::binding(1, 1)]] Sampler2D groundHeights;

static const float kGravity = 9.81;
// How deep the water is where there's no height map, or off its edge.
static const float kOpenDepth = 30.0;

// How deep the water is below its level at a point.
float depthAt(float2 xz) {
    if (water.ground.w < 0.5) return kOpenDepth;
    float2 uv = (xz - water.ground.xy) / water.ground.z;
    if (any(uv < 0.0) || any(uv > 1.0)) return kOpenDepth;
    return water.surface.x - groundHeights.SampleLevel(uv, 0.0).r;
}

// How much of a wave survives at a depth: a wave feels the bottom once the water is shallower than
// half its length, and dies away into the shallows.
float shoaling(float depth, float wavenumber) { return saturate(depth * wavenumber / 3.14159 * 1.4); }

// The surface is shaded where it is in the part of each pixel it covers (centroid), not at the
// pixel's own middle: on the horizon that can lie past the water's far edge, where the position
// worked out from the triangle runs off past the horizon and behind the camera, drawing a dark
// line. How fast the position changes across pixels is measured at their middles, where
// neighbors are evenly spaced: measured at the covered parts, it varies from pixel to pixel
// wherever the surface's tiny far triangles meet, and the finest waves stop fading out.
struct VertexOutput {
    float4 position : SV_Position;
    centroid float3 world : WORLD;  // where the surface is, moved by the waves
    centroid float2 rest : REST;    // where it would be, still: the waves are worked out from there
    float2 spacing : SPACING;       // the same, at the pixel's middle, for how much a pixel spans
};

[shader("vertex")]
VertexOutput vertexMain([[vk::location(0)]] float2 ring : POSITION) {
    float2 rest = ring + water.placement.xy;
    float depth = depthAt(rest);
    float reach = saturate(1.0 - distance(rest, frame.cameraPosition.xz) / water.surface.z);
    float3 world = float3(rest.x, water.surface.x, rest.y);
    uint count = uint(water.surface.w);
    for (uint i = 0; i < count; ++i) {
        Wave wave = water.waves[i];
        if (wave.motion.w < 0.5) continue;
        float height = wave.shape.w * shoaling(depth, wave.shape.z) * reach;
        float phase = wave.shape.z * dot(wave.shape.xy, rest) - wave.motion.x * water.surface.y + wave.motion.y;
        float sideways = wave.motion.z * height * cos(phase);
        world.xz += wave.shape.xy * sideways;
        world.y += height * sin(phase);
    }
    VertexOutput output;
    output.position = frame.viewProjection[0] * world.x + frame.viewProjection[1] * world.y
                    + frame.viewProjection[2] * world.z + frame.viewProjection[3];
    output.world = world;
    output.rest = rest;
    output.spacing = rest;
    return output;
}

struct FragmentOutput {
    [[vk::location(0)]] float4 light : SV_Target0;
    [[vk::location(0)]] [[vk::index(1)]] float4 through : SV_Target1;
};

// Schlick's approximation of how much light water reflects at an angle.
float fresnel(float cosine) { return 0.02 + 0.98 * pow(1.0 - saturate(cosine), 5.0); }

// A glint of a far light off the waves: GGX microfacets, with Smith's shadowing between them.
float3 glint(float3 normal, float3 toCamera, float3 toLight, float roughness, float3 lightColor) {
    float3 halfway = normalize(toCamera + toLight);
    float nl = saturate(dot(normal, toLight));
    float nv = max(dot(normal, toCamera), 1e-3);
    float nh = saturate(dot(normal, halfway));
    float a2 = roughness * roughness;
    float d = nh * nh * (a2 - 1.0) + 1.0;
    float distribution = a2 / (kPi * d * d);
    float visibility = 0.5 / (nl * sqrt(nv * nv * (1.0 - a2) + a2) + nv * sqrt(nl * nl * (1.0 - a2) + a2) + 1e-5);
    return lightColor * distribution * visibility * fresnel(dot(toCamera, halfway)) * nl;
}

float hash(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
float noise(float2 p) {
    float2 i = floor(p), f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(hash(i), hash(i + float2(1, 0)), f.x), lerp(hash(i + float2(0, 1)), hash(i + float2(1, 1)), f.x), f.y);
}

[shader("fragment")]
FragmentOutput fragmentMain(VertexOutput input) {
    float depth = depthAt(input.rest);
    // Where the ground stands above the water, as the height map has it, there's no water to draw:
    // only a shape's edge the map draws coarsely would show it.
    if (depth < -0.02) discard;
    float3 toCamera = frame.cameraPosition.xyz - input.world;
    float distance = length(toCamera);
    toCamera /= max(distance, 1e-4);

    // The surface's slope, from every wave at once. Waves too fine for the pixel to show fade out,
    // their slope going into how rough the surface looks instead, so the far water doesn't shimmer
    // and its glints spread wide, as they do on real water seen from afar.
    float footprint = max(length(fwidth(input.spacing)), 1e-4);
    float2 slope = 0.0;
    float sharpening = 0.0;
    float unresolved = 0.0;
    uint count = uint(water.surface.w);
    for (uint i = 0; i < count; ++i) {
        Wave wave = water.waves[i];
        float steep = wave.shape.z * wave.shape.w * shoaling(depth, wave.shape.z);
        float shown = saturate(2.0 - footprint * wave.shape.z * 0.9);
        float phase = wave.shape.z * dot(wave.shape.xy, input.rest) - wave.motion.x * water.surface.y + wave.motion.y;
        slope += wave.shape.xy * (steep * cos(phase) * shown);
        sharpening += wave.motion.z * steep * sin(phase) * shown;
        unresolved += 0.5 * steep * steep * (1.0 - shown);
    }
    float3 normal = normalize(float3(-slope.x, 1.0 - sharpening, -slope.y));
    float roughness = clamp(sqrt(0.0004 + unresolved * 2.0), 0.02, 0.6);

    // The light: with an atmosphere, the GPU's for the frame; without, the scene's own, in the
    // same units as lit surfaces use.
    bool air = hasAtmosphere(frame);
    Lighting light = lighting[0];
    float3 sun = air ? light.sun.rgb : frame.sunColor.rgb * kPi;
    float3 skyAbove = air ? light.skyAbove.rgb : frame.ambientAbove.rgb * kPi;
    float exposure = air ? light.exposure.x : 1.0;
    float3 toSun = normalize(frame.sunDirection.xyz);
    float shade = shadowAt(shadowMap, frame, input.world, float3(0.0, 1.0, 0.0));

    // The sky, reflected; a wave can't reflect what's below the horizon, so a reflection that dips
    // under it takes the sky just above.
    float3 reflected = reflect(-toCamera, normal);
    reflected.y = max(reflected.y, 0.01);
    reflected = normalize(reflected);
    float3 sky = air ? skyLight(skyView, reflected) : frame.skyColor.rgb;
    float reflectance = fresnel(dot(normal, toCamera));
    float3 color = sky * reflectance;
    color += glint(normal, toCamera, toSun, roughness, sun * shade);

    // The water itself: light going in is scattered back out by what's suspended in it, and what
    // shows from below is dimmed both on the way down to it and on the way back up. Seen at an
    // angle, a sight line goes further through the water than the depth.
    float3 extinction = water.absorption.rgb + water.scattering.rgb;
    float bend = sqrt(saturate(1.0 - (1.0 - dot(normal, toCamera) * dot(normal, toCamera)) / (1.33 * 1.33)));
    float path = max(depth, 0.0) / max(bend, 0.15);
    float3 down = exp(-extinction * max(depth, 0.0));
    float3 up = exp(-extinction * path);
    float3 entering = (sun * max(toSun.y, 0.0) * shade + skyAbove) * (1.0 - 0.06);
    float3 body = water.scattering.rgb / extinction * (1.0 - up) * entering / kPi * 0.33;
    color += body * (1.0 - reflectance);
    float3 through = down * up * (1.0 - reflectance);

    // Foam: sparse flecks where the water is only a few centimeters deep, drifting, the edge pushed
    // up and back as the waves come in; and on the steepest crests, where a wave starts to spill.
    float time = water.surface.y;
    float surge = 0.035 * sin(time * 1.3 + dot(input.rest, float2(0.31, 0.47))) + 0.03 * noise(input.rest * 0.9 + time * 0.2);
    float edge = 1.0 - smoothstep(0.0, 0.07, depth - surge);
    float lace = noise(input.rest * 6.3 + float2(time * 0.25, -time * 0.2)) * 0.55
               + noise(input.rest * 17.0 - time * 0.35) * 0.45;
    float crest = smoothstep(0.55, 0.85, sharpening);
    float foam = saturate(smoothstep(0.72, 0.9, lace) * edge * 0.7 + crest * lace);
    float3 foamLight = 0.75 * (sun * max(toSun.y, 0.0) * shade + skyAbove) / kPi;
    color = lerp(color, foamLight, foam);
    through *= 1.0 - foam;

    // The air between the water and the camera, as on any surface.
    if (air) {
        Medium medium = mediumAt(max(frame.cameraPosition.y, 0.0) * 0.001);
        float3 thinning = exp(-medium.extinction * distance * 0.001);
        float3 glow = skyLight(skyView, -toCamera);
        color = color * thinning + glow * (1.0 - thinning);
        through *= thinning;
    }

    FragmentOutput output;
    output.light = float4(min(color * exposure, 60000.0), 1.0);
    output.through = float4(through, 1.0);
    return output;
}
