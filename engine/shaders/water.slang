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
// The foam on the largest patch, in two pictures taking turns: water.foam.x says which is newest.
[[vk::binding(5, 1)]] Sampler2DArray foamA;
[[vk::binding(6, 1)]] Sampler2DArray foamB;
// The bubble pattern foam is drawn with (waves.slang's bubblesMain).
[[vk::binding(7, 1)]] Sampler2DArray bubbles;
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

// How far the surface's points may move sideways here, as a share of the waves' full push toward
// the crests: all of it, unless that would fold the surface over itself. The Jacobian says how the
// surface is squeezed, 1 untouched and 0 pinched to nothing, below which it folds; where a crest
// would go below kFlattest, the push is scaled back just enough to hold it there, so the surface
// stays one sheet and the crest is left to break into white water instead.
static const float kFlattest = 0.25;
float sidewaysShare(float2 bunching, float twist) {
    float squeeze = (1.0 + bunching.x) * (1.0 + bunching.y) - twist * twist;
    return squeeze >= kFlattest ? 1.0 : (1.0 - kFlattest) / max(1.0 - squeeze, 1e-4);
}

// How much of a patch's waves show at a point. Waves keep their height into the shallows until
// they break, once they're about 0.6 times as high as the water is deep: the largest patch's,
// the sea's main waves, are capped there; the shorter patches' fade only in the last 30 cm. Gusts
// vary the shorter patches.
float patchShare(uint patch, float depth, float gust) {
    if (patch == 0) return saturate(0.6 * max(depth, 0.0) / max(water.peak.w, 0.01)) * lerp(1.0, gust, 0.3);
    return saturate(depth / 0.3) * gust;
}

// How far the sea's main crests are into breaking here and now, 0 to 1, from the largest patch's own
// pictures: where they're squeezed near the breaking point, as the foam is born (waves.slang), and
// a little short of it, the band of the crest the break tumbles down.
float breakingAt(float4 displacement, float4 slopes) {
    float squeeze = (1.0 + slopes.z) * (1.0 + slopes.w) - displacement.w * displacement.w;
    return saturate((water.foam.z + 0.02 - squeeze) / 0.06);
}

// A breaking crest leans its top forward along the wind, spilling rather than standing as a peak,
// by up to this share of the waves' height.
static const float kLean = 0.1;

// Wind waves lean downwind: the main waves' points move along the wind by this many times their
// height, crests forward and troughs back, so a crest's front is steeper than its back.
static const float kForward = 1.5;

// The main waves' lean, `forward` times their height, adds to how the surface bunches up: along the
// wind, by how fast their height changes there.
void addLean(float forward, float2 mainSlope, inout float2 bunching, inout float twist) {
    float2 wind = water.wind.xy;
    bunching += forward * wind * mainSlope;
    twist += forward * 0.5 * (wind.x * mainSlope.y + wind.y * mainSlope.x);
}

