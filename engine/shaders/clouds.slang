// Clouds: a layer of cumulus drawn as a volume, lit by the sun and the sky through the air
// (air.slang). The layer follows the Earth's curve, as the sky does. Each sight line is followed
// through it in steps (marchFragment), into a picture smaller than the scene's: at each step, how
// much cloud is there, how much sunlight reaches it through the cloud on the way, and how much of
// that it sends toward the camera. The picture is then laid over the scene (blendFragment), behind
// whatever stands nearer than the cloud. The clouds' shapes come from repeating noise, worked out
// once (the three compute shaders). Where their shadows fall is a picture of its own, seen from
// above (shadeFragment), from which the air under them is left dark where they shade it: sunbeams.

#include "frame.slang"
#include "air.slang"

[[vk::binding(0, 0)]] ConstantBuffer<Frame> frame;
[[vk::binding(4, 0)]] Sampler2D transmittance;
[[vk::binding(5, 0)]] Sampler2D skyView;
[[vk::binding(6, 0)]] StructuredBuffer<Lighting> lighting;

// The noise: billows large and small, in boxes that repeat; and, flat, where the clouds stand.
[[vk::binding(0, 1)]] Sampler3D shapeNoise;
[[vk::binding(1, 1)]] Sampler3D detailNoise;
[[vk::binding(2, 1)]] Sampler2D weather;
[[vk::binding(3, 1)]] Sampler2D sceneDepth;
[[vk::binding(4, 1)]] Sampler2D cloudPicture;
[[vk::binding(5, 1)]] [[vk::image_format("rgba8")]] RWTexture3D<float4> shapeOut;
[[vk::binding(6, 1)]] [[vk::image_format("rgba8")]] RWTexture3D<float4> detailOut;
[[vk::binding(7, 1)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> weatherOut;
// How much of the sun's light gets down through the clouds, over a square of ground around the camera.
[[vk::binding(8, 1)]] Sampler2D shadePicture;

// The renderer's CloudSettings matches it.
struct CloudSettings {
    float4 layer;    // x: the bases' height, meters; y: from the bases to the highest tops, meters; z: coverage; w: density, times
    float4 drift;    // xy: how far the wind has carried them along x and z, meters
    // x: the most steps along a sight line; y: steps toward the sun; z: which noise shapes them
    // (Clouds::Noise); w: 1 with sunbeams
    float4 march;
    float4 picture;  // xy: the cloud picture's size in pixels; z: how wide one of its pixels is a meter from the camera
    // The shadow picture. xy: its square's middle, in x and z, where the sunlight crosses the bases'
    // height; z: 1 over the square's width in meters; w: how distinct shadows are, 0 with the sun
    // too low for the picture to follow them, when every point has their average
    float4 shade;
    // xyz: the direction the shadows are cast from: toward the sun, never lower than the picture
    // can follow; w: the haze of the damp air under the clouds, times the air's own (Clouds::haze)
    float4 shadeSun;
};
[[vk::push_constant]] ConstantBuffer<CloudSettings> clouds;

static const float kEarthRadius = kGroundRadius * 1000.0;  // meters
// The noises a cloud's shape can be made from, while the owner chooses one (Clouds::Noise).
static const int kCellular = 0, kSmooth = 1, kBlended = 2;
int noiseKind() { return int(clouds.march.z + 0.5); }
// How far the noise boxes span before repeating, in meters: the billows, the detail that frays
// their edges, that detail again near the camera, the pattern of where clouds stand, and its slow
// variation from region to region.
static const float kShapeSpan = 3300.0;
static const float kDetailSpan = 330.0;
static const float kFinestSpan = 113.0;
static const float kCellSpan = 43000.0;
static const float kRegionSpan = 171000.0;
static const float kShapeTexel = kShapeSpan / 128.0;
// How much light a meter of the thickest cloud takes out, at a density of 1: a fair-weather
// cumulus's, in which nothing shows past a couple of tens of meters.
static const float kExtinction = 0.05;
// How much of the sky's light a cloud sends on, against a white surface's.
static const float kSkyFill = 1.3;

// ---------------------------------------------------------------------------------------------
// The noise, worked out once.

uint3 scramble(uint3 v) {
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    return v;
}

// Three random numbers from 0 to 1 for a cell of a grid that repeats every `period` cells.
float3 cellRandom(int3 cell, int period, uint seed) {
    // Counted up from well below any cell asked for, so the remainder is never taken of a
    // negative number: GPUs don't agree on that one, and where they differ the noise doesn't repeat.
    int3 wrapped = (cell + period * 4096) % period;
    return float3(scramble(uint3(wrapped) + seed) >> 8u) / 16777216.0;
}

// Cellular noise that repeats: 1 at a point scattered in each cell, falling away to 0 between
// them, which makes round billows. `varied`, each is its own size, as a cloud's lumps are: all one
// size, as the noise is usually made, they show as a honeycomb where a surface follows them.
float billowsOf(float3 p, int cells, bool varied) {
    float3 scaled = p * float(cells);
    int3 home = int3(floor(scaled));
    float nearest = 1e9;
    for (int z = -1; z <= 1; ++z) {
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                int3 cell = home + int3(x, y, z);
                float3 toPoint = float3(cell) + cellRandom(cell, cells, 17u) - scaled;
                float size = varied ? lerp(0.55, 1.3, cellRandom(cell, cells, 53u).x) : 1.0;
                nearest = min(nearest, length(toPoint) / size);
            }
        }
    }
    return saturate(1.0 - nearest);
}

float billows(float3 p, int cells) { return billowsOf(p, cells, true); }

// Even billows at three sizes, each half the last and counting for less, as the usual recipe
// layers them.
float evenBillows(float3 p, int cells) {
    return billowsOf(p, cells, false) * 0.625 + billowsOf(p, cells * 2, false) * 0.25 + billowsOf(p, cells * 4, false) * 0.125;
}

