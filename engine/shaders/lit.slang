// Draws lit boxes: a sun, a sky-and-ground ambient light, a checker pattern on checkered
// surfaces, and distance haze that fades into the sky.

struct PushConstants {
    // The view-projection matrix as four columns.
    float4 viewProjection0;
    float4 viewProjection1;
    float4 viewProjection2;
    float4 viewProjection3;
    float4 sunDirection;    // xyz: toward the sun
    float4 cameraPosition;  // xyz
    float4 skyColor;        // rgb, linear
};

[[vk::push_constant]]
ConstantBuffer<PushConstants> frame;

struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    // The box's transform as four columns, and its color. Alpha 0 marks a checkered surface.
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
    // Box faces are axis-aligned, so scaling the normal like a direction keeps it pointing straight out.
    float3 normal = input.transform0.xyz * input.normal.x + input.transform1.xyz * input.normal.y
                  + input.transform2.xyz * input.normal.z;

    VertexOutput output;
    output.position = frame.viewProjection0 * world.x + frame.viewProjection1 * world.y
                    + frame.viewProjection2 * world.z + frame.viewProjection3 * world.w;
    output.worldPosition = world.xyz;
    output.normal = normal;
    output.color = input.color;
    return output;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target {
    float3 normal = normalize(input.normal);
    float3 base = input.color.rgb;
    if (input.color.a < 0.5) {
        float2 cell = floor(input.worldPosition.xz);
        float checker = abs(cell.x + cell.y) % 2.0;
        base *= lerp(0.88, 1.0, checker);
    }

    float3 sky = frame.skyColor.rgb;
    float3 ground = float3(0.18, 0.15, 0.12);
    float3 ambient = lerp(ground, sky, 0.5 + 0.5 * normal.y) * 0.45;
    float3 sun = float3(1.0, 0.92, 0.8) * 1.6 * saturate(dot(normal, normalize(frame.sunDirection.xyz)));
    float3 color = base * (ambient + sun);

    float distance = length(input.worldPosition - frame.cameraPosition.xyz);
    float haze = saturate((distance - 40.0) / 120.0);
    return float4(lerp(color, sky, haze), 1.0);
}
