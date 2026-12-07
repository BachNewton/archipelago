// Draws RmlUi's interface: colored, optionally textured triangles in window pixels. RmlUi's
// colors are sRGB with premultiplied alpha; the picture is stored as sRGB, so colors are
// converted to linear here and blended in linear space.

struct UiConstants {
    float2 scale;        // window pixels to clip space
    float2 translation;  // pixels
};

[[vk::push_constant]]
ConstantBuffer<UiConstants> ui;

[[vk::binding(0, 0)]]
Sampler2D image;

struct VertexInput {
    [[vk::location(0)]] float2 position : POSITION;
    [[vk::location(1)]] float4 color : COLOR;
    [[vk::location(2)]] float2 uv : TEXCOORD;
};

struct VertexOutput {
    float4 position : SV_Position;
    float4 color : COLOR;
    float2 uv : TEXCOORD;
};

float toLinear(float c) {
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

[shader("vertex")]
VertexOutput vertexMain(VertexInput input) {
    VertexOutput output;
    output.position = float4((input.position + ui.translation) * ui.scale - 1.0, 0.0, 1.0);
    float alpha = input.color.a;
    float3 straight = alpha > 0.0 ? input.color.rgb / alpha : float3(0.0);
    output.color = float4(float3(toLinear(straight.r), toLinear(straight.g), toLinear(straight.b)) * alpha, alpha);
    output.uv = input.uv;
    return output;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target {
    return input.color * image.Sample(input.uv);
}