// Smooth noise that repeats, about -1 to 1.
float smoothNoise(float3 p, int period) {
    float3 scaled = p * float(period);
    float3 whole = floor(scaled);
    int3 home = int3(whole);
    float3 f = scaled - whole;
    float3 blend = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float corners[8];
    for (int i = 0; i < 8; ++i) {
        int3 corner = int3(i & 1, (i >> 1) & 1, (i >> 2) & 1);
        float3 gradient = normalize(cellRandom(home + corner, period, 91u) * 2.0 - 1.0 + 1e-4);
        corners[i] = dot(gradient, f - float3(corner));
    }
    float x00 = lerp(corners[0], corners[1], blend.x), x10 = lerp(corners[2], corners[3], blend.x);
    float x01 = lerp(corners[4], corners[5], blend.x), x11 = lerp(corners[6], corners[7], blend.x);
    return lerp(lerp(x00, x10, blend.y), lerp(x01, x11, blend.y), blend.z) * 1.6;
}

// Smooth noise at several sizes, each half the last and half as strong, 0 to 1.
float smoothLayers(float3 p, int period, int layers) {
    float sum = 0.0, strength = 0.5, total = 0.0;
    for (int i = 0; i < layers; ++i) {
        sum += smoothNoise(p, period << i) * strength;
        total += strength;
        strength *= 0.5;
    }
    return saturate(0.5 + 0.5 * sum / total);
}

// Billows of four sizes, each half the last and standing half as high: lumps on lumps, as a
// cumulus's surface is. 0 to 1, about a half on average.
float lumpsOnLumps(float3 p, int cells) {
    return (billows(p, cells) + 0.5 * billows(p, cells * 2) + 0.25 * billows(p, cells * 4) + 0.125 * billows(p, cells * 8)) / 1.875;
}

// The same with the largest size held back: a cloud's broad shape is its heaps', and its lumps
// are the size below, each about as steep as a ball.
float puffs(float3 p, int cells) {
    return (0.7 * billows(p, cells) + billows(p, cells * 2) + 0.5 * billows(p, cells * 4) + 0.2 * billows(p, cells * 8)) / 2.4;
}

// The billows' box. Red: the lumps a cumulus is heaped from; green and blue: two smooth noises,
// which let the undersides wander and keep the lumps from looking alike; alpha: a slower one, the
// patches where a cloud is fraying.
[shader("compute")]
[numthreads(8, 8, 8)]
void shapeNoiseMain(uint3 id : SV_DispatchThreadID) {
    uint width, height, depth;
    shapeOut.GetDimensions(width, height, depth);
    float3 p = (float3(id) + 0.5) / float3(width, height, depth);
    float4 made = float4(puffs(p, 4), smoothLayers(p, 3, 5), smoothLayers(frac(p.zxy + 0.37), 4, 4), smoothLayers(frac(p.yzx + 0.61), 2, 3));
    // The other noises a cloud's lumps can be made from, each about a half on average like the first:
    // smooth noise alone, and smooth noise swollen by even billows, the blend the usual recipe
    // (Guerrilla's, for Horizon Zero Dawn) builds its clouds from.
    float smooth = smoothLayers(frac(p.yxz + 0.23), 4, 5);
    int kind = noiseKind();
    if (kind == kSmooth) made.r = saturate(0.5 + (smooth - 0.5) * 1.7);
    if (kind == kBlended) made.r = saturate(0.5 + (lerp(evenBillows(p, 4), 1.0, smooth) - 0.74) * 1.6);
    shapeOut[id] = made;
}

// Three smooth noises at a point, one for each direction: what swirlAt turns into a swirl.
float3 threeNoises(float3 p) {
    return float3(smoothNoise(p, 2) + 0.5 * smoothNoise(frac(p + 0.31), 4), smoothNoise(frac(p.yzx + 0.57), 2) + 0.5 * smoothNoise(frac(p.yzx + 0.83), 4),
                  smoothNoise(frac(p.zxy + 0.19), 2) + 0.5 * smoothNoise(frac(p.zxy + 0.71), 4));
}

// A direction to push a point that swirls as air does, never bunching up or thinning out (curl
// noise): how the three noises turn about each point.
float3 swirlAt(float3 p, float step) {
    float3 dx = threeNoises(frac(p + float3(step, 0.0, 0.0))) - threeNoises(frac(p - float3(step, 0.0, 0.0)));
    float3 dy = threeNoises(frac(p + float3(0.0, step, 0.0))) - threeNoises(frac(p - float3(0.0, step, 0.0)));
    float3 dz = threeNoises(frac(p + float3(0.0, 0.0, step))) - threeNoises(frac(p - float3(0.0, 0.0, step)));
    return float3(dy.z - dz.y, dz.x - dx.z, dx.y - dy.x) / (2.0 * step);
}

// The detail's box. Red: finer lumps on lumps; green, blue and alpha: a swirl, which bends the
// lumps into wisps where it's read across a wider span.
[shader("compute")]
[numthreads(8, 8, 8)]
void detailNoiseMain(uint3 id : SV_DispatchThreadID) {
    uint width, height, depth;
    detailOut.GetDimensions(width, height, depth);
    float3 p = (float3(id) + 0.5) / float3(width, height, depth);
    float lumps = lumpsOnLumps(p, 2);
    int kind = noiseKind();
    if (kind == kSmooth) lumps = saturate(0.5 + (smoothLayers(frac(p.yxz + 0.47), 2, 4) - 0.5) * 1.7);
    detailOut[id] = float4(lumps, saturate(0.5 + swirlAt(p, 1.0 / float(width)) * 0.04));
}

// How far out from its middle a heap reaches when its middle stands one unit above the clear level,
// in meters; and how far the pattern of heaps is pushed about, which makes their outlines irregular.
static const float kWidest = 1650.0;
static const float kWarp = 700.0;

