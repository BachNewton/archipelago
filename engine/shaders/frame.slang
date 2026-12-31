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
    // x: 1 with an atmosphere
    float4 skySettings;
    // From the world's directions to the stars' own, as three columns: the sky turning overhead.
    float4 starRotation[3];
    // The clouds' shadows (cloudShadePicture). xy: the middle, in x and z, of the square of ground
    // the picture covers, where the sunlight crosses the cloud bases' height; z: 1 over the square's
    // width in meters; w: the bases' height in meters, below 0 when clouds cast no shadows
    float4 cloudShade;
    // xy: how far a ray of sunlight travels along x and z for each meter it climbs; z: how distinct
    // the shadows are, 0 with the sun too low for the picture to follow them, when every point has
    // their average; w: from the bases to the highest tops, in meters
    float4 cloudShadeSun;
};

// How much of the sun's light gets down through the clouds, seen from above, with smaller averaged
// copies down to one point, the whole square's average. The renderer always binds a picture here.
[[vk::binding(13, 0)]] Sampler2D cloudShadePicture;

// How much of the sun's light reaches a point through the clouds, 0 to 1: one read of the picture
// where the ray of sunlight through the point crosses the bases' height, blurred to about what a
// pixel covers of the ground there, which is a long stretch seen from low down and far off. Points beyond the picture's square get its average; above the bases the shade fades
// to full light at the layer's top.
float cloudShadeAt(Frame frame, float3 position) {
    float base = frame.cloudShade.w;
    if (base < 0.0) return 1.0;
    float2 across = position.xz + frame.cloudShadeSun.xy * (base - position.y);
    float2 uv = (across - frame.cloudShade.xy) * frame.cloudShade.z + 0.5;
    float2 off = abs(uv - 0.5) * 2.0;
    float averaged = max(smoothstep(0.8, 1.0, max(off.x, off.y)), 1.0 - frame.cloudShadeSun.z);
    float shade = 1.0;
    if (averaged < 1.0) {
        float3 away = position - frame.cameraPosition.xyz;
        float covered = 0.001 * dot(away, away) / max(abs(away.y), 1.0);
        uint width, height;
        cloudShadePicture.GetDimensions(width, height);
        shade = cloudShadePicture.SampleLevel(uv, clamp(log2(covered * frame.cloudShade.z * float(width)), 0.0, 6.0)).r;
    }
    if (averaged > 0.0) shade = lerp(shade, cloudShadePicture.SampleLevel(float2(0.5, 0.5), 16.0).r, averaged);
    return lerp(shade, 1.0, saturate((position.y - base) / frame.cloudShadeSun.w));
}

bool hasAtmosphere(Frame frame) { return frame.skySettings.x > 0.5; }

// How much of the sun reaches a point: 1 in full light,
// 0 in shadow, softened over a few texels, and fading out toward the shadow area's edges; less
// under a cloud's shadow, wherever the point is.
float shadowAt(Sampler2DShadow shadowMap, Frame frame, float3 position, float3 normal) {
    float sun = cloudShadeAt(frame, position);
    if (frame.shadowSettings.x < 0.5) return sun;
    position += normal * frame.shadowSettings.z;
    float4 shadow = frame.shadowMatrix[0] * position.x + frame.shadowMatrix[1] * position.y
                  + frame.shadowMatrix[2] * position.z + frame.shadowMatrix[3];
    float3 coordinates = shadow.xyz / shadow.w;
    float2 uv = coordinates.xy * 0.5 + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0) || coordinates.z > 1.0) return sun;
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
    return sun * lerp(1.0, lit / 9.0, inside);
}
