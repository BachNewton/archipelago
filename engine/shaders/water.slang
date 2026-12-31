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
#include "shore_drawn.slang"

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
// The clumps of white water (waves.slang's clumpsMain).
[[vk::binding(8, 1)]] StructuredBuffer<Clump> clumps;
// The spilling white water (waves.slang's spillMain), in two pictures taking turns as the foam's do.
[[vk::binding(9, 1)]] Sampler2DArray spillA;
[[vk::binding(10, 1)]] Sampler2DArray spillB;
// How deep the water is where there's no height map, or off its edge.
static const float kOpenDepth = 30.0;

// How deep the water is below its level at a point, averaged over about `spacing` meters around it.
float depthAt(float2 xz, float spacing = 0.0) {
    if (water.ground.w < 0.5) return kOpenDepth;
    float2 uv = (xz - water.ground.xy) / water.ground.z;
    if (any(uv < 0.0) || any(uv > 1.0)) return kOpenDepth;
    // The map's first point is at its corner and its last at its far edge.
    uv = (uv * (water.ground.w - 1.0) + 0.5) / water.ground.w;
    float detail = max(0.0, log2(max(spacing, 1e-6) * water.ground.w / water.ground.z));
    return water.surface.x - groundHeights.SampleLevel(uv, detail).r;
}


// Smooth noise from -1 to 1, its lattice turned so no grid lines up with the world's.
// Each cell's way is hashed in whole numbers, so the cells that share a corner agree on it exactly,
// however far from the world's middle: they'd leave seams if not.
float2 gradientAt(float2 cell) {
    uint2 at = uint2(int2(cell));
    uint mixed = (at.x * 1597334677u) ^ (at.y * 3812015801u);
    mixed = (mixed ^ (mixed >> 15u)) * 2246822519u;
    float angle = float((mixed ^ (mixed >> 13u)) & 0xFFFFu) / 65536.0 * 6.2831853;
    return float2(cos(angle), sin(angle));
}
float gradientNoise(float2 p) {
    float2 i = floor(p), f = frac(p);
    float2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float a = dot(gradientAt(i), f), b = dot(gradientAt(i + float2(1, 0)), f - float2(1, 0));
    float c = dot(gradientAt(i + float2(0, 1)), f - float2(0, 1)), d = dot(gradientAt(i + float2(1, 1)), f - float2(1, 1));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y) * 1.4;
}

// Smooth noise from 0 to 1, with no square grid to show.
float noise(float2 p) { return saturate(gradientNoise(p) * 0.5 + 0.5); }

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