// One grid's heaps at a point of the square that repeats: each cell has one, strongest at a point
// in the cell and falling away around it, so where two overlap the stronger shows and they join
// without a seam. Each has an outline of its own: most near round, some drawn out up to twice as
// long as wide, each a way of its own, and blunter at one end than the other. All round, a field
// of them looks stamped from one mold. The cells out to `around` away are looked at.
float heapGrid(float2 p, int cells, int around, uint seed, bool large) {
    float2 scaled = p * float(cells);
    int2 home = int2(floor(scaled));
    float cell = kCellSpan / float(cells);
    float highest = -10.0;
    for (int y = -around; y <= around; ++y) {
        for (int x = -around; x <= around; ++x) {
            int2 at = home + int2(x, y);
            float3 random = cellRandom(int3(at, 0), cells, seed);
            float3 outline = cellRandom(int3(at, 1), cells, seed);
            float2 away = (float2(at) + random.xy - scaled) * cell / kWidest;
            float turn = outline.x * 2.0 * kPi;
            float2 along = float2(dot(away, float2(cos(turn), sin(turn))), dot(away, float2(-sin(turn), cos(turn))));
            float drawnOut = lerp(1.0, 2.0, outline.y * sqrt(outline.y));
            float out2 = along.x * along.x / drawnOut + along.y * along.y * drawnOut;
            out2 *= 1.0 + 0.45 * outline.z * along.x / sqrt(dot(away, away) + 1e-4);
            // Many weak heaps and few strong ones; the large grid's can be stronger still.
            float strength = large ? 0.2 + random.z * random.z * 1.3 : pow(random.z, 2.4) * 1.08;
            highest = max(highest, strength - out2);
        }
    }
    return highest;
}

// How strongly clouds stand at a point, seen from above: small heaps close together and large ones
// far apart, the whole pattern pushed about so no outline is smooth: more in some stretches, where
// clouds are ragged, and less in others, where they're compact.
float heapsAt(float2 p) {
    float2 push = float2(smoothLayers(float3(p, 0.13), 14, 4), smoothLayers(float3(p, 0.61), 14, 4)) - 0.5;
    float ragged = lerp(0.55, 1.45, smoothstep(0.35, 0.65, smoothLayers(float3(p, 0.81), 7, 2)));
    float2 pushed = p + push * 2.0 * kWarp * ragged / kCellSpan;
    // Clouds gather: over several kilometers, a stretch of larger ones, then a stretch of small ones
    // and gaps. Evenly strewn, a field of them looks laid out.
    float gathering = (smoothLayers(float3(p, 0.53), 5, 3) - 0.5) * 0.55;
    return max(heapGrid(pushed, 33, 2, 5u, false), heapGrid(pushed, 10, 1, 23u, true)) + gathering;
}

// Where clouds stand, seen from above. Red: how strongly; green: how fast that changes across the
// ground, per kWidest meters; blue: smooth noise, by which clouds stand taller here and flatter there.
[shader("compute")]
[numthreads(8, 8, 1)]
void weatherMain(uint3 id : SV_DispatchThreadID) {
    uint width, height;
    weatherOut.GetDimensions(width, height);
    float2 p = (float2(id.xy) + 0.5) / float2(width, height);
    float2 texel = 1.0 / float2(width, height);
    float2 change = float2(heapsAt(p + float2(texel.x, 0.0)) - heapsAt(p - float2(texel.x, 0.0)),
                           heapsAt(p + float2(0.0, texel.y)) - heapsAt(p - float2(0.0, texel.y))) / (2.0 * texel * kCellSpan);
    weatherOut[id.xy] = float4(heapsAt(p), length(change) * kWidest, smoothLayers(float3(p, 0.37), 12, 4), 1.0);
}

// ---------------------------------------------------------------------------------------------
// Where the cloud is.

// A cloud's shape, in meters. Its lumps stand this far in or out of its smooth outline for each
// unit of the noise: the large ones from the billows' box, a smooth swell with them, the finer ones
// from the detail's box, and the finest, near the camera.
static const float kLobes = 810.0;
static const float kSwell = 220.0;
static const float kFrayLobes = 170.0;
static const float kFinestLobes = 47.0;
// Wisps: where a cloud is fraying, thin veils of it trail out past its surface as far as kWispReach,
// bent by a swirl that repeats every kSwirlSpan and pushes points as far as kSwirl.
static const float kWispReach = 170.0;
static const float kWispThick = 0.36;  // how thick a veil is, against the cloud itself
static const float kSwirlSpan = 760.0;
static const float kSwirl = 90.0;
// The furthest the finer lumps move the surface, and the furthest anything reaches past a cloud's
// smooth outline.
static const float kFrayReach = 0.5 * (kFrayLobes + kFinestLobes);
static const float kReach = 0.5 * (kLobes + kSwell) + kFrayReach + kWispReach;
// A cloud's underside: the cloud stands on a level that wanders up and down by about kBaseWobble;
// its underside sags and lifts by kBaseSag, hangs in pouches under the cloud's large lumps by
// kBaseBulge, and rises by up to kRimLift toward the rim, though never through most of the cloud
// above it, so a cloud's edge tapers from below as well as from above, rounded like the rest of it
// rather than a slab's; wisps hang from it, it thickens over kBaseSoft, and near it the
// cloud's edge is tucked in by kUndercut, fading out by kUndercutHeight above, so a cloud is
// widest a little above its base, not at it.
static const float kBaseWobble = 45.0;
static const float kBaseSag = 90.0;
static const float kBaseBulge = 110.0;
static const float kRimLift = 170.0;
static const float kBaseWisps = 30.0;
static const float kBaseSoft = 60.0;
static const float kUndercut = 50.0;
static const float kUndercutHeight = 150.0;
// How high a heap one unit above the clear level stands, as a share of the layer's thickness:
// with kWidest, what makes a cloud about twice as wide as it's tall.
static const float kTall = 0.6;
// How a heap's height follows its strength: 2 makes a dome, flat on top; lower, more of a peak.
static const float kPeaked = 1.5;
// The lowest a cloud hangs below the layer's own base.
static const float kBelow = 2.0 * kBaseWobble + 0.5 * (kBaseSag + kBaseBulge + kBaseWisps);

// The heaps over a point of the ground.
struct Column {
    float excess;  // how far above the clear level they stand: above 0 under a cloud, most at its middle
    float slope;   // how fast that changes across the ground, per meter
    float tall;    // how tall clouds stand here, times the usual
};

Column columnAt(float2 xz) {
    float2 at = xz - clouds.drift.xy;
    float3 here = weather.SampleLevel(at / kCellSpan, 0.0).rgb;
    // More cloud in some regions and less in others, slowly.
    float regions = shapeNoise.SampleLevel(float3(at.y, 0.37 * kRegionSpan, -at.x) / kRegionSpan, 0.0).g;
    Column column;
    column.excess = here.r - (1.0 - clouds.layer.z) + (regions - 0.5) * 0.35;
    column.slope = here.g / kWidest;
    // Taller here and flatter there, a whole cloud at a time: the noise is slower than a cloud is wide.
    column.tall = lerp(0.5, 1.9, smoothstep(0.32, 0.68, here.b));
    return column;
}

