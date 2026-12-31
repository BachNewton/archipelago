// The water's waves, worked out on the GPU (see water_data.slang): for each of three patches,
// a spectrum of wind waves made once for the wind and fetch (spectrumMain), moved on in time each
// frame (evolveMain), turned into the patch's surface by an inverse Fourier transform along its
// rows then its columns (fourierRowsMain, fourierColumnsMain), and written out as the pictures the
// surface is drawn from (assembleMain): how far each point moves, its slopes, and their squares,
// whose averages over smaller copies of the picture say how rough the surface looks from afar.

#include "water_data.slang"

[[vk::binding(0, 0)]] ConstantBuffer<WaterData> water;
// Per patch: the spectrum's amplitude at each wavenumber (xy), and the complex conjugate of the
// amplitude at the opposite one (zw), which together keep the surface real.
[[vk::binding(1, 0)]] [[vk::image_format("rgba32f")]] RWTexture2DArray<float4> spectrum;
// Per patch, two layers, each two complex numbers: four fields at once, each pair of real
// fields packed into one complex one, transformed in place between these two.
[[vk::binding(2, 0)]] [[vk::image_format("rgba32f")]] RWTexture2DArray<float4> fieldsA;
[[vk::binding(3, 0)]] [[vk::image_format("rgba32f")]] RWTexture2DArray<float4> fieldsB;
// Per patch: how far each point moves (x, height, z), and how its x movement changes along z.
[[vk::binding(4, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> displacementOut;
// Per patch: the height's slope along x and z, and how the x and z movements change along them.
[[vk::binding(5, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> slopesOut;
// Per patch: the slopes squared and multiplied, for their spread once averaged, and the displacement's w again.
[[vk::binding(6, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> momentsOut;
// The foam on the largest patch, 0 to 1, in two pictures taking turns, each frame's from the other's.
[[vk::binding(7, 0)]] [[vk::image_format("r16f")]] RWTexture2DArray<float> foamA;
[[vk::binding(8, 0)]] [[vk::image_format("r16f")]] RWTexture2DArray<float> foamB;
// The bubble pattern foam is drawn with, worked out once.
[[vk::binding(9, 0)]] [[vk::image_format("r16f")]] RWTexture2DArray<float> bubblesOut;
// The clumps of white water.
[[vk::binding(10, 0)]] RWStructuredBuffer<Clump> clumps;
// The spilling white water (spillMain), in two pictures taking turns as the foam's do.
[[vk::binding(11, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> spillA;
[[vk::binding(12, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> spillB;

// The patches' slopes and their squares again, to read between their points and in their smaller copies.
[[vk::binding(13, 0)]] Sampler2DArray waveSlopes;
[[vk::binding(14, 0)]] Sampler2DArray waveMoments;

// One step of the waves: the time they're worked out for (usually the frame's; earlier ones while
// the foam is grown afresh), which foam picture it writes, and how many seconds it moves foam on.
struct WaveStep {
    float time;
    uint into;
    float seconds;
    float unused;
    float2 spillBefore;  // the middle of the spilling white water's square at the step before
};
[[vk::push_constant]] ConstantBuffer<WaveStep> waveStep;

static const float kPi = 3.14159265;

float2 times(float2 a, float2 b) { return float2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x); }
// i times a complex number.
float2 turned(float2 a) { return float2(-a.y, a.x); }

// The same random numbers every run for the same point: a PCG hash.
uint hash(uint v) {
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}
// Two independent numbers from a normal distribution, for a point of a patch.
float2 gaussian(uint2 point, uint patch) {
    uint seed = hash(point.x + kWavePoints * (point.y + kWavePoints * patch) + 0x9E3779B9u);
    float u1 = max(float(hash(seed) & 0xFFFFFFu) / 16777216.0, 1e-7);
    float u2 = float(hash(seed ^ 0x68E31DA4u) & 0xFFFFFFu) / 16777216.0;
    float r = sqrt(-2.0 * log(u1));
    return r * float2(cos(2.0 * kPi * u2), sin(2.0 * kPi * u2));
}

// How fast a wave of this wavenumber turns over, radians a second: by gravity, and for the
// shortest by surface tension too.
float angularFrequency(float k) { return sqrt(kGravity * k * (1.0 + k * k / (370.0 * 370.0))); }

// JONSWAP: how much of the sea's height variance is in waves of this frequency, for wind that
// has blown over a limited fetch; its peak and strength come from the wind and fetch.
float jonswap(float omega) {
    float peak = water.peak.x;
    float alpha = water.peak.y;
    float sigma = omega <= peak ? 0.07 : 0.09;
    float r = exp(-(omega - peak) * (omega - peak) / (2.0 * sigma * sigma * peak * peak));
    return alpha * kGravity * kGravity / pow(omega, 5.0) * exp(-1.25 * pow(peak / omega, 4.0)) * pow(3.3, r);
}

// Donelan and Banner's spread of waves' directions about the wind's: the waves at the peak keep
// close to it, those much shorter or longer spread wider.
float spreading(float omega, float angle) {
    float ratio = omega / water.peak.x;
    float beta;
    if (ratio < 0.95) beta = 2.61 * pow(ratio, 1.3);
    else if (ratio < 1.6) beta = 2.28 * pow(ratio, -1.3);
    else beta = pow(10.0, -0.4 + 0.8393 * exp(-0.567 * log(ratio * ratio)));
    float c = cosh(beta * angle);
    return beta / (2.0 * tanh(beta * kPi)) / (c * c);
}

// The wavenumber a point of a patch stands for: the middle of the patch is zero.
float2 wavenumberAt(uint2 point, uint patch) {
    return (float2(point) - float(kWavePoints / 2)) * (2.0 * kPi / water.sizes[patch]);
}

// The complex amplitude of a point of a patch's spectrum: random, at the size its share of the
// spectrum gives it, for the waves this patch holds and none of the others'.
float2 amplitude(uint2 point, uint patch) {
    float2 k = wavenumberAt(point, patch);
    float length_ = length(k);
    float lowest = patch == 0 ? 0.0 : water.bands[patch - 1];
    float highest = patch == kPatches - 1 ? 1e9 : water.bands[patch];
    if (length_ <= lowest || length_ > highest || water.wind.z < 0.05 || !patchShown(water.debug.y, patch)) return 0.0;
    float omega = angularFrequency(length_);
    float slope = kGravity / (2.0 * sqrt(kGravity * length_));  // how the frequency changes with the wavenumber
    float2 way = water.wind.xy;
    float angle = atan2(k.x * way.y - k.y * way.x, dot(k, way));
    float density = jonswap(omega) * spreading(omega, angle) * slope / length_;
    float step = 2.0 * kPi / water.sizes[patch];
    // The surface is the real part of a sum in which each point's wave meets its opposite's: a
    // quarter of the spectrum's share each, from two numbers of variance one, keeps its variance the
    // spectrum's.
    return gaussian(point, patch) * sqrt(density * step * step * 0.25);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void spectrumMain(uint3 id: SV_DispatchThreadID) {
    uint2 opposite = (kWavePoints - id.xy) % kWavePoints;
    float2 here = amplitude(id.xy, id.z);
    float2 there = amplitude(opposite, id.z);
    spectrum[id] = float4(here, there.x, -there.y);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void evolveMain(uint3 id: SV_DispatchThreadID) {
    float4 s = spectrum[id];
    float2 k = wavenumberAt(id.xy, id.z);
    float length_ = length(k);
    float base = 2.0 * kPi / kWaveRepeat;
    float phase = round(angularFrequency(length_) / base) * base * waveStep.time;
    float2 turn = float2(cos(phase), sin(phase));
    // Each wave runs along its wavenumber, so the spectrum's waves run with the wind: summed as
    // e^{i k·x}, that's e^{-iωt} on the amplitude at k and e^{+iωt} on its opposite's.
    float2 h = times(s.xy, float2(turn.x, -turn.y)) + times(s.zw, turn);
    float2 across = length_ > 0.0 ? k / length_ : 0.0;
    // Each field's spectrum: the sideways movement, toward the crests; the height; its slopes;
    // and how the sideways movement changes, for how the surface bunches up.
    float2 moveX = times(float2(0.0, across.x), h);
    float2 moveZ = times(float2(0.0, across.y), h);
    float2 slopeX = times(float2(0.0, k.x), h);
    float2 slopeZ = times(float2(0.0, k.y), h);
    float2 moveXX = -h * (k.x * across.x);
    float2 moveZZ = -h * (k.y * across.y);
    float2 moveXZ = -h * (k.x * across.y);
    // Two real fields in one complex one: a + i b.
    uint layer = id.z * 2;
    fieldsA[uint3(id.xy, layer)] = float4(moveX + turned(moveZ), h + turned(moveXZ));
    fieldsA[uint3(id.xy, layer + 1)] = float4(slopeX + turned(slopeZ), moveXX + turned(moveZZ));
}

// One line of an inverse Fourier transform, two complex numbers at each point, in shared memory:
// radix 2, from the points in bit-reversed order.
groupshared float4 line[2][kWavePoints];

float4 transformLine(float4 value, uint i) {
    line[0][reversebits(i) >> (32 - 8)] = value;
    GroupMemoryBarrierWithGroupSync();
    uint from = 0;
    for (uint size = 2; size <= kWavePoints; size *= 2) {
        uint halfSize = size / 2;
        uint within = i % size;
        uint start = i - within;
        uint j = within % halfSize;
        float angle = 2.0 * kPi * float(j) / float(size);
        float2 w = float2(cos(angle), sin(angle));
        float4 even = line[from][start + j];
        float4 odd = line[from][start + j + halfSize];
        float4 t = float4(times(w, odd.xy), times(w, odd.zw));
        line[1 - from][i] = within < halfSize ? even + t : even - t;
        from = 1 - from;
        GroupMemoryBarrierWithGroupSync();
    }
    return line[from][i];
}

[shader("compute")]
[numthreads(256, 1, 1)]
void fourierRowsMain(uint3 id: SV_DispatchThreadID) {
    uint3 at = uint3(id.x, id.y, id.z);
    fieldsB[at] = transformLine(fieldsA[at], id.x);
}

[shader("compute")]
[numthreads(256, 1, 1)]
void fourierColumnsMain(uint3 id: SV_DispatchThreadID) {
    uint3 at = uint3(id.y, id.x, id.z);
    fieldsA[at] = transformLine(fieldsB[at], id.x);
}

// The one wave of Water::Debug, at a point from its spot: how far it moves the surface, x, up and z.
float3 oneWaveAt(float2 p) {
    static const float kSteepness = 0.3;
    float2 along = water.wind.xy;
    float k = water.peak.z, wave = 2.0 * kPi / k;
    float s = dot(p, along), c = dot(p, float2(-along.y, along.x));
    float base = 2.0 * kPi / kWaveRepeat;
    // Its crest bows a little, the middle ahead of the ends.
    float phase = k * (s + 0.3 * c * c / wave) - round(water.peak.x / base) * base * waveStep.time;
    float high = kSteepness / k * exp(-pow(s / (0.6 * wave), 2.0) - pow(c / (0.4 * wave), 2.0));
    return float3(-along.x * sin(phase), cos(phase), -along.y * sin(phase)) * high;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void assembleMain(uint3 id: SV_DispatchThreadID) {
    if (id.z == 0 && water.oneWave.z > 0.5) {
        float size = water.sizes.x, sideways = water.surface.w;
        float2 p = (float2(id.xy) + 0.5) / float(kWavePoints) * size - water.oneWave.xy;
        p -= round(p / size) * size;
        static const float kApart = 0.1;
        float3 here = oneWaveAt(p);
        float3 alongX = (oneWaveAt(p + float2(kApart, 0.0)) - oneWaveAt(p - float2(kApart, 0.0))) / (2.0 * kApart);
        float3 alongZ = (oneWaveAt(p + float2(0.0, kApart)) - oneWaveAt(p - float2(0.0, kApart))) / (2.0 * kApart);
        float2 slope = float2(alongX.y, alongZ.y);
        displacementOut[id] = float4(here.x * sideways, here.y, here.z * sideways, alongZ.x * sideways);
        slopesOut[id] = float4(slope, float2(alongX.x, alongZ.z) * sideways);
        momentsOut[id] = float4(slope * slope, slope.x * slope.y, alongZ.x * sideways);
        return;
    }
    // The spectrum's middle at zero flips every other point's sign.
    float sign = ((id.x + id.y) & 1u) == 0u ? 1.0 : -1.0;
    float4 first = fieldsA[uint3(id.xy, id.z * 2)] * sign;
    float4 second = fieldsA[uint3(id.xy, id.z * 2 + 1)] * sign;
    float sideways = water.surface.w;
    float2 moved = first.xy * sideways;   // x, z
    float height = first.z;
    float movedXZ = first.w * sideways;
    float2 slope = second.xy;
    float2 bunching = second.zw * sideways;  // how the x movement changes along x, and z along z
    displacementOut[id] = float4(moved.x, height, moved.y, movedXZ);
    slopesOut[id] = float4(slope, bunching);
    momentsOut[id] = float4(slope * slope, slope.x * slope.y, movedXZ);
}

// The white water from the last step, layer 1 of the foam pictures, at a point between their
// points, in points: read by a Catmull-Rom curve through the 4 by 4 points around it, which keeps
// its edges sharp as it's carried a fraction of a point each step, and held within the four points
// nearest so it never overshoots.
float lastWhite(int2 point) {
    uint3 at = uint3(uint2(point) & (kWavePoints - 1), 1);
    return waveStep.into == 0 ? foamB[at] : foamA[at];
}
float whiteBefore(float2 p) {
    int2 corner = int2(floor(p));
    float2 f = p - float2(corner);
    float4 wx = float4(-f.x + 2.0 * f.x * f.x - f.x * f.x * f.x, 2.0 - 5.0 * f.x * f.x + 3.0 * f.x * f.x * f.x,
                       f.x + 4.0 * f.x * f.x - 3.0 * f.x * f.x * f.x, -f.x * f.x + f.x * f.x * f.x) * 0.5;
    float4 wy = float4(-f.y + 2.0 * f.y * f.y - f.y * f.y * f.y, 2.0 - 5.0 * f.y * f.y + 3.0 * f.y * f.y * f.y,
                       f.y + 4.0 * f.y * f.y - 3.0 * f.y * f.y * f.y, -f.y * f.y + f.y * f.y * f.y) * 0.5;
    float sum = 0.0, lowest = 1e9, highest = -1e9;
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            float value = lastWhite(corner + int2(x - 1, y - 1));
            sum += value * wx[x] * wy[y];
            if (x >= 1 && x <= 2 && y >= 1 && y <= 2) {
                lowest = min(lowest, value);
                highest = max(highest, value);
            }
        }
    }
    return clamp(sum, lowest, highest);
}

// A smooth random number, 0 to 1, over the plane, its bumps one unit across.
float waver(float2 p) {
    int2 cell = int2(floor(p));
    float2 f = p - float2(cell), t = f * f * (3.0 - 2.0 * f);
    float4 at;
    for (int i = 0; i < 4; ++i) {
        uint2 corner = uint2(cell + int2(i & 1, i >> 1) + 65536);
        at[i] = float(hash(corner.x * 73856093u ^ hash(corner.y * 19349663u)) & 0xFFFFu) / 65535.0;
    }
    return lerp(lerp(at.x, at.y, t.x), lerp(at.z, at.w, t.x), t.y);
}

// Whitecaps: where the sea's main crests, the largest patch's, squeeze past breaking, foam builds
// up; the shorter waves only shape it, as they ride the main ones. What was there spreads a little
// into its neighbors and fades. It stays where it was born while the waves run on through it, so
// it trails behind the crest that made it.
//
// The white water of a crest breaking right now, in layer 1, is born at its top and carried
// forward a little faster than the crest runs, so it pours down the crest's front; once it reaches
// the trough it slows and the crest passes over it, leaving it behind. It fades over about a
// quarter of the main waves' period.
[shader("compute")]
[numthreads(8, 8, 1)]
void foamMain(uint3 id: SV_DispatchThreadID) {
    uint3 at = uint3(id.xy, 0);
    float4 moved = displacementOut[at];
    float4 slopes = slopesOut[at];
    float squeeze = (1.0 + slopes.z) * (1.0 + slopes.w) - moved.w * moved.w;
    float breaking = saturate((water.foam.z - squeeze) / kBreakingWidth);
    float seconds = waveStep.seconds;
    uint last = kWavePoints - 1;
    uint3 left = uint3((id.x + last) & last, id.y, 0), right = uint3((id.x + 1) & last, id.y, 0);
    uint3 up = uint3(id.x, (id.y + last) & last, 0), down = uint3(id.x, (id.y + 1) & last, 0);
    float before, around;
    if (waveStep.into == 0) {
        before = foamB[at];
        around = (foamB[left] + foamB[right] + foamB[up] + foamB[down]) * 0.25;
    } else {
        before = foamA[at];
        around = (foamA[left] + foamA[right] + foamA[up] + foamA[down]) * 0.25;
    }
    float between = water.sizes.x / float(kWavePoints);
    float spread = min(water.foam.w * seconds / between, 0.5);
    float foam = lerp(before, around, spread) * exp(-seconds / water.foam.y) + kFoamBirth * seconds * breaking;

    float crestSpeed = kGravity / max(water.peak.x, 0.1);
    float high = moved.y / max(water.peak.w, 0.01);
    bool chosen = water.oneWave.w > 0.5;
    float carried = crestSpeed * (chosen ? whiteCarried(high) : lerp(0.15, 1.2, smoothstep(-0.2, 0.15, high)));
    float2 from = float2(id.xy) - water.wind.xy * (carried * seconds / between);
    float birth = saturate((water.foam.z - squeeze) / 0.04);
    float period = 2.0 * kPi / max(water.peak.x, 0.1);
    // It's the crest's front that spills, not its back.
    float front = chosen ? smoothstep(0.03, -0.05, dot(slopes.xy, water.wind.xy)) : 1.0;
    float white;
    if (chosen) {
        // The lip tips over and turns white, some stretches of it before others, and spills onto the water
        // just below, churning up more: a band along the top of the wave, far longer than it's deep.
        float2 rest = float2(id.xy) * between;
        float across = dot(rest, float2(-water.wind.y, water.wind.x));
        float tipping = smoothstep(0.25, 0.7, waver(float2(across / 5.0, waveStep.time * 0.5)));
        float lip = birth * front * smoothstep(0.38, 0.55, high) * lerp(0.1, 1.0, tipping);
        white = whiteBefore(from) * exp(-seconds / (0.13 * period));
        white += max(0.68 - white, 0.0) * (1.0 - exp(-9.0 * seconds * lip));
        float landing = smoothstep(0.15, 0.4, white) * whiteLands(high)
                      * smoothstep(0.1, 0.2, -dot(slopes.xy, water.wind.xy));  // only while the front is steep enough to fall down
        white += (1.0 - white) * (1.0 - exp(-6.0 * seconds * landing));
    } else {
        white = whiteBefore(from) * exp(-seconds / (0.25 * period)) + kWhiteBirth * seconds * birth * front;
    }
    white = min(white, 1.0);
    // What's left behind is what the white water sheds as it passes.
    if (chosen) foam = lerp(before, around, spread) * exp(-seconds / water.foam.y) + 0.9 * seconds * white;
    foam = min(foam, 1.0);
    if (waveStep.into == 0) foamA[at] = foam;
    else foamB[at] = foam;
    uint3 whiteAt = uint3(id.xy, 1);
    if (waveStep.into == 0) foamA[whiteAt] = white;
    else foamB[whiteAt] = white;
}

// The largest patch's waves at a point of the water at rest, on a smooth curve through its pictures' points.
void mainWavesAt(float2 rest, out float4 moved, out float4 slopes) {
    float2 at = rest / water.sizes.x * float(kWavePoints) - 0.5;
    int2 corner = int2(floor(at));
    float2 f = at - float2(corner);
    float4 acrossX = curveWeights(f.x), acrossY = curveWeights(f.y);
    moved = 0.0;
    slopes = 0.0;
    for (int i = 0; i < 16; ++i) {
        int2 offset = int2(i & 3, i >> 2);
        uint3 point = uint3(uint2(corner + offset - 1) & (kWavePoints - 1), 0);
        float weight = acrossX[offset.x] * acrossY[offset.y];
        moved += displacementOut[point] * weight;
        slopes += slopesOut[point] * weight;
    }
}

// The largest patch's slopes at a point of the water at rest, on the same smooth curve as mainWavesAt,
// its 16 points read in 4 reads between them.
float4 mainSlopesAt(float2 rest) {
    float2 at = rest / water.sizes.x * float(kWavePoints) - 0.5;
    float2 corner = floor(at), f = at - corner;
    float4 weightsX = curveWeights(f.x), weightsY = curveWeights(f.y);
    float2 near = float2(weightsX.x + weightsX.y, weightsY.x + weightsY.y), far = 1.0 - near;
    float2 before = corner - 0.5 + float2(weightsX.y, weightsY.y) / near, after = corner + 1.5 + float2(weightsX.w, weightsY.w) / far;
    float4 slopes = 0.0;
    for (int i = 0; i < 4; ++i) {
        bool2 later = bool2((i & 1) != 0, (i & 2) != 0);
        float3 uv = float3(select(later, after, before) / float(kWavePoints), 0.0);
        slopes += waveSlopes.SampleLevel(uv, 0.0) * ((later.x ? far.x : near.x) * (later.y ? far.y : near.y));
    }
    return slopes;
}

// How much of the water about a point of the water at rest is spilling right now, 0 to 1, where points are
// `step` meters apart.
//
// A crest spills where the surface is squeezed past a breaking point, as foam is born, on the main
// waves and on the shorter ones riding them alike, so the sea breaks in every size from the main crests
// down to wavelets a couple of meters long. The squeeze is taken to its first order, one less how far
// the points have crowded together, summed over the two larger patches; a crest's front counts as
// squeezed further by its slope, so white water lies from just behind the lip to some way down the
// front, more of the front the steeper the crest. Each patch is read at the detail the points can carry,
// and what that averages away comes back as a spread about the average (the slopes' own, which is as
// wide): then it's the share of the water about the point that's past breaking, which changes smoothly
// as waves too short for the points pass through, where asking whether the point itself breaks would
// flick between yes and no. `held` is how much white water the crest already carries just behind the
// point: a crest that has begun to spill goes on spilling until it's well short of steep enough to
// begin, as a real breaker does, so a whitecap lasts, and spreads along its crest from where it began.
float spillingAt(float2 rest, float step, float held) {
    float squeeze = 1.0, lean = 0.0, spread = 0.0;
    for (uint patch = 0; patch < 2; ++patch) {
        float size = water.sizes[patch];
        float level = max(0.0, log2(step * float(kWavePoints) / size));
        float3 uv = float3(rest / size, float(patch));
        float4 slopes;
        if (patch == 0 && level <= 0.0) {
            slopes = mainSlopesAt(rest);
        } else {
            slopes = waveSlopes.SampleLevel(uv, level);
            float4 moments = waveMoments.SampleLevel(uv, level);
            spread += max(moments.x - slopes.x * slopes.x, 0.0) + max(moments.y - slopes.y * slopes.y, 0.0);
        }
        squeeze += slopes.z + slopes.w;
        lean += dot(slopes.xy, water.wind.xy);
    }
    float sideways = water.surface.w;
    float soft = sqrt(kSpillSoft * kSpillSoft + (sideways * sideways + kSpillAhead * kSpillAhead) * spread);
    // The share of a bell curve this far past its middle, nearly.
    return smoothstep(-2.5, 2.5, (water.bands.w + kSpillHolds * held - squeeze - kSpillAhead * lean) / soft);
}

// The spilling white water a step ago at a point of one of its squares, or none where the square
// didn't reach then.
float4 spillLoad(int2 point, uint square) {
    int points = int(kSpillPoints);
    int2 first = int2(floor(waveStep.spillBefore / spillStepOf(square))) - points / 2;
    if (any(point < first) || any(point >= first + points)) return 0.0;
    uint3 at = uint3(uint2(point) & (kSpillPoints - 1), square);
    return waveStep.into == 0 ? spillB[at] : spillA[at];
}

// Spilling white water, each step, at each point of its squares of the water at rest.
//
// A deep-water crest breaks by spilling: its top tips forward and slides down its own front as white
// water, which rides there with the crest for as long as the crest is steep enough. The water itself
// stays where it is while the crest runs through it, so nothing here is carried along: each point of
// the water turns white as a spilling front reaches it and, once the crest has gone by, the white
// dissolves where it lies, over a second or so, into the foam it leaves, which fades over seconds. The
// longer a front takes to pass a point, the higher the white water piles up there: a long wave's
// stands high and leaves much foam, a wavelet's is a wisp. Every whitecap so comes on as its crest
// steepens, grows along it, and goes out into a patch of foam.
//
// Kept for each point: how much white water is on it, 0 to 1; the foam left on the water there, 0 to
// 1; how much of it is spilling right now; and how long a spilling front has been over it, 0 to 1,
// which is how high its white water stands.
[shader("compute")]
[numthreads(8, 8, 1)]
void spillMain(uint3 id: SV_DispatchThreadID) {
    float seconds = waveStep.seconds;
    int points = int(kSpillPoints);
    uint square = id.z;
    float step = spillStepOf(square);
    int2 first = int2(floor(water.white.xy / step)) - points / 2;
    int2 point = first + ((int2(id.xy) - first) & (points - 1));
    float2 rest = (float2(point) + 0.5) * step;
    float4 last = spillLoad(point, square);
    // How much is spilling a point and a half upwind, straight and to either side, where the crest just was.
    float2 along = water.wind.xy, side = float2(-along.y, along.x);
    float held = max(spillLoad(point - int2(round(along * 1.5)), square).b,
                     max(spillLoad(point - int2(round(along * 1.2 + side * 0.9)), square).b, spillLoad(point - int2(round(along * 1.2 - side * 0.9)), square).b));
    float spilling = spillingAt(rest, step, held) * saturate(water.white.z);
    float white = max(last.r * exp(-seconds / kSpillGoes), last.r + (spilling - last.r) * (1.0 - exp(-seconds / kSpillComes)));
    float stands = max(last.a * exp(-seconds / kSpillFalls), last.a + (spilling - last.a) * (1.0 - exp(-seconds / kSpillRises)));

    // The foam it leaves on the water under it: thick at first, its big bubbles bursting within a
    // second or so, and a thin film that lingers.
    float foam = last.g;
    foam *= exp(-seconds * (1.0 / water.foam.y + smoothstep(0.2, 0.55, foam) / 0.9));
    foam += (1.0 - foam) * (1.0 - exp(-3.0 * seconds * spilling * (0.25 + 0.75 * stands)));

    float4 now = float4(white, foam, spilling, stands);
    uint3 at = id;
    if (waveStep.into == 0) spillA[at] = now;
    else spillB[at] = now;
}

// A point's own spot within a cell of a repeating grid `cells` across, from 0 to 1 each way.
float2 cellSpot(int2 cell, int cells, uint salt) {
    uint2 wrapped = uint2((cell % cells + cells) % cells);
    uint seed = hash(wrapped.x + 1024u * wrapped.y + salt);
    return float2(float(hash(seed) & 0xFFFFu), float(hash(seed ^ 0x5bd1e995u) & 0xFFFFu)) / 65535.0;
}

// Smooth noise from 0 to 1 on a repeating grid `cells` across.
float repeatingNoise(float2 p, int cells, uint salt) {
    float2 at = p * float(cells);
    int2 cell = int2(floor(at));
    float2 f = at - float2(cell);
    f = f * f * (3.0 - 2.0 * f);
    float a = cellSpot(cell, cells, salt).x, b = cellSpot(cell + int2(1, 0), cells, salt).x;
    float c = cellSpot(cell + int2(0, 1), cells, salt).x, d = cellSpot(cell + int2(1, 1), cells, salt).x;
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

// How far a point is from the nearest and the second nearest of spots scattered one to a cell, in
// cells, on a grid repeating `cells` across the picture.
float2 nearestSpots(float2 p, int cells, uint salt) {
    float2 at = p * float(cells);
    int2 cell = int2(floor(at));
    float nearest = 9.0, next = 9.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            int2 other = cell + int2(x, y);
            float d = length(at - (float2(other) + 0.1 + 0.8 * cellSpot(other, cells, salt)));
            next = d < nearest ? nearest : min(next, d);
            nearest = min(nearest, d);
        }
    }
    return float2(nearest, next);
}

// The bubble pattern foam is drawn with, 0 to 1, repeating: foam is a film between bubbles, so as it
// thins it opens into holes of open water, irregular and of many sizes, leaving the film along their
// borders as a network of lace, finely pocked by small bubbles. Foam shows where the pattern is above
// a threshold that falls as there's more of it; the pattern is evened out, so foam drawn where it's
// above 1 less the foam's amount covers as much of the water as there is foam.
// Billows: rounded lumps packed together, as churned foam heaps up, repeating every way, `cells` of
// them across. 1 at a lump's middle, 0 in the creases between.
float billows(float3 p, int cells, uint salt) {
    float3 at = p * float(cells);
    int3 cell = int3(floor(at));
    float nearest = 9.0;
    for (int z = -1; z <= 1; ++z)
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x) {
                int3 other = cell + int3(x, y, z);
                uint slice = uint((other.z % cells + cells) % cells);
                float2 spot = cellSpot(other.xy, cells, salt + slice * 7919u);
                float deep = cellSpot(other.xy, cells, salt + slice * 7919u + 51u).x;
                nearest = min(nearest, length(at - (float3(other) + float3(spot, deep))));
            }
    return saturate(1.0 - nearest * nearest);
}

// Several sizes of smooth noise summed, each half the last and half as strong, repeating.
float repeatingFractal(float2 p, int cells, int sizes, uint salt) {
    float sum = 0.0, weight = 0.5, total = 0.0;
    for (int i = 0; i < sizes; ++i) {
        sum += weight * repeatingNoise(p, cells, salt + uint(i) * 131u);
        total += weight;
        weight *= 0.5;
        cells *= 2;
    }
    return sum / total;
}

// The pattern foam left on the water is torn into, 0 to 1, repeating: the eddies a breaking crest
// leaves stir its foam into ragged patches with holes, joined and trailed by strings, at every size
// from a couple of meters to a hand's width. Foam shows where the pattern is above 1 less its amount,
// and the pattern is evened out, so it covers about as much of the water as there is foam: nearly
// all of it with holes when thick, shreds and strings when thin.
float tornAt(float2 p) {
    // Stirred twice over, so the strings swirl.
    float2 q = p + (float2(repeatingFractal(p, 4, 3, 1001u), repeatingFractal(p, 4, 3, 2002u)) - 0.5) * 0.25;
    q += (float2(repeatingFractal(q, 9, 2, 3003u), repeatingFractal(q, 9, 2, 4004u)) - 0.5) * 0.06;
    const int cells[4] = {4, 9, 19, 41};
    const float weights[4] = {0.3, 0.3, 0.25, 0.15};
    float strings = 0.0;
    for (int i = 0; i < 4; ++i) {
        float ridge = 1.0 - abs(2.0 * repeatingNoise(q, cells[i], 5005u + uint(i) * 77u) - 1.0);
        strings += weights[i] * ridge * ridge;
    }
    float pattern = 0.4 * repeatingFractal(q, 3, 3, 6006u) + 0.6 * strings;
    // Its values lie in a bell curve about 0.517, 0.09 wide.
    return smoothstep(0.517 - 2.2 * 0.09, 0.517 + 2.2 * 0.09, pattern);
}

// The torn pattern, into the layer under the billowing noise, worked out once.
[shader("compute")]
[numthreads(8, 8, 1)]
void tornMain(uint3 id: SV_DispatchThreadID) {
    bubblesOut[uint3(id.xy, 1 + kBillowSlices)] = tornAt((float2(id.xy) + 0.5) / float(kBubblePoints));
}

[shader("compute")]
[numthreads(8, 8, 1)]
void bubblesMain(uint3 id: SV_DispatchThreadID) {
    if (id.z > 0) {
        float3 at = float3((float2(id.xy) + 0.5) / float(kBubblePoints), (float(id.z) - 0.5) / float(kBillowSlices));
        bubblesOut[id] = billows(at, 4, 11u) * 0.5 + billows(at, 9, 23u) * 0.3 + billows(at, 18, 37u) * 0.2;
        return;
    }
    float2 p = (float2(id.xy) + 0.5) / float(kBubblePoints);
    float2 warp = float2(repeatingNoise(p, 6, 1u), repeatingNoise(p, 6, 2u)) - 0.5;
    float2 big = nearestSpots(frac(p + warp * 0.08), 7, 17u);
    float2 middle = nearestSpots(frac(p + warp * 0.04), 19, 91u);
    float2 small = nearestSpots(p, 61, 313u);
    float bigFilm = 1.0 - smoothstep(0.0, 1.0, saturate((big.y - big.x) / 0.55));
    float middleFilm = 1.0 - smoothstep(0.0, 1.0, saturate((middle.y - middle.x) / 0.6));
    float bubbles = smoothstep(0.0, 1.0, saturate(small.x / 0.45));
    float pattern = bigFilm * 0.5 + middleFilm * 0.3 + bubbles * 0.12 + repeatingNoise(p, 64, 5u) * 0.08;
    // The pattern's values at each sixteenth of the way up, measured.
    const float levels[17] = {0.0169, 0.2192, 0.299, 0.3584, 0.406, 0.4448, 0.4843, 0.5301, 0.5742,
                              0.6151, 0.6526, 0.6937, 0.7414, 0.7901, 0.8388, 0.8915, 0.9958};
    float evened = 0.0;
    for (int i = 0; i < 16; ++i) {
        if (pattern >= levels[i]) evened = (float(i) + saturate((pattern - levels[i]) / (levels[i + 1] - levels[i]))) / 16.0;
    }
    bubblesOut[uint3(id.xy, 0)] = evened;
}

// A random number from 0 to 1, from a seed, moving the seed on.
float randomFrom(inout uint seed) {
    seed = hash(seed);
    return float(seed & 0xFFFFFFu) / 16777216.0;
}

// The largest patch at its point nearest a point of the water at rest: how high it stands there,
// and how far into breaking its crest is (0 to 1, as foamMain births foam).
float mainHeightAt(float2 rest, out float breaking) {
    int2 point = int2(floor(rest / water.sizes.x * float(kWavePoints))) & int(kWavePoints - 1);
    uint3 at = uint3(uint2(point), 0);
    float4 moved = displacementOut[at];
    float4 slopes = slopesOut[at];
    float squeeze = (1.0 + slopes.z) * (1.0 + slopes.w) - moved.w * moved.w;
    breaking = saturate((water.foam.z - squeeze) / 0.04);
    return moved.y;
}

// The slopes of two smooth random fields at a point, their bumps one unit across.
void eddyFields(float3 p, out float3 first, out float3 second) {
    int3 cell = int3(floor(p));
    float3 f = p - float3(cell), t = f * f * (3.0 - 2.0 * f), dt = 6.0 * f * (1.0 - f);
    first = second = 0.0;
    for (int i = 0; i < 8; ++i) {
        int3 corner = int3(i & 1, (i >> 1) & 1, i >> 2);
        uint3 at = uint3(cell + corner + 65536);
        uint h = hash(at.x * 73856093u ^ hash(at.y * 19349663u ^ hash(at.z * 83492791u)));
        float3 w = lerp(1.0 - t, t, float3(corner)), d = dt * (2.0 * float3(corner) - 1.0);
        float3 slope = float3(d.x * w.y * w.z, w.x * d.y * w.z, w.x * w.y * d.z);
        first += slope * (float(h & 0xFFFFu) / 32767.5 - 1.0);
        second += slope * (float(h >> 16) / 32767.5 - 1.0);
    }
}

// The air's own movement at a place (x, z and height) this high above the water: the wind, slower
// near the water as it's measured to be, and its eddies, which it carries along. What's near together moves
// together in them, so spray is folded and torn into wisps rather than scattered.
float3 airAt(float3 place, float above) {
    static const float kRough = 0.002;  // meters: a hard-driven sea's drag on the wind
    float speed = water.wind.z * log(max(above, 0.3) / kRough) / log(10.0 / kRough);
    float3 air = float3(water.wind.xy * speed, 0.0);
    float3 riding = place - float3(water.wind.xy * (0.75 * water.wind.z * waveStep.time), 0.0);
    float3 a, b, c, d;
    // Crossing two fields' slopes gives a flow that neither gathers nor thins the air.
    eddyFields(riding / 3.2 + float3(0.0, 0.0, 0.3 * waveStep.time), a, b);
    eddyFields(riding / 1.1 + float3(7.0, 3.0, 0.8 * waveStep.time), c, d);
    return air + (cross(a, b) * 0.12 + cross(c, d) * 0.05) * speed;
}

// White water in the air, each step, from two causes. Its drops are far too fine to see one by one, so
// each of these stands for a wisp of thousands.
//
// Spray is peeled off the lip by the wind. Nothing throws it: it leaves level, going as the crest goes,
// and the wind draws it out ahead. It rises only where the air does, which over a crest comes in
// patches some meters across: there the veil lifts and curls over, and between them it stays low and
// sinks down the front.
//
// Splash is thrown, where the spilling lip strikes the water just below: low, small bursts that soon
// drop back.
void moveSpray(uint index, Clump wisp, float seconds, float2 along, float2 side, float crestSpeed) {
    float own = float(hash(index * 677u) & 0xFFFFu) / 65535.0;
    bool splash = index % kSplashOneIn == 0;
    if (wisp.motion.w > 0.0) {
        float taken = splash ? 0.7 : lerp(0.1, 0.24, own);  // seconds for the air to take it along
        float ignored;
        float above = wisp.place.z - water.surface.x - mainHeightAt(wisp.place.xy, ignored);
        float3 air = airAt(wisp.place.xyz, above);
        if (!splash) {
            float2 riding = wisp.place.xy - along * (0.6 * water.wind.z * waveStep.time);
            float rising = smoothstep(0.35, 0.9, waver(float2(dot(riding, along) / 5.0, dot(riding, side) / 3.5)));
            air.z += max(0.8 * water.wind.z - crestSpeed, 0.0) * 0.75 * rising * exp(-wisp.place.w / 0.6);
        }
        air.z -= kGravity * taken;
        wisp.motion.xyz += (air - wisp.motion.xyz) * (1.0 - exp(-seconds / taken));
        wisp.place.xyz += wisp.motion.xyz * seconds;
        wisp.place.w += seconds;
        if (wisp.place.w >= wisp.motion.w || above < -0.4) wisp.motion.w = 0.0;
        clumps[index] = wisp;
        return;
    }
    if (!splash && water.oneWave.w < 2.5) return;
    uint seed = hash(index * 9781u + asuint(waveStep.time) * 6271u);
    if (randomFrom(seed) >= water.clumps.x * seconds) return;
    // Wind starts to tear water off crests at about 9 m/s, and does it in earnest in a gale.
    float reach = water.clumps.z, strong = smoothstep(9.0, 24.0, water.wind.z);
    float step = 2.0 * water.sizes.x / float(kWavePoints), time = waveStep.time;
    // A few tries at finding a place on the lip, or where it lands.
    for (int i = 0; i < 8; ++i) {
        float r = reach * sqrt(randomFrom(seed)), angle = randomFrom(seed) * 2.0 * kPi;
        float2 rest = water.oneWave.z > 0.5 ? water.oneWave.xy + (r / reach) * kPi / water.peak.z * float2(cos(angle), sin(angle))
                                            : water.placement.xy + r * float2(cos(angle), sin(angle));
        float breaking, ignored;
        float high = mainHeightAt(rest, breaking);
        float across = dot(rest, side), near = 1.0 - 0.7 * r / reach;
        int2 point = int2(floor(rest / water.sizes.x * float(kWavePoints))) & int(kWavePoints - 1);
        float4 moved = displacementOut[uint3(uint2(point), 0)];
        float white = lastWhite(point);
        float3 thrown;
        if (splash) {
            // Along the roller's leading edge, where white water runs onto water that's still dark.
            int2 ahead = int2(floor((rest + along * step) / water.sizes.x * float(kWavePoints)));
            float edge = saturate((white - lastWhite(ahead)) * 2.5) * smoothstep(0.25, 0.6, white);
            float burst = smoothstep(0.35, 0.85, waver(float2(across / 1.6, time * 2.2 + 20.0)));
            if (randomFrom(seed) > edge * whiteLands(high / max(water.peak.w, 0.01)) * near * (0.1 + 0.9 * burst)) continue;
            if (randomFrom(seed) > 0.4) continue;
            float hard = randomFrom(seed);
            thrown = float3(along * crestSpeed * (0.9 + 0.35 * hard) + side * ((randomFrom(seed) - 0.5) * 2.0), (0.3 + 1.3 * burst) * (0.3 + 0.7 * hard));
            wisp.place.xy = rest + moved.xz;
            wisp.place.z = water.surface.x + high + water.peak.w * 0.1;
            wisp.motion.w = 0.4 + 0.5 * randomFrom(seed);
        } else {
            if (breaking <= 0.1) continue;
            if (high < mainHeightAt(rest + along * step, ignored) || high < mainHeightAt(rest - along * step, ignored)) continue;
            float gust = smoothstep(0.2, 0.8, waver(float2(across / 4.0, time * 1.3)));
            float strand = waver(float2(across / 0.45, time * 2.5 + 40.0)) * 0.6 + waver(float2(across / 0.17, time * 4.0 + 80.0)) * 0.4;
            if (randomFrom(seed) > breaking * near * lerp(0.03, 1.0, strong) * (0.08 + 0.92 * gust) * strand * strand * 2.5) continue;
            thrown = float3(along * crestSpeed * (1.0 + 0.2 * strand) + side * (strand - 0.5), 0.5 * strand);
            // Where the wave's shape puts it, as the surface is drawn when breaking.
            wisp.place.xy = rest + moved.xz * 2.2 + along * (0.9 * high);
            wisp.place.z = water.surface.x + high + water.peak.w * 0.1 * smoothstep(0.08, 0.7, white);
            wisp.motion.w = 0.7 + 1.0 * randomFrom(seed);
        }
        // It leaves over the whole step, not in a layer for each.
        wisp.motion.xyz = thrown;
        wisp.place.xyz += thrown * (seconds * randomFrom(seed));
        wisp.place.w = 0.0;
        clumps[index] = wisp;
        return;
    }
}

// How far the main waves move a point of the water at rest as the surface is drawn (water.slang's
// surfaceAt), x, up and z, a breaking crest peaked and leaning as it is there; and how that changes
// with the point, along x (xy) and along z (zw).
float3 mainMoveAt(float2 rest, out float4 changes) {
    float4 moved, slopes;
    mainWavesAt(rest, moved, slopes);
    float squeeze = (1.0 + slopes.z) * (1.0 + slopes.w) - moved.w * moved.w;
    float steepening = smoothstep(water.foam.z + 0.12, water.foam.z - 0.04, squeeze) * float((uint(water.debug.z) >> 2) & 1u);
    float peaking = 1.0 + (kChosenPeaking - 1.0) * steepening;
    float forward = water.debug.w * water.bands.z + kChosenSpill * steepening;
    float2 wind = water.wind.xy;
    changes = float4(slopes.z * peaking + forward * wind.x * slopes.x, moved.w * peaking + forward * wind.y * slopes.x,
                     moved.w * peaking + forward * wind.x * slopes.y, slopes.w * peaking + forward * wind.y * slopes.y);
    return float3(moved.x * peaking + wind.x * forward * moved.y, moved.y, moved.z * peaking + wind.y * forward * moved.y);
}

// The point of the water at rest that the main waves have moved to under a place in the world, and
// how high the surface stands there: found by Newton's method, as the waves crowd the water's points
// toward a crest, where a plainer search closes in too slowly.
float2 restUnder(float2 place, out float high) {
    float4 changes;
    float2 rest = place - mainMoveAt(place, changes).xz;
    float3 moved = 0.0;
    for (int i = 0; i < 3; ++i) {
        moved = mainMoveAt(rest, changes);
        float2 off = rest + moved.xz - place;
        float a = 1.0 + changes.x, b = changes.z, c = changes.y, d = 1.0 + changes.w;
        float across = max(a * d - b * c, 0.2);
        if (i < 2) rest -= float2(d * off.x - b * off.y, a * off.y - c * off.x) / across;
    }
    high = water.surface.x + moved.y;
    return rest;
}

// The newest spilling white water at a point of the water at rest, between its picture's points.
float4 spillLoadNow(int2 point) {
    int points = int(kSpillPoints);
    int2 first = int2(floor(water.white.xy / kSpillStep)) - points / 2;
    if (any(point < first) || any(point >= first + points)) return 0.0;
    uint3 at = uint3(uint2(point) & (kSpillPoints - 1), 0);
    return waveStep.into == 0 ? spillA[at] : spillB[at];
}
float4 spillNow(float2 rest) {
    float2 at = rest / kSpillStep - 0.5;
    int2 corner = int2(floor(at));
    float2 f = at - float2(corner);
    return lerp(lerp(spillLoadNow(corner), spillLoadNow(corner + int2(1, 0)), f.x),
                lerp(spillLoadNow(corner + int2(0, 1)), spillLoadNow(corner + int2(1, 1)), f.x), f.y);
}

// White water in the air over a spilling crest, each step, of two kinds that have nothing to do with
// each other once they're off the water. Each stands for a wisp of drops too fine to see one by one,
// or for a few big ones. `place` is where it is in the world, x, z and height.
//
// A splash is thrown: where a crest is spilling right now, drops are flung up and forward a hand's
// breadth to half a meter, and fall back within half a second. They're heavy, so the wind hardly moves them.
//
// Spray is what the wind tears off the white water's churning top, in puffs, some stretches and
// moments and not others. It starts off going as the white water under it goes, with no speed of its
// own, and within a tenth of a second or two it's the wind's: it streams on ahead of the crest, faster
// than the wave, lifted and folded only by the wind's own eddies, thins, and settles.
void moveAirborne(uint index, Clump bit, float seconds) {
    bool thrown = index % kThrownOneIn == 0;
    float own = float(hash(index * 677u) & 0xFFFFu) / 65535.0;
    float2 along = water.wind.xy, side = float2(-along.y, along.x);
    float crestSpeed = kGravity / max(water.peak.x, 0.1);
    if (bit.motion.w > 0.0) {
        float high;
        restUnder(bit.place.xy, high);
        float above = bit.place.z - high;
        float3 air = airAt(bit.place.xyz, above);
        if (thrown) {
            bit.motion.xyz += (air - bit.motion.xyz) * (1.0 - exp(-seconds / 1.5));
            bit.motion.z -= kGravity * seconds;
        } else {
            // Fine drops fall through the air at well under a meter a second.
            air.z -= lerp(0.2, 0.7, own);
            bit.motion.xyz += (air - bit.motion.xyz) * (1.0 - exp(-seconds / lerp(0.08, 0.22, own)));
        }
        bit.place.xyz += bit.motion.xyz * seconds;
        bit.place.w += seconds;
        if (bit.place.w >= bit.motion.w || above < -0.05) bit.motion.w = 0.0;
        clumps[index] = bit;
        return;
    }
    uint seed = hash(index * 9781u + asuint(waveStep.time) * 6271u);
    if (randomFrom(seed) >= water.clumps.x * seconds) return;
    float time = waveStep.time;
    // Wind starts to tear water off crests at about 9 m/s, and does it in earnest in a gale.
    float torn = smoothstep(8.0, 24.0, water.wind.z);
    float size = float(kSpillPoints) * kSpillStep * 0.9;
    // A few tries at finding white water to come off.
    for (int i = 0; i < 6; ++i) {
        float2 rest = water.white.xy + (float2(randomFrom(seed), randomFrom(seed)) - 0.5) * size;
        float4 spill = spillNow(rest);
        if (spill.r < 0.15) continue;
        float across = dot(rest, side);
        float chance, life;
        float3 going = float3(along * crestSpeed, 0.0);
        if (thrown) {
            // Flung up off the spilling front in bursts, here and there along the crest: a fringe that's
            // gone as soon as it's seen.
            float burst = smoothstep(0.3, 0.75, waver(float2(across / 0.9, time * 2.4 + 20.0)));
            chance = spill.b * spill.b * spill.r * (0.1 + 0.9 * burst) * 0.7 * sqrt(water.white.z);
            float hard = randomFrom(seed);
            going += float3(along * (0.4 + 2.0 * hard) * lerp(0.5, 1.0, torn) + side * ((randomFrom(seed) - 0.5) * 1.2),
                            (0.4 + 2.4 * hard * randomFrom(seed)) * lerp(0.5, 1.0, spill.r));
            life = 0.15 + 0.3 * randomFrom(seed);
        } else {
            float gust = smoothstep(0.25, 0.7, waver(float2(across / 2.6, time * 1.3)));
            float strand = waver(float2(across / 0.5, time * 2.3 + 40.0));
            // Off the thick of it, where it stands highest.
            chance = smoothstep(0.4, 0.8, spill.r) * (0.3 + 0.7 * spill.b) * torn
                   * (0.04 + 0.96 * gust) * strand * strand * 1.2 * water.white.z;
            going += float3(along * crestSpeed * 0.15 * randomFrom(seed) + side * ((randomFrom(seed) - 0.5) * 0.6), 0.2 + 0.9 * randomFrom(seed));
            life = 0.4 + 0.7 * randomFrom(seed);
        }
        if (randomFrom(seed) > chance) continue;
        float4 changes;
        float3 lifted = mainMoveAt(rest, changes);
        bit.place.xy = rest + lifted.xz;
        bit.place.z = water.surface.x + lifted.y + water.peak.w * 0.05 * spill.r;
        bit.motion.xyz = going;
        // It leaves over the whole step, not in a layer for each.
        bit.place.xyz += going * (seconds * randomFrom(seed));
        bit.place.w = 0.0;
        bit.motion.w = life;
        clumps[index] = bit;
        return;
    }
}

// The clumps of white water, each step. A clump in its life rides the water as the white water does
// (foamMain): carried forward a little faster than the crest on its upper part, so it pours down the
// crest's front, and slowing in the trough, where the crest leaves it behind; one thrown up falls
// back under gravity and rides on from where it lands. A free clump may start at a point near the
// camera where a main crest is breaking right now, the nearer the likelier, thrown forward with the
// crest and a little up, the more the stronger the wind. Far off, the white water drawn on the
// surface is enough, so none starts there.
[shader("compute")]
[numthreads(64, 1, 1)]
void clumpsMain(uint3 id: SV_DispatchThreadID) {
    if (id.x >= kClumps) return;
    float seconds = waveStep.seconds;
    if (seconds <= 0.0) return;
    bool airborne = water.oneWave.w > 1.5;
    Clump clump = clumps[id.x];
    float2 along = water.wind.xy, side = float2(-along.y, along.x);
    float crestSpeed = kGravity / max(water.peak.x, 0.1);
    if (airborne) {
        moveSpray(id.x, clump, seconds, along, side, crestSpeed);
        return;
    }
    if (clump.motion.w > 0.0) {
        float breaking;
        float high = mainHeightAt(clump.place.xy, breaking) / max(water.peak.w, 0.01);
        float2 carried = along * (crestSpeed * lerp(0.15, 1.2, smoothstep(-0.2, 0.15, high)));
        clump.motion.xy += (carried - clump.motion.xy) * (1.0 - exp(-seconds / 0.5));
        clump.place.xy += clump.motion.xy * seconds;
        clump.motion.z -= kGravity * seconds;
        clump.place.z += clump.motion.z * seconds;
        if (clump.place.z < 0.0) {
            clump.place.z = 0.0;
            clump.motion.z = 0.0;
        }
        clump.place.w += seconds;
        if (clump.place.w >= clump.motion.w) clump.motion.w = 0.0;
        clumps[id.x] = clump;
        return;
    }
    uint seed = hash(id.x * 9781u + asuint(waveStep.time) * 6271u);
    if (randomFrom(seed) >= water.clumps.x * seconds) return;
    float reach = water.clumps.z;
    float r = reach * sqrt(randomFrom(seed));
    float angle = randomFrom(seed) * 2.0 * kPi;
    float2 rest = water.placement.xy + r * float2(cos(angle), sin(angle));
    if (water.oneWave.z > 0.5) rest = water.oneWave.xy + (r / reach) * kPi / water.peak.z * float2(cos(angle), sin(angle));
    float breaking;
    mainHeightAt(rest, breaking);
    if (breaking <= 0.0 || randomFrom(seed) > breaking * (1.0 - r / reach)) return;
    float strong = saturate(water.wind.z / 20.0);
    clump.place = float4(rest, 0.05, 0.0);
    clump.motion.xy = along * (crestSpeed * (1.1 + 0.3 * (randomFrom(seed) - 0.5))) + side * ((randomFrom(seed) - 0.5) * 1.5);
    clump.motion.z = (0.3 + 1.5 * randomFrom(seed)) * strong;
    clump.motion.w = 1.0 + 2.0 * randomFrom(seed);
    clumps[id.x] = clump;
}

// The white water in the air over spilling crests, each step, kept where the clumps are.
[shader("compute")]
[numthreads(64, 1, 1)]
void airborneMain(uint3 id: SV_DispatchThreadID) {
    if (id.x >= kClumps || waveStep.seconds <= 0.0) return;
    moveAirborne(id.x, clumps[id.x], waveStep.seconds);
}
