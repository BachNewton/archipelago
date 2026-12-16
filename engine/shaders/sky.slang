// Draws what's behind everything: the sky color and, when the scene asks for them, stars. It
// covers the whole screen at the farthest depth, so only pixels nothing else drew show it. With an
// atmosphere, the sky is the air lit by the sun, with its disc, and the stars turning overhead,
// both dimmed by the air in front of them.

#include "frame.slang"
#include "air.slang"

[[vk::binding(0, 0)]]
ConstantBuffer<Frame> frame;
[[vk::binding(4, 0)]]
Sampler2D transmittance;
[[vk::binding(5, 0)]]
Sampler2D skyView;
[[vk::binding(6, 0)]]
StructuredBuffer<Lighting> lighting;

struct StarsSettings {
    float4 settings;  // x: 1 to draw stars; y: the height of a pixel, in radians of view; z: the sun's size, in radians
};
[[vk::push_constant]]
ConstantBuffer<StarsSettings> stars;

struct VertexOutput {
    float4 position : SV_Position;
    float2 screen : SCREEN;  // -1 to 1 across the screen
};

[shader("vertex")]
VertexOutput vertexMain(uint vertex : SV_VulkanVertexID) {
    // One triangle big enough to cover the screen.
    float2 corner = float2(float((vertex << 1) & 2), float(vertex & 2)) * 2.0 - 1.0;
    VertexOutput output;
    output.position = float4(corner, 0.0, 1.0);  // depth is reversed: 0 is the farthest
    output.screen = corner;
    return output;
}

float hash(float3 p) {
    p = frac(p * float3(443.897, 441.423, 437.195));
    p += dot(p, p.yzx + 19.19);
    return frac((p.x + p.y) * p.z);
}

// Stars in one layer: space split into cells, at most one star per cell, at a random point in it.
float3 starLayer(float3 direction, float cells, float chance, float pixel) {
    float3 point = direction * cells;
    float3 cell = floor(point);
    float3 color = 0.0;
    for (int i = 0; i < 8; ++i) {
        float3 corner = cell + float3(float(i & 1), float((i >> 1) & 1), float((i >> 2) & 1)) - 0.5;
        if (hash(corner) > chance) continue;
        float3 star = corner + float3(hash(corner + 1.7), hash(corner + 3.1), hash(corner + 5.3));
        float3 toward = normalize(star);
        float angle = acos(saturate(dot(toward, direction)));
        // Each star is about a pixel and a half across whatever the resolution, so it never flickers.
        float glow = saturate(1.0 - angle / (pixel * 1.2));
        float brightness = pow(hash(corner + 7.7), 4.0) * 1.8 + 0.08;
        float warmth = hash(corner + 9.9);
        float3 tint = lerp(float3(0.75, 0.85, 1.0), float3(1.0, 0.85, 0.65), warmth);
        color += tint * brightness * glow * glow;
    }
    return color;
}

// One star's light, in lux, at the brightness starLayer gives it.
static const float kStarLux = 4e-6;
// The brightness starLayer gives its brightest star; and the faintest a light can be beside what's
// behind it and still be seen, about what eyes notice in daylight and finer than a screen's steps
// in the middle tones.
static const float kBrightestStar = 1.88;
static const float kFaintestContrast = 0.01;

// The sky through the air, in candela per square meter, exposed for the frame.
float3 atmosphereSky(float3 direction) {
    float3 color = skyLight(skyView, direction);
    float r = cameraRadius(frame.cameraPosition.y);
    float3 through = transmittanceToward(transmittance, r, direction.y);
    float pixel = stars.settings.y;
    // The stars, turned with the sky: each a point of light, its brightness spread over its pixel.
    float3 starward = frame.starRotation[0].xyz * direction.x + frame.starRotation[1].xyz * direction.y
                    + frame.starRotation[2].xyz * direction.z;
    // Worked out only where the brightest star, undimmed by the air, could show against the sky
    // behind it: by day even it is too faint a part of the sky's light to see.
    float brightest = kBrightestStar * kStarLux / (pixel * pixel);
    bool seen = brightest > dot(color, kLuminance) * kFaintestContrast;
    float3 starlight = seen ? starLayer(starward, 60.0, 0.05, pixel) + starLayer(starward, 160.0, 0.025, pixel) * 0.35 : 0.0;
    color += (starlight * kStarLux / (pixel * pixel) + kAirglow) * through;
    float size = stars.settings.z;
    if (size > 0.0) {
        // The sun's disc, darker toward its edge, holding all its light.
        float3 toSun = normalize(frame.sunDirection.xyz);
        float sunAngle = acos(saturate(dot(direction, toSun)));
        if (sunAngle < size + pixel) {
            float edge = saturate((size - sunAngle) / (pixel * 1.5) + 0.5);
            float limb = sqrt(saturate(1.0 - (sunAngle / size) * (sunAngle / size)));
            color += frame.sunColor.rgb / (kPi * size * size) * (0.4 + 0.6 * limb) / 0.8 * edge * through;
        }
    }
    return min(color * lighting[0].exposure.x, 60000.0);
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target {
    // The point on the far plane behind this pixel, kept in homogeneous form: its w shrinks toward
    // nothing as the far plane recedes, so the direction is found without dividing by it.
    float4 far = frame.inverseViewProjection[0] * input.screen.x + frame.inverseViewProjection[1] * input.screen.y
               + frame.inverseViewProjection[2] * 0.0 + frame.inverseViewProjection[3];
    float3 direction = normalize(far.xyz - frame.cameraPosition.xyz * far.w);
    if (hasAtmosphere(frame)) return float4(atmosphereSky(direction), 1.0);
    float3 color = frame.skyColor.rgb;
    if (stars.settings.x > 0.5) {
        float pixel = stars.settings.y;
        // A few bright stars, and more faint ones.
        color += starLayer(direction, 60.0, 0.05, pixel);
        color += starLayer(direction, 160.0, 0.025, pixel) * 0.35;
    }
    float sunSize = stars.settings.z;
    if (sunSize > 0.0) {
        // A bright disc with a soft edge, inside a glow that fades over several times its size.
        float3 sun = normalize(frame.sunDirection.xyz);
        float angle = acos(saturate(dot(direction, sun)));
        float pixel = stars.settings.y;
        float disc = saturate((sunSize - angle) / (pixel * 1.5) + 0.5);
        float3 tint = frame.sunColor.rgb / max(max(frame.sunColor.r, frame.sunColor.g), max(frame.sunColor.b, 1e-4));
        float glow = exp(-angle / (sunSize * 1.6)) * 0.55 + exp(-angle / (sunSize * 8.0)) * 0.12;
        color = lerp(color + tint * glow, float3(1.0, 0.98, 0.92) * 1.4, disc);
    }
    return float4(color, 1.0);
}
