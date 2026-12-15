// Draws water: a level surface around the camera, raised into the waves worked out on the GPU
// (waves.slang) from the wind and fetch, over everything else drawn. It reflects the sky, more at a glancing angle (Fresnel), and the sun glints in it;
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

#include "water_data.slang"

[[vk::binding(0, 1)]] ConstantBuffer<WaterData> water;
[[vk::binding(1, 1)]] Sampler2D groundHeights;
// The three patches' pictures, from waves.slang, each with smaller averaged copies.
[[vk::binding(2, 1)]] Sampler2DArray waveDisplacement;
[[vk::binding(3, 1)]] Sampler2DArray waveSlopes;
[[vk::binding(4, 1)]] Sampler2DArray waveMoments;
// How deep the water is where there's no height map, or off its edge.
static const float kOpenDepth = 30.0;

// How deep the water is below its level at a point, averaged over about `spacing` meters around it.
float depthAt(float2 xz, float spacing = 0.0) {
    if (water.ground.w < 0.5) return kOpenDepth;
    float2 uv = (xz - water.ground.xy) / water.ground.z;
    if (any(uv < 0.0) || any(uv > 1.0)) return kOpenDepth;
    float detail = max(0.0, log2(max(spacing, 1e-6) * water.ground.w / water.ground.z));
    return water.surface.x - groundHeights.SampleLevel(uv, detail).r;
}


// Smooth noise from -1 to 1, its lattice turned so no grid lines up with the world's.
float2 gradientAt(float2 cell) {
    float angle = frac(sin(dot(cell, float2(127.1, 311.7))) * 43758.5453) * 6.2831853;
    return float2(cos(angle), sin(angle));
}
float gradientNoise(float2 p) {
    float2 i = floor(p), f = frac(p);
    float2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float a = dot(gradientAt(i), f), b = dot(gradientAt(i + float2(1, 0)), f - float2(1, 0));
    float c = dot(gradientAt(i + float2(0, 1)), f - float2(0, 1)), d = dot(gradientAt(i + float2(1, 1)), f - float2(1, 1));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y) * 1.4;
}

// How strong the shorter waves are here, about 1 on average: gusts and lulls drift across the water
// with the wind, ruffling some stretches and leaving others calmer, on a scale no patch repeats at,
// as cat's paws do on a calm. They're streaks drawn out along the wind, three times as long as
// they're wide, as gusts are, not round puffs.
float gustAt(float2 xz) {
    float2 drift = water.wind.xy * water.gusts.z * water.placement.z;
    float2 along = water.wind.xy, across = float2(-along.y, along.x);
    float2 moved = xz - drift;
    float2 p = float2(dot(moved, along) / 3.0, dot(moved, across)) / water.gusts.y;
    float2x2 turn = float2x2(0.8, -0.6, 0.6, 0.8);
    float n = gradientNoise(p) * 0.65 + gradientNoise(mul(turn, p) * 2.3 + 17.0) * 0.35;
    return lerp(1.0, 0.25 + 1.5 * smoothstep(-0.55, 0.55, n), water.gusts.x);
}

// A patch's picture read smoothly between its points, for up close, where each point spans many
// pixels: straight-line blending between them leaves creases along their grid that the sun's glints
// show as squares; a cubic B-spline doesn't. Four blended reads of the full-size picture.
float4 sampleSmooth(Sampler2DArray picture, float2 uv, float patch) {
    float2 at = uv * float(kWavePoints) - 0.5;
    float2 index = floor(at);
    float2 f = at - index;
    float2 f2 = f * f, f3 = f2 * f;
    float2 w0 = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0;
    float2 w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
    float2 w2 = (1.0 + 3.0 * f + 3.0 * f2 - 3.0 * f3) / 6.0;
    float2 w3 = f3 / 6.0;
    float2 g0 = w0 + w1, g1 = w2 + w3;
    float2 h0 = (index - 0.5 + w1 / g0) / float(kWavePoints);
    float2 h1 = (index + 1.5 + w3 / g1) / float(kWavePoints);
    float4 a = picture.SampleLevel(float3(h0.x, h0.y, patch), 0.0), b = picture.SampleLevel(float3(h1.x, h0.y, patch), 0.0);
    float4 c = picture.SampleLevel(float3(h0.x, h1.y, patch), 0.0), d = picture.SampleLevel(float3(h1.x, h1.y, patch), 0.0);
    return g0.y * (g0.x * a + g1.x * b) + g1.y * (g0.x * c + g1.x * d);
}

