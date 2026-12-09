// Draws lit shapes: a sun, a sky-and-ground ambient light, point lights, a checker pattern on
// checkered surfaces, bumps and mottling on rock, and distance haze that fades into the sky. With
// an atmosphere, the light is real light: the sun and moon through the air, the sky's light, and
// the air's haze between a shape and the camera.
// Glowing surfaces show their color unlit. A material's pictures color the surface, tilt it with a
// normal map, set how brightly it reflects the sun, and cut parts of it away.

#include "frame.slang"
#include "air.slang"

[[vk::binding(0, 0)]]
ConstantBuffer<Frame> frame;
[[vk::binding(1, 0)]]
Sampler2DShadow shadowMap;
// Rock's noise, worked out once, repeating every 16 noise cells: its slope in xyz, its height in w.
[[vk::binding(2, 0)]]
Sampler3D rockNoise;

// Every posed model's bone matrices, as four columns each, from its instance's pose onward.
[[vk::binding(3, 0)]]
StructuredBuffer<float4> poses;

// With an atmosphere: the sky from the camera, and the light the GPU worked out for the frame.
[[vk::binding(5, 0)]]
Sampler2D skyView;
[[vk::binding(6, 0)]]
StructuredBuffer<Lighting> lighting;

// The material's pictures. Those it leaves out are one texel: white, a flat normal and full shine.
[[vk::binding(0, 1)]]
Sampler2D colorPicture;
[[vk::binding(1, 1)]]
Sampler2D normalPicture;
[[vk::binding(2, 1)]]
Sampler2D shinePicture;

// What the material says beyond its pictures; the renderer's MaterialConstants matches it.
struct MaterialConstants {
    float4 shine;     // rgb: the highlight's color, linear; w: how tight it is
    float4 settings;  // x: 1 when cut out; y: 1 with a normal map
};
[[vk::push_constant]]
ConstantBuffer<MaterialConstants> material;

struct VertexInput {
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float2 uv : TEXCOORD;
    // The shape's transform as four columns, and its color. Alpha says the surface: 0 checkered,
    // 1 plain, 2 glowing, 3 rock.
    [[vk::location(3)]] float4 transform0 : TRANSFORM0;
    [[vk::location(4)]] float4 transform1 : TRANSFORM1;
    [[vk::location(5)]] float4 transform2 : TRANSFORM2;
    [[vk::location(6)]] float4 transform3 : TRANSFORM3;
    [[vk::location(7)]] float4 color : COLOR;
    // Up to four bones that move the vertex and how much each does, adding up to 1; and where the
    // instance's bone matrices start in `poses`, or all ones when its mesh doesn't bend.
    [[vk::location(8)]] uint4 bones : BONES;
    [[vk::location(9)]] float4 weights : WEIGHTS;
    [[vk::location(10)]] uint pose : POSE;
};

// The vertex in its shape's own space, bent by its bones when the shape is posed: each bone's
// matrix weighted by how much that bone moves the vertex.
void bend(VertexInput input, out float3 position, out float3 normal) {
    position = input.position;
    normal = input.normal;
    if (input.pose == 0xFFFFFFFFu) return;
    float4 c0 = 0.0, c1 = 0.0, c2 = 0.0, c3 = 0.0;
    for (int i = 0; i < 4; ++i) {
        float weight = input.weights[i];
        if (weight <= 0.0) continue;
        uint at = (input.pose + input.bones[i]) * 4;
        c0 += poses[at] * weight;
        c1 += poses[at + 1] * weight;
        c2 += poses[at + 2] * weight;
        c3 += poses[at + 3] * weight;
    }
    position = (c0 * position.x + c1 * position.y + c2 * position.z + c3).xyz;
    normal = c0.xyz * normal.x + c1.xyz * normal.y + c2.xyz * normal.z;
}

struct VertexOutput {
    float4 position : SV_Position;
    float3 worldPosition : WORLD_POSITION;
    float3 normal : NORMAL;
    float4 color : COLOR;
    float2 uv : TEXCOORD;
    // Where on the shape, in its own space, and the shape's turn: rock's texture is worked out there,
    // so it moves with the shape and carries on across a cut.
    float3 shapePosition : SHAPE_POSITION;
    nointerpolation float3 turnX : TURN_X;
    nointerpolation float3 turnY : TURN_Y;
    nointerpolation float3 turnZ : TURN_Z;
};