// Whether a column is clear from the bases to the tops, whatever the lumps add.
bool clearColumn(Column column) {
    float lift = kReach / (kTall * clouds.layer.y * column.tall);
    return -column.excess > kReach * sqrt(column.slope * column.slope + 1e-8) + max(lift * lift, lift);
}

// How far inside a cloud's shape a point is, in meters, before the finer lumps roughen its surface:
// 0 on the surface, above 0 inside. `p` is across the ground (x, z) and, in y, meters above the
// layer's base; `column` is columnAt there; `level` picks how blurred the noise is read, for points
// far off. `aboveBase` comes back as the point's height above the cloud's own underside there, and
// `wispy` as how much the cloud is fraying there, 0 to 1.
//
// A cloud is a heap: the further its column stands above the clear level (`excess`), the higher it
// reaches, so each heap is a rounded peak, taller the wider it is, small ones flat and large ones
// towering, and overlapping heaps make one cloud of several peaks. Lumps then stand out of it and
// bite into it.
float insideAt(float3 p, Column column, float level, out float aboveBase, out float wispy) {
    float thickness = clouds.layer.y;
    aboveBase = 0.0;
    wispy = 0.0;
    if (p.y <= -kBelow || p.y >= thickness) return -1e4;
    float3 at = float3(p.x - clouds.drift.x, p.y, p.z - clouds.drift.y);
    float4 noise = shapeNoise.SampleLevel(at / kShapeSpan, level);
    // The heap stands on the wandering level; the underside's own relief cuts into it from below,
    // leaving its top as it is.
    float standing = p.y - (noise.g - 0.5) * 4.0 * kBaseWobble;
    float tallest = kTall * thickness * column.tall;
    float rim = 1.0 - smoothstep(0.0, 0.3, column.excess);
    float lift = min(kRimLift * rim * rim, 0.6 * tallest * pow(max(column.excess, 0.0), 1.0 / kPeaked) + 60.0);
    aboveBase = standing + (noise.b - 0.5) * kBaseSag + (noise.r - 0.5) * kBaseBulge - lift;
    float z = max(standing, 0.0);
    // Heights squeezed in under the layer's top, so the tallest clouds round off below it.
    float free = 0.7 * thickness, rest = thickness - free;
    float squeezed = z < free ? z : free - rest * log(max(1.0 - (z - free) / rest, 1e-4));
    float rise = squeezed / tallest;
    // Fraying in patches, less toward a heap's crown, where a cloud is still growing and its lumps
    // are crisp; and along the foot of its rim.
    float crown = z / max(tallest * pow(max(column.excess, 0.0), 1.0 / kPeaked), 150.0);
    float patches = smoothstep(0.5, 0.68, noise.a) * (1.0 - 0.8 * smoothstep(0.45, 0.85, crown));
    float foot = (1.0 - smoothstep(0.02, 0.12, column.excess)) * (1.0 - smoothstep(120.0, 350.0, z));
    wispy = max(patches, foot);
    float tucked = saturate(1.0 - z / kUndercutHeight);
    float heap = column.excess - column.slope * kUndercut * tucked * tucked - pow(rise, kPeaked);
    // From the heap's own units to meters: by how fast they change here, across and up.
    float climbing = kPeaked * pow(max(rise, 1e-4), kPeaked - 1.0) / tallest;
    float steep = sqrt(column.slope * column.slope + climbing * climbing + 1e-8);
    return heap / steep + kLobes * (noise.r - 0.5) + kSwell * (noise.b - 0.5);
}

// Whether a point that far inside a cloud's shape may hold cloud, once the finer lumps have moved
// its surface and wisps trail from it.
bool mayHoldCloud(float inside, float wispy) { return inside > -(kFrayReach + kWispReach * wispy); }

// How much cloud a point holds, 0 to 1, that far inside and that high above the underside, where
// steps are `fine` meters apart: none outside, thickening to full over a few meters near the top,
// where a cloud is growing and crisp, and over more lower down; never over less than a step, so far
// clouds come out soft rather than grainy; and thinning away downward to the underside.
float cloudFrom(float inside, float aboveBase, float fine) {
    float edge = max(lerp(18.0, 7.0, saturate(aboveBase / 400.0)), fine);
    return saturate(inside / edge) * saturate(aboveBase / max(kBaseSoft, fine));
}

// How much cloud is at a point, 0 to 1, from insideAt there: finer lumps move the surface in and
// out, turned inside out near the underside, where they make it ragged, and near the camera lumps
// a few meters across roughen it further. Where the cloud is fraying (`wispy`), the lumps are bent
// by the swirl, and thin veils of cloud trail out past the surface along the walls between them.
// `lumps` comes back as the finer lumps' noise there: high on a lump, low in the crease between two.
float cloudAt(float inside, float aboveBase, float wispy, float3 p, float level, float fine, out float lumps) {
    float3 at = float3(p.x - clouds.drift.x, p.y, p.z - clouds.drift.y);
    if (wispy > 0.0) at += (detailNoise.SampleLevel(at / kSwirlSpan, 0.0).gba - 0.5) * 2.0 * kSwirl * wispy;
    // Read blurred to the size of a step, so lumps finer than the steps average out rather than
    // show as speckle.
    lumps = detailNoise.SampleLevel(at / kDetailSpan, max(log2(fine / (kDetailSpan / 32.0)) + 0.5, 0.0)).r;
    // Underneath, the lumps are turned inside out and held back: an underside is dull and even.
    float hanging = saturate(1.0 - aboveBase / 160.0);
    float moved = inside + kFrayLobes * (lerp(lumps, 1.0 - lumps, hanging) - 0.5) * (1.0 - 0.6 * hanging);
    float near = saturate((40.0 - fine) / 30.0);
    float finest = 0.5;
    if (near > 0.0) {
        finest = detailNoise.SampleLevel(at / kFinestSpan, 0.0).r;
        moved += kFinestLobes * (finest - 0.5) * near;
    }
    float under = aboveBase + (lumps - 0.5) * kBaseWisps;
    float cloud = cloudFrom(moved, under, fine);
    if (wispy > 0.0 && cloud < 1.0) {
        // Thinning with distance from the surface, and only as thin sheets where the lumps' noise
        // passes one level, which the swirl has curled: seen edge on, strands. Finer ones near the
        // camera; never thinner than a step, so far off they blur into a faint haze. The owner's
        // pick: at times they read as fern frost on glass, but blurred, or drawn out along the
        // wind into fibres, they were worse.
        float fringe = saturate(1.0 + moved / (kWispReach * wispy));
        float walls = lerp(lumps, 0.6 * lumps + 0.4 * finest, near);
        float thin = max(0.05, fine * 0.004);
        float sheet = 1.0 - smoothstep(0.4 * thin, thin, abs(walls - 0.42));
        float veil = sheet * fringe * sqrt(fringe) * saturate((under + 40.0) / 40.0) * (0.05 / thin);
        cloud = max(cloud, kWispThick * veil);
    }
    // For shading: no creases underneath.
    lumps = lerp(lumps, 0.65, hanging);
    return cloud;
}

