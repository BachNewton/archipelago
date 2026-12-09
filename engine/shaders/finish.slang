// Turns the drawn picture, whose light can be far brighter than a screen shows, into the one on
// screen. With an atmosphere, it first measures how bright the scene is and adapts the exposure
// toward it, as eyes do; then it exposes the picture and rolls its highlights off softly. A scene
// without one is shown as it is.

#include "air.slang"

// The frame's light, which holds the exposure: written by the measure, read by the finish.
[[vk::binding(6, 0)]] RWStructuredBuffer<Lighting> lighting;
[[vk::binding(7, 0)]] Sampler2D picture;
[[vk::binding(8, 0)]] StructuredBuffer<Lighting> lightingRead;

// What the renderer tells it, by push constant; its FinishConstants matches it.
struct FinishConstants {
    // x: 1 to expose and tone map; z: the frame's number, which moves the dither
    float4 finish;
    // y: 1 to settle the exposure at once rather than adapt; z: seconds since the last frame;
    // w: exposure compensation, in stops
    float4 exposure;
};
[[vk::push_constant]] ConstantBuffer<FinishConstants> constants;

groupshared float logSums[256];
groupshared float weightSums[256];

// The scene's average brightness, from a grid of points across the picture, weighted toward its
// middle and averaged in logarithms so a bright sun doesn't swamp it; then the exposure moves
// toward the one that suits it, taking about a second.
[shader("compute")]
[numthreads(256, 1, 1)]
void exposureMain(uint index: SV_GroupIndex) {
    Lighting light = lighting[0];
    float drawnAt = max(light.exposure.x, 1e-12);
    const uint across = 64, down = 36;
    float logSum = 0.0, weightSum = 0.0;
    for (uint s = index; s < across * down; s += 256) {
        float2 uv = (float2(s % across, s / across) + 0.5) / float2(across, down);
        float3 color = picture.SampleLevel(uv, 0.0).rgb;
        float luminance = dot(color, kLuminance) / drawnAt;
        float2 fromMiddle = (uv - 0.5) * float2(1.5, 1.0);
        float weight = exp(-dot(fromMiddle, fromMiddle) * 3.0);
        logSum += log2(max(luminance, 1e-6)) * weight;
        weightSum += weight;
    }
    logSums[index] = logSum;
    weightSums[index] = weightSum;
    GroupMemoryBarrierWithGroupSync();
    for (uint stride = 128; stride > 0; stride /= 2) {
        if (index < stride) {
            logSums[index] += logSums[index + stride];
            weightSums[index] += weightSums[index + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (index != 0) return;
    float average = exp2(logSums[0] / weightSums[0]);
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
// their hue, so a sunset stays orange rather than going white.
float3 neutral(float3 color) {
    const float startCompression = 0.8 - 0.04;
    const float desaturation = 0.15;
    float lowest = min(color.r, min(color.g, color.b));
    float offset = lowest < 0.08 ? lowest - 6.25 * lowest * lowest : 0.04;
    color -= offset;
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

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target {
    float3 color = picture.SampleLevel(input.uv, 0.0).rgb;
    if (constants.finish.x < 0.5) return float4(color, 1.0);
    Lighting light = lightingRead[0];
    color *= light.exposure.y / max(light.exposure.x, 1e-12);
    // In the dark, colors fade toward a cool grey, as eyes see them.
    float night = nightVision(light.exposure.z) * 0.75;
    color = lerp(color, dot(color, kLuminance) * float3(0.62, 0.78, 1.0) * 1.15, night);
    color = neutral(color);
    // A little noise, a fraction of a step of the screen's 256, so smooth skies don't band.
    float2 pixel = input.position.xy + constants.finish.z * float2(5.3, 7.1);
    float noise = frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715)))) - 0.5;
    float3 encoded = float3(toEncoded(color.r), toEncoded(color.g), toEncoded(color.b)) + noise / 255.0;
    return float4(toLinear(saturate(encoded.r)), toLinear(saturate(encoded.g)), toLinear(saturate(encoded.b)), 1.0);
}
