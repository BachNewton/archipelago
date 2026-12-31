// Turns the drawn picture, whose light can be far brighter than a screen shows, into the one on
// screen. With an atmosphere, it first measures how bright the scene is and adapts the exposure
// toward it, as eyes do; then it exposes the picture and rolls its highlights off softly. A scene
// without one is shown as it is.

#include "air.slang"

// The frame's light, which holds the exposure: written by the measure, read by the finish.
[[vk::binding(6, 0)]] RWStructuredBuffer<Lighting> lighting;
[[vk::binding(7, 0)]] Sampler2D picture;
[[vk::binding(8, 0)]] StructuredBuffer<Lighting> lightingRead;
// The patterns glare makes around a bright light (glare.hpp), each the eye a moment apart: how much
// brighter than its ring's average each point is, by color, reaching kGlarePatternDegrees out.
[[vk::binding(9, 0)]] Sampler2DArray glarePatterns;
static const uint kGlareFrames = 8;
static const float kGlarePatternDegrees = 12.0;

// What the renderer tells it, by push constant; its FinishConstants matches it.
struct FinishConstants {
    // x: 1 to expose and tone map; y: seconds since the start, which move the glare; z: the frame's
    // number, which moves the dither; w: the sun's radius, in radians
    float4 finish;
    // y: 1 to settle the exposure at once rather than adapt; z: seconds since the last frame;
    // w: exposure compensation, in stops
    float4 exposure;
    // xy: where the sun is in the picture, 0 to 1; z: the picture's height in degrees of view;
    // w: 1 when the sun is ahead of the camera
    float4 sun;
    // x: the sun's height above the horizon the camera sees, in degrees; y: how much of clouds'
    // light the measure counts, 1 for all of it
    float4 horizon;
};
[[vk::push_constant]] ConstantBuffer<FinishConstants> constants;

// The measure's histogram: the points' weights, and their weighted logarithms of brightness,
// by how bright they are, in fixed point so they add up atomically.
static const uint kBins = 64;
static const float kLowestLog = -20.0, kHighestLog = 20.0;  // log2 of candela per square meter
static const float kFixed = 1024.0;
groupshared uint binWeights[kBins];
groupshared uint binLogs[kBins];

// The scene's brightness, from a grid of points across the picture weighted toward its middle:
// the average, in logarithms, of its brightest third, less the brightest few points. Eyes look at
// what's lit: at dusk they see the bright sky in its deep colors and the land under it go dark,
// rather than opening up for the dark land and washing the sky out; and a small bright light, the
// sun itself or a lamp, doesn't swamp the rest. The owner chose the brightest third over the
// brighter half and the whole picture, comparing dusk in Sky Lab. Then the exposure moves toward
// the one that suits it, taking about a second.
static const float kFromShare = 0.67, kToShare = 0.98;
[shader("compute")]
[numthreads(256, 1, 1)]
void exposureMain(uint index: SV_GroupIndex) {
    Lighting light = lighting[0];
    float drawnAt = max(light.exposure.x, 1e-12);
    if (index < kBins) {
        binWeights[index] = 0;
        binLogs[index] = 0;
    }
    GroupMemoryBarrierWithGroupSync();
    const uint across = 64, down = 36;
    for (uint s = index; s < across * down; s += 256) {
        float2 uv = (float2(s % across, s / across) + 0.5) / float2(across, down);
        // The picture's alpha is how much of a point isn't cloud: clouds laid over it leave there how
        // much shows through them. A cloud's light counts for less (see Clouds::metered).
        float4 drawn = picture.SampleLevel(uv, 0.0);
        float luminance = dot(drawn.rgb, kLuminance) / drawnAt * lerp(constants.horizon.y, 1.0, saturate(drawn.a));
        float2 fromMiddle = (uv - 0.5) * float2(1.5, 1.0);
        float weight = exp(-dot(fromMiddle, fromMiddle) * 3.0);
        float logLuminance = clamp(log2(max(luminance, 1e-12)), kLowestLog, kHighestLog - 1e-3);
        uint bin = uint((logLuminance - kLowestLog) / (kHighestLog - kLowestLog) * float(kBins));
        InterlockedAdd(binWeights[bin], uint(weight * kFixed + 0.5));
        InterlockedAdd(binLogs[bin], uint(weight * (logLuminance - kLowestLog) * kFixed + 0.5));
    }
    GroupMemoryBarrierWithGroupSync();
    if (index != 0) return;
    float total = 0.0;
    for (uint b = 0; b < kBins; ++b) total += float(binWeights[b]);
    float from = total * kFromShare, to = total * kToShare;
    float below = 0.0, logSum = 0.0, weightSum = 0.0;
    for (uint b = 0; b < kBins; ++b) {
        float weight = float(binWeights[b]);
        if (weight <= 0.0) continue;
        // The part of this bin's weight that falls between the two shares.
        float taken = clamp(min(below + weight, to) - max(below, from), 0.0, weight);
        logSum += float(binLogs[b]) / weight * taken;
        weightSum += taken;
        below += weight;
    }
    float average = exp2(logSum / max(weightSum, 1e-6) + kLowestLog);
    float target = targetExposure(average, constants.exposure.w);
    float settle = constants.exposure.y > 0.5 ? 1.0 : 1.0 - exp(-constants.exposure.z / 1.1);
    float adapted = exp2(lerp(log2(max(light.exposure.y, 1e-12)), log2(target), settle));
    lighting[0].exposure = float4(light.exposure.x, adapted, average, 0.0);
}