[shader("vertex")]
VertexOutput vertexMain(VertexInput input) {
    float3 position, bentNormal;
    bend(input, position, bentNormal);
    float4 world = input.transform0 * position.x + input.transform1 * position.y
                 + input.transform2 * position.z + input.transform3;
    // Normals transform by the inverse transpose (here up to its length, which the fragment shader
    // normalizes away), which keeps them at right angles to surfaces under any scaling.
    float3 a = input.transform0.xyz;
    float3 b = input.transform1.xyz;
    float3 c = input.transform2.xyz;
    float3 normal = cross(b, c) * bentNormal.x + cross(c, a) * bentNormal.y + cross(a, b) * bentNormal.z;

    VertexOutput output;
    output.position = frame.viewProjection[0] * world.x + frame.viewProjection[1] * world.y
                    + frame.viewProjection[2] * world.z + frame.viewProjection[3] * world.w;
    output.worldPosition = world.xyz;
    output.normal = normal;
    output.color = input.color;
    output.uv = input.uv;
    output.shapePosition = position;
    output.turnX = normalize(a);
    output.turnY = normalize(b);
    output.turnZ = normalize(c);
    return output;
}

// The shadow pass: depth as the sun sees it. Glowing surfaces are dropped, so they cast no shadow,
// and so are the parts of a cut-out surface its color picture leaves out.
struct ShadowOutput {
    float4 position : SV_Position;
    float2 uv : TEXCOORD;
};

[shader("vertex")]
ShadowOutput shadowVertex(VertexInput input) {
    ShadowOutput output;
    output.uv = input.uv;
    if (input.color.a > 1.5 && input.color.a < 2.5) {
        output.position = float4(0.0, 0.0, -2.0, 1.0);
        return output;
    }
    float3 position, normal;
    bend(input, position, normal);
    float4 world = input.transform0 * position.x + input.transform1 * position.y
                 + input.transform2 * position.z + input.transform3;
    output.position = frame.shadowMatrix[0] * world.x + frame.shadowMatrix[1] * world.y
                    + frame.shadowMatrix[2] * world.z + frame.shadowMatrix[3] * world.w;
    return output;
}

[shader("fragment")]
void shadowFragment(ShadowOutput input) {
    if (colorPicture.Sample(input.uv).a < 0.5) discard;
}

// The normal map's direction at a point, turned onto the surface. The surface's directions along
// the picture come from how its position and uv change between neighboring pixels, so meshes need
// no tangents of their own; the picture's green points toward its top, which is -v.
float3 mapNormal(VertexOutput input, float3 normal) {
    float3 across = ddx(input.worldPosition);
    float3 down = ddy(input.worldPosition);
    float2 uvAcross = ddx(input.uv);
    float2 uvDown = ddy(input.uv);
    float3 downPerp = cross(down, normal);
    float3 acrossPerp = cross(normal, across);
    float3 alongU = downPerp * uvAcross.x + acrossPerp * uvDown.x;
    float3 alongV = downPerp * uvAcross.y + acrossPerp * uvDown.y;
    float scale = rsqrt(max(max(dot(alongU, alongU), dot(alongV, alongV)), 1e-20));
    float3 mapped = normalPicture.Sample(input.uv).xyz * 2.0 - 1.0;
    return normalize(alongU * (mapped.x * scale) - alongV * (mapped.y * scale) + normal * mapped.z);
}

// How much of the sun reaches a point: 1 in full sun, 0 in shadow, softened over a few texels.
float sunlight(float3 position, float3 normal) {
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
    return lit / 9.0;
}

