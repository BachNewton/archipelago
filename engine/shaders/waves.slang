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
// Per patch: the foam on it, 0 to 1, in two pictures taking turns, each frame's from the other's.
[[vk::binding(7, 0)]] [[vk::image_format("r16f")]] RWTexture2DArray<float> foamA;
[[vk::binding(8, 0)]] [[vk::image_format("r16f")]] RWTexture2DArray<float> foamB;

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
    if (length_ <= lowest || length_ > highest || water.wind.z < 0.05) return 0.0;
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
    float2 h = times(s.xy, turn) + times(s.zw, float2(turn.x, -turn.y));
    float2 across = length_ > 0.0 ? k / length_ : 0.0;
    // Each field's spectrum: the sideways movement, toward the crests; the height; its slopes;
    // and how the sideways movement changes, for how the surface bunches up.
    float2 moveX = times(float2(0.0, -across.x), h);
    float2 moveZ = times(float2(0.0, -across.y), h);
    float2 slopeX = times(float2(0.0, k.x), h);
    float2 slopeZ = times(float2(0.0, k.y), h);
    float2 moveXX = h * (k.x * across.x);
    float2 moveZZ = h * (k.y * across.y);
    float2 moveXZ = h * (k.x * across.y);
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

// Whitecaps: where this patch's surface is squeezed past breaking at a crest, foam is born; what
// was there fades. It stays where it was born while the waves run on through it, so it trails
// behind the crest that made it. (Moving it downwind as well meant resampling it between points
// every frame, which blurred it into a haze.)
[shader("compute")]
[numthreads(8, 8, 1)]
void foamMain(uint3 id: SV_DispatchThreadID) {
    float4 moved = displacementOut[id];
    float4 slopes = slopesOut[id];
    float squeeze = (1.0 + slopes.z) * (1.0 + slopes.w) - moved.w * moved.w;
    float breaking = saturate((water.foam.z - squeeze) / 0.12);
    float before = waveStep.into == 0 ? foamB[id] : foamA[id];
    float foam = max(before * exp(-waveStep.seconds / water.foam.y), breaking);
    if (waveStep.into == 0) foamA[id] = foam;
    else foamB[id] = foam;
}