// Within this many meters of the camera the surface takes the gusts' strength from its mesh's points.
static const float kGustNear = 40.0;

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
float sidewaysShare(float2 bunching, float twist, float flattest) {
    float squeeze = (1.0 + bunching.x) * (1.0 + bunching.y) - twist * twist;
    return squeeze >= flattest ? 1.0 : (1.0 - flattest) / max(1.0 - squeeze, 1e-4);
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

// A main crest coming up to breaking steepens: from a little before its breaking point to just past
// it, its push toward the crest grows to kPeaking times, so its top sharpens to a peak, held short
// of folding at kSharpest rather than kFlattest, and it leans downwind by kSpill more times its
// height, so its front stands up as it spills; then, as the crest runs on past breaking, it relaxes.
// Linear waves alone never come near breaking: the sea's steepest main crests, the ones that do
// break, are squeezed by only about a fifth.
static const float kPeaking = 3.0;
static const float kSharpest = 0.08;
static const float kSpill = 3.0;
float steepeningAt(float4 displacement, float4 slopes) {
    float squeeze = (1.0 + slopes.z) * (1.0 + slopes.w) - displacement.w * displacement.w;
    return smoothstep(water.foam.z + 0.12, water.foam.z - 0.04, squeeze);
}

// Waves driven hard lean downwind: the main waves' points move along the wind by `forward` times
// their height (WaterData's bands.z, and more as they break), crests forward and troughs back, so a
// crest's front is steeper than its back. That adds to how the surface bunches up: along the
// wind, by how fast their height changes there.
void addLean(float forward, float2 mainSlope, inout float2 bunching, inout float twist) {
    float2 wind = water.wind.xy;
    bunching += forward * wind * mainSlope;
    twist += forward * 0.5 * (wind.x * mainSlope.y + wind.y * mainSlope.x);
}

// What Water::Debug changes in how the water is drawn: the view (0 as it is, 1 clay, 2 height,
// 3 foam, 4 breaking, 5 wireframe), how much of their lean downwind the main waves have, how much of the
// foam left behind is drawn, how much of the white water on crests breaking right now, how much
// breaking crests steepen, and how much of its body the white water has, and whether the finest ripples are drawn. The water as it is is
// drawn by its own shaders, vertexMain and fragmentMain, with none of it worked out, so the
// switches cost nothing there.
struct Look {
    uint view;
    float lean;
    float foam;
    float whiteWater;
    float steepen;
    float body;
    bool finest;
    uint whitecap;  // how white water is made (Water::Debug::Whitecap)
};
static const Look kAsItIs = { 0, 1.0, 1.0, 1.0, 1.0, 1.0, true, 0 };
// How a crest breaks, by the way white water is made (water_data.slang's kChosenSpill).
float spillOf(Look look) { return look.whitecap == 0 ? kSpill : kChosenSpill; }
float peakingOf(Look look) { return look.whitecap == 0 ? kPeaking : kChosenPeaking; }
float sharpestOf(Look look) { return look.whitecap == 0 ? kSharpest : kChosenSharpest; }
Look debugLook() {
    uint shown = uint(water.debug.z);
    Look look = { uint(water.debug.x), water.debug.w, float(shown & 1u), float((shown >> 1) & 1u),
                  float((shown >> 2) & 1u), float((shown >> 3) & 1u), ((shown >> 4) & 1u) != 0u, uint(water.oneWave.w) };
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
    centroid float gust : GUST;     // the gusts' strength there (gustAt)
};

// White water has a body of its own: a mass of foam standing on the water, like a breaking crest's
// roller, up to kWhiteDepth times the waves' height where it's thickest, its top heaped in lumps
// one and two meters across that ride and churn with it, its edge dropping steeply to the water
// where it thins. `amount` is how much white water there is here (waves.slang's foamMain), and
// sizes of lump too small for `spacing` meters (the mesh's, or a pixel's) are left out. `lumps`
// gives how high this bit of the heap stands, 0 in its creases to 1 on its tops.
static const float kWhiteDepth = 0.12;
float whiteBodyAt(float2 rest, float amount, float time, float spacing, out float lumps) {
    float2 along = water.wind.xy, side = float2(-along.y, along.x);
    float crestSpeed = kGravity / max(water.peak.x, 0.1);
    float2 riding = rest - along * (1.1 * crestSpeed * time);
    float2 at = float2(dot(riding, along), dot(riding, side) * 1.4);
    lumps = lerp(0.5, noise(at / 2.2 + float2(time * 0.3, 1.7)), saturate(1.5 - spacing / 1.1)) * 0.6
          + lerp(0.5, noise(at / 0.9 + float2(5.1, -time * 0.5)), saturate(1.5 - spacing / 0.45)) * 0.4;
    lumps = saturate((lumps - 0.5) * 2.0 + 0.5);
    return water.peak.w * kWhiteDepth * smoothstep(0.1, 0.5, amount) * (0.3 + 1.4 * lumps);
}

// How high the layer of foam a breaking crest carries stands over the water, meters, by how much white
// water there is, for the ways of making it still being chosen between.
float layerHeight(float amount) { return water.peak.w * 0.07 * smoothstep(0.08, 0.8, amount); }

// The largest patch's waves at a point of the water at rest, on the same smooth curve as waves.slang's
// mainWavesAt, its 16 points read in 4 reads between them.
void mainWavesCurved(float2 rest, float detail, out float4 moved, out float4 slopes) {
    float2 at = rest / water.sizes.x * float(kWavePoints) - 0.5;
    float2 corner = floor(at), f = at - corner;
    float4 weightsX = curveWeights(f.x), weightsY = curveWeights(f.y);
    float2 near = float2(weightsX.x + weightsX.y, weightsY.x + weightsY.y), far = 1.0 - near;
    float2 before = corner - 0.5 + float2(weightsX.y, weightsY.y) / near, after = corner + 1.5 + float2(weightsX.w, weightsY.w) / far;
    moved = 0.0;
    slopes = 0.0;
    for (int i = 0; i < 4; ++i) {
        bool2 later = bool2((i & 1) != 0, (i & 2) != 0);
        float3 uv = float3(select(later, after, before) / float(kWavePoints), 0.0);
        float weight = (later.x ? far.x : near.x) * (later.y ? far.y : near.y);
        moved += waveDisplacement.SampleLevel(uv, detail) * weight;
        slopes += waveSlopes.SampleLevel(uv, detail) * weight;
    }
}

// The surface at a point of the rings, with the body of the white water on it.
VertexOutput surfaceAt(float2 ring, Look look) {
    float2 rest = ring + water.placement.xy;
    float away = distance(rest, frame.cameraPosition.xz);
    float reach = smoothstep(water.surface.z, water.surface.z * 0.5, away);
    // The patches' pictures, and the depth, read at the detail the rings' spacing here can carry,
    // so the far, widely spaced rings move with the waves' average rather than jumping between them
    // as they follow the camera.
    float spacing = max(0.2, away * 0.05);
    float depth = depthAt(rest, spacing);
    // Near land the main waves give way to the shore's water, standing on the ground as it is there.
    ShoreWater ashore = shoreWaterNear(rest, spacing);
    depth += ashore.top * ashore.share;
    float gust = gustAt(rest);
    float3 moved = 0.0;
    float2 bunching = 0.0;
    float twist = 0.0;
    float steepening = 0.0;
    float mainHeight = 0.0;
    float2 mainSlope = 0.0;
    for (uint patch = 0; patch < kPatches; ++patch) {
        float size = water.sizes[patch];
        float detail = max(0.0, log2(spacing * float(kWavePoints) / size));
        float3 uv = float3(rest / size, float(patch));
        float share = patchShare(patch, depth, gust) * (patch == 0 ? 1.0 - ashore.share : 1.0);
        float4 displacement = waveDisplacement.SampleLevel(uv, detail);
        float4 slopes = waveSlopes.SampleLevel(uv, detail);
        if (patch == 0) {
            // A spilling crest is drawn finely enough to show the straight lines between the picture's points.
            if (look.whitecap == 4) mainWavesCurved(rest, detail, displacement, slopes);
            steepening = steepeningAt(displacement, slopes) * saturate(share) * look.steepen;
            mainHeight = displacement.y * share;
            mainSlope = slopes.xy * share;
            float peaking = 1.0 + (peakingOf(look) - 1.0) * steepening;
            displacement.xzw *= peaking;
            slopes.zw *= peaking;
        }
        moved += displacement.xyz * share;
        twist += displacement.w * share;
        bunching += slopes.zw * share;
    }
    float forward = look.lean * water.bands.z + spillOf(look) * steepening;
    moved.xz += water.wind.xy * (forward * mainHeight);
    addLean(forward, mainSlope, bunching, twist);
    moved.xz *= sidewaysShare(bunching, twist, lerp(kFlattest, sharpestOf(look), steepening));
    float3 world = float3(rest.x, water.surface.x, rest.y) + moved * reach;
    world.y += ashore.top * ashore.share;
    float3 mainUv = float3(rest / water.sizes.x, 1.0);
    float mainDetail = max(0.0, log2(spacing * float(kWavePoints) / water.sizes.x));
    float whiteAmount = (water.foam.x < 0.5 ? foamA.SampleLevel(mainUv, mainDetail).r : foamB.SampleLevel(mainUv, mainDetail).r)
                      * saturate(patchShare(0, depth, gust));
    float lumps;
    if (look.whitecap == 0) world.y += whiteBodyAt(rest, whiteAmount, water.placement.z, spacing, lumps) * look.body * reach;
    else world.y += layerHeight(whiteAmount) * (look.whitecap >= 2 ? 1.0 : 0.5) * look.body * look.whiteWater * reach;
    VertexOutput output;
    output.position = frame.viewProjection[0] * world.x + frame.viewProjection[1] * world.y
                    + frame.viewProjection[2] * world.z + frame.viewProjection[3];
    output.world = world;
    output.rest = rest;
    output.spacing = rest;
    output.gust = gust;
    return output;
}

[shader("vertex")]
VertexOutput vertexMain([[vk::location(0)]] float2 ring : POSITION) { return surfaceAt(ring, kAsItIs); }

[shader("vertex")]
VertexOutput vertexDebug([[vk::location(0)]] float2 ring : POSITION) {
    return surfaceAt(ring, debugLook());
}

struct FragmentOutput {
    [[vk::location(0)]] float4 light : SV_Target0;
    [[vk::location(0)]] [[vk::index(1)]] float4 through : SV_Target1;
};

// Schlick's approximation of how much light water reflects at an angle.
float fresnel(float cosine) { return 0.02 + 0.98 * pow(1.0 - saturate(cosine), 5.0); }

// The tilts the sky is read at along each of a pixel's two sight lines, in spreads of its slopes:
// between them the eight that each stand for an equal share of a bell curve, the outermost and
// innermost along one line and the rest along the other, each set evenly about the middle.
static const int kTilts = 4;
static const float kTiltsAt[2][kTilts] = {{-1.6630, -0.1705, 0.1705, 1.6630}, {-0.9617, -0.5298, 0.5298, 0.9617}};

// The angle whose sine is `x`, for 0 to 1, within a few hundred-millionths of a radian (Abramowitz
// and Stegun 4.4.46). The built-in one costs about five times as much, and each pixel asks for the
// sky at ten heights.
float arcsine(float x) {
    float p = -0.0012624911;
    p = p * x + 0.0066700901;
    p = p * x - 0.0170881256;
    p = p * x + 0.0308918810;
    p = p * x - 0.0501743046;
    p = p * x + 0.0889789874;
    p = p * x - 0.2145988016;
    p = p * x + 1.5707963050;
    return 0.5 * kPi - sqrt(1.0 - x) * p;
}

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

// The white water of crests breaking right now, drawn from how much of it there is here (`amount`,
// waves.slang's foamMain), revealing the bubble pattern: rings of foam around holes, drawn out into
// filaments along the wind, in two sizes riding at their own speeds so it churns as it pours. Its
// edges are crisp lace, or soft patches as `softness` goes to 1. It's near white only while
// fresh: as it thins it dims and lets the water through. Far off, it's the share it covers.
//
// Real white water is busy: turbulence breaks it at every size from meters to centimeters into
// bright clumps, grey gaps, holes and torn filaments. Five sizes of turbulent noise, each churning
// at its own speed, vary how bright it is and where it opens into holes, and raise it in a little
// relief; each size fades to its average where it's too small for a pixel (`pixel` meters across)
// to draw, so far off it's even.
struct WhiteWater {
    float cover;    // how much of the pixel it covers, 0 to 1
    float fresh;    // how fresh: 1 just broken, dimming toward 0 as it thins
    float grain;    // how bright this bit of it is against its average, about 0 to 1
    float height;   // how high its relief stands here, meters
};
WhiteWater whiteWaterAt(float2 rest, float amount, float time, float2 acrossX, float2 acrossY, float far, float softness,
                        float pixel) {
    float2 along = water.wind.xy, side = float2(-along.y, along.x);
    float crestSpeed = kGravity / max(water.peak.x, 0.1);
    float lace = bubblesAt(rest - along * (1.1 * crestSpeed * time), acrossX, acrossY, 0.8);
    float churn = bubblesAt((rest - along * (0.9 * crestSpeed * time) + side * 2.7) * 1.9, acrossX * 1.9, acrossY * 1.9, 0.4);
    // The turbulence: ridged noise, sharp-crested where a churning sheet folds, sizes halving from
    // 2 m, each riding a little differently down the face and boiling over time.
    float turbulence = 0.0, weights = 0.0;
    float size = 2.0;
    for (int octave = 0; octave < 5; ++octave) {
        float2 riding = rest - along * ((1.0 + 0.08 * float(octave)) * crestSpeed * time);
        float2 at = float2(dot(riding, along), dot(riding, side) * 1.6) / size + float2(time * 0.35, -time * 0.2) * (1.0 + float(octave));
        // The noise spread across its whole range (it keeps near its middle), then folded into ridges.
        float spread = saturate((noise(at + float(octave) * 7.31) - 0.5) * 3.0 + 0.5);
        float ridge = 1.0 - abs(spread * 2.0 - 1.0);
        float drawn = saturate(1.5 - pixel * 3.0 / size);
        float weight = 0.5 + 0.5 * size;  // the larger sizes carry more of it
        turbulence += lerp(0.5, ridge * ridge, drawn) * weight;
        weights += weight;
        size *= 0.5;
    }
    turbulence /= weights;
    float torn = saturate((turbulence - 0.5) * 3.0 + 0.5);
    float pattern = lace * 0.3 + churn * 0.2 + torn * 0.5;
    float shown = saturate(amount * 1.05);
    float edgeWidth = lerp(max(fwidth(pattern), 0.01), 0.35, softness);
    WhiteWater white;
    white.cover = lerp(saturate((pattern - 1.0 + shown) / edgeWidth + 0.5) * saturate(amount * 8.0), shown, far);
    white.fresh = smoothstep(0.15, 0.8, amount);
    white.grain = lerp(torn, 0.5, far);
    white.height = turbulence * 0.12 * (1.0 - far);
    return white;
}

// The billowing noise foam heaps up in (waves.slang), at a point, meters, in lumps no finer than
// `pixel` meters: mostly from 0.45 in the creases to 0.85 on the lumps.
float billowAt(float3 p, float pixel) {
    float3 at = p / kBillowTile;
    float slice = frac(at.z) * float(kBillowSlices);
    float lower = floor(slice), level = max(0.0, log2(pixel * float(kBubblePoints) / kBillowTile));
    float next = lower + 1.0 >= float(kBillowSlices) ? 0.0 : lower + 1.0;
    return lerp(bubbles.SampleLevel(float3(at.xy, 1.0 + lower), level).r, bubbles.SampleLevel(float3(at.xy, 1.0 + next), level).r, slice - lower);
}

// The same at a point that changes by `acrossX` and `acrossY` from one pixel to the next, averaged
// over what the pixel covers, stretched along the way it's seen at a slant.
float billowOver(float3 p, float2 acrossX, float2 acrossY) {
    float3 at = p / kBillowTile;
    float slice = frac(at.z) * float(kBillowSlices);
    float lower = floor(slice);
    float next = lower + 1.0 >= float(kBillowSlices) ? 0.0 : lower + 1.0;
    float2 gx = acrossX / kBillowTile, gy = acrossY / kBillowTile;
    return lerp(bubbles.SampleGrad(float3(at.xy, 1.0 + lower), gx, gy).r, bubbles.SampleGrad(float3(at.xy, 1.0 + next), gx, gy).r, slice - lower);
}

// How much white water there is once it's torn into tongues and gaps, by lumps meters across that
// ride with it: a crest never breaks evenly along its length.
float tornAmount(float amount, float2 ridden, float pixel) {
    float2 along = water.wind.xy, side = float2(-along.y, along.x);
    // Drawn out down the front, as it pours that way.
    float2 p = float2(dot(ridden, along) * 0.45, dot(ridden, side));
    float big = noise(p / 2.6) * 0.35 + noise(p / 1.0 + 9.3) * 0.3 + noise(p / 0.35 + 3.1) * 0.2 + noise(p / 0.12 + 5.7) * 0.15;
    return saturate(amount * 1.5 - 1.3 * saturate(big - 0.25) * (1.0 - 0.5 * amount));
}

// The foam left behind: a net of thin veins, crooked and broken, in four sizes, drawn out along the
// wind, thick in some places and missing from others. How much of the water they cover, 0 to 1;
// where they're finer than a pixel, on average.
float veinsAt(float2 rest, float amount, float pixel) {
    float2 along = water.wind.xy, side = float2(-along.y, along.x);
    float2 p = float2(dot(rest, along) * 0.4, dot(rest, side));
    p += float2(gradientNoise(p * 0.9), gradientNoise(p * 0.9 + 31.0)) * 0.18 + float2(gradientNoise(p * 3.7), gradientNoise(p * 3.7 + 11.0)) * 0.1;
    float patchy = smoothstep(0.25, 0.75, noise(p / 2.4 + 5.0));
    float cover = 0.0, size = 0.45;
    float here = saturate(amount * (0.4 + 1.3 * patchy));
    for (int i = 0; i < 4; ++i) {
        float line = abs(gradientNoise(p / size + float(i) * 13.7));
        float broken = noise(p / size * 0.6 + float(i) * 7.1);
        float wide = (0.03 + 0.1 * here) * saturate(broken * 2.2 - 0.3);
        float drawn = saturate(1.6 - pixel * 5.0 / size);
        // Never thinner than about a pixel, but fainter instead, so it doesn't break into dots.
        float shown = max(wide, pixel * 1.1 / size);
        float vein = saturate((1.0 - line / max(shown, 1e-3)) * 1.6) * saturate(wide / max(shown, 1e-3) * 1.3);
        cover = 1.0 - (1.0 - cover) * (1.0 - lerp(wide * 1.3, vein, drawn) * 0.8);
        size *= 0.52;
    }
    return cover * smoothstep(0.02, 0.3, here);
}

// How high the layer of foam stands here, as a share of its full height. White water at sea is a thin,
// silky sheet, not a heap: fine-grained and drawn out the way it slides, with nicks and shallow
// hollows. `block` is the point in the billowing noise that rides with it.
float heapAt(float3 block, float pixel) {
    float2 along = water.wind.xy, side = float2(-along.y, along.x);
    float3 drawn = float3(dot(block.xy, along) * 0.4, dot(block.xy, side), block.z);
    float middle = billowAt(drawn * 2.3, pixel * 2.3), fine = billowAt(drawn * 7.0 + 1.3, pixel * 7.0);
    return 0.35 + 0.65 * saturate((middle * 0.5 + fine * 0.5 - 0.45) * 2.4);
}

// White water and the foam it leaves, for the ways of making it still being chosen between: how much
// of the pixel they cover, and the light they send toward the camera.
struct Whitecap {
    float cover;
    float3 light;
};
Whitecap whitecapAt(uint way, float2 rest, float left, float3 normal, float3 toCamera, float3 toSun, float3 sun, float3 skyAbove,
                    float2 acrossX, float2 acrossY, float pixel) {
    static const float kFresh = 0.85;  // the share of light thick, fresh foam sends back
    float2 along = water.wind.xy, side = float2(-along.y, along.x);
    float time = water.placement.z;
    float2 riding = along * (1.08 * kGravity / max(water.peak.x, 0.1) * time);
    float whole = whiteAmountAt(rest, acrossX, acrossY), amount = tornAmount(whole, rest - riding, pixel);
    Whitecap cap;
    float veins = veinsAt(rest, left, pixel);
    cap.cover = veins * 0.8;
    float even = saturate((dot(normal, toSun) + 0.4) / 1.4);
    cap.light = 0.6 * (sun * even + skyAbove * (0.5 + 0.5 * normal.y)) / kPi;
    if (whole < 0.02) return cap;

    float white = 0.0;
    float3 light = 0.0;
    if (way >= 2) {
        // Along the line of sight, down through the layer from its top, gathering foam: solid where
        // the billows stand, open between them, each point shaded by the foam between it and the sun.
        float2 slope = -normal.xz / max(normal.y, 0.2);
        slope *= min(1.0, 1.0 / max(length(slope), 1e-4));  // at a sharp crest it says nothing of the layer around
        float3 into = -toCamera;
        float sinking = min(into.y - dot(slope, into.xz), -0.25);  // skimming over a crest, it would miss the layer
        float sunClimb = toSun.y - dot(slope, toSun.xz);
        float top = layerHeight(whole);
        static const int kSteps = 24;
        float step = min(top * 1.3 / -sinking, 3.0) / float(kSteps);
        float clear = 1.0;
        for (int i = 0; i < kSteps && clear > 0.03; ++i) {
            float at = step * (float(i) + 0.5);
            float2 here = rest + into.xz * at;
            float high = top + sinking * at;
            if (high < 0.0) break;
            float2 uv = here / water.sizes.x;
            float there = water.foam.x < 0.5 ? foamA.SampleLevel(float3(uv, 1.0), 0.0).r : foamB.SampleLevel(float3(uv, 1.0), 0.0).r;
            float layer = layerHeight(tornAmount(there, here - riding, pixel));
            float3 block = float3(here - riding, high + time * 0.35);
            float heap = layer * heapAt(block, pixel);
            float thick = saturate((heap - high) / 0.03);
            if (thick <= 0.01) continue;
            float hidden = 0.0;
            for (int j = 0; j < 2; ++j) {
                float reach = j == 0 ? 0.1 : 0.35;
                float3 toward = float3(toSun.xz, sunClimb) * reach;
                hidden += saturate((layer * heapAt(block + toward, max(pixel, 0.03)) - high - toward.z) / 0.12);
            }
            float open = saturate((high / max(layer, 0.02) - 0.1) * 1.25);
            // Down in its hollows it's more water than air: the light that comes back out of them has been
            // through the water between the bubbles, and has its color.
            float3 wet = lerp(water.foamGlow.rgb * 0.8, 1.0, saturate(open * 1.5));
            float3 lit = kFresh * wet * (sun * exp(-1.0 * hidden) * lerp(even, 1.0, 0.35) * lerp(0.45, 1.0, open) + skyAbove * lerp(0.2, 1.0, open)) / kPi;
            float taken = 1.0 - exp(-thick * step * 60.0);
            light += lit * (clear * taken);
            clear *= 1.0 - taken;
        }
        white = 1.0 - clear;
        light /= max(white, 1e-3);
        // Its lumps are wet, and catch the sun in sparkles.
        float3 spark = float3(rest - riding, time * 0.6) * 5.0;
        float2 tilt = float2(billowAt(spark, pixel * 5.0) - billowAt(spark + float3(0.12, 0.0, 0.0), pixel * 5.0),
                             billowAt(spark, pixel * 5.0) - billowAt(spark + float3(0.0, 0.12, 0.0), pixel * 5.0)) * 5.0;
        light += glint(normalize(normal + float3(tilt.x, 0.0, tilt.y)), toCamera, toSun, 0.25, sun) * 0.6;
    } else {
        // Solid where there's plenty, breaking up into ragged tongues toward its edges, its lumps
        // raising it in relief that catches the light.
        float3 block = float3(rest - riding, time * 0.5);
        float lumps = billowAt(block, pixel), fine = billowAt(block * 3.1 + 1.7, pixel * 3.1);
        float ragged = saturate((lumps * 0.65 + fine * 0.35 - 0.46) * 2.5);
        white = smoothstep(0.0, 0.14, amount * 1.3 - 0.1 - ragged * 0.7);
        float raised = ragged * 0.22;
        float2 change = float2(ddx(raised), ddy(raised));
        float across = acrossX.x * acrossY.y - acrossX.y * acrossY.x;
        float2 rise = abs(across) > 1e-12 ? 0.7071 * 0.7071 * float2(change.x * acrossY.y - change.y * acrossX.y, change.y * acrossX.x - change.x * acrossY.x) / across : 0.0;
        rise *= min(1.0, 1.5 / max(length(rise), 1e-4));
        float3 facing = normalize(normal - float3(rise.x, 0.0, rise.y));
        float soft = saturate((dot(facing, toSun) + 0.35) / 1.35);
        light = kFresh * lerp(0.6, 1.0, ragged) * (sun * soft + skyAbove * (0.5 + 0.5 * facing.y)) / kPi;
    }
    cap.light = lerp(cap.light, light, saturate(white / max(white + cap.cover * (1.0 - white), 1e-3)));
    cap.cover = white + cap.cover * (1.0 - white);
    return cap;
}

// The bubble cloud the white water drives under the surface, from layer 1 of the newest foam
// picture read blurred at `level`, seen `deep` meters down along the line of sight.
float bubbleCloudAt(float2 rest, float2 sink, float level) {
    float3 uv = float3((rest + sink) / water.sizes.x, 1.0);
    return water.foam.x < 0.5 ? foamA.SampleLevel(uv, level).r : foamB.SampleLevel(uv, level).r;
}

// How much white water there is here, from layer 1 of the newest foam picture, read smoothly up
// close and averaged over what the pixel covers further off.
float whiteAmountAt(float2 rest, float2 acrossX, float2 acrossY) {
    float size = water.sizes.x;
    float3 uv = float3(rest / size, 1.0);
    float2 gx = acrossX / size, gy = acrossY / size;
    bool magnified = max(length(gx), length(gy)) * float(kWavePoints) < 1.0;
    if (water.foam.x < 0.5) return magnified ? sampleSmooth(foamA, uv.xy, 1.0).r : foamA.SampleGrad(uv, gx, gy).r;
    return magnified ? sampleSmooth(foamB, uv.xy, 1.0).r : foamB.SampleGrad(uv, gx, gy).r;
}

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
// 20 degrees up from upwind and to the side, so crests' fronts darken, or its foam, as much white as there is foam: as bright at
// any hour, whatever the exposure.
FragmentOutput debugView(uint view, float3 world, float foam, float breaking) {
    // The surface's true shape: the normal of its triangles as drawn, not the waves' smooth one.
    float3 shape = normalize(cross(ddx(world), ddy(world)));
    if (shape.y < 0.0) shape = -shape;
    float2 across = float2(-water.wind.y, water.wind.x);
    float2 from = (across - water.wind.xy) * 0.665;
    float lit = saturate(dot(shape, float3(from.x, 0.342, from.y)));
    FragmentOutput output;
    output.through = 0.0;
    output.light = float4(float3(foam, foam, foam), 1.0);
    if (view == 3) return output;
    float3 color;
    if (view == 1 || view == 5) {
        color = 0.5 * (0.1 + 0.9 * lit);
    } else if (view == 4) {
        // The clay, with the foam faintly blue and where a main crest is breaking right now red.
        color = lerp(0.5 * (0.1 + 0.9 * lit), float3(0.15, 0.3, 0.6) * (0.4 + 0.6 * lit), saturate(foam) * 0.6);
        color = lerp(color, float3(0.9, 0.05, 0.02) * (0.4 + 0.6 * lit), saturate(breaking));
    } else {
        // Against the waves' height: troughs blue, the calm level green to yellow, crests red.
        float high = saturate((world.y - water.surface.x) / max(water.peak.w, 0.01) + 0.5) * 3.0;
        float3 ramp = high < 1.0 ? lerp(float3(0.02, 0.08, 0.6), float3(0.05, 0.5, 0.1), high)
                    : high < 2.0 ? lerp(float3(0.05, 0.5, 0.1), float3(0.85, 0.75, 0.05), high - 1.0)
                                 : lerp(float3(0.85, 0.75, 0.05), float3(0.8, 0.05, 0.03), high - 2.0);
        color = ramp * (0.45 + 0.55 * lit);
    }
    output.light = float4(color * 1.6, 1.0);
    return output;
}

// Ripples finer than any patch holds, down to a couple of centimeters: the smallest patch's own
// pictures read again, kFinest times smaller, turned a little so the two don't line up, and drifting
// downwind to make up for how slowly so small a copy would run. Wind waves this short are about as
// steep whatever their size, so the copy needs only its strength set: it carries
// the slopes too fine for the patches (WaterData's gusts.w), which the surface's roughness stands in
// for where these ripples aren't drawn. Adds their slope and what a pixel
// averages away of them; where a pixel spans most of one, they're all roughness. `whole` is the smallest
// patch's moments averaged over all of it.
static const float kFinest = 6.0;
void addFinest(float2 rest, float2 acrossX, float2 acrossY, float gust, float3 whole, inout float2 slope, inout float variance) {
    float fine = water.gusts.w * gust * gust;
    float size = water.sizes[kPatches - 1] / kFinest;
    float span = max(length(acrossX), length(acrossY));
    float shown = 1.0 - smoothstep(0.05, 0.15, span);
    if (shown <= 0.0 || fine <= 0.0) {
        variance += fine;
        return;
    }
    static const float2 kTurn = float2(0.921, 0.390);
    float2 at = rest - water.wind.xy * (0.15 * water.placement.z);
    float2 turned = float2(kTurn.x * at.x - kTurn.y * at.y, kTurn.y * at.x + kTurn.x * at.y);
    float2 turnedX = float2(kTurn.x * acrossX.x - kTurn.y * acrossX.y, kTurn.y * acrossX.x + kTurn.x * acrossX.y) / size;
    float2 turnedY = float2(kTurn.x * acrossY.x - kTurn.y * acrossY.y, kTurn.y * acrossY.x + kTurn.x * acrossY.y) / size;
    float3 uv = float3(turned / size, float(kPatches - 1));
    float2 read = waveSlopes.SampleGrad(uv, turnedX, turnedY).xy;
    float4 moments = waveMoments.SampleGrad(uv, turnedX, turnedY);
    float carried = fine * shown;
    float strength = carried / max(whole.x + whole.y, 1e-6);
    read *= sqrt(strength);
    slope += float2(kTurn.x * read.x + kTurn.y * read.y, -kTurn.y * read.x + kTurn.x * read.y);
    float averaged = saturate(log2(max(span / size * float(kWavePoints), 1e-6)));
    variance += fine - carried + max((moments.x + moments.y) * strength - dot(read, read), 0.0) * averaged;
}

// The slope toward the camera, of all those the waves have, that's seen where a painted one lies.
// The finer waves are painted on the surface, not raised, so seen at a slant their far sides would
// show too, pointing away from the camera, where real waves hide them behind their crests: up to a
// quarter of the pixels at some distances, a noise of dark specks and strips of the sky's horizon.
// Seen from `rise` (the sight line's slope), a slope shows by how squarely it's turned to the camera,
// and past edge on not at all. So each is moved to the slope as far through those seen as it is
// through all of them: the picture keeps its shapes and has the slopes really seen, unchanged from
// above. `slopes` is their spread (root mean square), a bell curve's; the curve here is fitted to the
// exact answer, within 3% of that spread.
float seenSlope(float toward, float rise, float slopes) {
    float a = max(rise, 0.0) / max(slopes, 1e-4);
    float up = toward / max(slopes, 1e-4) + a + 0.632 / (1.0 + 0.675 * a);
    return (0.5 * (up + sqrt(up * up + 0.644 + 1.735 / (1.0 + 0.104 * a * a))) - a) * slopes;
}

// The waves' height at a point, read at the detail `spacing` meters can carry.
float heightAt(float2 rest, float spacing, float3 shares) {
    float height = 0.0;
    for (uint patch = 0; patch < kPatches; ++patch) {
        float size = water.sizes[patch];
        height += waveDisplacement.SampleLevel(float3(rest / size, float(patch)), max(0.0, log2(spacing * float(kWavePoints) / size))).y * shares[patch];
    }
    return height;
}

// Whether a number that's never negative is above zero at this pixel or any of the three beside it
// that are shaded with it: what such a block of four all skip, none of them needs from another to
// tell how fast something changes across the screen.
bool anyNearby(float x) {
    float s = x + abs(ddx_fine(x)) + abs(ddy_fine(x));
    return s + abs(ddx_fine(s)) + abs(ddy_fine(s)) > 0.0;
}

FragmentOutput shade(VertexOutput input, Look look) {
    float depth = depthAt(input.rest);
    // Near land, the shore's water: as deep as its surface stands over the ground.
    ShoreWater ashore = shoreWaterAt(input.world.xz, ddx(input.spacing), ddy(input.spacing));
    if (ashore.share > 0.0) depth = lerp(depth, ashore.top - shoreGroundAt(input.world.xz), ashore.share);
    // Where the ground stands above the water, as the height map has it, there's no water to draw:
    // only a shape's edge the map draws coarsely would show it.
    if (depth < -0.02 * (1.0 - ashore.share)) discard;
    float3 toCamera = frame.cameraPosition.xyz - input.world;
    float distance = length(toCamera);
    toCamera /= max(distance, 1e-4);

    // The surface's slope, from the three patches, each read averaged over what this pixel covers,
    // stretched along the way it's seen at a slant. What the averaging smooths away isn't lost: the
    // spread of the slopes it averaged (their mean square less the square of their mean, LEAN
    // mapping) becomes how rough the surface looks, so far water spreads the sun's glints as wide as
    // its waves would, with no line where the waves give way to roughness.
    float2 acrossX = ddx(input.spacing), acrossY = ddy(input.spacing);
    // Gusts are tens of meters across: near the camera, where the mesh's points are far closer than
    // that, their strength comes from those points; further off it's worked out for the pixel.
    float gust = input.gust;
    float gustFar = smoothstep(kGustNear, 2.0 * kGustNear, distance);
    if (gustFar > 0.0) gust = lerp(gust, gustAt(input.rest), gustFar);
    float2 flatToCamera = normalize(toCamera.xz + 1e-6);
    float3 shares = float3(patchShare(0, depth, gust) * (1.0 - ashore.share), patchShare(1, depth, gust), patchShare(2, depth, gust));
    // How far apart the mesh's points are here, and how much of the main waves they raise.
    float gap = max(0.2, distance * 0.05);
    float raised = 1.0 - smoothstep(0.1, 0.4, gap * water.peak.z / (2.0 * kPi));
    // The spread of the slopes along the sight line that the mesh doesn't raise.
    float spreadAll = 0.5 * water.gusts.w * gust * gust;
    float spreadSea = spreadAll;  // the same with the main waves whole
    float3 wholeSmallest = 0.0;
    for (uint each = 0; each < kPatches; ++each) {
        float3 whole = waveMoments.SampleLevel(float3(0.5, 0.5, float(each)), log2(float(kWavePoints))).xyz;
        wholeSmallest = whole;
        float along = dot(whole, float3(flatToCamera * flatToCamera, 2.0 * flatToCamera.x * flatToCamera.y)) * shares[each] * shares[each];
        spreadSea += along;
        spreadAll += along * (each == 0 ? 1.0 - raised : 1.0);
    }
    spreadAll = sqrt(spreadAll);
    spreadSea = sqrt(spreadSea);
    // The waves too fine for the mesh stand up all the same: the sight line is followed through their
    // heights to where it meets them, so a crest hides what's behind it. Painted flat, they drew long
    // thin streaks at a slant where real ones make short patches. Only as far off as a pixel is
    // finer than the waves it would tell apart; past there seenSlope alone hides the far sides.
    float sight = max(toCamera.y / max(length(toCamera.xz), 1e-4), 0.002);
    float pixel = min(length(acrossX), length(acrossY));
    float followed = 1.0 - smoothstep(0.1, 0.3, pixel);
    // The light: with an atmosphere, the GPU's for the frame; without, the scene's own, in the
    // same units as lit surfaces use.
    bool air = hasAtmosphere(frame);
    Lighting light = lighting[0];
    float3 sun = air ? light.sun.rgb : frame.sunColor.rgb * kPi;
    float3 skyAbove = air ? light.skyAbove.rgb : frame.ambientAbove.rgb * kPi;
    float exposure = air ? light.exposure.x : 1.0;
    float3 toSun = normalize(frame.sunDirection.xyz);
    float shade = shadowAt(shadowMap, frame, input.world, float3(0.0, 1.0, 0.0));

    float2 slope = 0.0;
    float2 bunching = 0.0;
    float twist = 0.0;
    float variance = 0.0;
    float4 mainDisplacement = 0.0, mainSlopes = 0.0;
    float mainShare = 0.0;
    float steepening = 0.0;
    // Where one sight line a pixel lands on a ripple or misses it, the reflections' edges come out
    // jagged, which anti-aliasing, smoothing only the edges of shapes, can't help. So several are
    // followed, spread over the pixel, and averaged as they'll look: weighted down by their
    // brightness, or one that catches the sun would outshine the rest and leave the edge hard.
    float3 color = 0.0, normal = 0.0;
    float reflectance = 0.0, weights = 0.0;
    float focus = 0.0;  // how the surface curves, summed over both sight lines: below 0 on a crest
    float2 middle = input.rest, wholeX = acrossX, wholeY = acrossY;
    // Where across the sky-view picture the camera looks (air.slang's skyViewUv).
    float compass = atan2(-toCamera.z, -toCamera.x) / (2.0 * kPi) + 0.5;
    float3 plainSky = frame.skyColor.rgb;  // the sky without an atmosphere, the same every way
    const float2 places[2] = {float2(-0.25, -0.25), float2(0.25, 0.25)};
    for (int ray = 0; ray < 2; ++ray) {
        input.rest = middle + wholeX * places[ray].x + wholeY * places[ray].y;
        acrossX = wholeX * 0.7071;
        acrossY = wholeY * 0.7071;
        slope = 0.0; bunching = 0.0; twist = 0.0; variance = 0.0; mainDisplacement = 0.0; mainSlopes = 0.0; mainShare = 0.0; steepening = 0.0;
        if (followed > 0.0) {
            const int steps = 8;
            float top = min(1.2 * spreadAll * gap, 0.4 * water.peak.w);
            float reach = min(top / sight, 4.0 * top / max(spreadAll, 1e-3));
            float mesh = heightAt(input.rest, gap, shares);
            float before = reach, above = 1.0, landed = 0.0;
            for (int i = 0; i <= steps; ++i) {
                float at = reach * (1.0 - 2.0 * float(i) / float(steps));
                float clear = at * sight + mesh - heightAt(input.rest + flatToCamera * at, pixel, shares);
                if (clear <= 0.0) {
                    landed = i == 0 ? at : lerp(before, at, above / max(above - clear, 1e-6));
                    break;
                }
                before = at;
                above = clear;
            }
            input.rest += flatToCamera * (landed * followed);
            // Where it lands faces the camera, so a pixel covers less there than of a level surface.
            float shrink = lerp(1.0, sight / (sight + 0.7 * spreadAll), followed);
            acrossX -= flatToCamera * (dot(acrossX, flatToCamera) * (1.0 - shrink));
            acrossY -= flatToCamera * (dot(acrossY, flatToCamera) * (1.0 - shrink));
        }
        if (look.finest) addFinest(input.rest, acrossX, acrossY, gust, wholeSmallest, slope, variance);
        else variance = water.gusts.w * gust * gust;
        for (uint patch = 0; patch < kPatches; ++patch) {
            float size = water.sizes[patch];
            float3 uv = float3(input.rest / size, float(patch));
            float share = shares[patch];
            // The moments' picture holds the twist too (the displacement's w), so only the main waves,
            // whose height is wanted, have their displacement read.
            float4 moments = waveMoments.SampleGrad(uv, acrossX / size, acrossY / size);
            // How many of the picture's points a pixel spans, along the shorter way of its footprint (as
            // the stretched reading picks its detail): below one, the picture is magnified.
            float2 pointsX = acrossX / size * float(kWavePoints), pointsY = acrossY / size * float(kWavePoints);
            float longer = max(length(pointsX), length(pointsY)), shorter = min(length(pointsX), length(pointsY));
            float detail = log2(max(max(shorter, longer / 8.0), 1e-6));
            float smooth = saturate(-detail * 2.0);
            // Fully magnified, the smooth reading is all of it, and the averaged one isn't read.
            float4 slopes = 0.0;
            if (smooth < 1.0) slopes = waveSlopes.SampleGrad(uv, acrossX / size, acrossY / size);
            if (smooth > 0.0) slopes = lerp(slopes, sampleSmooth(waveSlopes, uv.xy, uv.z), smooth);
            float4 displacement = float4(0.0, 0.0, 0.0, moments.w);
            float peaking = 1.0;
            if (patch == 0) {
                displacement.y = waveDisplacement.SampleGrad(uv, acrossX / size, acrossY / size).y;
                mainDisplacement = displacement;
                mainSlopes = slopes;
                mainShare = saturate(share);
                steepening = steepeningAt(displacement, slopes) * mainShare * look.steepen;
                peaking = 1.0 + (peakingOf(look) - 1.0) * steepening;
            }
            slope += slopes.xy * share;
            bunching += slopes.zw * (share * peaking);
            // A patch's points crowd toward its crests by its height's curve over its waves' wavenumber.
            if (patch > 0) focus += (slopes.z + slopes.w) * share * (patch == 1 ? sqrt(water.bands.x * water.bands.y) : 2.5 * water.bands.y);
            twist += displacement.w * (share * peaking);
            // Only averaging over many points makes the surface look rough; magnified, the spread
            // between neighboring points is the blending's, not the waves'. The longer way of the footprint
            // tells: at a slant a pixel averages many points along it and less than one across.
            float averaged = saturate(log2(max(longer, 1e-6)));
            variance += max(moments.x + moments.y - dot(slopes.xy, slopes.xy), 0.0) * share * share * averaged;
        }
        // Where points crowd toward a crest the surface there is steeper than its slope at rest says, by
        // as much as the sideways push and the lean downwind, held back short of folding, crowd them.
        addLean(look.lean * water.bands.z + spillOf(look) * steepening, mainSlopes.xy * mainShare, bunching, twist);
        slope /= 1.0 + bunching * sidewaysShare(bunching, twist, lerp(kFlattest, sharpestOf(look), steepening));
        slope += ashore.slope * ashore.share;
        // Water with every ripple drawn is a mirror, so its glints are only as wide as the sun's own disc.
        static const float kSunDisc = 0.003;
        float roughness = min(sqrt(kSunDisc * kSunDisc + variance), 0.7);

        // The slopes as seen: what this pixel averages away is left to its roughness, whose glints hide
        // their own far sides, and to the tilts the sky is read at.
        float unseen = 0.5 * max(roughness * roughness - kSunDisc * kSunDisc, 0.0);
        float raisedToward = -dot(mainSlopes.xy, flatToCamera) * mainShare * raised;
        float sightRise = toCamera.y / max(length(toCamera.xz), 1e-4) + raisedToward;
        float toward = -dot(slope, flatToCamera) - raisedToward;
        float spreadHere = max(spreadAll, sqrt(unseen));
        float shownToward = seenSlope(toward, sightRise, sqrt(max(spreadHere * spreadHere - unseen, 0.0)));
        shownToward = lerp(shownToward, max(toward, 0.02 - sightRise), followed);
        slope -= flatToCamera * (shownToward - toward);
        float3 rayNormal = normalize(float3(-slope.x, 1.0, -slope.y));

        // The sky, reflected by the slopes this pixel spans, not by their average alone: where the water
        // is rough, as all far water is, facets tilted toward the camera reflect higher, bluer sky and are
        // seen more, while those tilted away reflect the bright horizon at a glancing angle or, past it,
        // the back of the next wave, which is darker. Read at eight tilts across the spread of slopes
        // toward and away from the camera, where the sky changes most, four along each of the pixel's
        // sight lines (kTiltsAt), each with its own reflectance, weighted by how much of each is seen
        // (Bruneton, Neyret and Holzschuch 2010). Eight, each standing for an equal share of the slopes:
        // after sunset the sky is thin bands of color, and with fewer each pixel caught one or two of
        // them by chance, a confetti of red, yellow and black. A mirror-flat
        // average copied the horizon's band, red at dawn, and lost the line between sea and sky.
        float3 rayColor = 0.0;
        float rayReflectance = 0.0;
        {
            float spread = sqrt(max(roughness * roughness - kSunDisc * kSunDisc, 0.0) * 0.5);
            // The facets tilt toward and away from the camera, so all of them reflect toward the same
            // compass direction, the one the camera looks (`compass`): only how high they reflect differs.
            // What a facet tilted past the horizon sees: the sea behind it, as anyone looking down at it
            // that little would, so mostly the low sky that sea reflects in turn, off the slopes of it
            // that can be seen (seenSlope). Given only the sky overhead and the water's own color, it
            // was nearly black, and at sunset outlined each ripple's bright side in black.
            float3 past = reflect(-toCamera, rayNormal);
            float fall = max(-past.y / max(length(past.xz), 1e-4), 0.03);
            float back = seenSlope(0.0, fall, spreadSea);
            float fallLong = rsqrt(1.0 + fall * fall), backLong = rsqrt(1.0 + back * back);
            float backShare = fresnel((fall + back) * fallLong * backLong);
            // A facet leans from the pixel's own slope along the sight line alone, so how squarely it
            // faces the camera and how high it reflects come from that one number.
            float slopeLong = 1.0 + dot(slope, slope), slopeToward = dot(slope, flatToCamera);
            float facing = toCamera.y - dot(slope, toCamera.xz), level = dot(flatToCamera, toCamera.xz);
            float rising[kTilts], reflecting[kTilts];
            for (int i = 0; i < kTilts; ++i) {
                float tilt = kTiltsAt[ray][i] * spread;
                float tilted = lerp(seenSlope(toward + tilt, sightRise, spreadHere),
                                    shownToward + seenSlope(tilt, sightRise + shownToward, spread), followed);
                float lean = shownToward - tilted;
                float upright = rsqrt(slopeLong + lean * (2.0 * slopeToward + lean));  // the facet's normal's height
                float square = (facing - lean * level) * upright;
                rising[i] = 2.0 * square * upright - toCamera.y;  // how steeply its reflection climbs
                reflecting[i] = fresnel(max(square, 0.0));
            }
            // The sky each reflects, and the low sky behind: without an atmosphere, the same every way.
            float3 backSky = plainSky, skyward[kTilts];
            for (int i = 0; i < kTilts; ++i) skyward[i] = plainSky;
            if (air) {
                // The night sky's own glow (airglow), which the sky adds beyond the light the air scatters
                // from the sun, dimmed by the air as the sky draws it: without it night water reflected
                // nothing and lay black under a glowing sky, and foam lit by that glow stood out too bright.
                float3 glow = kAirglow * transmittanceToward(transmittance, cameraRadius(frame.cameraPosition.y), max(past.y, 0.01));
                // The angle a slope stands at is the arcsine of its rise over its length.
                float backHeight = sqrt(clamp(arcsine(fall * fallLong) + 2.0 * arcsine(back * backLong), 0.005, 0.5 * kPi) / (0.5 * kPi));
                backSky = skyView.SampleLevel(float2(compass, 0.5 + 0.5 * backHeight), 0.0).rgb / kSkyViewScale + glow;
                for (int i = 0; i < kTilts; ++i) {
                    float height = sqrt(arcsine(clamp(rising[i], 0.005, 1.0)) / (kPi * 0.5));
                    skyward[i] = skyView.SampleLevel(float2(compass, 0.5 + 0.5 * height), 0.0).rgb / kSkyViewScale + glow;
                }
            }
            float3 nextWave = backShare * backSky
                            + (1.0 - backShare) * 0.33 * water.scattering.rgb / (water.absorption.rgb + water.scattering.rgb)
                            * (sun * max(toSun.y, 0.0) * shade + skyAbove) / kPi;
            for (int i = 0; i < kTilts; ++i) {
                // Past the horizon a facet sees the next wave instead of the sky, faded in over a few
                // degrees: switched at once, the smallest waves' steep facets crossing it drew hard-edged
                // dark blobs, like the domes of boiling water.
                float3 light = lerp(nextWave, skyward[i], smoothstep(-0.08, 0.08, rising[i]));
                rayColor += light * reflecting[i];
                rayReflectance += reflecting[i];
            }
            rayColor /= float(kTilts);
            rayReflectance /= float(kTilts);
        }
        rayColor += glint(rayNormal, toCamera, toSun, roughness, sun * shade);
        float rayWeight = 1.0 / (1.0 + max(rayColor.r, max(rayColor.g, rayColor.b)) * exposure);
        color += rayColor * rayWeight;
        reflectance += rayReflectance * rayWeight;
        normal += rayNormal;
        weights += rayWeight;
    }
    color /= weights;
    reflectance /= weights;
    normal = normalize(normal);
    input.rest = middle;
    acrossX = wholeX;
    acrossY = wholeY;
    // Water too thin to see as water is a film on the ground, whose own shader draws it shining:
    // the water's look fades in across the first of its depth.
    float film = lerp(1.0, smoothstep(0.0, kShoreFilm, depth), ashore.share);
    color *= film;
    reflectance *= film;
    float3 surfaceLight = color;  // the reflection and glints, which wet foam keeps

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
    // The sun's light on the bottom is gathered under the ripples' crests and spread under their
    // troughs, as a lens does: light moving on the bottom of the shallows. Sharpest a little way
    // down, blurring out deeper, and drawn near the camera only.
    float gathered = clamp(0.25 * max(depth, 0.0) * exp(-max(depth, 0.0) / 0.7) * 0.5 * focus, -0.6, 1.5);
    through *= lerp(1.0, 1.0 / (1.0 + gathered), sunShare * saturate(depth * 6.0) * saturate(1.5 - distance / 30.0));
    // Bubbles carried under by breaking crests light up the water around and under the foam, in the
    // water's own color as they scatter its light back up, outlasting the foam above them.
    float bubbled = saturate(foamAt(input.rest, acrossX, acrossY, 6.0) * 1.5) * look.foam;
    color += water.foamGlow.rgb * water.foamLook.y * bubbled * entering / kPi * (1.0 - reflectance);
    // Light through the crests: with the sun behind a wave, its thin top lets the sunlight through,
    // glowing with the water's own color, most toward the crest, the more squarely the sun is behind
    // it, and most of all on a crest steepening to break.
    float crest = smoothstep(0.15, 0.5, mainDisplacement.y * mainShare / max(water.peak.w, 0.01));
    float2 lookFlat = normalize(-toCamera.xz + 1e-6), sunFlat = normalize(toSun.xz + 1e-6);
    float behind = saturate(dot(lookFlat, sunFlat));
    float towardUs = saturate(dot(normal.xz, -lookFlat) * 5.0);  // the crest's face turned toward the camera
    float thin = saturate(length(slope) * 3.0);  // steep, so the crest is thin enough to see through
    // A crest steepening to break is thinnest of all: it glows most just before it turns white.
    float shining = crest * thin * towardUs * behind * behind * behind * saturate(1.0 - toSun.y) * (0.4 + 1.2 * steepening);
    color += water.foamGlow.rgb * water.foamLook.w * 0.1 * shining * sun * shade / kPi * (1.0 - reflectance);

    // Foam: along the shore where the water is only a few centimeters deep, its edge pushed up and
    // back as the waves come in, and whitecaps where the main crests have broken. Both are drawn by
    // the bubble pattern: thick, fresh foam covers nearly all of it; as foam thins, only the film
    // between the biggest holes is left, as lace with soft edges. Where a pixel spans many bubbles,
    // it's their average, as much white as there is foam, not a shimmer.
    float time = water.placement.z;
    // Far off, where the shore's water isn't worked out: a fringe where the main waves outgrow the
    // depth, coming and going with their crests, and none on a calm.
    float surf = 1.0 - saturate(0.6 * max(depth, 0.0) / max(water.peak.w, 0.01));
    float edge = surf * sqrt(surf) * (0.3 + 0.7 * saturate(3.0 * mainDisplacement.y / max(water.peak.w, 0.01))) * saturate(water.peak.w / 0.8) * (1.0 - ashore.held);
    float spans = length(fwidth(input.spacing));
    float far = saturate((spans - 0.03) / 0.2);
    float pattern = bubblesAt(input.rest, acrossX, acrossY, water.foamLook.z);
    // The active whitecap: the white water of crests breaking right now, pouring down their fronts.
    float breaking = breakingAt(mainDisplacement, mainSlopes) * mainShare;
    float whiteAmount = whiteAmountAt(input.rest, acrossX, acrossY) * mainShare;
    // Most of the sea has no white water on it, and there none of this is worked out.
    bool whiteNear = look.whitecap == 0 && anyNearby(whiteAmount);
    WhiteWater white = {0.0, 0.0, 0.0, 0.0};
    if (whiteNear) white = whiteWaterAt(input.rest, whiteAmount, time, acrossX, acrossY, far, water.foamGlow.w, spans);
    white.cover *= look.whitecap == 0 ? look.whiteWater : 0.0;
    // The pattern's edges kept crisp at any distance: about a pixel wide.
    float edgeWidth = max(fwidth(pattern), 0.01);
    float caps = foamAt(input.rest, acrossX, acrossY, 1.0) * saturate(shares.x) * (look.whitecap == 0 ? look.foam : 0.0);
    float shore = edge * 0.75 * look.foam;
    float overCaps = pattern - 1.0 + caps, overShore = pattern - 1.0 + shore;
    float capFoam = lerp(saturate(overCaps / edgeWidth + 0.5) * saturate(caps * 20.0), caps, far);
    float shoreFoam = lerp(saturate(overShore / edgeWidth + 0.5) * saturate(shore * 20.0), shore, far) * 0.8;
    // Film is thin near a hole's edge and thick away from it: thin, it's dimmer and lets some of the
    // water through, and the foam stands up in a little relief where it thickens.
    float over = max(overCaps, overShore);
    float thick = lerp(saturate(over * 5.0), 0.7, far);
    // Near land, the foam the shore's water churns up and carries, as lace.
    ShoreFoam lace = { 0.0, 0.0 };
    if (ashore.held > 0.0) {
        lace = shoreFoamAt(input.world.xz, acrossX, acrossY, shoreLeftAt(input.world.xz, acrossX, acrossY));
        lace.cover *= ashore.held * look.foam;
        thick = max(thick, lace.thick * saturate(lace.cover * 4.0));
    }
    float foam = max(max(shoreFoam, capFoam) * lerp(0.75, 1.0, thick), lace.cover * lerp(0.25, 0.9, lace.thick));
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
    // The bubble cloud under the white water: bubbles carried down by the break scatter the water's
    // own light back up, a soft glow in the water's color around and under the white, seen through
    // the surface a little way down, and lasting after the white has gone.
    float2 sink = -toCamera.xz * (0.4 / max(dot(normal, toCamera), 0.25));
    float cloud = saturate(bubbleCloudAt(input.rest, sink, 1.5) * 2.0) * mainShare * look.whiteWater;
    color += water.foamGlow.rgb * water.foamLook.y * cloud * entering / kPi * (1.0 - reflectance);
    // The white water over it, wet: it takes the place of the light from the water's body, not of
    // the reflection and glints on it. Light scatters through it, so its body and relief shade it
    // softly, a little more light on the sides facing the sun; its clumps are brighter than its gaps,
    // and their wet tops glint. It's as bright as real foam only when fresh, and as it thins it dims and
    // lets the water through.
    // Its body, as the mesh raised it, and its finer relief on top: together they set how it faces
    // the light, and the creases between its lumps are shaded, as light reaches less far into them.
    float whiteShown = 0.0;
    if (whiteNear) {
        float lumps;
        float heaped = whiteBodyAt(input.rest, whiteAmount, time, spans, lumps) * look.body;
        lumps = lerp(0.5, lumps, look.body);
        float reliefHeight = white.height + heaped;
        float2 reliefChange = float2(ddx(reliefHeight), ddy(reliefHeight));
        float2 reliefRise = abs(across) > 1e-12 ? float2(reliefChange.x * acrossY.y - reliefChange.y * acrossX.y,
                                                         reliefChange.y * acrossX.x - reliefChange.x * acrossY.x) / across : 0.0;
        float3 whiteNormal = normalize(normal - float3(reliefRise.x, 0.0, reliefRise.y));
        float soft = saturate((dot(whiteNormal, toSun) + 0.6) / 1.6);
        float bright = water.foamLook.x * lerp(0.25, 1.0, white.fresh) * lerp(0.4, 1.15, white.grain) * lerp(0.55, 1.0, lumps);
        float3 whiteLight = bright * (sun * soft * shade + skyAbove * (0.6 + 0.4 * whiteNormal.y)) / kPi
                          + glint(whiteNormal, toCamera, toSun, 0.12, sun * shade) * 0.3 * white.grain;
        whiteShown = white.cover * lerp(0.35, 0.95, white.fresh);
        color = lerp(color, whiteLight * (1.0 - reflectance) + surfaceLight, whiteShown);
        through *= 1.0 - whiteShown;
    }
    if (look.whitecap == 4) {
        // Spilling white water stands on the surface as a mesh of its own (spillVertex); what's drawn
        // here is what it leaves on the water, flat: its foam, and the glow of the bubbles driven under it.
        // From the finest square reaching here, run into the next at its edge.
        float4 spilled = 0.0, around = 0.0;
        float still = 1.0;
        for (uint square = 0; square < uint(water.white.w) && still > 0.0; ++square) {
            float within = spillWithin(input.rest, square);
            if (within <= 0.0) continue;
            float size = float(kSpillPoints) * spillStepOf(square);
            float3 spillUv = float3(input.rest / size, float(square));
            float wide = max(3.0 - 2.0 * float(square), 0.0);
            spilled += still * within * (water.foam.x < 0.5 ? spillA.SampleGrad(spillUv, acrossX / size, acrossY / size)
                                                            : spillB.SampleGrad(spillUv, acrossX / size, acrossY / size));
            around += still * within * (water.foam.x < 0.5 ? spillA.SampleLevel(spillUv, wide) : spillB.SampleLevel(spillUv, wide));
            still *= 1.0 - within;
        }
        spilled *= 1.0 - ashore.share;
        around *= 1.0 - ashore.share;
        float2 along = water.wind.xy, side = float2(-along.y, along.x);
        float2 drawn = float2(dot(input.rest, side), dot(input.rest, along));
        // A pixel seen at a slant is long and thin: what it's short across says what it can still show.
        float narrow = sqrt(max(abs(acrossX.x * acrossY.y - acrossX.y * acrossY.x), 1e-10));
        // It's torn into ragged patches and strings (waves.slang's tornAt), a little drawn out along the
        // wind: nearly a sheet with holes while it's thick, shreds and strings as it thins, and more of it
        // in some stretches than others.
        float uneven = noise(drawn * float2(0.5, 0.2)) * 0.6 + noise(drawn * float2(1.5, 0.6) + 5.3) * 0.4;
        uneven = saturate((uneven - 0.5) / 0.34 + 0.5);
        float left = spilled.g * look.foam;
        float2 tornPlace = float2(drawn.x, drawn.y / 2.5);
        float2x2 toWide = float2x2(side / kTornTile, along / (2.5 * kTornTile)), toSmall = float2x2(side / 3.1, along / 7.75);
        float layer = float(1 + kBillowSlices);
        float film = bubbles.SampleGrad(float3(tornPlace / kTornTile, layer), mul(toWide, acrossX), mul(toWide, acrossY)).r * 0.65
                   + bubbles.SampleGrad(float3(tornPlace / 3.1 + 0.37, layer), mul(toSmall, acrossX), mul(toSmall, acrossY)).r * 0.35;
        film = saturate((film - 0.5) * 1.35 + 0.5);
        float sheet = min(left * (0.45 + 1.2 * uneven), 0.9);
        float farLace = saturate((narrow - 0.04) / 0.14);
        // Small holes all through it, where bubbles have burst.
        float holes = 1.0 - bubblesAt(input.rest * 4.0, acrossX * 4.0, acrossY * 4.0, 0.0);
        float overFilm = film - 1.0 + sheet - 0.14 * holes * (1.0 - farLace);
        // It's a film of fine bubbles, thin all over and thinnest at its edges and where it has nearly
        // gone: the water shows through it.
        float shownLace = lerp(smoothstep(0.0, 0.2, overFilm) * lerp(0.2, 0.5, saturate(overFilm * 3.0)), sheet * 0.35, farLace)
                        * lerp(0.5, 1.0, smoothstep(0.08, 0.45, left));
        float even = saturate((dot(normal, toSun) + 0.3) / 1.3);
        float3 laceLight = 0.7 * (sun * even * shade + skyAbove * (0.5 + 0.5 * normal.y)) / kPi;
        // The bubbles driven under glow with the water's own color, deepened by the water they're seen through.
        float driven = saturate(around.g * 1.3 + around.r * 1.5) * look.whiteWater * lerp(1.0, 0.6, uneven);
        color += water.foamGlow.rgb * water.foamGlow.rgb * water.foamGlow.rgb * 0.3 * driven * entering / kPi * (1.0 - reflectance);
        color = lerp(color, laceLight, shownLace);
        through *= 1.0 - shownLace;
        whiteShown = shownLace;
    } else if (look.whitecap != 0) {
        float left = foamAt(input.rest, acrossX, acrossY, 1.0) * mainShare * look.foam;
        Whitecap cap = whitecapAt(look.whitecap, input.rest, left, normal, toCamera, toSun, sun * shade, skyAbove, acrossX, acrossY,
                                 sqrt(max(abs(across), 1e-10)) * 1.4);
        // The bubbles driven under glow with the water's own color, all around the white and after it.
        float driven = saturate(bubbleCloudAt(input.rest, float2(0.0), 2.5) * 0.8 + left * 0.5) * look.whiteWater;
        color += water.foamGlow.rgb * 0.22 * driven * entering / kPi * (1.0 - reflectance);
        cap.cover *= look.whiteWater;
        color = lerp(color, cap.light, cap.cover);
        through *= 1.0 - cap.cover;
        whiteShown = cap.cover;
    }
    if (look.view != 0) return debugView(look.view, input.world, max(foam, whiteShown), breaking);

    // The air between the water and the camera, as on any surface.
    if (air) {
        Medium medium = mediumAt(max(frame.cameraPosition.y, 0.0) * 0.001);
        float3 thinning = exp(-medium.extinction * distance * 0.001);
        float latitude = arcsine(abs(toCamera.y));
        float3 glow = skyView.SampleLevel(float2(compass, 0.5 - 0.5 * sign(toCamera.y) * sqrt(latitude / (kPi * 0.5))), 0.0).rgb / kSkyViewScale;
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
    return shade(input, kAsItIs);
}

[shader("fragment")]
FragmentOutput fragmentDebug(VertexOutput input) { return shade(input, debugLook()); }

// The edges of the surface's triangles, over the clay, faded out far away where they crowd together.
[shader("fragment")]
FragmentOutput fragmentLines(VertexOutput input) {
    if (depthAt(input.rest) < -0.02) discard;
    float shown = 1.0 - smoothstep(40.0, 160.0, length(frame.cameraPosition.xyz - input.world));
    FragmentOutput output;
    output.light = float4(float3(0.01, 0.03, 0.08) * shown, 1.0);
    output.through = float4(float3(1.0 - shown), 1.0);
    return output;
}

// Spilling white water: what waves.slang's spillMain holds at a point of the water at rest.
struct Spill {
    float white;     // how much white water is on it, 0 to 1
    float foam;      // the foam left on the water there, 0 to 1
    float spilling;  // how much of it is spilling right now, 0 to 1
    float stands;    // how long a spilling front has been over it, 0 to 1, which is how high the white water stands
};
// How much of a point is one of the squares' to show: 1 inside it, to 0 at its edge.
float spillWithin(float2 rest, uint square) {
    float2 off = abs(rest - spillMiddle(water.white.xy, square)) / (0.5 * float(kSpillPoints) * spillStepOf(square));
    return 1.0 - smoothstep(0.88, 0.96, max(off.x, off.y));
}
Spill spillRead(float4 read, float2 rest, uint square) {
    float within = spillWithin(rest, square);
    // A wider square starts just inside the edge of the one before, so there's no gap between them.
    if (square > 0) {
        float2 off = abs(rest - spillMiddle(water.white.xy, square - 1)) / (0.5 * float(kSpillPoints) * spillStepOf(square - 1));
        within *= smoothstep(0.8, 0.88, max(off.x, off.y));
    }
    Spill spill = { read.r * within, read.g * within, read.b * within, read.a * within };
    return spill;
}
Spill spillAt(float2 rest, float level, uint square) {
    float3 uv = float3(rest / (float(kSpillPoints) * spillStepOf(square)), float(square));
    return spillRead(water.foam.x < 0.5 ? spillA.SampleLevel(uv, level) : spillB.SampleLevel(uv, level), rest, square);
}

// The spilling white water is broken water, not a cloud: on the water, strands and strings of white
// with gaps between them, from solid in its thick core to a film at every edge, through which the wave
// shows; and over that, where a long wave's top spills, spray standing in the air (curtainVertex).
//
// How high white water stands at its highest, of its full height, by how long a spilling front has
// been over it (Spill's `stands`): hardly at all on a wavelet or where a crest has only begun to spill.
float spillTop(float stands) { return 1.55 * smoothstep(0.3, 0.9, stands); }
// The white water's full height, meters: about a quarter of the waves' own, and no higher than a gale's
// crests throw it before the wind has it.
float spillVeil() { return min(water.peak.w * 0.26, 0.7) * sqrt(water.white.z); }

struct SpillOutput {
    float4 position : SV_Position;
    float3 world : WORLD;
    float2 rest : REST;
    float open : OPEN;                     // how much of the sea's own waves are here: none where the shore's water has taken over
    nointerpolation uint square : SQUARE;  // which of its squares it's in
};

// The white water on the water: a point of mesh to a point of its picture. Where there's none near,
// its points are left out.
[shader("vertex")]
SpillOutput spillVertex([[vk::location(0)]] float2 grid : POSITION, uint square : SV_VulkanInstanceID) {
    SpillOutput output;
    float step = spillStepOf(square);
    float2 rest = grid * (step / kSpillStep) + spillMiddle(water.white.xy, square);
    output.square = square;
    output.rest = rest;
    output.world = 0.0;
    output.open = 0.0;
    // A point that isn't a number takes its triangles with it.
    output.position = asfloat(0x7FC00000u);
    if (spillAt(rest, 2.0, square).white < 0.02) return output;
    // It breaks on the open sea's waves, which give way to the shore's water near land.
    output.open = 1.0 - shoreWaterNear(rest, step).share;
    if (output.open <= 0.0) return output;
    float3 world = surfaceAt(rest - water.placement.xy, debugLook()).world;
    // A wider square's stands as high as its white water's middle.
    if (square > 0) world.y += 0.4 * spillVeil() * spillAt(rest, 1.0, square).stands;
    // Drawn a little nearer than the water it lies on, whose own mesh is coarser, the more so further
    // off, and cuts the corners of the same surface.
    float away = distance(frame.cameraPosition.xyz, world);
    world += (frame.cameraPosition.xyz - world) * (0.04 / max(away, 0.1) + 0.04 * smoothstep(5.0, 30.0, away));
    output.position = frame.viewProjection[0] * world.x + frame.viewProjection[1] * world.y
                    + frame.viewProjection[2] * world.z + frame.viewProjection[3];
    output.world = world;
    return output;
}

// The pattern white water is torn into (waves.slang's tornAt), in two sizes, at a place in the white
// water's own pattern, meters: 0 to 1, evened out, so the lines along which it's a half wind and
// branch at every size from an arm's length to a finger's width. White water lies along those lines,
// as strands as wide as there's white water. With it (y), the smaller size alone, by which a thin strand
// comes and goes along its line, so threads end and don't close into rings.
float2 spillTorn(float2 ride, float2 rideX, float2 rideY) {
    float layer = float(1 + kBillowSlices);
    static const float kWide = 2.6, kFine = 0.7;
    float fine = bubbles.SampleGrad(float3(ride / kFine + 0.37, layer), rideX / kFine, rideY / kFine).r;
    return float2(bubbles.SampleGrad(float3(ride / kWide, layer), rideX / kWide, rideY / kWide).r * 0.6 + fine * 0.4, fine);
}

// A random number from 0 to 1 for a cell of a grid.
float cellRandom(int3 cell, uint salt) {
    uint3 at = uint3(cell + 32768);
    uint h = (at.x * 73856093u) ^ (at.y * 19349663u) ^ (at.z * 83492791u) ^ (salt * 2654435761u);
    h = (h ^ (h >> 16)) * 0x7feb352du;
    h = (h ^ (h >> 15)) * 0x846ca68bu;
    return float((h ^ (h >> 16)) & 0xFFFFu) / 65535.0;
}

// Beads of water: drops scattered through the air, one to a cell of a grid at most, of which a layer
// shows those it cuts through. `place` is a point in the grid, in cells; `share` how many of the cells
// hold a drop, 0 to 1; `pixel` what a pixel spans, in cells; `toSun` the way to the sun across the grid.
// A drop is glass: lit all through, with a bright point where it catches the sun, which a few catch
// squarely and flash. Smaller than a pixel, it's drawn a pixel wide and as much fainter. Gives how much
// of the pixel drops cover (x), how bright a drop's point is here (y), and the same for wet white
// water, which glints at such points whether a drop is there or not (z).
float3 beadsAt(float3 place, float share, float pixel, float2 toSun) {
    int3 cell = int3(floor(place));
    float3 within = place - float3(cell);
    float chosen = cellRandom(cell, 1u);
    float size = cellRandom(cell, 2u);
    size = 0.05 + 0.15 * size * size;
    float drawn = clamp(0.7 * pixel, size, 0.42);
    float3 middle = drawn + (1.0 - 2.0 * drawn) * float3(cellRandom(cell, 3u), cellRandom(cell, 4u), cellRandom(cell, 5u));
    float3 off = within - middle;
    float cover = saturate((drawn - length(off)) / max(pixel, 0.02) + 0.5) * (size * size) / (drawn * drawn)
                * smoothstep(chosen, chosen + 0.15, share * 0.7);
    float point = saturate(1.0 - length(off.xy - toSun * drawn * 0.4) / (drawn * 0.5));
    float flash = pow(cellRandom(cell, 6u), 8.0);
    return float3(cover, point * point * (1.0 + 6.0 * flash), saturate(1.0 - length(off) / 0.45) * flash);
}

// The light on white water, and how the air between dims it.
struct WhiteLight {
    float3 sun;
    float3 sky;       // from straight above
    float3 toSun;
    float exposure;
    bool air;
};
WhiteLight whiteLightAt(float3 world) {
    WhiteLight light;
    light.air = hasAtmosphere(frame);
    Lighting given = lighting[0];
    light.sun = (light.air ? given.sun.rgb : frame.sunColor.rgb * kPi) * shadowAt(shadowMap, frame, world, float3(0.0, 1.0, 0.0));
    light.sky = light.air ? given.skyAbove.rgb : frame.ambientAbove.rgb * kPi;
    light.toSun = normalize(frame.sunDirection.xyz);
    light.exposure = light.air ? given.exposure.x : 1.0;
    return light;
}
float4 whiteSeen(float3 color, float alpha, WhiteLight light, float3 toCamera, float distance) {
    if (light.air) {
        Medium medium = mediumAt(max(frame.cameraPosition.y, 0.0) * 0.001);
        float3 thinning = exp(-medium.extinction * distance * 0.001);
        color = color * thinning + skyLight(skyView, -toCamera) * alpha * (1.0 - thinning);
    }
    return float4(min(color * light.exposure, 60000.0), alpha);
}

// How thick white water is at a place in its pattern where there's `laid` of it, 0 to about 1: from a
// strand's middle to a film past its edge, eaten into by bubbles of two sizes. With it, how far the place
// is off the middle of its strand and how wide that is, in the pattern's own measure.
float laidThick(float2 at, float2 atX, float2 atY, float laid, out float off, out float wide) {
    static const float2 kDrawn = float2(1.0, 0.45);
    float2 pattern = spillTorn(at * kDrawn, atX * kDrawn, atY * kDrawn);
    off = abs(pattern.x - 0.5);
    wide = 0.5 * laid * lerp(2.0 * smoothstep(0.35, 0.75, pattern.y), 1.0, saturate(laid * 3.0));
    float bubbled = 0.6 * bubblesAt(at * 1.7, atX * 1.7, atY * 1.7, 0.0) + 0.4 * bubblesAt(at * 6.1 + 0.31, atX * 6.1, atY * 6.1, 0.0);
    return saturate((wide - off) / 0.22 + 0.2) * (0.35 + bubbled) * (0.7 + 0.5 * laid);
}

// The white water on the water, by how much there is here: as thick as there's plenty, and thinning
// from the middle of each strand to a film at its edge, so it runs from solid white to barely there. It's
// full of fine bubbles, which roughen it, and lit by how the wave under it and its own lumps face the sun.
[shader("fragment")]
float4 spillFragment(SpillOutput input) : SV_Target {
    float2 acrossX = ddx(input.rest), acrossY = ddy(input.rest);
    float size = float(kSpillPoints) * spillStepOf(input.square);
    float3 uv = float3(input.rest / size, float(input.square));
    Spill spill = spillRead(water.foam.x < 0.5 ? spillA.SampleGrad(uv, acrossX / size, acrossY / size)
                                               : spillB.SampleGrad(uv, acrossX / size, acrossY / size), input.rest, input.square);
    if (spill.white < 0.015) discard;
    float2 along = water.wind.xy, side = float2(-along.y, along.x);
    float time = water.surface.y;
    // What a pixel spans here, meters, across the line of sight.
    float pixel = min(length(ddx(input.world)), length(ddy(input.world)));
    // Further off than a pixel can show its strands and drops, their average.
    float far = saturate(pixel / 0.03 - 0.5);
    // Its pattern belongs to the water it lies on, and the crest running through only brings it out
    // and lets it go. Moved along with the crests, it would slide through every whitecap whose wave
    // is shorter than the main ones, and so slower, and its strands would scurry over the water.
    float2 at = float2(dot(input.rest, side), dot(input.rest, along));
    float2 atX = float2(dot(acrossX, side), dot(acrossX, along)), atY = float2(dot(acrossY, side), dot(acrossY, along));
    // More of it in some stretches than others.
    float tuft = billowOver(float3(at * float2(0.55, 0.3), time * 0.25), atX * float2(0.55, 0.3), atY * float2(0.55, 0.3)) * 0.6
               + billowOver(float3(at * float2(1.9, 1.1) + 0.7, time * 0.6), atX * float2(1.9, 1.1), atY * float2(1.9, 1.1)) * 0.4;
    tuft = lerp(saturate((tuft - 0.45) / 0.4), 0.5, far);
    // Thin where a crest has only begun to spill and on a wavelet, thick under a long wave's spilling
    // top, and thinning behind it.
    float lying = spill.white * saturate(0.15 + 1.2 * spill.stands) * (0.3 + 0.7 * tuft);
    float3 toCamera = frame.cameraPosition.xyz - input.world;
    float distance = length(toCamera);
    toCamera /= max(distance, 1e-4);

    // It lies along the lines of its pattern, drawn out down the front as it pours: wide where there's
    // plenty, down to threads where there's little. Where there's little it's fainter rather than narrower:
    // threads that shrank from their ends would crawl over the water as they came and went.
    float laid = max(lying, 0.22), shown = saturate(lying / 0.22);
    float off, wide;
    float thick = shown * laidThick(at, atX, atY, laid, off, wide);
    float near = 1.0 - exp(-7.0 * thick * thick - 1.6 * thick);
    float average = 0.95 * saturate((spill.white * saturate(0.4 + 1.3 * spill.stands) * (0.7 + 0.3 * spill.spilling) - 0.07) * 2.2);
    float cover = lerp(near, average, far);

    // Beads of water where strands have pinched off: along their lines, past their ends and beside them.
    // Their grid is as coarse as it takes for its cells to span some pixels, so drops further off are
    // fewer and larger, as only the larger show from there, and never so close together that the grid shows.
    static const float kCell = 0.035;  // meters between drops, up close
    float fringe = saturate(1.5 * spill.spilling) * smoothstep(0.03, 0.3, lying) * (1.0 - 0.85 * lying) * (1.0 - smoothstep(0.02, 0.16, off - wide));
    float coarser = max(0.0, log2(pixel / (0.12 * kCell)));
    float level = floor(coarser), cell = kCell * exp2(level);
    float3 place = float3(at.x, 0.0, at.y / 2.0);
    WhiteLight light = whiteLightAt(input.world);
    float2 sunAcross = float2(dot(light.toSun.xz, side), light.toSun.y);
    sunAcross /= max(length(sunAcross), 1e-3);
    // Each size of grid keeps its own drops in their own places, whichever two are being shown.
    float3 beads = lerp(beadsAt(place / cell + 7.3 * level + 0.5, fringe, pixel / cell, sunAcross),
                        beadsAt(place / (2.0 * cell) + 7.3 * (level + 1.0) + 0.5, fringe, pixel / (2.0 * cell), sunAcross),
                        smoothstep(0.5, 1.0, frac(coarser)));
    // Too far for drops to show, none.
    float fine = 1.0 - smoothstep(0.03, 0.06, pixel);
    float drops = beads.x * fine * (1.0 - cover);

    // How it faces: the two larger patches' slopes.
    float2 slope = 0.0;
    for (uint patch = 0; patch < 2; ++patch) {
        float patchSize = water.sizes[patch];
        slope += waveSlopes.SampleGrad(float3(input.rest / patchSize, float(patch)), acrossX / patchSize, acrossY / patchSize).xy;
    }
    float3 normal = normalize(float3(-slope.x, 1.0, -slope.y));
    // Light goes a little way round it, as it scatters about inside.
    float faces = saturate((dot(normal, light.toSun) + 0.35) / 1.35);
    // Against the sun, light comes through where it's thin and is stopped where it's thick.
    float against = pow(saturate(dot(-toCamera, light.toSun)), 3.0);
    float body = saturate(thick);
    // Its own lumps: brighter where it falls away toward the sun, darker where more of it stands there.
    float lumps = 0.0;
    if (far < 1.0) {
        float2 toward = light.toSun.xz / max(length(light.toSun.xz), 1e-3) * max(0.03, 1.5 * pixel);
        float offThere, wideThere;
        lumps = (thick - shown * laidThick(at + float2(dot(toward, side), dot(toward, along)), atX, atY, laid, offThere, wideThere)) * (1.0 - far);
    }
    float lit = lerp(saturate(faces * (0.85 + 0.25 * body) + 0.55 * lumps), 0.35 + 0.65 * saturate(light.toSun.y * 1.5 + 0.25), 0.5 * far)
              * lerp(1.0, 0.4 + 2.4 * (1.0 - body) * (1.0 - body), against * (1.0 - far));
    float open = lerp(lerp(0.6, 1.0, body) * (0.55 + 0.45 * normal.y), 1.0, far);
    float3 white = (light.sun * lit * (1.0 + 3.0 * beads.z * fine) + light.sky * open) / kPi;
    float3 drop = (light.sun * (0.5 + beads.y * fine * (1.0 + 2.0 * against)) + light.sky) / kPi;
    float alpha = (cover + drops) * input.open;
    if (alpha < 0.003) discard;
    return whiteSeen((white * cover + drop * drops) * input.open, alpha, light, toCamera, distance);
}

// Spray standing in the air over a spilling crest, near the camera. It's drawn as curtains: upright
// see-through sheets standing on the water, on lines kCurtainStep apart each way across it, each standing
// for the spray between it and the next. Those of the two ways are shown by how squarely they face the
// camera, so from low over the water, as from a boat, the line of sight goes through one after another
// and they show as one body with depth. Sheets lying one above another would show as stripes from there.
static const float kCurtainStep = 0.5;
static const uint kCurtainLines = 120;   // each way (kCurtainLines in water.cpp)
static const uint kCurtainPieces = 240;  // along each, half as long as the lines are apart
// How much of the light spray stops at its thickest, each meter.
static const float kSprayDense = 2.6;

struct CurtainOutput {
    float4 position : SV_Position;
    float3 world : WORLD;
    float2 rest : REST;
    float up : UP;        // meters above the water
    float open : OPEN;    // how much of the sea's own waves are here, as SpillOutput's
    float2 faces : FACES; // the way across the sheet
};

[shader("vertex")]
CurtainOutput curtainVertex(uint vertex : SV_VulkanVertexID, uint way : SV_VulkanInstanceID) {
    static const float2 kCorners[6] = {float2(0, 0), float2(1, 0), float2(1, 1), float2(0, 0), float2(1, 1), float2(0, 1)};
    uint piece = vertex / 6;
    float2 corner = kCorners[vertex % 6];
    float line = (float(piece / kCurtainPieces) - 0.5 * float(kCurtainLines)) * kCurtainStep;
    float run = (float(piece % kCurtainPieces) + corner.x - 0.5 * float(kCurtainPieces)) * 0.5 * kCurtainStep;
    // Each stays on its own line of the water, wherever the square goes.
    float2 rest = floor(water.white.xy / kCurtainStep) * kCurtainStep + (way == 0 ? float2(run, line) : float2(line, run));
    CurtainOutput output;
    output.rest = rest;
    output.world = 0.0;
    output.up = 0.0;
    output.open = 0.0;
    output.faces = way == 0 ? float2(0, 1) : float2(1, 0);
    output.position = asfloat(0x7FC00000u);
    Spill near = spillAt(rest, 2.0, 0);
    if (near.spilling < 0.01 || near.stands < 0.08) return output;
    output.open = 1.0 - shoreWaterNear(rest, kCurtainStep).share;
    if (output.open <= 0.0) return output;
    float veil = 1.3 * spillVeil();
    output.up = corner.y * veil;
    // Leaning downwind as it rises.
    float3 world = surfaceAt(rest - water.placement.xy, debugLook()).world + float3(water.wind.x, 0.0, water.wind.y) * (0.6 * corner.y * corner.y * veil);
    world.y += output.up;
    output.position = frame.viewProjection[0] * world.x + frame.viewProjection[1] * world.y
                    + frame.viewProjection[2] * world.z + frame.viewProjection[3];
    output.world = world;
    return output;
}

// Spray hangs in ragged wisps, thickest just over the white water and thinning to nothing at its top,
// higher in some stretches of the crest than others, and goes along with the crest that throws it.
[shader("fragment")]
float4 curtainFragment(CurtainOutput input) : SV_Target {
    Spill spill = spillAt(input.rest, 0.0, 0);
    float thrown = input.open * smoothstep(0.05, 0.6, spill.spilling) * smoothstep(0.25, 0.85, spill.stands);
    if (thrown <= 0.005) discard;
    float2 along = water.wind.xy, side = float2(-along.y, along.x);
    float crestSpeed = kGravity / max(water.peak.x, 0.1), time = water.surface.y;
    float ahead = dot(input.world.xz, along) - crestSpeed * time;
    // Its picture is much the same from one sheet to the next, only sliding a little, so it keeps
    // together as the crest runs through them.
    float2 at = float2(dot(input.world.xz, side) + 0.3 * ahead, input.up - 0.12 * ahead);
    float2 atX = ddx(at), atY = ddy(at);
    float gust = saturate((billowOver(float3(at.x * 0.8, 0.4 * ahead, time * 0.5), float2(atX.x * 0.8, 0.0), float2(atY.x * 0.8, 0.0)) - 0.4) / 0.45);
    float stands = spillVeil() * 1.3 * thrown * (0.3 + 0.7 * gust);
    float2 wisps = spillTorn(at * float2(0.9, 0.55) + float2(0.0, -0.5 * time), atX * float2(0.9, 0.55), atY * float2(0.9, 0.55));
    float strand = 1.0 - smoothstep(0.0, 0.42, abs(wisps.x - 0.5));
    // It's drops, not smoke: grainy all through, the more the thinner it gets.
    float2 grainAt = at * 3.1 + float2(0.0, -1.5 * time);
    float grain = lerp(bubblesAt(grainAt, atX * 3.1, atY * 3.1, 0.0), 0.5, saturate(length(atX) / 0.05));
    // The wisps reach to different heights, so its top is ragged.
    float height = input.up / max(stands * (0.65 + 0.35 * strand + 0.3 * (wisps.y - 0.5)), 0.02);
    float dense = thrown * pow(saturate(1.0 - height), 1.8) * (0.4 + 0.9 * strand) * lerp(1.0, 2.0 * grain, 0.35 + 0.6 * saturate(height)) * smoothstep(0.0, 0.1, input.up);
    if (dense <= 0.002) discard;
    float3 toCamera = frame.cameraPosition.xyz - input.world;
    float distance = length(toCamera);
    toCamera /= max(distance, 1e-4);
    float2 level = normalize(toCamera.xz + 1e-5);
    float cover = 1.0 - exp(-kSprayDense * kCurtainStep * dense * abs(dot(level, input.faces)));
    cover *= smoothstep(0.5, 2.5, distance);
    if (cover <= 0.002) discard;
    WhiteLight light = whiteLightAt(input.world);
    // Drops send light on more than back: with the sun behind them they glow.
    float toward = saturate(dot(-toCamera, light.toSun));
    float3 color = (light.sun * (0.6 + 1.6 * pow(toward, 6.0)) + light.sky * 0.9) / kPi;
    return whiteSeen(color * cover, cover, light, toCamera, distance);
}

// The clumps of white water: each a soft puff of foam facing the camera, sitting on the surface
// where the waves put its point of the water (half sunk, so the water hides its lower part), grown
// as it spreads over its life and faded at its end. A free clump's corners all land on one point,
// drawing nothing.
struct ClumpOutput {
    float4 position : SV_Position;
    float2 corner : CORNER;   // -1 to 1 across the puff
    float3 world : WORLD;
    float3 right : RIGHT;     // the puff's way across and up on the screen, in the world
    float3 up : UP;
    float fade : FADE;        // how much of it shows, over its life
    float seed : SEED;        // its own random number, 0 to 1, for its shape
};

// The veil of spray: each wisp a soft smear with no edge, spreading and thinning as it goes, and so many
// of them, each so faint, that only the veil shows. It's drawn out along the strand it's part of, which
// is the way it's moving as seen from the crest that threw it.
ClumpOutput sprayVertex(Clump wisp, uint index, float2 corner, ClumpOutput output) {
    float life = wisp.place.w / wisp.motion.w;
    float3 middle = float3(wisp.place.x, wisp.place.z, wisp.place.y);
    float3 toCamera = frame.cameraPosition.xyz - middle;
    float away = length(toCamera);
    toCamera /= max(away, 1e-3);
    float focal = length(float3(frame.viewProjection[0].y, frame.viewProjection[1].y, frame.viewProjection[2].y));
    float pixel = away * 2.0 / (focal * 1100.0);  // about, on a screen some 1100 pixels high
    float2 crest = water.wind.xy * (kGravity / max(water.peak.x, 0.1));
    float3 strand = float3(wisp.motion.x - crest.x, wisp.motion.z, wisp.motion.y - crest.y);
    float3 across = strand - toCamera * dot(strand, toCamera);
    float3 right = length(across) > 1e-3 ? normalize(across) : normalize(cross(float3(0.0, 1.0, 0.0), toCamera));
    float3 up = cross(toCamera, right);
    float wide = lerp(0.05, 0.13, output.seed) * (0.7 + 2.6 * life);
    float shownWide = max(wide, pixel);
    float halfLong = shownWide * (1.0 + 2.0 * length(across) / (length(across) + 3.0));
    float3 world = middle + right * (corner.x * halfLong) + up * (corner.y * shownWide);
    output.position = frame.viewProjection[0] * world.x + frame.viewProjection[1] * world.y + frame.viewProjection[2] * world.z
                    + frame.viewProjection[3];
    output.world = world;
    output.right = right;
    output.up = up;
    // Right in front of the camera a wisp would show as a smear of its own.
    output.fade = 0.0016 / (shownWide * shownWide) * smoothstep(0.0, 0.06, life) * pow(1.0 - life, 1.7) * smoothstep(0.5, 3.0, away);
    output.fade = min(output.fade, 0.25);
    return output;
}
float4 sprayFragment(ClumpOutput input) {
    float r = saturate(1.0 - dot(input.corner, input.corner));
    float cover = r * r * input.fade;
    if (cover <= 0.0005) discard;
    bool air = hasAtmosphere(frame);
    Lighting light = lighting[0];
    float3 sun = (air ? light.sun.rgb : frame.sunColor.rgb * kPi) * cloudShadeAt(frame, input.world);
    float3 skyAbove = air ? light.skyAbove.rgb : frame.ambientAbove.rgb * kPi;
    float exposure = air ? light.exposure.x : 1.0;
    // Drops send light on more than back: with the sun behind them they glow.
    float3 toCamera = normalize(frame.cameraPosition.xyz - input.world);
    float toward = saturate(dot(-toCamera, normalize(frame.sunDirection.xyz)));
    float3 color = (sun * (0.7 + 1.6 * pow(toward, 6.0)) + skyAbove * 0.8) / kPi;
    return float4(min(color * exposure, 60000.0) * cover, cover);
}

// White water in the air over a spilling crest (waves.slang's moveAirborne), kept where the clumps
// are and drawn as they are, each a small shape facing the camera. Spray is a soft smear with no
// edge, spreading and thinning as it goes, drawn out along the strand it's part of, each so faint that
// only many together show, as a mist thin enough to see the sea through. A splash is a drop of
// water, small, round and bright, there and gone beside the white water that threw it.
struct AirborneOutput {
    float4 position : SV_Position;
    float2 corner : CORNER;  // -1 to 1 across it
    float3 world : WORLD;
    float fade : FADE;       // how much of it shows, over its life
    float thrown : THROWN;   // 1 for a splash, 0 for spray
};

[shader("vertex")]
AirborneOutput airborneVertex(uint vertex : SV_VulkanVertexID) {
    static const float2 kCorners[6] = {float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1)};
    uint index = vertex / 6;
    Clump bit = clumps[index];
    float2 corner = kCorners[vertex % 6];
    float seed = frac(sin(float(index) * 12.9898) * 43758.5453);
    AirborneOutput output;
    output.corner = corner;
    output.fade = 0.0;
    output.world = 0.0;
    output.thrown = index % kThrownOneIn == 0 ? 1.0 : 0.0;
    output.position = float4(2.0, 2.0, 2.0, 1.0);
    if (bit.motion.w <= 0.0) return output;
    float life = bit.place.w / bit.motion.w;
    float3 middle = float3(bit.place.x, bit.place.z, bit.place.y);
    float3 toCamera = frame.cameraPosition.xyz - middle;
    float away = length(toCamera);
    toCamera /= max(away, 1e-3);
    float focal = length(float3(frame.viewProjection[0].y, frame.viewProjection[1].y, frame.viewProjection[2].y));
    float pixel = away * 2.0 / (focal * 1100.0);  // about, on a screen some 1100 pixels high
    // As seen from the crest it left.
    float2 crest = water.wind.xy * (kGravity / max(water.peak.x, 0.1));
    float3 strand = float3(bit.motion.x - crest.x, bit.motion.z, bit.motion.y - crest.y);
    float3 across = strand - toCamera * dot(strand, toCamera);
    float3 right = length(across) > 1e-3 ? normalize(across) : normalize(cross(float3(0.0, 1.0, 0.0), toCamera));
    float wide, halfLong;
    if (output.thrown > 0.5) {
        float size = lerp(0.003, 0.008, seed);
        wide = max(size, 0.6 * pixel);
        halfLong = wide + min(length(across) * 0.004, size);
        output.fade = 0.7 * (size * size) / (wide * wide) * smoothstep(0.0, 0.1, life) * (1.0 - life) * smoothstep(0.5, 3.0, away);
    } else {
        float size = lerp(0.03, 0.07, seed) * (0.6 + 2.4 * life);
        wide = max(size, pixel);
        halfLong = wide * (1.0 + 1.2 * length(across) / (length(across) + 3.0));
        // Right in front of the camera a wisp would show as a smear of its own.
        output.fade = min(0.0001 / (wide * wide) * smoothstep(0.0, 0.08, life) * pow(1.0 - life, 1.5) * smoothstep(0.5, 3.0, away), 0.025);
    }
    float3 world = middle + right * (corner.x * halfLong) + cross(toCamera, right) * (corner.y * wide);
    output.position = frame.viewProjection[0] * world.x + frame.viewProjection[1] * world.y + frame.viewProjection[2] * world.z
                    + frame.viewProjection[3];
    output.world = world;
    return output;
}

[shader("fragment")]
float4 airborneFragment(AirborneOutput input) : SV_Target {
    float r = saturate(1.0 - dot(input.corner, input.corner));
    float cover = (input.thrown > 0.5 ? smoothstep(0.0, 0.5, r) : r * r) * input.fade;
    if (cover <= 0.0005) discard;
    bool air = hasAtmosphere(frame);
    Lighting light = lighting[0];
    float3 sun = (air ? light.sun.rgb : frame.sunColor.rgb * kPi) * cloudShadeAt(frame, input.world);
    float3 skyAbove = air ? light.skyAbove.rgb : frame.ambientAbove.rgb * kPi;
    float exposure = air ? light.exposure.x : 1.0;
    // Drops send light on more than back: with the sun behind them they glow.
    float3 toCamera = normalize(frame.cameraPosition.xyz - input.world);
    float toward = saturate(dot(-toCamera, normalize(frame.sunDirection.xyz)));
    float3 color = (sun * (0.7 + 1.6 * pow(toward, 6.0)) + skyAbove * 0.8) / kPi;
    return float4(min(color * exposure, 60000.0) * cover, cover);
}

[shader("vertex")]
ClumpOutput clumpVertex(uint vertex : SV_VulkanVertexID) {
    static const float2 kCorners[6] = {float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1)};
    uint index = vertex / 6;
    Clump clump = clumps[index];
    float2 corner = kCorners[vertex % 6];
    ClumpOutput output;
    output.corner = corner;
    output.fade = 0.0;
    output.seed = frac(sin(float(index) * 12.9898) * 43758.5453);
    output.world = 0.0;
    output.right = float3(1, 0, 0);
    output.up = float3(0, 1, 0);
    output.position = float4(2.0, 2.0, 2.0, 1.0);
    if (clump.motion.w <= 0.0) return output;
    if (water.oneWave.w > 1.5) return sprayVertex(clump, index, corner, output);
    float life = clump.place.w / clump.motion.w;
    VertexOutput surface = surfaceAt(clump.place.xy - water.placement.xy, debugLook());
    float size = (0.06 + 0.16 * output.seed * output.seed) * (0.7 + 0.8 * life) * water.clumps.y;
    float3 middle = surface.world + float3(0.0, clump.place.z + size * 0.2, 0.0);
    float3 toCamera = normalize(frame.cameraPosition.xyz - middle);
    // Drawn out along the way it's going, as churning foam is torn into streaks.
    float3 going = float3(clump.motion.x, clump.motion.z, clump.motion.y);
    float3 across = going - toCamera * dot(going, toCamera);
    float3 right = length(across) > 1e-3 ? normalize(across) : normalize(cross(float3(0.0, 1.0, 0.0), toCamera));
    float3 up = cross(toCamera, right);
    float stretch = 1.0 + min(length(across) * 0.15, 1.5);
    float3 world = middle + (right * corner.x * stretch + up * corner.y) * size;
    output.position = frame.viewProjection[0] * world.x + frame.viewProjection[1] * world.y + frame.viewProjection[2] * world.z
                    + frame.viewProjection[3];
    output.world = world;
    output.right = right;
    output.up = up;
    output.fade = smoothstep(0.0, 0.08, life) * (1.0 - smoothstep(0.6, 1.0, life));
    return output;
}