// ---------------------------------------------------------------------------------------------
// The layer's shape: a shell around the Earth.

// The height of the point `t` meters along a sight line that starts at height `h` and climbs at
// `rise` (the direction's y), over a round Earth. Worked out from small numbers only, so it's
// exact to centimeters, where the distance to the Earth's middle would round to half a meter.
float heightAlong(float h, float rise, float t) {
    float a = kEarthRadius + h;
    float x = (2.0 * rise * t + t * t / a) / a;
    return h + a * x / (1.0 + sqrt(1.0 + x));
}

// Where along such a sight line it is at height `level`: the nearer and the farther distance,
// either of which may be behind the start. False if it never is.
bool crossings(float h, float rise, float level, out float nearer, out float farther) {
    float a = kEarthRadius + h;
    float b = a * rise;
    float c = (h - level) * (2.0 * kEarthRadius + h + level);
    float discriminant = b * b - c;
    nearer = 0.0;
    farther = 0.0;
    if (discriminant < 0.0) return false;
    float root = sqrt(discriminant);
    float q = -(b + (b >= 0.0 ? root : -root));
    float other = q != 0.0 ? c / q : 0.0;
    nearer = min(q, other);
    farther = max(q, other);
    return true;
}

// The stretch of a sight line inside the layer, from `start` to `end` meters along it.
bool layerSpan(float h, float rise, float base, float top, out float start, out float end) {
    float n0, f0, n1, f1;
    bool meetsBases = crossings(h, rise, base, n0, f0);
    bool meetsTops = crossings(h, rise, top, n1, f1);
    start = 0.0;
    end = 0.0;
    if (h < base) {
        // From underneath: in through the bases, out through the tops.
        start = f0;
        end = f1;
        return true;
    }
    if (h > top) {
        // From above: in through the tops, out through the bases or, skimming, the tops again.
        if (!meetsTops || n1 <= 0.0) return false;
        start = n1;
    }
    end = meetsBases && n0 > 0.0 ? n0 : f1;
    return true;
}

// ---------------------------------------------------------------------------------------------
// The light.

// The sun's light reaching a height, where the sun stands at cosine `mu` from straight up there:
// through the air, reddening as it sinks, and gone once the Earth is in the way, the edge of its
// shadow softened as atmosphere.slang's is. Clouds are still lit from below after sunset on the ground.
float3 sunAt(float height, float mu) {
    float r = kGroundRadius + max(height, 0.0) * 0.001;
    float horizon = -sqrt(max(1.0 - (kGroundRadius / r) * (kGroundRadius / r), 0.0));
    float lit = smoothstep(horizon - 0.005, horizon + 0.005, mu);
    if (lit <= 0.0) return 0.0;
    return frame.sunColor.rgb * transmittance.SampleLevel(transmittanceUv(r, max(mu, horizon + 0.005)), 0.0).rgb * lit;
}

float henyeyGreenstein(float cosine, float g) {
    return (1.0 - g * g) / (4.0 * kPi * pow(max(1.0 + g * g - 2.0 * g * cosine, 1e-4), 1.5));
}

// How much of the light arriving at a droplet it sends on at an angle: mostly straight on, which
// makes thin edges blaze with the sun behind them, and a little back. `spread` below 1 evens it
// out, as light that has bounced several times has forgotten where it came from.
float phase(float cosine, float spread) {
    return 0.2 * henyeyGreenstein(cosine, -0.25 * spread) + 0.5 * henyeyGreenstein(cosine, 0.65 * spread) +
           0.3 * henyeyGreenstein(cosine, 0.9 * spread);
}

// How much cloud lies between a point and the sun, as optical depth: a few samples toward it, each
// twice as far as the last. The nearest two have the finer lumps, which is what shades one lump
// with the next; further off they'd make no difference.
float depthTowardSun(float3 p, float3 toSun, float level) {
    int count = int(clouds.march.y);
    float depth = 0.0;
    float reach = 0.0, stride = 28.0;
    for (int i = 0; i < count; ++i) {
        float3 at = p + toSun * (reach + stride * 0.5);
        float aboveBase, wispy;
        float inside = insideAt(at, columnAt(at.xz), level + float(i) * 0.5, aboveBase, wispy);
        float unused;
        depth += (i < 2 && mayHoldCloud(inside, wispy) ? cloudAt(inside, aboveBase, wispy, at, level, stride, unused) : cloudFrom(inside, aboveBase, stride)) * stride;
        reach += stride;
        stride *= 2.0;
    }
    return depth * kExtinction * clouds.layer.w;
}

// The average density, against the ground's, of a kind of air that thins out over `scale` meters
// of height, along a straight path from height h0 to h1.
float meanAir(float h0, float h1, float scale) {
    float d = (h1 - h0) / scale;
    float along = abs(d) < 1e-3 ? 1.0 - 0.5 * d : (1.0 - exp(-d)) / d;
    return exp(-h0 / scale) * along;
}