// What Water::Debug changes in how the water is drawn: the view (0 as it is, 1 clay, 2 height,
// 3 foam), how far the main waves lean downwind, times their height, and how much of the foam is
// drawn. The water as it is is drawn by its own shaders, vertexMain and fragmentMain, with none of
// it worked out, so the switches cost nothing there.
struct Look {
    uint view;
    float forward;
    float foam;
};
Look debugLook() {
    Look look = { uint(water.debug.x), kForward * water.debug.w, water.debug.z };
    return look;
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

// The surface at a point of the rings, its main waves leaning downwind by `forward` times their height.
VertexOutput surfaceAt(float2 ring, float forward) {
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
    float2 bunching = 0.0;
    float twist = 0.0;
    float breaking = 0.0;
    float mainHeight = 0.0;
    float2 mainSlope = 0.0;
    for (uint patch = 0; patch < kPatches; ++patch) {
        float size = water.sizes[patch];
        float detail = max(0.0, log2(spacing * float(kWavePoints) / size));
        float3 uv = float3(rest / size, float(patch));
        float share = patchShare(patch, depth, gust);
        float4 displacement = waveDisplacement.SampleLevel(uv, detail);
        float4 slopes = waveSlopes.SampleLevel(uv, detail);
        moved += displacement.xyz * share;
        twist += displacement.w * share;
        bunching += slopes.zw * share;
        if (patch == 0) {
            breaking = breakingAt(displacement, slopes) * saturate(share);
            mainHeight = displacement.y * share;
            mainSlope = slopes.xy * share;
        }
    }
    moved.xz += water.wind.xy * (forward * mainHeight);
    addLean(forward, mainSlope, bunching, twist);
    moved.xz *= sidewaysShare(bunching, twist);
    moved.xz += water.wind.xy * (kLean * water.peak.w * breaking);
    float3 world = float3(rest.x, water.surface.x, rest.y) + moved * reach;
    VertexOutput output;
    output.position = frame.viewProjection[0] * world.x + frame.viewProjection[1] * world.y
                    + frame.viewProjection[2] * world.z + frame.viewProjection[3];
    output.world = world;
    output.rest = rest;
    output.spacing = rest;
    return output;
}

[shader("vertex")]
VertexOutput vertexMain([[vk::location(0)]] float2 ring : POSITION) { return surfaceAt(ring, kForward); }

[shader("vertex")]
VertexOutput vertexDebug([[vk::location(0)]] float2 ring : POSITION) { return surfaceAt(ring, debugLook().forward); }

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

// Smooth noise from 0 to 1, with no square grid to show.
float noise(float2 p) { return saturate(gradientNoise(p) * 0.5 + 0.5); }

// The foam on the main waves here, read smoothly between its points up close, where each spans many
// pixels, and averaged over what the pixel covers further off; `blur` times wider, for the glow of
// the bubbles under it.
float foamAt(float2 rest, float2 acrossX, float2 acrossY, float blur) {
    float size = water.sizes.x;
    float3 uv = float3(rest / size, 0.0);
    float2 gx = acrossX / size * blur, gy = acrossY / size * blur;
    bool magnified = max(length(gx), length(gy)) * float(kWavePoints) < 1.0;
    if (water.foam.x < 0.5) return magnified ? sampleSmooth(foamA, uv.xy, 0.0).r : foamA.SampleGrad(uv, gx, gy).r;
    return magnified ? sampleSmooth(foamB, uv.xy, 0.0).r : foamB.SampleGrad(uv, gx, gy).r;
}

// The bubble pattern here, averaged over what the pixel covers, drawn out along the wind by
// `streak` (0 to 1) to twice as long.
float bubblesAt(float2 xz, float2 acrossX, float2 acrossY, float streak) {
    float2 along = water.wind.xy, side = float2(-along.y, along.x);
    float2x2 toPattern = float2x2(along / ((1.0 + streak) * kBubbleTile), side / kBubbleTile);
    return bubbles.SampleGrad(float3(mul(toPattern, xz), 0.0), mul(toPattern, acrossX), mul(toPattern, acrossY)).r;
}

// A debug view (Water::Debug), opaque: the surface's own shape or its height, lit by a fixed light
// 20 degrees up from across the wind and scaled to the picture's exposure, or its foam, as much
// white as there is foam whatever the exposure.
FragmentOutput debugView(uint view, float3 world, float foam, float3 skyAbove, float exposure) {
    // The surface's true shape: the normal of its triangles as drawn, not the waves' smooth one.
    float3 shape = normalize(cross(ddx(world), ddy(world)));
    if (shape.y < 0.0) shape = -shape;
    float2 across = float2(-water.wind.y, water.wind.x);
    float lit = saturate(dot(shape, float3(across.x * 0.94, 0.342, across.y * 0.94)));
    FragmentOutput output;
    output.through = 0.0;
    output.light = float4(float3(foam, foam, foam), 1.0);
    if (view == 3) return output;
    float3 color;
    if (view == 1) {
        color = 0.5 * (0.1 + 0.9 * lit);
    } else {
        // Against the waves' height: troughs blue, the calm level green to yellow, crests red.
        float high = saturate((world.y - water.surface.x) / max(water.peak.w, 0.01) + 0.5) * 3.0;
        float3 ramp = high < 1.0 ? lerp(float3(0.02, 0.08, 0.6), float3(0.05, 0.5, 0.1), high)
                    : high < 2.0 ? lerp(float3(0.05, 0.5, 0.1), float3(0.85, 0.75, 0.05), high - 1.0)
                                 : lerp(float3(0.85, 0.75, 0.05), float3(0.8, 0.05, 0.03), high - 2.0);
        color = ramp * (0.45 + 0.55 * lit);
    }
    output.light = float4(color * exposure * 3.0 * dot(skyAbove, kLuminance) / kPi, 1.0);
    return output;
}

FragmentOutput shade(VertexOutput input, Look look) {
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
    float twist = 0.0;
    float variance = water.gusts.w * gust * gust;
    float4 mainDisplacement = 0.0, mainSlopes = 0.0;
    float mainShare = 0.0;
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
        float4 displacement = waveDisplacement.SampleGrad(uv, acrossX / size, acrossY / size);
        twist += displacement.w * share;
        if (patch == 0) {
            mainDisplacement = displacement;
            mainSlopes = slopes;
            mainShare = saturate(share);
        }
        // Only averaging over many points makes the surface look rough; magnified, the spread
        // between neighboring points is the blending's, not the waves'.
        float averaged = saturate(detail);
        variance += max(moments.x + moments.y - dot(slopes.xy, slopes.xy), 0.0) * share * share * averaged;
    }
    // Where points crowd toward a crest the surface there is steeper than its slope at rest says, by
    // as much as the sideways push and the lean downwind, held back short of folding, crowd them.
    addLean(look.forward, mainSlopes.xy * mainShare, bunching, twist);
    slope /= 1.0 + bunching * sidewaysShare(bunching, twist);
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

    // The sky, reflected by the slopes this pixel spans, not by their average alone: where the water
    // is rough, as all far water is, facets tilted toward the camera reflect higher, bluer sky and are
    // seen more, while those tilted away reflect the bright horizon at a glancing angle or, past it,
    // the back of the next wave, which is darker. Read at four tilts across the spread of slopes
    // toward and away from the camera, where the sky changes most, each with its own reflectance,
    // weighted by how much of each is seen (Bruneton, Neyret and Holzschuch 2010). A mirror-flat
    // average copied the horizon's band, red at dawn, and lost the line between sea and sky.
    float3 color = 0.0;
    float reflectance = 0.0;
    {
        float spread = sqrt(max(roughness * roughness - 0.0004, 0.0) * 0.5);
        float3 towardUs = toCamera - normal * dot(toCamera, normal);
        towardUs = dot(towardUs, towardUs) > 1e-8 ? normalize(towardUs) : float3(0.0, 0.0, 0.0);
        // The facets tilt toward and away from the camera, so all four reflect toward the same
        // compass direction, the one the camera looks: only how high they reflect differs.
        float across = atan2(-toCamera.z, -toCamera.x) / (2.0 * kPi) + 0.5;
        // The night sky's own glow (airglow), which the sky adds beyond the light the air scatters
        // from the sun, dimmed by the air as the sky draws it: without it night water reflected
        // nothing and lay black under a glowing sky, and foam lit by that glow stood out too bright.
        float3 glow = air ? kAirglow * transmittanceToward(transmittance, cameraRadius(frame.cameraPosition.y),
                                                           max(reflect(-toCamera, normal).y, 0.01))
                          : 0.0;
        float3 horizon = air ? skyView.SampleLevel(float2(across, 0.5 + 0.5 * sqrt(0.01 / (kPi * 0.5))), 0.0).rgb / kSkyViewScale + glow
                             : frame.skyColor.rgb;
        const float tilts[4] = {-2.3344, -0.742, 0.742, 2.3344};
        const float shares[4] = {0.0459, 0.4541, 0.4541, 0.0459};
        float seen = 0.0;
        for (int i = 0; i < 4; ++i) {
            float3 facet = normalize(normal + towardUs * (tilts[i] * spread));
            float cosine = dot(facet, toCamera);
            if (cosine <= 0.0) continue;
            float weight = shares[i] * cosine / max(facet.y, 0.1);
            float3 reflected = reflect(-toCamera, facet);
            // Past the horizon a facet sees the next wave instead of the sky, faded in over a few
            // degrees: switched at once, the smallest waves' steep facets crossing it drew hard-edged
            // dark blobs, like the domes of boiling water.
            float height = sqrt(asin(clamp(reflected.y, 0.005, 1.0)) / (kPi * 0.5));
            float3 skyward = air ? skyView.SampleLevel(float2(across, 0.5 + 0.5 * height), 0.0).rgb / kSkyViewScale + glow : frame.skyColor.rgb;
            float3 light = lerp(horizon * 0.3, skyward, smoothstep(-0.08, 0.08, reflected.y));
            float facetReflectance = fresnel(cosine);
            color += light * facetReflectance * weight;
            reflectance += facetReflectance * weight;
            seen += weight;
        }
        color /= max(seen, 1e-6);
        reflectance /= max(seen, 1e-6);
    }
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
    // Bubbles carried under by breaking crests light up the water around and under the foam, in the
    // water's own color as they scatter its light back up, outlasting the foam above them.
    float bubbled = saturate(foamAt(input.rest, acrossX, acrossY, 6.0) * 1.5) * look.foam;
    color += water.foamGlow.rgb * water.foamLook.y * bubbled * entering / kPi * (1.0 - reflectance);
    // Light through the crests: with the sun behind a wave, its thin top lets the sunlight through,
    // glowing with the water's own color, most toward the crest and the more squarely the sun is
    // behind it.
    float crest = smoothstep(0.15, 0.5, mainDisplacement.y * mainShare / max(water.peak.w, 0.01));
    float2 lookFlat = normalize(-toCamera.xz + 1e-6), sunFlat = normalize(toSun.xz + 1e-6);
    float behind = saturate(dot(lookFlat, sunFlat));
    float towardUs = saturate(dot(normal.xz, -lookFlat) * 5.0);  // the crest's face turned toward the camera
    float thin = saturate(length(slope) * 3.0);  // steep, so the crest is thin enough to see through
    float shining = crest * thin * towardUs * behind * behind * behind * saturate(1.0 - toSun.y);
    color += water.foamGlow.rgb * water.foamLook.w * 0.1 * shining * sun * shade / kPi * (1.0 - reflectance);

    // Foam: along the shore where the water is only a few centimeters deep, its edge pushed up and
    // back as the waves come in, and whitecaps where the main crests have broken. Both are drawn by
    // the bubble pattern: thick, fresh foam covers nearly all of it; as foam thins, only the film
    // between the biggest holes is left, as lace with soft edges. Where a pixel spans many bubbles,
    // it's their average, as much white as there is foam, not a shimmer.
    float time = water.placement.z;
    float surge = 0.035 * sin(time * 1.3 + dot(input.rest, float2(0.31, 0.47))) + 0.03 * noise(input.rest * 0.9 + time * 0.2);
    float edge = 1.0 - smoothstep(0.0, 0.07, depth - surge);
    float spans = length(fwidth(input.spacing));
    float far = saturate((spans - 0.03) / 0.2);
    float pattern = bubblesAt(input.rest, acrossX, acrossY, water.foamLook.z);
    // The active whitecap: where a main crest is breaking right now, its foam is fresh and dense,
    // riding with the crest; up close, it churns, its bubbles tumbling over one another.
    float breaking = breakingAt(mainDisplacement, mainSlopes) * mainShare;
    if (breaking > 0.0 && far < 1.0) {
        float2 tumble = float2(sin(time * 2.3 + input.rest.x * 0.7), cos(time * 1.9 + input.rest.y * 0.6)) * 0.35;
        float churned = bubblesAt(input.rest + tumble + water.wind.xy * time * 0.4, acrossX, acrossY, 0.0);
        pattern = lerp(pattern, churned, breaking * (1.0 - far));
    }
    // The pattern's edges kept crisp at any distance: about a pixel wide.
    float edgeWidth = max(fwidth(pattern), 0.01);
    float caps = max(foamAt(input.rest, acrossX, acrossY, 1.0) * saturate(patchShare(0, depth, gust)), breaking);
    float shore = edge * 0.6;
    float overCaps = pattern - 1.0 + caps, overShore = pattern - 1.0 + shore;
    float capFoam = lerp(saturate(overCaps / edgeWidth + 0.5) * saturate(caps * 20.0), caps, far);
    float shoreFoam = lerp(saturate(overShore / edgeWidth + 0.5) * saturate(shore * 20.0), shore, far) * 0.8;
    // Film is thin near a hole's edge and thick away from it: thin, it's dimmer and lets some of the
    // water through, and the foam stands up in a little relief where it thickens.
    float over = max(overCaps, overShore);
    float thick = max(lerp(saturate(over * 5.0), 0.7, far), breaking);
    float foam = max(shoreFoam, capFoam) * lerp(0.75, 1.0, thick) * look.foam;
    float2 change = float2(ddx(thick), ddy(thick));
    float across = acrossX.x * acrossY.y - acrossX.y * acrossY.x;
    float2 rise = abs(across) > 1e-12 ? float2(change.x * acrossY.y - change.y * acrossX.y, change.y * acrossX.x - change.x * acrossY.x) / across : 0.0;
    float3 foamNormal = normalize(normal - float3(rise.x, 0.0, rise.y) * 0.02 * (1.0 - far));
    // Foam is a rough surface on the wave sending back a share of the light, as measured on real foam;
    // light wraps a little past where it faces the sun, as it scatters through the bubbles.
    float facing = saturate((dot(foamNormal, toSun) + 0.3) / 1.3);
    float3 foamLight = water.foamLook.x * lerp(0.8, 1.0, thick) * (sun * facing * shade + skyAbove * (0.5 + 0.5 * foamNormal.y)) / kPi;
    color = lerp(color, foamLight, foam);
    through *= 1.0 - foam;
    if (look.view != 0) return debugView(look.view, input.world, foam, skyAbove, exposure);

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

[shader("fragment")]
FragmentOutput fragmentMain(VertexOutput input) {
    Look look = { 0, kForward, 1.0 };
    return shade(input, look);
}

[shader("fragment")]
FragmentOutput fragmentDebug(VertexOutput input) { return shade(input, debugLook()); }