// A puff of foam is lit as the white water is: light scatters through it, so it's lit softly, a
// little more on the side facing the sun and less underneath, where the water and the rest of the
// heap shade it; it sends back about half the light when fresh. Its outline is torn, not round.
[shader("fragment")]
float4 clumpFragment(ClumpOutput input) : SV_Target {
    if (water.oneWave.w > 1.5) return sprayFragment(input);
    float2 c = input.corner;
    float torn = noise(c * 2.3 + input.seed * 17.0) * 0.5 + noise(c * 5.1 - input.seed * 9.0) * 0.3
               + noise(c * 11.0 + input.seed * 3.0) * 0.2;
    float reach = dot(c, c) + (torn - 0.5) * 1.4;
    float cover = (1.0 - smoothstep(0.2, 0.9, reach)) * input.fade * 0.65;
    if (cover <= 0.004) discard;
    bool air = hasAtmosphere(frame);
    Lighting light = lighting[0];
    float3 sun = (air ? light.sun.rgb : frame.sunColor.rgb * kPi) * cloudShadeAt(frame, input.world);
    float3 skyAbove = air ? light.skyAbove.rgb : frame.ambientAbove.rgb * kPi;
    float exposure = air ? light.exposure.x : 1.0;
    float3 toCamera = normalize(frame.cameraPosition.xyz - input.world);
    float bulge = sqrt(saturate(1.0 - dot(c, c))) * 0.5;
    float3 normal = normalize(input.right * c.x + input.up * c.y + toCamera * bulge);
    float3 toSun = normalize(frame.sunDirection.xyz);
    float soft = saturate((dot(normal, toSun) + 0.6) / 1.6);
    float below = lerp(0.55, 1.0, saturate(normal.y * 0.5 + 0.5));
    float grain = lerp(0.7, 1.1, torn / 0.75);
    float3 color = water.foamLook.x * grain * below * (sun * soft + skyAbove * (0.6 + 0.4 * normal.y)) / kPi;
    return float4(min(color * exposure, 60000.0) * cover, cover);
}