// How much light gets through the air between the camera at height h0 and a point `distance`
// meters off at height h1.
float3 throughAir(float h0, float h1, float distance) {
    h0 = max(h0, 0.0);
    h1 = max(h1, 0.0);
    float3 extinction = kRayleighScattering * meanAir(h0, h1, kRayleighHeight * 1000.0) +
                        kMieExtinction * meanAir(h0, h1, kMieHeight * 1000.0);
    return exp(-extinction * distance * 0.001);
}

// ---------------------------------------------------------------------------------------------
// The clouds' shadows.

// How much of the sun's light gets down through the cloud layer, 0 to 1, along the ray of sunlight
// that crosses the bases' height at each point of a square of ground: the cloud along it, in even
// steps, without the finer lumps, which a shadow's edge doesn't show.
[shader("fragment")]
float4 shadeFragment(VertexOutput input) : SV_Target {
    float2 across = clouds.shade.xy + input.screen * 0.5 / clouds.shade.z;
    float3 sunward = clouds.shadeSun.xyz;
    float path = (clouds.layer.y + kBelow) / sunward.y;
    int count = clamp(int(ceil(path / 160.0)), 12, 40);
    float stride = path / float(count);
    float level = clamp(log2(stride / kShapeTexel), 0.0, 5.0);
    float3 lowest = float3(across.x, 0.0, across.y) - sunward * (kBelow / sunward.y);
    float depth = 0.0;
    for (int i = 0; i < count && depth < 120.0; ++i) {
        float3 p = lowest + sunward * (stride * (float(i) + 0.5));
        Column column = columnAt(p.xz);
        if (clearColumn(column)) continue;
        float aboveBase, wispy;
        float inside = insideAt(p, column, level, aboveBase, wispy);
        depth += cloudFrom(inside, aboveBase, min(stride, 100.0)) * stride;
    }
    return exp(-depth * kExtinction * clouds.layer.w);
}

// How much of the sun's light reaches a point through the clouds, 0 to 1, from the shadow picture:
// `p` is in the world, its y meters above the ground; `blur` is how many meters to average the
// shadows over there; `average` is the whole picture's, which points beyond its square get. Right
// under the bases; fading to full light up through the layer, where a cloud works out its own shade.
float shadeAt(float3 p, float blur, float average) {
    float3 sunward = clouds.shadeSun.xyz;
    float2 across = p.xz + sunward.xz * ((clouds.layer.x - p.y) / sunward.y);
    float2 uv = (across - clouds.shade.xy) * clouds.shade.z + 0.5;
    float2 off = abs(uv - 0.5) * 2.0;
    float edge = max(off.x, off.y);
    float shade = average;
    if (edge < 1.0) {
        float level = max(log2(blur * clouds.shade.z * 768.0), 0.0);  // the picture's points are 1/768 of its square
        shade = lerp(shadePicture.SampleLevel(uv, level).r, average, max(smoothstep(0.8, 1.0, edge), 1.0 - clouds.shade.w));
    }
    return lerp(shade, 1.0, saturate((p.y - clouds.layer.x) / clouds.layer.y));
}

// How far sunbeams are followed from the camera, in meters, and in how many steps.
static const float kBeamReach = 24000.0;
static const int kBeamSteps = 16;

// A number from 0 to 1 for each pixel, as different as can be from its neighbors': it shifts where
// each sight line's steps fall, so their gaps show as fine grain rather than as bands.
float grain(float2 pixel) { return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715)))); }

struct VertexOutput {
    float4 position : SV_Position;
    float2 screen : SCREEN;  // -1 to 1 across the screen
};

[shader("vertex")]
VertexOutput vertexMain(uint vertex : SV_VulkanVertexID) {
    // One triangle big enough to cover the screen.
    float2 corner = float2(float((vertex << 1) & 2), float(vertex & 2)) * 2.0 - 1.0;
    VertexOutput output;
    output.position = float4(corner, 0.0, 1.0);
    output.screen = corner;
    return output;
}

float4 unproject(float2 screen, float depth) {
    return frame.inverseViewProjection[0] * screen.x + frame.inverseViewProjection[1] * screen.y
         + frame.inverseViewProjection[2] * depth + frame.inverseViewProjection[3];
}

