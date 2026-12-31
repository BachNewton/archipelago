// Draws lit shapes: a sun, a sky-and-ground ambient light, point lights, a checker pattern on
// checkered surfaces, bumps and mottling on rock, and distance haze that fades into the sky. With
// an atmosphere, the light is real light: the sun through the air, the sky's light, and
// the air's haze between a shape and the camera. Surfaces reflect it as physically based materials
// do (brdf.slang): their pictures color them, tilt them with a normal map, make them rough or
// polished, metal or not, darken the crevices the sky can't reach, raise them in relief, and cut
// parts of them away. Glowing surfaces show their color unlit.

#include "frame.slang"
#include "air.slang"
#include "brdf.slang"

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

#include "shore_drawn.slang"

// The material's pictures. Those it leaves out are one texel: white, a flat normal, and a surface
// open to the sky, its roughness and metalness the material's own, and flat.
[[vk::binding(0, 1)]]
Sampler2D colorPicture;
[[vk::binding(1, 1)]]
Sampler2D normalPicture;
// r: occlusion; g: roughness; b: metalness; a: height
[[vk::binding(2, 1)]]
Sampler2D surfacePicture;
// Laid once over a region of the uv: rgb times the surface's color; a: height, its slope tilting it.
[[vk::binding(3, 1)]]
Sampler2D overlayPicture;

