// What every shader drawing the scene knows about the frame; the renderer's FrameData matches it.
// Included by lit.slang and sky.slang.
struct Light {
    float4 positionRadius;  // xyz: where; w: how far it reaches
    float4 color;           // rgb, linear, times its brightness
};
struct Frame {
    // The view-projection matrix and its inverse, as four columns each.
    float4 viewProjection[4];
    float4 inverseViewProjection[4];
    float4 sunDirection;    // xyz: toward the sun
    float4 sunColor;        // rgb, linear: with an atmosphere, its light above the air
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
    // x: 1 with an atmosphere; y: 1 when the moon casts the shadows rather than the sun
    float4 skySettings;
    float4 moonDirection;   // xyz: toward the moon
    float4 moonColor;       // rgb, linear: its light above the air
    // From the world's directions to the stars' own, as three columns: the sky turning overhead.
    float4 starRotation[3];
};

bool hasAtmosphere(Frame frame) { return frame.skySettings.x > 0.5; }

// How much of the sun (or the moon, when it casts the shadows) reaches a point: 1 in full light,
// 0 in shadow, softened over a few texels, and fading out toward the shadow area's edges.
float shadowAt(Sampler2DShadow shadowMap, Frame frame, float3 position, float3 normal) {
    if (frame.shadowSettings.x < 0.5) return 1.0;
    position += normal * frame.shadowSettings.z;
    float4 shadow = frame.shadowMatrix[0] * position.x + frame.shadowMatrix[1] * position.y
                  + frame.shadowMatrix[2] * position.z + frame.shadowMatrix[3];
    float3 coordinates = shadow.xyz / shadow.w;
    float2 uv = coordinates.xy * 0.5 + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0) || coordinates.z > 1.0) return 1.0;
    float texel = frame.shadowSettings.y;
    float lit = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            lit += shadowMap.SampleCmpLevelZero(uv + float2(x, y) * texel, coordinates.z);
        }
    }
    // Toward the shadow area's edge, shadows fade out, rather than stopping at a straight line.
    float2 fromEdge = min(uv, 1.0 - uv);
    float inside = smoothstep(0.0, 0.08, min(fromEdge.x, fromEdge.y));
    return lerp(1.0, lit / 9.0, inside);
}