// How much of a patch's waves show at a point. Waves keep their height into the shallows until
// they break, once they're about 0.6 times as high as the water is deep: the largest patch's,
// the sea's main waves, are capped there; the shorter patches' fade only in the last 30 cm. Gusts
// vary the shorter patches.
float patchShare(uint patch, float depth, float gust) {
    if (patch == 0) return saturate(0.6 * max(depth, 0.0) / max(water.peak.w, 0.01)) * lerp(1.0, gust, 0.3);
    return saturate(depth / 0.3) * gust;
}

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
    float away = distance(rest, frame.cameraPosition.xz);
    float reach = smoothstep(water.surface.z, water.surface.z * 0.5, away);
    // The patches' pictures, and the depth, read at the detail the rings' spacing here can carry,
    // so the far, widely spaced rings move with the waves' average rather than jumping between them
    // as they follow the camera.
    float spacing = max(0.2, away * 0.05);
    float depth = depthAt(rest, spacing);
    float gust = gustAt(rest);
    float3 moved = 0.0;
    for (uint patch = 0; patch < kPatches; ++patch) {
        float size = water.sizes[patch];
        float detail = max(0.0, log2(spacing * float(kWavePoints) / size));
        moved += waveDisplacement.SampleLevel(float3(rest / size, float(patch)), detail).xyz * patchShare(patch, depth, gust);
    }
    float3 world = float3(rest.x, water.surface.x, rest.y) + moved * reach;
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

    // The surface's slope, from the three patches, each read averaged over what this pixel covers,
    // stretched along the way it's seen at a slant. What the averaging smooths away isn't lost: the
    // spread of the slopes it averaged (their mean square less the square of their mean, LEAN
    // mapping) becomes how rough the surface looks, so far water spreads the sun's glints as wide as
    // its waves would, with no line where the waves give way to roughness.
    float2 acrossX = ddx(input.spacing), acrossY = ddy(input.spacing);
    float gust = gustAt(input.rest);
    float2 slope = 0.0;
    float2 bunching = 0.0;
    float variance = water.gusts.w * gust * gust;
    for (uint patch = 0; patch < kPatches; ++patch) {
        float size = water.sizes[patch];
        float3 uv = float3(input.rest / size, float(patch));
        float share = patchShare(patch, depth, gust);
        float4 slopes = waveSlopes.SampleGrad(uv, acrossX / size, acrossY / size);
        float4 moments = waveMoments.SampleGrad(uv, acrossX / size, acrossY / size);
        // How many of the picture's points a pixel spans, along the shorter way of its footprint (as
        // the stretched reading picks its detail): below one, the picture is magnified.
        float2 pointsX = acrossX / size * float(kWavePoints), pointsY = acrossY / size * float(kWavePoints);
        float longer = max(length(pointsX), length(pointsY)), shorter = min(length(pointsX), length(pointsY));
        float detail = log2(max(max(shorter, longer / 8.0), 1e-6));
        float smooth = saturate(-detail * 2.0);
        if (smooth > 0.0) slopes = lerp(slopes, sampleSmooth(waveSlopes, uv.xy, uv.z), smooth);
        slope += slopes.xy * share;
        bunching += slopes.zw * share;
        // Only averaging over many points makes the surface look rough; magnified, the spread
        // between neighboring points is the blending's, not the waves'.
        float averaged = saturate(detail);
        variance += max(moments.x + moments.y - dot(slopes.xy, slopes.xy), 0.0) * share * share * averaged;
    }
    // Where points crowd toward a crest the surface there is steeper than its slope at rest says.
    slope /= max(1.0 + bunching, 0.2);
    float3 normal = normalize(float3(-slope.x, 1.0, -slope.y));
    float roughness = clamp(sqrt(0.0004 + variance), 0.02, 0.7);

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
    // The light reaching the bottom is dimmed by the water on the way down, and the sun's share of
    // it by the surface first: the lower the sun, the more of its light the surface reflects away,
    // most of it once the sun is low.
    float3 sunLight = sun * max(toSun.y, 0.0) * shade;
    float sunShare = dot(sunLight, kLuminance) / max(dot(sunLight + skyAbove, kLuminance), 1e-6);
    float3 down = exp(-extinction * max(depth, 0.0)) * (1.0 - sunShare * fresnel(max(toSun.y, 0.0)));
    float3 up = exp(-extinction * path);
    float3 entering = (sun * max(toSun.y, 0.0) * shade + skyAbove) * (1.0 - 0.06);
    float3 body = water.scattering.rgb / extinction * (1.0 - up) * entering / kPi * 0.33;
    color += body * (1.0 - reflectance);
    float3 through = down * up * (1.0 - reflectance);

    // Foam: sparse flecks where the water is only a few centimeters deep, drifting, the edge pushed
    // up and back as the waves come in; and on the steepest crests, where a wave starts to spill.
    float time = water.placement.z;
    float surge = 0.035 * sin(time * 1.3 + dot(input.rest, float2(0.31, 0.47))) + 0.03 * noise(input.rest * 0.9 + time * 0.2);
    float edge = 1.0 - smoothstep(0.0, 0.07, depth - surge);
    float lace = noise(input.rest * 6.3 + float2(time * 0.25, -time * 0.2)) * 0.55
               + noise(input.rest * 17.0 - time * 0.35) * 0.45;
    float foam = saturate(smoothstep(0.72, 0.9, lace) * edge * 0.7);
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
