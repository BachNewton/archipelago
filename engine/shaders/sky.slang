// Draws what's behind everything: the sky color and, when the scene asks for them, stars. It
// covers the whole screen at the farthest depth, so only pixels nothing else drew show it.

// What every shader drawing the scene knows about the frame; the renderer's FrameData matches it.
struct Light {
    float4 positionRadius;  // xyz: where; w: how far it reaches
    float4 color;           // rgb, linear, times its brightness
};
struct Frame {
    // The view-projection matrix and its inverse, as four columns each.
    float4 viewProjection[4];
    float4 inverseViewProjection[4];
    float4 sunDirection;    // xyz: toward the sun
    float4 sunColor;        // rgb, linear
    float4 ambientAbove;    // rgb, linear
    float4 ambientBelow;    // rgb, linear
    float4 cameraPosition;  // xyz; w: where haze starts
    float4 skyColor;        // rgb, linear; w: the haze's range, 0 for none
    float4 lightCount;      // x
    Light lights[8];
    // From world space to the shadow map's, as four columns.
    float4 shadowMatrix[4];
    // x: 1 when there are shadows; y: a shadow map texel's width, as a share of the map; z: how far
    // to step off a surface before looking it up, in meters, so it doesn't shadow itself
    float4 shadowSettings;
};

[[vk::binding(0, 0)]]
ConstantBuffer<Frame> frame;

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
    output.position = float4(corner, 1.0, 1.0);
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

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target {
    float3 color = frame.skyColor.rgb;
    float4 far = frame.inverseViewProjection[0] * input.screen.x + frame.inverseViewProjection[1] * input.screen.y
               + frame.inverseViewProjection[2] * 1.0 + frame.inverseViewProjection[3];
    float3 direction = normalize(far.xyz / far.w - frame.cameraPosition.xyz);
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