// One sight line through the clouds. Gives the light they send to the camera (rgb, exposed for
// the frame) and how much of what's behind them still shows (alpha).
[shader("fragment")]
float4 marchFragment(VertexOutput input) : SV_Target {
    float3 camera = frame.cameraPosition.xyz;
    float4 far = unproject(input.screen, 0.0);
    float3 direction = normalize(far.xyz - camera * far.w);
    // Nothing behind what the scene drew here: its depth, 0 where it drew nothing.
    float limit = 1e12;
    float depth = sceneDepth.SampleLevel(input.screen * 0.5 + 0.5, 0.0).r;
    if (depth > 0.0) {
        float4 drawn = unproject(input.screen, depth);
        limit = length(drawn.xyz / drawn.w - camera);
    }

    float h = max(camera.y, 0.5);
    float base = clouds.layer.x, thickness = clouds.layer.y;
    float start, end;
    bool reaches = layerSpan(h, direction.y, base - kBelow, base + thickness, start, end);
    float groundNear, groundFar;
    bool meetsGround = crossings(h, direction.y, 0.0, groundNear, groundFar) && groundNear > 0.0;
    if (meetsGround) end = min(end, groundNear);
    end = min(end, limit);
    reaches = reaches && end > start;

    // Through clear air the steps are long, and longer with distance, where the same cloud covers
    // fewer pixels; longer still where the stretch is too long for the steps allowed. On meeting
    // cloud the line goes back a step and walks in finely, since a cloud's lit skin is thin: a step
    // too far inside it finds the light already gone, which shows as grain.
    float allowed = max(clouds.march.x, 8.0);
    float longest = thickness / 40.0;
    float growth = max(0.012, pow(end / max(start, 500.0), 1.0 / allowed) - 1.0);
    // A cloud pixel's width a meter away: fine steps and the noise's blur follow it.
    float pixel = clouds.picture.z;

    float3 toSun = normalize(frame.sunDirection.xyz);
    float towardSun = dot(direction, toSun);
    Lighting light = lighting[0];
    // The sky's light on a cloud, as it sends it on after many bounces: about what a white surface
    // would, most of what falls on it. It comes from the half of the sky a side of the cloud looks
    // out on: the half toward the sun, or the half away from it, which at dusk is the blue and
    // violet that fills a cloud's shade while its sunward side is lit orange. And from below, the
    // ground's light.
    float3 level = normalize(float3(toSun.x, 0.0, toSun.z) + float3(1e-4, 0.0, 0.0));
    float3 across = float3(-level.z, 0.0, level.x);
    float3 overhead = skyLight(skyView, float3(0.0, 1.0, 0.0));
    float3 skyToward = (overhead + skyLight(skyView, normalize(level + float3(0.0, 0.4, 0.0))) +
                        skyLight(skyView, normalize(level * 0.5 + across * 0.87 + float3(0.0, 0.7, 0.0))) +
                        skyLight(skyView, normalize(level * 0.5 - across * 0.87 + float3(0.0, 0.7, 0.0)))) * (0.25 * kSkyFill);
    float3 skyAway = (overhead + skyLight(skyView, normalize(-level + float3(0.0, 0.4, 0.0))) +
                      skyLight(skyView, normalize(-level * 0.5 + across * 0.87 + float3(0.0, 0.7, 0.0))) +
                      skyLight(skyView, normalize(-level * 0.5 - across * 0.87 + float3(0.0, 0.7, 0.0)))) * (0.25 * kSkyFill);
    float3 fromBelow = light.skyBelow.rgb * 0.8 / kPi;
    float density = clouds.layer.w;
    float a = kEarthRadius + h;

    float3 scattered = 0.0;
    float through = 1.0;
    float distanceSum = 0.0, weight = 0.0;
    float t = start + max(longest, start * growth) * grain(input.position.xy);
    float clearAt = start;  // the last point found clear
    bool walking = false;   // finely, in or just past cloud
    int misses = 0;         // fine steps since the last that found cloud
    for (int i = 0; reaches && i < int(allowed) && t < end; ++i) {
        float stride = max(longest, t * growth);
        float fine = clamp(t * pixel * 1.5, 7.0, stride);
        float level = clamp(log2(fine / kShapeTexel), 0.0, 5.0);
        float height = heightAlong(h, direction.y, t);
        float3 p = float3(camera.x + direction.x * t, height - base, camera.z + direction.z * t);
        Column column = columnAt(p.xz);
        if (clearColumn(column)) {
            // Clear from the bases to the tops: nothing to add, and a longer step to the next look.
            walking = false;
            clearAt = t;
            t += stride * 2.0;
            continue;
        }
        float aboveBase, wispy;
        float inside = insideAt(p, column, level, aboveBase, wispy);
        bool held = mayHoldCloud(inside, wispy);
        if (held && !walking) {
            // Into a cloud: where exactly, by halving the stretch since the last clear point, so
            // neighboring sight lines start walking at the same depth under its surface.
            float outside = clearAt, within = t;
            for (int halving = 0; halving < 4; ++halving) {
                float middle = 0.5 * (outside + within);
                float3 m = float3(camera.x + direction.x * middle, heightAlong(h, direction.y, middle) - base, camera.z + direction.z * middle);
                float unused, wispyThere;
                float insideThere = insideAt(m, columnAt(m.xz), level, unused, wispyThere);
                if (mayHoldCloud(insideThere, wispyThere)) within = middle;
                else outside = middle;
            }
            walking = true;
            misses = 0;
            t = within + fine * 0.5;
            continue;
        }
        float lumps = 0.5;
        float cloud = held ? cloudAt(inside, aboveBase, wispy, p, level, fine, lumps) : 0.0;
        if (!held) clearAt = t;
        if (cloud > 0.002) {
            misses = 0;
            float extinction = cloud * kExtinction * density;
            float sunDepth = depthTowardSun(p, toSun, level);
            // Where the sun stands as seen from this point, further round the Earth than the camera.
            float mu = (a * toSun.y + t * towardSun) / (kEarthRadius + height);
            float3 sun = sunAt(height, mu);
            // Light bounces from droplet to droplet many times inside a cloud, which is why one is
            // white all through rather than lit only on its skin. Each bounce is taken as a weaker
            // light that reaches deeper and has spread out more.
            float direct = 0.0;
            float strength = 1.0, reach = 1.0, spread = 1.0;
            for (int bounce = 0; bounce < 7; ++bounce) {
                direct += strength * phase(towardSun, spread) * exp(-sunDepth * reach);
                strength *= 0.72;
                reach *= 0.5;
                spread *= 0.5;
            }
            // The sky reaches less of a crease between lumps than of a lump's crown.
            float up = saturate(aboveBase / 400.0);
            float open = lerp(0.45, 1.0, smoothstep(0.3, 0.65, lumps));
            // The sunward half of the sky where little cloud lies toward the sun, the other half in the shade.
            float3 fromSky = lerp(skyAway, skyToward, exp(-sunDepth * 0.35));
            float3 source = sun * direct * lerp(0.8, 1.0, open) + (fromSky * lerp(0.35, 1.0, up) + fromBelow * lerp(1.0, 0.3, up)) * open;
            float stepThrough = exp(-extinction * fine);
            float added = through * (1.0 - stepThrough);
            scattered += source * added;
            distanceSum += t * added;
            weight += added;
            through *= stepThrough;
            if (through < 0.004) {
                through = 0.0;
                break;
            }
        } else if (walking && !held && ++misses > 6) {
            // Out the far side for a while: back to long steps.
            walking = false;
        }
        t += walking ? fine : stride;
    }

    // The air between the camera and the cloud: light lost on the way, and the air's own glow. The
    // sky picture has the glow of the whole sight line, to the ground or out of the air; the cloud
    // hides the part behind it, leaving the share the air in front makes of it.
    float3 wholeLine = meetsGround ? throughAir(h, 0.0, groundNear) : transmittanceToward(transmittance, cameraRadius(camera.y), direction.y);
    float3 glow = skyLight(skyView, direction);
    float3 color = 0.0;
    if (weight > 0.0) {
        float distance = distanceSum / weight;
        float3 air = throughAir(h, heightAlong(h, direction.y, distance), distance);
        float3 inFront = saturate((1.0 - air) / max(1.0 - wholeLine, 1e-3));
        color = scattered * air + glow * inFront * (1.0 - through);
    }

    // Sunbeams. The air under the clouds glows with the sunlight it scatters toward the camera, and
    // the sky and the haze drawn over the scene have that glow as if no cloud stood in the sun's
    // way. Along the stretch of the sight line under the bases' height, the share of that glow made
    // in a cloud's shadow is taken back out, which leaves the lit air between shadows standing out
    // as beams. The air is clear, so they're faint except toward the sun; damp air under the clouds
    // (Clouds::haze), which is hazier than the air above them, scatters more of the sunlight
    // crossing it and shows them from the side as well.
    float fromBases, toBases;
    bool meetsBases = crossings(h, direction.y, base, fromBases, toBases);
    float beamStart = 0.0, beamEnd = 0.0;
    if (h < base) beamEnd = toBases;
    else if (meetsBases && fromBases > 0.0) {
        beamStart = fromBases;
        beamEnd = toBases;
    }
    beamEnd = min(min(beamEnd, limit), kBeamReach);
    if (meetsGround) beamEnd = min(beamEnd, groundNear);
    if (clouds.march.w > 0.5 && beamEnd > beamStart + 1.0) {
        float stretch = beamEnd - beamStart;
        float average = shadePicture.SampleLevel(float2(0.5, 0.5), 16.0).r;
        float rayleigh = rayleighPhase(towardSun), forward = miePhase(towardSun);
        float damp = clouds.shadeSun.w;
        float shift = grain(input.position.xy + 31.7);
        float acrossShadows = length(direction.xz - clouds.shadeSun.xz * (direction.y / clouds.shadeSun.y));
        float3 glowing = 0.0, glowingShaded = 0.0;  // the sunlight the air sends to the camera, and the part from shaded air
        float3 dampLit = 0.0, dampAll = 0.0;        // the same for the damp air's haze
        for (int i = 0; i < kBeamSteps; ++i) {
            // Closer together near the camera, where a shadow's edge covers more of the picture.
            float along = (float(i) + shift) / float(kBeamSteps);
            float at = beamStart + stretch * along * along;
            float height = heightAlong(h, direction.y, at);
            // Shadows are averaged over how far the gap to the next step carries the sight line
            // across them: read sharp, the steps would miss some and catch others, which shows as
            // a pattern. Looking along the sunlight it stays in one shadow or one beam, which is
            // why beams show best fanning out from the sun.
            float gap = stretch * 2.0 * along / float(kBeamSteps) * acrossShadows;
            float lit = shadeAt(float3(camera.x + direction.x * at, height, camera.z + direction.z * at), gap, average);
            float hazeHere = kMieScattering * exp(-height / (kMieHeight * 1000.0));
            float3 reaching = throughAir(h, height, at) * along;
            float3 sentOn = (kRayleighScattering * (exp(-height / (kRayleighHeight * 1000.0)) * rayleigh) + hazeHere * forward) * reaching;
            glowing += sentOn;
            glowingShaded += sentOn * (1.0 - lit);
            float3 dampHere = reaching * (hazeHere * exp(-damp * hazeHere * (kMieExtinction / kMieScattering) * (at - beamStart) * 0.001));
            dampLit += dampHere * lit;
            dampAll += dampHere;
        }
        // Under the clouds the stretch is in front of them; from above, behind.
        float behind = h < base ? 1.0 : through;
        if (damp > 0.0) {
            // The damp air's own light, from the sun where it's lit and from all round everywhere,
            // and what it hides of everything behind it.
            float middle = heightAlong(h, direction.y, 0.5 * (beamStart + beamEnd));
            float3 around = (light.skyAbove.rgb + light.skyBelow.rgb) * (0.5 / kPi);
            float3 dampLight = (sunAt(middle, toSun.y) * forward * dampLit + around * dampAll) * (damp * stretch * 2.0 / float(kBeamSteps) * 0.001);
            float dampThrough = exp(-damp * kMieExtinction * exp(-middle / (kMieHeight * 1000.0)) * stretch * 0.001);
            if (h < base) color *= dampThrough;
            color += dampLight * behind;
            through *= dampThrough;
        }
        // Most of the air's glow is sunlight scattered once, which a shadow takes away; the rest has
        // bounced about the sky and fills shadows too.
        float3 stretchShare = saturate((throughAir(h, heightAlong(h, direction.y, beamStart), beamStart) -
                                        throughAir(h, heightAlong(h, direction.y, beamEnd), beamEnd)) / max(1.0 - wholeLine, 1e-3));
        color -= glow * stretchShare * (0.8 * behind) * (glowingShaded / max(glowing, 1e-12));
    }
    return float4(clamp(color * light.exposure.x, -60000.0, 60000.0), through);
}