// Rock's noise at a point measured in noise cells: its slope per cell (xyz) and height (w).
// `scale` is cells per meter and `across` and `down` how far one pixel reaches in meters, so the
// texture reads the detail level that matches the pixel: finer noise than that, read texel by
// texel, would make neighboring pixels fetch far-apart memory, which is slow.
float4 noiseAt(float3 cells, float scale, float3 across, float3 down) {
    // Stored as fractions of the largest slope and height (kRockNoiseRange in rock_noise.hpp).
    return rockNoise.SampleGrad(cells / 16.0, across * (scale / 16.0), down * (scale / 16.0)) * float4(3.6, 3.6, 3.6, 1.3);
}

// Rock: rough stone from noise in the shape's own space. Eight layers of bumps, from swells about
// two meters across down to grit of a couple of centimeters, each 0.6 times as tall as the one
// before, so the fine detail stays strong and the surface reads crisp. Layers finer than a pixel
// fade out, so they never shimmer. The bumps tilt the normal; hollows and patches mottle the color.
void rock(VertexOutput input, inout float3 normal, inout float3 base) {
    float3 p = input.shapePosition;
    float3 across = ddx(p);
    float3 down = ddy(p);
    float footprint = max(length(abs(across) + abs(down)), 1e-4);  // how much of the rock one pixel covers, in meters
    float height = 0.0;
    float3 slope = 0.0;
    float cellsPerMeter = 0.45;
    float depth = 0.35;  // in meters
    for (int layer = 0; layer < 8; ++layer) {
        float fade = saturate(1.5 - footprint * cellsPerMeter * 3.0);
        if (fade <= 0.0) break;
        float4 noise = noiseAt(p * cellsPerMeter + float(layer) * 5.37, cellsPerMeter, across, down);
        height += noise.w * depth * fade;
        slope += noise.xyz * cellsPerMeter * depth * fade;
        cellsPerMeter *= 2.1;
        depth *= 0.6;
    }
    // The slope in the world, turned with the shape; only its part along the surface tilts the normal.
    float3 worldSlope = input.turnX * slope.x + input.turnY * slope.y + input.turnZ * slope.z;
    normal = normalize(normal - (worldSlope - dot(worldSlope, normal) * normal) * 0.9);
    float patches = noiseAt(p * 0.18 + 41.7, 0.18, across, down).w * 0.5 + noiseAt(p * 0.7 + 7.3, 0.7, across, down).w * 0.25;
    base *= (1.0 + patches * 0.45) * saturate(0.75 + height * 0.6);
}

// A light from far away on a surface: how squarely it meets it, where a bump can't catch it on a
// face turned away.
float facingLight(float3 normal, float3 surface, float3 toward) {
    return saturate(dot(normal, toward)) * saturate(dot(surface, toward) * 8.0);
}

