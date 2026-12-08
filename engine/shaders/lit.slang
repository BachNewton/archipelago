// Draws lit shapes: a sun, a sky-and-ground ambient light, point lights, a checker pattern on
// checkered surfaces, and distance haze that fades into the sky. Glowing surfaces show their color
// unlit.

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
};

[[vk::binding(0, 0)]]
ConstantBuffer<Frame> frame;

struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    // The shape's transform as four columns, and its color. Alpha says the surface: 0 checkered,
    // 1 plain, 2 glowing.
    [[vk::location(2)]] float4 transform0 : TRANSFORM0;
    [[vk::location(3)]] float4 transform1 : TRANSFORM1;
    [[vk::location(4)]] float4 transform2 : TRANSFORM2;
    [[vk::location(5)]] float4 transform3 : TRANSFORM3;
    [[vk::location(6)]] float4 color : COLOR;
};

struct VertexOutput {
    float4 position : SV_Position;
    float3 worldPosition : WORLD_POSITION;
    float3 normal : NORMAL;
    float4 color : COLOR;
};

[shader("vertex")]
VertexOutput vertexMain(VertexInput input) {
    float4 world = input.transform0 * input.position.x + input.transform1 * input.position.y
                 + input.transform2 * input.position.z + input.transform3;
    // Normals transform by the inverse transpose (here up to its length, which the fragment shader
    // normalizes away), which keeps them at right angles to surfaces under any scaling.
    float3 a = input.transform0.xyz;
    float3 b = input.transform1.xyz;
    float3 c = input.transform2.xyz;
    float3 normal = cross(b, c) * input.normal.x + cross(c, a) * input.normal.y + cross(a, b) * input.normal.z;

    VertexOutput output;
    output.position = frame.viewProjection[0] * world.x + frame.viewProjection[1] * world.y
                    + frame.viewProjection[2] * world.z + frame.viewProjection[3] * world.w;
    output.worldPosition = world.xyz;
    output.normal = normal;
    output.color = input.color;
    return output;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target {
    float3 sky = frame.skyColor.rgb;
    float distance = length(input.worldPosition - frame.cameraPosition.xyz);
    float hazeRange = frame.skyColor.w;
    float haze = hazeRange > 0.0 ? saturate((distance - frame.cameraPosition.w) / hazeRange) : 0.0;

    if (input.color.a > 1.5) return float4(lerp(input.color.rgb, sky, haze), 1.0);

    float3 normal = normalize(input.normal);
    float3 base = input.color.rgb;
    if (input.color.a < 0.5) {
        float2 cell = floor(input.worldPosition.xz);
        float checker = abs(cell.x + cell.y) % 2.0;
        base *= lerp(0.88, 1.0, checker);
    }

    float3 light = lerp(frame.ambientBelow.rgb, frame.ambientAbove.rgb, 0.5 + 0.5 * normal.y);
    light += frame.sunColor.rgb * saturate(dot(normal, normalize(frame.sunDirection.xyz)));
    uint lightCount = uint(frame.lightCount.x);
    for (uint i = 0; i < lightCount; ++i) {
        float3 toLight = frame.lights[i].positionRadius.xyz - input.worldPosition;
        float reach = length(toLight);
        float fade = saturate(1.0 - reach / frame.lights[i].positionRadius.w);
        light += frame.lights[i].color.rgb * fade * fade * saturate(dot(normal, toLight / max(reach, 1e-4)));
    }
    return float4(lerp(base * light, sky, haze), 1.0);
}