struct VertexOutput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD;
};

[shader("vertex")]
VertexOutput vertexMain(uint vertex: SV_VulkanVertexID) {
    // One triangle big enough to cover the screen.
    float2 corner = float2(float((vertex << 1) & 2), float(vertex & 2));
    VertexOutput output;
    output.position = float4(corner * 2.0 - 1.0, 0.0, 1.0);
    output.uv = corner;
    return output;
}

// Khronos' PBR Neutral: colors as they are up to near full brightness, then compressed, keeping
// their hue, so a sunset stays orange rather than going white. Its toe deepens the darkest colors,
// here by their brightness alone: Khronos takes the same amount off red, green and blue, which
// leaves a dark near-grey with one strong color, and dusk's water looked like a heat map of blue,
// orange and black. The owner chose this over Khronos' own, whose sunset skies are richer, and over
// halfway between.
float3 neutral(float3 color) {
    const float startCompression = 0.8 - 0.04;
    const float desaturation = 0.15;
    float lowest = min(color.r, min(color.g, color.b));
    float offset = lowest < 0.08 ? lowest - 6.25 * lowest * lowest : 0.04;
    color *= max(dot(color - offset, kLuminance), 0.0) / max(dot(color, kLuminance), 1e-9);
    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression) return color;
    const float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / (peak + d - startCompression);
    color *= newPeak / peak;
    float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
    return lerp(color, newPeak, g);
}

float toEncoded(float linear) { return linear <= 0.0031308 ? linear * 12.92 : 1.055 * pow(linear, 1.0 / 2.4) - 0.055; }
float toLinear(float encoded) { return encoded <= 0.04045 ? encoded / 12.92 : pow((encoded + 0.055) / 1.055, 2.4); }