// What the material says beyond its pictures; the renderer's MaterialConstants matches it.
struct MaterialConstants {
    float4 surface;   // x: roughness; y: metalness; z: height between the lowest and highest points, meters; w: how far it soaks up water, 0 to 1
    float4 settings;  // x: 1 when cut out; y: 1 with a normal map; z: uv units the pictures repeat over; w: 1 when varied
    float4 overlay;   // xy: the overlay's corner in uv; z: its size, 0 for none; w: its relief, meters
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
    // The vertex's own color, white when the mesh has none.
    [[vk::location(11)]] float4 tint : TINT;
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
    float3 tint : TINT;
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
    output.tint = input.tint.rgb;
    output.uv = input.uv / max(material.settings.z, 1e-6);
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
    output.uv = input.uv / max(material.settings.z, 1e-6);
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

// How a surface's uv changes across the world near a pixel: for each of u and v, the direction
// along the surface it grows fastest in, scaled so a step in the world times it is the change in
// it. Worked out from how position and uv change between neighboring pixels, so meshes need no
// tangents of their own.
void uvGradients(VertexOutput input, float2 uvAcross, float2 uvDown, float3 normal, out float3 alongU, out float3 alongV) {
    float3 across = ddx(input.worldPosition);
    float3 down = ddy(input.worldPosition);
    float3 downPerp = cross(down, normal);
    float3 acrossPerp = cross(normal, across);
    float area = dot(normal, cross(across, down));
    float inverse = abs(area) > 1e-20 ? 1.0 / area : 0.0;
    alongU = (downPerp * uvAcross.x + acrossPerp * uvDown.x) * inverse;
    alongV = (downPerp * uvAcross.y + acrossPerp * uvDown.y) * inverse;
}

// The normal map's direction at a point, turned onto the surface; the picture's green points
// toward its top, which is -v. `uvAcross` and `uvDown` are how its uv changes between pixels.
float3 mapNormal(VertexOutput input, float2 uv, float2 uvAcross, float2 uvDown, float3 normal) {
    float3 alongU, alongV;
    uvGradients(input, uvAcross, uvDown, normal, alongU, alongV);
    float scale = rsqrt(max(max(dot(alongU, alongU), dot(alongV, alongV)), 1e-20));
    float3 mapped = normalPicture.SampleGrad(uv, uvAcross, uvDown).xyz * 2.0 - 1.0;
    return normalize(alongU * (mapped.x * scale) - alongV * (mapped.y * scale) + normal * mapped.z);
}

float sunlight(float3 position, float3 normal) { return shadowAt(shadowMap, frame, position, normal); }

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

// Where a material's pictures are read at a point: once, or for a varied material, three times,
// hex tiling after Mikkelsen's "Practical Real-Time Hex-Tiling" (2022): the surface is split into
// hexagons about two pictures across, each with the picture shifted at random and turned a little, and a
// point blends the three hexagons around it, favoring the nearest and, where they meet, the one
// with more going on at that point, so one small picture laid over a wide area shows neither a
// grid of repeats nor the hexagons' edges.
// Each placement's change between pixels comes from the material's own uv, turned: neighboring
// pixels in different hexagons would otherwise see a jump, read the picture's blurriest level, and
// draw the hexagons' edges as lines.
struct Placements {
    float2 uv[3];
    float2 across[3], down[3];  // how each placement's uv changes between pixels
    float2x2 turn[3];  // each placement's turning, from the material's uv to its own
    float weight[3];
    uint count;
    uint main;         // the placement weighed most
};

float hash21(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }

Placements placementsAt(float2 uv) {
    Placements placements;
    placements.uv[0] = uv;
    placements.turn[0] = float2x2(1, 0, 0, 1);
    placements.across[0] = ddx(uv);
    placements.down[0] = ddy(uv);
    placements.weight[0] = 1.0;
    placements.count = 1;
    placements.main = 0;
    if (material.settings.w < 0.5) return placements;
    const float2x2 toSkewed = float2x2(1.0, 0.0, -0.57735027, 1.15470054);
    float2 skewed = mul(toSkewed, uv * 0.6);
    float2 cell = floor(skewed);
    float3 inside = float3(frac(skewed), 0.0);
    inside.z = 1.0 - inside.x - inside.y;
    float flip = inside.z < 0.0 ? 1.0 : 0.0;
    float sign = 2.0 * flip - 1.0;
    float2 corners[3] = { cell + float2(flip, flip), cell + float2(flip, 1.0 - flip), cell + float2(1.0 - flip, flip) };
    float3 weights = float3(-inside.z * sign, flip - inside.y * sign, flip - inside.x * sign);
    weights = max(weights, 0.0);
    float best = -1.0;
    for (uint i = 0; i < 3; ++i) {
        // Turned only a little: a picture's normal map often leans one way overall, so turning it
        // further would light each hexagon differently.
        float angle = (hash21(corners[i]) - 0.5) * 0.5;
        float c = cos(angle), s = sin(angle);
        placements.turn[i] = float2x2(c, -s, s, c);
        float2 shift = float2(hash21(corners[i] + 17.3), hash21(corners[i] + 41.9));
        placements.uv[i] = mul(placements.turn[i], uv) + shift;
        placements.across[i] = mul(placements.turn[i], ddx(uv));
        placements.down[i] = mul(placements.turn[i], ddy(uv));
        placements.weight[i] = weights[i];
        if (weights[i] > best) {
            best = weights[i];
            placements.main = i;
        }
    }
    placements.count = 3;
    return placements;
}

// The hexagons' blend at a point, favoring where each picture is bright or dark rather than middling
// (Mikkelsen's contrast weighting), so their meeting shows the stronger detail, not a washed-out mix.
void sharpenPlacements(inout Placements placements, float3 colors[3]) {
    if (placements.count < 3) return;
    float total = 0.0;
    float best = -1.0;
    for (uint i = 0; i < 3; ++i) {
        float contrast = abs(dot(colors[i], float3(0.2126, 0.7152, 0.0722)) - 0.4) * 2.0 + 0.3;
        float w = pow(placements.weight[i] * contrast, 2.0);
        placements.weight[i] = w;
        total += w;
    }
    for (uint i = 0; i < 3; ++i) {
        placements.weight[i] /= max(total, 1e-6);
        if (placements.weight[i] > best) {
            best = placements.weight[i];
            placements.main = i;
        }
    }
}

// Parallax: the surface's relief, from its height picture, seen at an angle. Stepping from where
// a sight line meets the flat surface on down through the relief, it finds where the line first
// meets the raised surface, and returns how far that is across the picture, in the material's uv.
// Fades out with distance, where relief is too fine to see.
float2 parallax(VertexOutput input, Placements placements, float3 normal, float3 toCamera, float distance) {
    float depth = material.surface.z * saturate(1.5 - distance / 20.0);
    if (depth <= 1e-4) return 0.0;
    uint m = placements.main;
    float2 uv = placements.uv[m];
    float3 alongU, alongV;
    uvGradients(input, ddx(input.uv), ddy(input.uv), normal, alongU, alongV);
    float facing = max(dot(toCamera, normal), 0.25);
    int steps = int(lerp(24.0, 8.0, facing));
    // The sight line's drift across the surface for each step down, in the material's uv.
    float3 drift = -(toCamera - normal * dot(toCamera, normal)) / facing * (depth / steps);
    float2 step = float2(dot(drift, alongU), dot(drift, alongV));
    float2 ddxUv = placements.across[m], ddyUv = placements.down[m];
    float2 offset = 0.0;
    float layer = 0.0;
    float below = 1.0 - surfacePicture.SampleGrad(uv, ddxUv, ddyUv).a;
    float previousBelow = below, previousLayer = 0.0;
    for (int i = 0; i < steps && layer < below; ++i) {
        previousBelow = below;
        previousLayer = layer;
        offset += step;
        layer += 1.0 / steps;
        below = 1.0 - surfacePicture.SampleGrad(uv + mul(placements.turn[m], offset), ddxUv, ddyUv).a;
    }
    // Between the last two steps, where the line crossed the relief.
    float after = below - layer, before = previousBelow - previousLayer;
    float t = saturate(before / max(before - after, 1e-5));
    return offset - step * (1.0 - t);
}

// The overlay at a point, if the material has one and the point is in its region: its color on the
// surface, and its height's slope tilting the surface, found from the heights a texel either side.
void applyOverlay(VertexOutput input, float3 surface, inout float3 normal, inout float3 base) {
    float size = material.overlay.z;
    if (size <= 0.0) return;
    float2 uv = input.uv * material.settings.z;  // the mesh's own uv, before the pictures' repeating
    float2 at = (uv - material.overlay.xy) / size;
    if (any(at < 0.0) || any(at > 1.0)) return;
    float4 here = overlayPicture.Sample(at);
    base *= here.rgb;
    float relief = material.overlay.w;
    if (relief <= 0.0) return;
    uint width, height;
    overlayPicture.GetDimensions(width, height);
    float texel = 1.0 / float(width);
    float east = overlayPicture.Sample(at + float2(texel, 0.0)).a, west = overlayPicture.Sample(at - float2(texel, 0.0)).a;
    float south = overlayPicture.Sample(at + float2(0.0, texel)).a, north = overlayPicture.Sample(at - float2(0.0, texel)).a;
    // The height's change per unit of the mesh's uv, then per meter across the surface.
    float2 slope = float2(east - west, south - north) * relief / (2.0 * texel * size);
    float3 alongU, alongV;
    uvGradients(input, ddx(uv), ddy(uv), surface, alongU, alongV);
    float3 tilt = alongU * slope.x + alongV * slope.y;
    normal = normalize(normal - (tilt - dot(tilt, surface) * surface));
}

// What a surface is at a point, from its material's pictures.
struct Surfacing {
    float4 color;
    float3 normal;
    float occlusion;
    float roughness;
    float metalness;
};

Surfacing surfaceAt(VertexOutput input, float3 surface, float3 toCamera, float distance) {
    Placements placements = placementsAt(input.uv);
    // The colors first, unshifted, to weigh the hexagons by.
    // Every loop over the placements runs to three, skipping those past their count, so the
    // compiler unrolls it and the arrays stay in registers rather than going out to memory.
    float4 colors[3];
    float3 shades[3];
    [unroll] for (uint i = 0; i < 3; ++i) {
        colors[i] = i < placements.count ? colorPicture.SampleGrad(placements.uv[i], placements.across[i], placements.down[i]) : 0.0;
        shades[i] = colors[i].rgb;
    }
    sharpenPlacements(placements, shades);
    float2 relief = parallax(input, placements, surface, toCamera, distance);
    Surfacing s;
    s.color = 0.0;
    s.normal = 0.0;
    float4 picture = 0.0;
    [unroll] for (uint i = 0; i < 3; ++i) {
        if (i >= placements.count) continue;
        float2 uv = placements.uv[i] + mul(placements.turn[i], relief);
        float w = placements.weight[i];
        float2 across = placements.across[i], down = placements.down[i];
        s.color += (any(relief != 0.0) ? colorPicture.SampleGrad(uv, across, down) : colors[i]) * w;
        picture += surfacePicture.SampleGrad(uv, across, down) * w;
        if (material.settings.y > 0.5) s.normal += mapNormal(input, uv, across, down, surface) * w;
    }
    s.normal = material.settings.y > 0.5 ? normalize(s.normal) : surface;
    if (material.settings.w > 0.5) {
        // And a slow variation in tone, as ground has from patch to patch.
        s.color.rgb *= 1.0 + 0.14 * rockNoise.SampleLevel(input.worldPosition * (0.03 / 16.0) + 0.61, 0.0).w * 1.3;
    }
    s.occlusion = picture.r;
    s.roughness = saturate(picture.g * material.surface.x);
    s.metalness = saturate(picture.b * material.surface.y);
    return s;
}

// A light from far away on a surface: how squarely it meets it, where a bump can't catch it on a
// face turned away.
float facingLight(float3 normal, float3 surface, float3 toward) {
    return saturate(dot(normal, toward)) * saturate(dot(surface, toward) * 8.0);
}

// The light a surface sends toward the camera. With an atmosphere, the GPU's light for the frame,
// in lux; without, the scene's own, scaled to the same model so a plain sky's colors come out as
// they are. The sun lights it, casting shadows, and glints in it; the sky
// above and the ground below light it from every side, less in its crevices, and the sky shows in
// it, sharply in a polished surface and blurred in a rough one; point lights add their own.
float3 lightSurface(VertexOutput input, Surfacing s, float3 base, float3 surface, float3 toCamera) {
    bool air = hasAtmosphere(frame);
    Lighting light = lighting[0];
    float3 toSun = normalize(frame.sunDirection.xyz);
    float shadow = sunlight(input.worldPosition, surface);
    float3 sun = (air ? light.sun.rgb : frame.sunColor.rgb * kPi) * shadow;
    float3 above = air ? light.skyAbove.rgb : frame.ambientAbove.rgb * kPi;
    float3 below = air ? light.skyBelow.rgb : frame.ambientBelow.rgb * kPi;

    float3 normal = s.normal;
    float3 diffuse = base * (1.0 - s.metalness);
    float3 f0 = lerp(0.04, base, s.metalness);
    float3 irradiance = lerp(below, above, 0.5 + 0.5 * normal.y) * s.occlusion;
    float sunFacing = facingLight(normal, surface, toSun);
    irradiance += sun * sunFacing;
    float3 color = 0.0;
    if (sunFacing > 0.0) color += specular(normal, toCamera, toSun, s.roughness, f0, sun) * saturate(dot(surface, toSun) * 8.0);
    uint lightCount = uint(frame.lightCount.x);
    for (uint i = 0; i < lightCount; ++i) {
        float3 toLight = frame.lights[i].positionRadius.xyz - input.worldPosition;
        float reach = length(toLight);
        float fade = saturate(1.0 - reach / frame.lights[i].positionRadius.w);
        float3 lux = frame.lights[i].color.rgb * fade * fade * (air ? 1.0 : kPi);
        float3 toward = toLight / max(reach, 1e-4);
        irradiance += lux * saturate(dot(normal, toward));
        color += specular(normal, toCamera, toward, s.roughness, f0, lux);
    }
    color += diffuse * irradiance / kPi;
    // The sky in the surface: its reflection, the ground's where it turns down, blurring toward the
    // sky's average light as the surface roughens.
    float3 reflected = reflect(-toCamera, normal);
    float3 sharp = air ? skyLight(skyView, normalize(float3(reflected.x, max(reflected.y, 0.01), reflected.z)))
                       : frame.skyColor.rgb;
    sharp = lerp(below / kPi, sharp, smoothstep(-0.1, 0.05, reflected.y));
    float3 surroundings = lerp(sharp, lerp(below, above, 0.5 + 0.5 * normal.y) / kPi, s.roughness);
    color += fresnelRough(dot(normal, toCamera), f0, s.roughness) * surroundings * s.occlusion;
    return color;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input) : SV_Target {
    float3 sky = frame.skyColor.rgb;
    float3 toCamera = frame.cameraPosition.xyz - input.worldPosition;
    float distance = length(toCamera);
    toCamera /= max(distance, 1e-4);
    float hazeRange = frame.skyColor.w;
    float haze = hazeRange > 0.0 ? saturate((distance - frame.cameraPosition.w) / hazeRange) : 0.0;

    float3 surface = normalize(input.normal);
    Surfacing s = surfaceAt(input, surface, toCamera, distance);
    // A cut-out surface covers the share of the pixel's samples its alpha says, sharpened to a
    // clean edge about a pixel wide.
    float coverage = material.settings.x > 0.5 ? (s.color.a - 0.5) / max(fwidth(s.color.a), 1e-4) + 0.5 : 1.0;

    bool air = hasAtmosphere(frame);
    if (input.color.a > 1.5 && input.color.a < 2.5) {
        if (air) return float4(min(input.color.rgb * s.color.rgb * lighting[0].exposure.x, 60000.0), coverage);
        return float4(lerp(input.color.rgb * s.color.rgb, sky, haze), coverage);
    }

    float3 base = input.color.rgb * input.tint * s.color.rgb;
    applyOverlay(input, surface, s.normal, base);
    if (input.color.a > 2.5) rock(input, s.normal, base);
    if (input.color.a < 0.5) {
        float2 cell = floor(input.worldPosition.xz);
        float checker = abs(cell.x + cell.y) % 2.0;
        base *= lerp(0.88, 1.0, checker);
    }
    // By water: the ground dark and shining where waves have lately been, with their foam left on it.
    float2 acrossX = ddx(input.worldPosition.xz), acrossY = ddy(input.worldPosition.xz);
    if (shore.map.w > 0.5) {
        float soak = material.surface.w;
        ShoreGround ashore = shoreGroundLook(input.worldPosition, surface.y, acrossX, acrossY, soak);
        base *= lerp(1.0, lerp(0.62, 0.42, soak), ashore.wet);
        s.roughness = lerp(lerp(s.roughness, s.roughness * 0.8, ashore.wet), 0.06, ashore.film);
        s.normal = normalize(lerp(s.normal, surface, 0.8 * ashore.film));
        float foam = ashore.foam.cover * lerp(0.25, 0.9, ashore.foam.thick);
        base = lerp(base, 0.5, foam);
        s.roughness = lerp(s.roughness, 0.9, foam);
    }
    float3 color = lightSurface(input, s, base, surface, toCamera);
    if (!air) return float4(lerp(color, sky, haze), coverage);

    // The air between: light lost on the way, and the air's own glow, which along a sight line
    // tends toward the sky's color beyond it.
    Medium medium = mediumAt(max(frame.cameraPosition.y, 0.0) * 0.001);
    float3 through = exp(-medium.extinction * distance * 0.001);
    float3 glow = skyLight(skyView, -toCamera);
    color = color * through + glow * (1.0 - through);
    return float4(min(color * lighting[0].exposure.x, 60000.0), coverage);
}
