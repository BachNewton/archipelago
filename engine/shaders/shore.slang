// The water of the last stretch before land, worked out on the GPU (see shore_data.slang): shallow
// water flowing over the ground's own heights, in squares of points that follow the camera.
//
// Each point of a square is a column of water standing on the ground there; between each two
// columns, how fast the water crosses. A step moves the water the way it's already going and
// the way the surface slopes, slowed by the ground under thin water (flowMain), then fills and
// empties the columns by what crossed (fillMain): the shallow water equations, after Chentanez and
// Müller's solver (2010) and Stelling and Duinmeijer's (2003), with ground running dry and wet again.
// Shallow water alone runs every wave as fast as the square root of gravity times depth, far too
// fast in deep water, so the depth a wave feels is the one that gives the sea's main waves their true
// speed at each depth (`felt`).
//
// Once a frame, what the water leaves is moved on (carryMain, settleMain): its foam, the patterns
// the foam is drawn with, the surface as the water and the ground draw it, and how high it reached.

#include "shore_data.slang"

[[vk::binding(0, 0)]] ConstantBuffer<ShoreData> shore;
// Per square: each column's depth, how fast the water crosses to the next column along x and along
// z, meters a second, and the seconds since it was under water.
[[vk::binding(1, 0)]] [[vk::image_format("rgba32f")]] RWTexture2DArray<float4> columns;
// After a step's first half, before the columns take it up: how much water crosses to the next
// column along x and along z (square meters a second, of the depth a wave feels), and how fast.
[[vk::binding(2, 0)]] [[vk::image_format("rgba32f")]] RWTexture2DArray<float4> crossing;
// The ground under each column, above the calm water's level, and how near land it is, 0 to 1.
[[vk::binding(3, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> bed;
// What the water leaves, as it's drawn: foam; the clock since the ground was under water
// (shoreClock); how many columns from water that's drawn as water; and the highest the water
// reached lately, above the calm level.
[[vk::binding(4, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> left;
// The same on its way there: foam, the highest reached, the surface, and how many columns from
// water that's drawn as water.
[[vk::binding(5, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> leftNext;
// Two patterns carried by the flow: how far the water at each point has come since each started afresh.
[[vk::binding(6, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> carried;
[[vk::binding(7, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> carriedNext;
// The surface as it's drawn: its height above the calm level, carried on level into dry ground so
// the waterline falls where it meets the ground; its slope along x and z; and how far the water
// here is left to itself, 0 where it's held to the sea's waves to 1.
[[vk::binding(8, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> surface;
// The sea's main waves where they stand: how far their points have moved sideways (xy), and how
// fast the water moves there (zw).
[[vk::binding(9, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> seaOut;
// The foam's pattern, worked out once.
[[vk::binding(10, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> laceOut;
[[vk::binding(11, 0)]] Sampler2D groundHeights;
// The sea's waves (waves.slang), of which the largest patch is read.
[[vk::binding(12, 0)]] Sampler2DArray waveDisplacement;
[[vk::binding(13, 0)]] Sampler2D sea;
[[vk::binding(14, 0)]] Sampler2DArray leftRead;
[[vk::binding(15, 0)]] Sampler2DArray carriedRead;
[[vk::binding(16, 0)]] Sampler2DArray surfaceRead;

// One step: which square, how many seconds it moves on, whether everything starts afresh, a count of
// frames for what's random, whether each carried pattern starts afresh, the fastest a wave may run
// in this square and the fastest the water itself may (meters a second), and where the square's middle was at the step before (z: 1 if it
// was worked out then).
struct ShoreStep {
    uint level;
    float seconds;
    uint afresh;
    uint frame;
    float2 restart;
    float fastest;
    float swiftest;
    float4 before;
};
[[vk::push_constant]] ConstantBuffer<ShoreStep> step;

static const float kGravity = 9.81;
static const float kPi = 3.14159265;
// How hard the ground drags on water flowing over it.
static const float kFriction = 0.012;
// Ground counts as land from this far above the calm water, meters, looked for in this many
// readings along each way out.
static const float kLandAt = -0.15;
static const uint kLandReadings = 7u;
// Water thinner than this soaks into the ground or dries off it, at this many meters a second.
static const float kFilm = 0.004;
static const float kSeep = 0.003;
// The highest the water reached sinks back this fast, meters a second, as the ground above dries.
static const float kSink = 0.004;
// Foam on the water fades to a third in about this many seconds; left on the ground, in this many.
static const float kFoamFade = 5.0;
static const float kFoamFadeAground = 3.5;

// The same random numbers every run for the same point: a PCG hash.
uint hash(uint v) {
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}
float randomAt(uint2 at, uint salt) { return float(hash(at.x + 8191u * (at.y + 8191u * salt)) & 0xFFFFFFu) / 16777216.0; }

// A value nudged at random by less than a half-precision number can hold near it, so many small
// changes add up on average where each alone would round away.
float nudged(float value, float random) {
    return value + (random - 0.5) * exp2(floor(log2(max(abs(value), 1e-3))) - 10.0);
}

// A square's first column along x and z, counting columns from the world's origin, and the column a
// point of its picture holds: the picture wraps round, each column keeping its place in it wherever
// the square's middle goes.
int2 firstColumn(float2 middle, float spacing) { return int2(round(middle / spacing)) - int(kShorePoints / 2); }
int2 columnAt(uint2 point, float4 level) {
    int2 first = firstColumn(level.xy, level.z);
    return first + ((int2(point) - first) & int(kShorePoints - 1));
}
uint3 pointOf(int2 column, uint level) { return uint3(uint2(column & int(kShorePoints - 1)), level); }
float2 middleOf(int2 column, float4 level) { return (float2(column) + 0.5) * level.z; }

// Whether a column was in its square at the step before: one that wasn't holds what the far side
// of the square left there, and starts afresh.
bool wasThere(int2 column, uint level) {
    float4 before = step.before;
    if (before.z < 0.5 || step.afresh != 0u) return false;
    int2 first = firstColumn(before.xy, shore.levels[level].z);
    return all(column >= first) && all(column < first + int(kShorePoints));
}

// How much a column at a square's edge is given over to what's around the square, 0 to 1.
float atEdge(int2 column, float4 level) {
    int2 first = firstColumn(level.xy, level.z);
    int2 inward = min(column - first, first + int(kShorePoints) - 1 - column);
    return 1.0 - smoothstep(kShoreEdge, kShoreHeld, float(min(inward.x, inward.y)));
}

// How far a column is held to the sea's waves, 0 near land or in the shallows to 1 offshore, from
// its ground and how near land it is (`bed`).
float offshoreOf(float2 under) { return smoothstep(shore.hold.x, shore.hold.y, max(-under.x, 0.0)) * (1.0 - under.y); }

// The depth a wave feels: all of it in the shallows, and in deeper water the depth at which shallow
// water runs as fast as the sea's main waves really do there (the square of their speed over
// gravity, from Eckart's approximation of how depth slows a wave), never more than a step can follow.
// Offshore, where the water is held to the sea's waves, it's the depth that runs a wave as fast as
// those waves go, deep water's speed whatever the depth: held to waves faster than it can carry, the
// water passes little of them on toward land.
float felt(float depth, float offshore) {
    float k = shore.waves.z;
    float deep = step.fastest * step.fastest / kGravity;
    return lerp(min(tanh(k * depth) / k, deep), deep, offshore);
}

// How much water crosses between two columns, square meters a second, from how fast it crosses and
// the column it leaves: its depth, and how far offshore it is.
float crossingOf(float speed, float2 behind, float2 ahead) {
    float2 from = speed > 0.0 ? behind : ahead;
    return from.x > kShoreDry ? speed * felt(from.x, from.y) : 0.0;
}

// The ground's height above the calm water at a point, read averaged over about `spacing` meters;
// deep where there's no map.
float mapHeight(float2 xz, float spacing) {
    bool inside;
    float2 uv = shoreMapUv(shore.map, xz, inside);
    if (!inside) return -30.0;
    float detail = max(0.0, log2(max(spacing, 1e-6) * shore.map.w / shore.map.z));
    return groundHeights.SampleLevel(uv, detail).r - shore.sea.x;
}

// What a column is held to, and how firmly: offshore, the sea's main waves, their height and
// their flow, as the water beyond the squares draws them; at the fine square's edge, the coarse
// square's water. `share` is how much of the way a step brings the column to it.
struct Held {
    float height;  // the surface, above the calm level
    float2 flow;   // the water crossing, square meters a second
    float share;
    float free;    // how far the water here is left to itself, 0 to 1
};
Held heldAt(int2 column, uint level, float ground, float near) {
    float4 square = shore.levels[level];
    float2 xz = middleOf(column, square);
    float depth = max(-ground, 0.0);
    float2 patch = xz / shore.waves.x;
    float4 moved = waveDisplacement.SampleLevel(float3(patch, 0.0), 0.0);
    float4 moving = sea.SampleLevel(patch, 0.0);
    // The main waves stand no higher than 0.6 of the depth, as the water beyond the squares has them.
    float stands = saturate(0.6 * depth / max(shore.sea.y, 0.01));
    // A wave carries water forward under its crest and back under its trough, as much as it stands
    // high times its speed: as much goes back as comes, so the sea is held to that, not to the water's
    // own speed, which would pump the shallows full.
    Held held;
    held.height = moved.y * stands;
    float offshore = offshoreOf(float2(ground, near));
    held.flow = moving.zw * (sqrt(kGravity * felt(depth, offshore)) / shore.waves.y) * stands;
    held.free = 1.0 - offshore;
    held.share = 1.0 - exp(-step.seconds / shore.hold.w * offshore);
    float edge = atEdge(column, square);
    if (level == 0u && shore.levels[1].w > 0.5 && edge > 0.0) {
        float4 coarse = shore.levels[1];
        float span = shoreSpan(coarse);
        float4 around = columns[pointOf(int2(floor(xz / coarse.z)), 1u)];
        held.height = lerp(held.height, surfaceRead.SampleLevel(float3(xz / span, 1.0), 0.0).x, edge);
        held.flow = lerp(held.flow, around.yz * felt(around.x, offshore), edge);
    }
    held.share = max(held.share, edge);
    if (!wasThere(column, level)) held.share = 1.0;
    return held;
}

struct Column {
    float depth;
    float2 across;  // how fast the water crosses to the next column along x, and along z
    float since;
};
Column read(int2 column) {
    float4 c = columns[pointOf(column, step.level)];
    Column result = { c.x, c.yz, c.w };
    return result;
}

// The first half of a step: how fast the water crosses to the next column along x and along z, and
// how much of it.
// Water carries its own motion with it (taken from upstream), runs down the surface's slope, and is
// slowed by the ground the more the thinner it is. Ground that's dry lets none out, and lets water in
// only once the surface beside it stands higher than it does.
[shader("compute")]
[numthreads(8, 8, 1)]
void flowMain(uint3 id : SV_DispatchThreadID) {
    uint level = step.level;
    float4 square = shore.levels[level];
    float spacing = square.z, seconds = step.seconds;
    int2 at = columnAt(id.xy, square);
    Column c = read(at);
    Column xp = read(at + int2(1, 0)), xm = read(at + int2(-1, 0)), zp = read(at + int2(0, 1)), zm = read(at + int2(0, -1));
    Column xpzm = read(at + int2(1, -1)), xmzp = read(at + int2(-1, 1));
    float4 under = bed[pointOf(at, level)], underXp = bed[pointOf(at + int2(1, 0), level)], underZp = bed[pointOf(at + int2(0, 1), level)];
    float ground = under.x, groundXp = underXp.x, groundZp = underZp.x;
    float top = ground + c.depth, topXp = groundXp + xp.depth, topZp = groundZp + zp.depth;
    float2 deep = float2(c.depth, offshoreOf(under.xy)), deepXp = float2(xp.depth, offshoreOf(underXp.xy)), deepZp = float2(zp.depth, offshoreOf(underZp.xy));

    float u = c.across.x, uXm = xm.across.x, uXp = xp.across.x, uZp = zp.across.x, uZm = zm.across.x;
    float w = c.across.y, wZm = zm.across.y, wZp = zp.across.y, wXp = xp.across.y, wXm = xm.across.y;
    // Each crossing's speed the other way, from the four crossings around it.
    float wAtU = 0.25 * (w + wZm + wXp + xpzm.across.y);
    float uAtW = 0.25 * (u + uXm + uZp + xmzp.across.x);
    float carriedU = (u > 0.0 ? u * (u - uXm) : u * (uXp - u)) + (wAtU > 0.0 ? wAtU * (u - uZm) : wAtU * (uZp - u));
    float carriedW = (w > 0.0 ? w * (w - wZm) : w * (wZp - w)) + (uAtW > 0.0 ? uAtW * (w - wXm) : uAtW * (wXp - w));
    // All of a column moves as one only in the shallows: in water too deep for the waves to break,
    // they stir its top alone, and carrying their speed along at its full depth would work up currents
    // that tear holes in it.
    float carries = 1.0 - smoothstep(0.5 * shore.hold.x, shore.hold.x, c.depth);
    float uNext = u - seconds / spacing * (carries * carriedU + kGravity * (topXp - top));
    float wNext = w - seconds / spacing * (carries * carriedW + kGravity * (topZp - top));

    bool dry = c.depth <= kShoreDry, dryXp = xp.depth <= kShoreDry, dryZp = zp.depth <= kShoreDry;
    if ((dry && dryXp) || (dry && ground > topXp) || (dryXp && groundXp > top)) uNext = 0.0;
    if ((dry && dryZp) || (dry && ground > topZp) || (dryZp && groundZp > top)) wNext = 0.0;
    if (dry) {
        uNext = min(uNext, 0.0);
        wNext = min(wNext, 0.0);
    }
    if (dryXp) uNext = max(uNext, 0.0);
    if (dryZp) wNext = max(wNext, 0.0);
    float pace = length(float2(uNext, wNext));
    uNext /= 1.0 + seconds * kFriction * pace / max(uNext > 0.0 ? c.depth : xp.depth, 0.002);
    wNext /= 1.0 + seconds * kFriction * pace / max(wNext > 0.0 ? c.depth : zp.depth, 0.002);

    Held held = heldAt(at, level, ground, under.y);
    float2 fromX = held.flow.x > 0.0 ? deep : deepXp, fromZ = held.flow.y > 0.0 ? deep : deepZp;
    uNext = lerp(uNext, held.flow.x / max(felt(fromX.x, fromX.y), 0.05), held.share);
    wNext = lerp(wNext, held.flow.y / max(felt(fromZ.x, fromZ.y), 0.05), held.share);
    // No faster than under half the way to the next column in a step, so a column the water runs
    // through never gives more than it has.
    // And no faster than the sea's waves can drive it, however short the step, so the water does the
    // same at any frame rate.
    float swiftest = min(0.45 * spacing / max(seconds, 1e-5), step.swiftest);
    uNext = clamp(uNext, -swiftest, swiftest);
    wNext = clamp(wNext, -swiftest, swiftest);
    crossing[pointOf(at, level)] = float4(crossingOf(uNext, deep, deepXp), crossingOf(wNext, deep, deepZp), uNext, wNext);
}

// How long ago ground this high above the calm water was last under it, for a column starting
// afresh: just now at the calm level, long ago above the waves' reach.
float sinceAt(float ground) {
    float up = saturate(ground / max(shore.sea.z, 0.01));
    return ground < shore.sea.z ? kDrySeconds * 0.8 * up * up : 1.0e4;
}

// The second half of a step: each column filled and emptied by what crosses its four sides. The
// thinnest film soaks away, or the ground would never dry.
[shader("compute")]
[numthreads(8, 8, 1)]
void fillMain(uint3 id : SV_DispatchThreadID) {
    uint level = step.level;
    float4 square = shore.levels[level];
    int2 at = columnAt(id.xy, square);
    uint3 point = pointOf(at, level);
    float4 c = columns[point];
    float4 out = crossing[point];
    float inX = crossing[pointOf(at + int2(-1, 0), level)].x, inZ = crossing[pointOf(at + int2(0, -1), level)].y;
    float depth = max(c.x - step.seconds / square.z * (out.x - inX + out.y - inZ), 0.0);
    if (depth < kFilm) depth = max(depth - kSeep * step.seconds, 0.0);
    float4 under = bed[point];
    Held held = heldAt(at, level, under.x, under.y);
    depth = lerp(depth, max(held.height - under.x, 0.0), held.share);
    float since = wasThere(at, level) ? c.w : sinceAt(under.x);
    since = depth > 5.0 * kShoreDry ? 0.0 : since + step.seconds;
    columns[point] = float4(depth, out.zw, since);
}

// The ground under each column of a square, and how near land it is: once whenever the square
// moves or the sea changes.
[shader("compute")]
[numthreads(8, 8, 1)]
void placeMain(uint3 id : SV_DispatchThreadID) {
    uint level = step.level;
    float4 square = shore.levels[level];
    int2 at = columnAt(id.xy, square);
    float2 xz = middleOf(at, square);
    // How far off land is, along eight ways out from the column, each to where the ground comes up
    // through the water between two readings: it changes evenly from column to column, a cliff's too, as
    // water held firmly right beside water left to itself would shear along the line between them.
    float ground = mapHeight(xz, square.z);
    float reach = shore.hold.z, stride = reach / float(kLandReadings);
    float away = ground > kLandAt ? 0.0 : reach;
    for (uint i = 0u; i < 8u && away > 0.0; ++i) {
        float angle = float(i) * (kPi / 4.0);
        float2 out = float2(cos(angle), sin(angle));
        float before = ground;
        for (uint n = 1u; n <= kLandReadings && float(n - 1u) * stride < away; ++n) {
            float here = mapHeight(xz + out * (float(n) * stride), 0.5 * stride);
            if (here > kLandAt) {
                away = min(away, (float(n - 1u) + (kLandAt - before) / (here - before)) * stride);
                break;
            }
            before = here;
        }
    }
    bed[pointOf(at, level)] = float4(ground, 1.0 - smoothstep(0.3 * reach, reach, away), 0.0, 0.0);
}

// The sea's main waves' flow: how fast their water moves, from how far their points moved since
// the step before, evened out over a few frames, as half-precision pictures hold a frame's motion
// coarsely.
[shader("compute")]
[numthreads(8, 8, 1)]
void seaMain(uint3 id : SV_DispatchThreadID) {
    uint width, height, layers;
    waveDisplacement.GetDimensions(width, height, layers);
    float4 moved = waveDisplacement.SampleLevel(float3((float2(id.xy) + 0.5) / float(width), 0.0), 0.0);
    float4 before = seaOut[id.xy];
    float2 flow = 0.0;
    if (step.afresh == 0u && step.seconds > 1e-5) {
        flow = lerp(before.zw, (moved.xz - before.xy) / step.seconds, saturate(step.seconds / 0.05));
    }
    seaOut[id.xy] = float4(moved.xz, flow);
}

// Once a frame: what the water leaves, moved on. Foam is born where the water churns (the steep
// front of a bore as it runs in, the fast thin tongue of a run-up), is carried with the flow, and
// fades; left on the ground it stays where it is and goes sooner. The two patterns are carried the
// same way. The surface is carried on level from the water's edge into the dry ground beside it.
[shader("compute")]
[numthreads(8, 8, 1)]
void carryMain(uint3 id : SV_DispatchThreadID) {
    uint which = step.level;
    float4 square = shore.levels[which];
    float spacing = square.z, seconds = step.seconds;
    int2 at = columnAt(id.xy, square);
    uint3 point = pointOf(at, which);
    Column c = read(at), xp = read(at + int2(1, 0)), xm = read(at + int2(-1, 0)), zp = read(at + int2(0, 1)), zm = read(at + int2(0, -1));
    float4 under = bed[point];
    float ground = under.x;
    bool wet = c.depth > kShoreDry;
    bool known = wasThere(at, which);
    float2 flow = 0.5 * (c.across + float2(xm.across.x, zm.across.y));
    float2 xz = middleOf(at, square);
    float3 from = float3((wet ? xz - flow * seconds : xz) / shoreSpan(square), float(which));
    float4 before = left[point];
    float foam = known ? leftRead.SampleLevel(from, 0.0).x : 0.0;
    // It spreads a little into the water beside it, which also evens out what each row of columns
    // was given as a front crossed it.
    if (known && wet) {
        foam = lerp(foam, 0.25 * (left[pointOf(at + int2(1, 0), which)].x + left[pointOf(at + int2(-1, 0), which)].x +
                                  left[pointOf(at + int2(0, 1), which)].x + left[pointOf(at + int2(0, -1), which)].x), 0.2);
    }
    float4 pattern = known ? (wet ? carriedRead.SampleLevel(from, 0.0) - float4(flow, flow) * seconds : carried[point]) : 0.0;
    if (step.restart.x > 0.5) pattern.xy = 0.0;
    if (step.restart.y > 0.5) pattern.zw = 0.0;

    // The surface around, for its slope: dry ground beside the water counts as level with it.
    float top = ground + c.depth;
    float4 underXp = bed[pointOf(at + int2(1, 0), which)], underXm = bed[pointOf(at + int2(-1, 0), which)];
    float4 underZp = bed[pointOf(at + int2(0, 1), which)], underZm = bed[pointOf(at + int2(0, -1), which)];
    float groundXp = underXp.x, groundXm = underXm.x, groundZp = underZp.x, groundZm = underZm.x;
    float2 deep = float2(c.depth, offshoreOf(under.xy)), deepXp = float2(xp.depth, offshoreOf(underXp.xy)), deepXm = float2(xm.depth, offshoreOf(underXm.xy));
    float2 deepZp = float2(zp.depth, offshoreOf(underZp.xy)), deepZm = float2(zm.depth, offshoreOf(underZm.xy));
    bool wetXp = xp.depth > kShoreDry, wetXm = xm.depth > kShoreDry, wetZp = zp.depth > kShoreDry, wetZm = zm.depth > kShoreDry;
    float topXp = wetXp ? groundXp + xp.depth : top, topXm = wetXm ? groundXm + xm.depth : top;
    float topZp = wetZp ? groundZp + zp.depth : top, topZm = wetZm ? groundZm + zm.depth : top;
    // Foam is churned up where water running as fast as its own waves piles into slower water: the
    // front of a bore, the tip of a tongue running up the ground, a backwash meeting the next wave.
    // The deeper the water there, the thicker the foam. And where water rises fast against ground
    // standing over it, as a wave slapping rock.
    float rising = -(crossingOf(c.across.x, deep, deepXp) - crossingOf(xm.across.x, deepXm, deep) +
                     crossingOf(c.across.y, deep, deepZp) - crossingOf(zm.across.y, deepZm, deep)) / spacing;
    float racing = length(flow) / sqrt(kGravity * max(c.depth, 0.005));
    float breaking = smoothstep(0.3, 0.65, racing) * smoothstep(0.1, 0.6, rising / max(c.depth, 0.02));
    float wall = (!wetXp && groundXp > top + 0.1) || (!wetXm && groundXm > top + 0.1) || (!wetZp && groundZp > top + 0.1) ||
                 (!wetZm && groundZm > top + 0.1) ? 1.0 : 0.0;
    // And along the steep front of a bore as it comes on, the more the higher the front stands: a
    // front is a few columns wide however fine they are, so what counts as steep goes by their spacing.
    float steep = length(float2(topXp - topXm, topZp - topZm)) / (2.0 * spacing);
    float sharp = 0.12 * pow(0.5 / spacing, 0.4);
    float front = smoothstep(sharp, 2.2 * sharp, steep) * smoothstep(0.02, 0.2, rising) * lerp(0.3, 1.0, saturate(steep * 3.0 * spacing / 0.4));
    float churn = wet ? max(max(breaking * lerp(0.45, 1.0, saturate(c.depth / 0.3)), front), 0.8 * wall * smoothstep(0.15, 0.9, rising)) : 0.0;
    foam = max(foam * exp(-seconds / (wet ? kFoamFade : kFoamFadeAground)), churn);

    // The highest the water reached lately.
    float random = randomAt(id.xy, step.frame);
    float reached = known ? before.w - kSink * seconds : 0.7 * shore.sea.z;
    reached = nudged(max(wet ? top : -100.0, reached), random);

    // The surface as it's drawn: where there's water enough to see as water, and it isn't clinging to
    // ground too steep for a surface to follow (thinner than it falls from one column to the next),
    // it's the water's own, less the film. Elsewhere it's
    // carried on level from the nearest such water, for a couple of dozen columns, never standing
    // above the ground there; each column counts its steps from that water, so once the water has
    // gone, what was carried on from it goes too, rather than standing as high as a wave reached.
    float lowest = min(min(wetXp ? topXp : 1.0e3, wetXm ? topXm : 1.0e3), min(wetZp ? topZp : 1.0e3, wetZm ? topZm : 1.0e3));
    float drop = top - lowest;
    bool seen = c.depth > kShoreFilm && drop < max(spacing, c.depth);
    float carriedOn = top - kShoreFilm;
    float steps = 0.0;
    if (!seen) {
        const float kFarthest = 24.0;
        float deepest = -(shore.sea.y + 0.5);
        float best = deepest;
        steps = kFarthest + 8.0;
        if (known) {
            for (int z = -1; z <= 1; ++z) {
                for (int x = -1; x <= 1; ++x) {
                    if (x == 0 && z == 0) continue;
                    uint3 other = pointOf(at + int2(x, z), which);
                    float theirs = left[other].z + 1.0;
                    if (theirs < steps) {
                        steps = theirs;
                        best = surface[other].x;
                    }
                }
            }
        } else {
            if (xp.depth > kShoreFilm) best = max(best, topXp - kShoreFilm);
            if (xm.depth > kShoreFilm) best = max(best, topXm - kShoreFilm);
            if (zp.depth > kShoreFilm) best = max(best, topZp - kShoreFilm);
            if (zm.depth > kShoreFilm) best = max(best, topZm - kShoreFilm);
            if (best > deepest) steps = 1.0;
        }
        // Past the farthest it's carried, it falls away to below any wave's trough.
        best = lerp(best, deepest, saturate((steps - kFarthest) / 8.0));
        carriedOn = min(best, ground - 0.001);
    }
    leftNext[point] = float4(foam, reached, carriedOn, steps);
    carriedNext[point] = clamp(pattern, -30.0, 30.0);
}

// Then, once what's carried is worked out for every column, it's written where it's drawn from, with
// the surface's slope. The clock and the highest the water reached are evened out over the columns
// around, so the edge of the wet ground runs smoothly between columns.
[shader("compute")]
[numthreads(8, 8, 1)]
void settleMain(uint3 id : SV_DispatchThreadID) {
    uint level = step.level;
    float4 square = shore.levels[level];
    int2 at = columnAt(id.xy, square);
    uint3 point = pointOf(at, level);
    // The surface and the highest reached over the columns around, and the clock.
    float tops[9];
    float reached = 0.0, clock = 0.0;
    for (int z = -1; z <= 1; ++z) {
        for (int x = -1; x <= 1; ++x) {
            uint3 other = pointOf(at + int2(x, z), level);
            float weight = float((2 - abs(x)) * (2 - abs(z))) / 16.0;
            float4 next = leftNext[other];
            tops[(z + 1) * 3 + x + 1] = next.z;
            reached += next.y * weight;
            clock += shoreClock(columns[other].w) * weight;
        }
    }
    float4 next = leftNext[point];
    float4 under = bed[point];
    // The slope, from the columns either side and those beside them, and where it's water the
    // surface evened out the same way: a front running aslant to the rows of columns would
    // otherwise show each row's step.
    float2 slope = float2(tops[2] + 2.0 * tops[5] + tops[8] - tops[0] - 2.0 * tops[3] - tops[6],
                          tops[6] + 2.0 * tops[7] + tops[8] - tops[0] - 2.0 * tops[1] - tops[2]) / (8.0 * square.z);
    float top = next.z;
    if (next.z > under.x) {
        top = (4.0 * tops[4] + 2.0 * (tops[1] + tops[3] + tops[5] + tops[7]) + tops[0] + tops[2] + tops[6] + tops[8]) / 16.0;
    }
    left[point] = float4(next.x, clock, next.w, reached);
    surface[point] = float4(top, clamp(slope, -4.0, 4.0), 1.0 - offshoreOf(under.xy));
    carried[point] = carriedNext[point];
}

// A spot's place in its cell of a grid repeating `cells` across, and the spots' distances.
float2 spotIn(int2 cell, int cells, uint salt) {
    uint2 wrapped = uint2((cell % cells + cells) % cells);
    uint seed = hash(wrapped.x + uint(cells) * (wrapped.y + uint(cells) * salt));
    return float2(float(seed & 0xFFFFu), float(hash(seed) & 0xFFFFu)) / 65536.0;
}
float2 nearestSpots(float2 p, int cells, uint salt) {
    float2 at = p * float(cells);
    int2 cell = int2(floor(at));
    float nearest = 9.0, next = 9.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            int2 other = cell + int2(x, y);
            float d = length(at - (float2(other) + 0.1 + 0.8 * spotIn(other, cells, salt)));
            next = d < nearest ? nearest : min(next, d);
            nearest = min(nearest, d);
        }
    }
    return float2(nearest, next);
}
float smoothNoise(float2 p, int cells, uint salt) {
    float2 at = p * float(cells);
    int2 cell = int2(floor(at));
    float2 f = at - float2(cell);
    f = f * f * (3.0 - 2.0 * f);
    float a = spotIn(cell, cells, salt).x, b = spotIn(cell + int2(1, 0), cells, salt).x;
    float c = spotIn(cell + int2(0, 1), cells, salt).x, d = spotIn(cell + int2(1, 1), cells, salt).x;
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

// How far a point is into the nearest of round holes scattered one to a cell, on a grid repeating
// `cells` across: 0 at a hole's middle, 1 at its rim, more in the walls between holes. The holes
// are of every size up to their cell's.
float holesAt(float2 p, int cells, uint salt) {
    float2 at = p * float(cells);
    int2 cell = int2(floor(at));
    float nearest = 9.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            int2 other = cell + int2(x, y);
            float2 spot = spotIn(other, cells, salt);
            float size = 0.3 + 0.45 * spotIn(other, cells, salt + 77u).x;
            nearest = min(nearest, length(at - (float2(other) + 0.15 + 0.7 * spot)) / size);
        }
    }
    return nearest;
}

// The foam's pattern, repeating, worked out once. Foam on moving water is a raft of bubbles torn
// open: round holes of clear water of every size, the film between them thinning to strands where
// two holes nearly meet and to islets where three do. Red is how far each point is into the nearest
// large hole (holesAt, halved); green the same for the small holes; blue single bubbles, 1 at each
// one's middle, as the film itself is made of and as it frays into; alpha a slow unevenness that
// tears the foam into patches.
[shader("compute")]
[numthreads(8, 8, 1)]
void laceMain(uint3 id : SV_DispatchThreadID) {
    float2 p = (float2(id.xy) + 0.5) / float(kLacePoints);
    float2 warp = float2(smoothNoise(p, 4, 1u), smoothNoise(p, 4, 2u)) - 0.5;
    float2 swirl = float2(smoothNoise(p, 11, 3u), smoothNoise(p, 11, 4u)) - 0.5;
    float large = holesAt(frac(p + warp * 0.1 + swirl * 0.03), 7, 17u);
    float small = holesAt(frac(p + warp * 0.05 + swirl * 0.02), 23, 91u);
    float2 beads = nearestSpots(p, 89, 313u);
    float bead = (1.0 - smoothstep(0.2, 0.45, beads.x)) * (0.5 + 0.5 * smoothNoise(p, 61, 5u));
    float torn = 0.45 * smoothNoise(p, 3, 7u) + 0.35 * smoothNoise(p, 7, 8u) + 0.2 * smoothNoise(p, 17, 9u);
    laceOut[id.xy] = float4(saturate(0.5 * large), saturate(0.5 * small), bead, smoothstep(0.3, 0.7, torn));
}