// Glare: light from the sun scattered inside the eye, a veil over everything near it that hides
// the edge of its disc, with fine needles fanning out (the ciliary corona), in the pattern the
// eye's pupil, lens and lashes give it (glare.hpp). How bright the veil is follows Stiles and
// Holladay's measure of glare in the eye: ten times the light reaching the eye, in lux, over the
// angle from the light in degrees, squared; so it fades as the air dims the sun.
// The owner chose these, judging the sun live in Sky Lab: the veil at 0.3 of the eye's measured
// glare, and the needles at a trace in daylight, so the noon sun is a soft blaze, not a sparkle.
static const float kGlareStrength = 0.3;
// How strongly the needles show in full daylight, against the veil.
static const float kDaylightNeedles = 0.04;
float3 glare(float2 uv, Lighting light) {
    if (constants.sun.w < 0.5 || kGlareStrength <= 0.0) return 0.0;
    uint width, height;
    picture.GetDimensions(width, height);
    float degreesPerPixel = constants.sun.z / float(height);
    float2 offset = (uv - constants.sun.xy) * float2(width, height) * degreesPerPixel;
    float degrees = length(offset);
    // Only as much of the sun as shows gives glare. Its setting behind the Earth's horizon is
    // already in the light reaching the eye, smoothly; what the picture tells is whether land or
    // anything else is in front of it: points across its disc above the horizon, each counting
    // for more the further it's past far brighter than the scene, as only the sun's disc is (even
    // the glow around it is far dimmer). Points at or below the horizon line say nothing, since the
    // picture there is a pixel or two of ground.
    float shown = 1.0;
    float sunRadius = constants.finish.w;
    if (all(constants.sun.xy >= 0.0) && all(constants.sun.xy <= 1.0) && sunRadius > 0.0) {
        float discLight = light.exposure.z * 3000.0;
        float radiusDegrees = sunRadius * 57.2957795;
        float2 radiusUv = radiusDegrees / degreesPerPixel / float2(width, height);
        float lit = 0.0, count = 0.0;
        for (int i = -2; i <= 2; ++i) {
            for (int j = -2; j <= 2; ++j) {
                float2 p = float2(i, j) * 0.4;
                if (dot(p, p) > 0.81) continue;
                // The picture's y runs down, so a point lower on the disc is nearer the horizon.
                if (constants.horizon.x - p.y * radiusDegrees < 2.0 * degreesPerPixel) continue;
                float there = dot(picture.SampleLevel(constants.sun.xy + p * radiusUv, 0.0).rgb, kLuminance) / max(light.exposure.x, 1e-12);
                lit += saturate(log10(max(there, 1e-12) / discLight) * 0.5 + 0.5);
                count += 1.0;
            }
        }
        if (count > 0.0) shown = lit / count;
    }
    float veil = 10.0 / (degrees * degrees + 0.1);
    // The eye is never still: its pupil flickers wider and narrower and the particles in its lens
    // drift, so the needles keep dissolving and re-forming. Every moment of the eye is mixed in at
    // once, each fading in and out at its own slow, uneven pace, so no one pattern ever shows on
    // its own; the mix's contrast is brought back to one pattern's, which mixing would soften. The
    // whole swells and shrinks a little with the pupil. It fades out toward its edge, read at the
    // size that suits the screen.
    float3 pattern = 1.0;
    if (degrees < kGlarePatternDegrees) {
        float time = constants.finish.y;
        float breathing = 1.0 + 0.015 * sin(time * 1.7) + 0.01 * sin(time * 4.3 + 1.3);
        float2 at = offset / (kGlarePatternDegrees * breathing) * 0.5 + 0.5;
        float lod = log2(max(512.0 / (2.0 * kGlarePatternDegrees) * degreesPerPixel, 1.0));
        float3 mixed = 0.0;
        float weights = 0.0, squares = 0.0;
        for (uint frame = 0; frame < kGlareFrames; ++frame) {
            float f = float(frame);
            float w = 0.5 + 0.5 * sin(time * (0.9 + 0.37 * f) + f * 2.4) * sin(time * (0.53 + 0.21 * f) + f * 1.1);
            w *= w;
            mixed += glarePatterns.SampleLevel(float3(at, f), lod).rgb * w;
            weights += w;
            squares += w * w;
        }
        mixed /= max(weights, 1e-6);
        pattern = max(1.0 + (mixed - 1.0) * sqrt(weights * weights / max(squares, 1e-6)), 0.0);
    }
    pattern = lerp(pattern, 1.0, smoothstep(0.6, 1.0, degrees / kGlarePatternDegrees));
    // The colors at the needles' tips, faint: in an eye the speckle of particles at many depths in
    // the lens averages most of the color out, which one pattern can't.
    pattern = lerp(dot(pattern, kLuminance), pattern, 0.35);
    // The needles stand out against the dark, from a wide pupil, as from a light on a dark night;
    // in daylight the pupil is small and the needles are lost in the veil's broad blaze.
    float dark = saturate((3.0 - log10(max(light.exposure.z, 1e-6))) / 4.0);
    pattern = 1.0 + (pattern - 1.0) * lerp(kDaylightNeedles, 1.0, dark);
    return light.sun.rgb * veil * pattern * kGlareStrength * shown;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target {
    float3 color = picture.SampleLevel(input.uv, 0.0).rgb;
    if (constants.finish.x < 0.5) return float4(color, 1.0);
    Lighting light = lightingRead[0];
    float drawnAt = max(light.exposure.x, 1e-12);
    float luminance = dot(color, kLuminance) / drawnAt;
    color *= light.exposure.y / drawnAt;
    color += glare(input.uv, light) * light.exposure.y;
    // In the dark, colors fade toward a cool grey, as eyes see them: by rods, which see no color.
    // Where the light itself is bright enough for cones, as in a dawn glow on a dark night, its
    // color stays.
    float night = min(nightVision(light.exposure.z), nightVision(luminance)) * 0.75;
    color = lerp(color, dot(color, kLuminance) * float3(0.62, 0.78, 1.0) * 1.15, night);
    color = neutral(color);
    // A little noise, a fraction of a step of the screen's 256, so smooth skies don't band.
    float2 pixel = input.position.xy + constants.finish.z * float2(5.3, 7.1);
    float noise = frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715)))) - 0.5;
    float3 encoded = float3(toEncoded(color.r), toEncoded(color.g), toEncoded(color.b)) + noise / 255.0;
    return float4(toLinear(saturate(encoded.r)), toLinear(saturate(encoded.g)), toLinear(saturate(encoded.b)), 1.0);
}