// A surface's light with an atmosphere, as it arrives at the camera, exposed for the frame: the sun
// and the moon (one of them casting shadows), the sky above and the ground below, point lights in
// lux, and between the surface and the camera, the air dimming it and adding its own glow.
float3 throughAir(VertexOutput input, float3 normal, float3 surface, float3 base, float3 shineColor, float3 toCamera, float distance) {
    Lighting light = lighting[0];
    float3 toSun = normalize(frame.sunDirection.xyz);
    float3 toMoon = normalize(frame.moonDirection.xyz);
    float shadow = sunlight(input.worldPosition, surface);
    bool moonShadows = frame.skySettings.y > 0.5;
    float3 sun = light.sun.rgb * (moonShadows ? 1.0 : shadow);
    float3 moon = light.moon.rgb * (moonShadows ? shadow : 1.0);
    float3 irradiance = lerp(light.skyBelow.rgb, light.skyAbove.rgb, 0.5 + 0.5 * normal.y);
    irradiance += sun * facingLight(normal, surface, toSun) + moon * facingLight(normal, surface, toMoon);
    uint lightCount = uint(frame.lightCount.x);
    for (uint i = 0; i < lightCount; ++i) {
        float3 toLight = frame.lights[i].positionRadius.xyz - input.worldPosition;
        float reach = length(toLight);
        float fade = saturate(1.0 - reach / frame.lights[i].positionRadius.w);
        irradiance += frame.lights[i].color.rgb * fade * fade * saturate(dot(normal, toLight / max(reach, 1e-4)));
    }
    float3 color = base * irradiance / kPi;
    // The sun's highlight, normalized so a tighter one is brighter as well as smaller.
    float3 view = toCamera / max(distance, 1e-4);
    float power = material.shine.w * 4.0;
    float3 halfway = normalize(toSun + view);
    color += sun * shineColor * (power + 8.0) / (8.0 * kPi) * pow(saturate(dot(normal, halfway)), power) * facingLight(normal, surface, toSun);

    // The air between: light lost on the way, and the air's own glow, which along a sight line
    // tends toward the sky's color beyond it.
    Medium air = mediumAt(max(frame.cameraPosition.y, 0.0) * 0.001);
    float3 through = exp(-air.extinction * distance * 0.001);
    float3 glow = skyView.SampleLevel(skyViewUv(-view), 0.0).rgb;
    color = color * through + glow * (1.0 - through);
    return min(color * light.exposure.x, 60000.0);
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target {
    float3 sky = frame.skyColor.rgb;
    float3 toCamera = frame.cameraPosition.xyz - input.worldPosition;
    float distance = length(toCamera);
    float hazeRange = frame.skyColor.w;
    float haze = hazeRange > 0.0 ? saturate((distance - frame.cameraPosition.w) / hazeRange) : 0.0;

    float4 picture = colorPicture.Sample(input.uv);
    float3 shineColor = material.shine.rgb * shinePicture.Sample(input.uv).rgb;
    float3 surface = normalize(input.normal);
    float3 normal = material.settings.y > 0.5 ? mapNormal(input, surface) : surface;
    // A cut-out surface covers the share of the pixel's samples its alpha says, sharpened to a
    // clean edge about a pixel wide.
    float coverage = material.settings.x > 0.5 ? (picture.a - 0.5) / max(fwidth(picture.a), 1e-4) + 0.5 : 1.0;

    if (input.color.a > 1.5 && input.color.a < 2.5) {
        if (hasAtmosphere(frame)) return float4(min(input.color.rgb * picture.rgb * lighting[0].exposure.x, 60000.0), coverage);
        return float4(lerp(input.color.rgb * picture.rgb, sky, haze), coverage);
    }

    float3 base = input.color.rgb * picture.rgb;
    if (input.color.a > 2.5) rock(input, normal, base);
    if (input.color.a < 0.5) {
        float2 cell = floor(input.worldPosition.xz);
        float checker = abs(cell.x + cell.y) % 2.0;
        base *= lerp(0.88, 1.0, checker);
    }

    if (hasAtmosphere(frame)) return float4(throughAir(input, normal, surface, base, shineColor, toCamera, distance), coverage);

    float3 light = lerp(frame.ambientBelow.rgb, frame.ambientAbove.rgb, 0.5 + 0.5 * normal.y);
    // A bump can't catch the sun on a face turned away from it.
    float3 toSun = normalize(frame.sunDirection.xyz);
    float facing = saturate(dot(normal, toSun)) * saturate(dot(surface, toSun) * 8.0);
    float3 highlight = 0.0;
    if (facing > 0.0) {
        float3 sun = frame.sunColor.rgb * sunlight(input.worldPosition, surface);
        light += sun * facing;
        // The sun's highlight, where the surface turns it toward the camera: halfway between the
        // two directions. The material's tightness is Phong's, which this tighter curve matches.
        float3 halfway = normalize(toSun + toCamera / max(distance, 1e-4));
        float shine = pow(saturate(dot(normal, halfway)), material.shine.w * 4.0);
        highlight = sun * shineColor * (shine * saturate(dot(surface, toSun) * 8.0));
    }
    uint lightCount = uint(frame.lightCount.x);
    for (uint i = 0; i < lightCount; ++i) {
        float3 toLight = frame.lights[i].positionRadius.xyz - input.worldPosition;
        float reach = length(toLight);
        float fade = saturate(1.0 - reach / frame.lights[i].positionRadius.w);
        light += frame.lights[i].color.rgb * fade * fade * saturate(dot(normal, toLight / max(reach, 1e-4)));
    }
    return float4(lerp(base * light + highlight, sky, haze), coverage);
}
