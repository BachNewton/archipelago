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
// Per patch: the slopes squared and multiplied, for their spread once averaged.
[[vk::binding(6, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> momentsOut;
// The foam on the largest patch, 0 to 1, in two pictures taking turns, each frame's from the other's.
[[vk::binding(7, 0)]] [[vk::image_format("r16f")]] RWTexture2DArray<float> foamA;
[[vk::binding(8, 0)]] [[vk::image_format("r16f")]] RWTexture2DArray<float> foamB;
// The bubble pattern foam is drawn with, worked out once.
[[vk::binding(9, 0)]] [[vk::image_format("r16f")]] RWTexture2DArray<float> bubblesOut;

// One step of the waves: the time they're worked out for (usually the frame's; earlier ones while
// the foam is grown afresh), which foam picture it writes, and how many seconds it moves foam on.
struct WaveStep {
    float time;
    uint into;
    float seconds;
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

[shader("compute")]
[numthreads(8, 8, 1)]
void assembleMain(uint3 id: SV_DispatchThreadID) {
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
    momentsOut[id] = float4(slope * slope, slope.x * slope.y, 0.0);
}

// Whitecaps: where the sea's main crests, the largest patch's, squeeze past breaking, foam builds
// up; the shorter waves only shape it, as they ride the main ones. What was there spreads a little
// into its neighbors and fades. It stays where it was born while the waves run on through it, so
// it trails behind the crest that made it.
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
    foam = min(foam, 1.0);
    if (waveStep.into == 0) foamA[at] = foam;
    else foamB[at] = foam;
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
[shader("compute")]
[numthreads(8, 8, 1)]
void bubblesMain(uint3 id: SV_DispatchThreadID) {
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
