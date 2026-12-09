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