// Lays the cloud picture over the scene: for each of the scene's pixels, the cloud picture's four
// nearest, leaving out those whose sight line stopped at something much nearer or farther than
// what this pixel shows, so clouds don't smear across the edge of a mountain in front of them.
[shader("fragment")]
float4 blendFragment(VertexOutput input) : SV_Target {
    float2 uv = input.screen * 0.5 + 0.5;
    float2 size = clouds.picture.xy;
    float depth = sceneDepth.SampleLevel(uv, 0.0).r;
    float2 at = uv * size - 0.5;
    float2 corner = floor(at);
    float2 f = at - corner;
    float4 sum = 0.0, closest = float4(0.0, 0.0, 0.0, 1.0);
    float total = 0.0, least = 1e9;
    for (int i = 0; i < 4; ++i) {
        float2 offset = float2(float(i & 1), float(i >> 1));
        float2 texel = (clamp(corner + offset, 0.0, size - 1.0) + 0.5) / size;
        float4 cloud = cloudPicture.SampleLevel(texel, 0.0);
        float its = sceneDepth.SampleLevel(texel, 0.0).r;
        float apart = abs(its - depth) / max(max(its, depth), 1e-20);
        float share = lerp(1.0 - f.x, f.x, offset.x) * lerp(1.0 - f.y, f.y, offset.y);
        if (apart < least) {
            least = apart;
            closest = cloud;
        }
        if (apart < 0.1) {
            sum += cloud * share;
            total += share;
        }
    }
    return total > 1e-3 ? sum / total : closest;
}
