// Works out the sky, as pictures the sky and lit shaders read: how much light gets through the air
// (once, at startup), how much it scatters more than once (once), how the whole sky looks from the
// camera (every frame), and the light that reaches the ground from the sun and the sky
// (every frame). See air.slang.

#include "air.slang"

[[vk::binding(0, 0)]] RWTexture2D<float4> transmittanceOut;
[[vk::binding(1, 0)]] RWTexture2D<float4> multipleOut;
[[vk::binding(2, 0)]] RWTexture2D<float4> skyViewOut;
[[vk::binding(3, 0)]] Sampler2D transmittance;
[[vk::binding(4, 0)]] Sampler2D multiple;
[[vk::binding(5, 0)]] Sampler2D skyView;
[[vk::binding(6, 0)]] RWStructuredBuffer<Lighting> lighting;
// The sky-view picture as worked out, before its noise is smoothed out.
[[vk::binding(7, 0)]] RWTexture2D<float4> skyViewRough;

[[vk::push_constant]] ConstantBuffer<AirSettings> air;

// Transmittance: from each height, toward each angle, how much light gets through to the top.
[shader("compute")]
[numthreads(8, 8, 1)]
void transmittanceMain(uint3 id: SV_DispatchThreadID) {
    uint width, height;
    transmittanceOut.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;
    float r, mu;
    transmittanceRay((float2(id.xy) + 0.5) / float2(width, height), r, mu);
    float3 origin = float3(0.0, r, 0.0);
    float3 direction = float3(sqrt(1.0 - mu * mu), mu, 0.0);
    float distance = max(raySphere(origin, direction, kTopRadius), 0.0);
    const int steps = 128;
    float step = distance / steps;
    float3 depth = 0.0;
    for (int i = 0; i < steps; ++i) {
        float3 p = origin + direction * ((float(i) + 0.5) * step);
        depth += mediumAt(length(p) - kGroundRadius).extinction * step;
    }
    transmittanceOut[id.xy] = float4(exp(-depth), 1.0);
}

// Multiple scattering, after Hillaire: for each height and sun angle, the light scattered more
// than once, as if from a sun of unit brightness, scattering evenly in every direction.
[shader("compute")]
[numthreads(8, 8, 1)]
void multipleMain(uint3 id: SV_DispatchThreadID) {
    uint width, height;
    multipleOut.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;
    float2 uv = (float2(id.xy) + 0.5) / float2(width, height);
    float sunCosine = uv.x * 2.0 - 1.0;
    float r = kGroundRadius + uv.y * (kTopRadius - kGroundRadius) + 0.01;
    float3 origin = float3(0.0, r, 0.0);
    float3 toSun = float3(sqrt(1.0 - sunCosine * sunCosine), sunCosine, 0.0);
    const float isotropic = 1.0 / (4.0 * kPi);
    float3 second = 0.0;
    float3 fraction = 0.0;
    const int sides = 8;
    for (int a = 0; a < sides; ++a) {
        for (int b = 0; b < sides; ++b) {
            // Directions spread evenly over the sphere.
            float cosTheta = 1.0 - 2.0 * (float(a) + 0.5) / sides;
            float phi = 2.0 * kPi * (float(b) + 0.5) / sides;
            float sinTheta = sqrt(1.0 - cosTheta * cosTheta);
            float3 direction = float3(sinTheta * cos(phi), cosTheta, sinTheta * sin(phi));
            float tGround = raySphere(origin, direction, kGroundRadius);
            float tTop = raySphere(origin, direction, kTopRadius);
            float distance = tGround > 0.0 ? tGround : tTop;
            const int steps = 20;
            float step = distance / steps;
            float3 throughput = 1.0;
            float3 light = 0.0;
            float3 scatteredShare = 0.0;
            for (int i = 0; i < steps; ++i) {
                float3 p = origin + direction * ((float(i) + 0.5) * step);
                float pr = length(p);
                Medium medium = mediumAt(pr - kGroundRadius);
                float3 scattering = medium.rayleigh + medium.mie;
                float3 stepThrough = exp(-medium.extinction * step);
                float3 integral = (1.0 - stepThrough) / max(medium.extinction, 1e-6);
                float3 sunThrough = transmittanceToward(transmittance, pr, dot(p / pr, toSun));
                light += throughput * scattering * sunThrough * isotropic * integral;
                scatteredShare += throughput * scattering * integral;
                throughput *= stepThrough;
            }
            if (tGround > 0.0) {
                float3 groundPoint = origin + direction * tGround;
                float groundSun = saturate(dot(normalize(groundPoint), toSun));
                light += throughput * transmittanceToward(transmittance, kGroundRadius, groundSun) * groundSun * kGroundAlbedo / kPi;
            }
            second += light / (sides * sides);
            fraction += scatteredShare / (sides * sides);
        }
    }
    multipleOut[id.xy] = float4(second / (1.0 - fraction), 1.0);
}

float3 multipleAt(float r, float sunCosine) {
    float2 uv = float2(sunCosine * 0.5 + 0.5, saturate((r - kGroundRadius) / (kTopRadius - kGroundRadius)));
    return multiple.SampleLevel(uv, 0.0).rgb;
}

// How much of a light reaches a point in the air: none once the Earth is in the way, with the
// edge of its shadow softened over about the sun's own width either side of the point's horizon,
// as the sun's disc and the air's bending of its light soften it. A hard edge would show as
// blotches between neighboring directions of the sky, each lit or not by chance.
float3 lightReaching(float r, float mu) {
    float horizon = -sqrt(max(1.0 - (kGroundRadius / r) * (kGroundRadius / r), 0.0));
    float lit = smoothstep(horizon - 0.005, horizon + 0.005, mu);
    if (lit <= 0.0) return 0.0;
    return transmittance.SampleLevel(transmittanceUv(r, max(mu, horizon + 0.005)), 0.0).rgb * lit;
}

// The sky-view picture: the light arriving at the camera from every direction, scattered toward
// it by the air from the sun.
[shader("compute")]
[numthreads(8, 8, 1)]
void skyViewMain(uint3 id: SV_DispatchThreadID) {
    uint width, height;
    skyViewOut.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;
    float3 direction = skyViewDirection((float2(id.xy) + 0.5) / float2(width, height));
    float3 origin = float3(0.0, cameraRadius(air.settings.x), 0.0);
    float tGround = raySphere(origin, direction, kGroundRadius);
    float tTop = raySphere(origin, direction, kTopRadius);
    float distance = tGround > 0.0 ? tGround : tTop;
    float3 toSun = normalize(air.sunDirection.xyz);
    float sunCosine = dot(direction, toSun);
    float rayleighPhaseSun = rayleighPhase(sunCosine), miePhaseSun = miePhase(sunCosine);
    // Steps a little closer together near the camera, where the air is densest, but not so spread
    // out far away that twilight's shadow edge, hundreds of kilometers off, falls between them.
    // Each step is sampled at its own fraction of the way through it, different for each
    // direction, so where light changes sharply along the way, as at the Earth's shadow edge in
    // twilight, neighboring directions don't line up into stripes; and different for each step,
    // by the golden ratio, so that where the light changes smoothly, as in the haze's glow around
    // the sun, the steps' errors cancel rather than add up into a mottle.
    const int steps = 128;
    float start = frac(52.9829189 * frac(dot(float2(id.xy), float2(0.06711056, 0.00583715))));
    float3 throughput = 1.0;
    float3 radiance = 0.0;
    float previous = 0.0;
    for (int i = 0; i < steps; ++i) {
        float t = distance * pow((float(i) + 1.0) / steps, 1.5);
        float step = t - previous;
        float shift = frac(start + float(i) * 0.618034);
        float3 p = origin + direction * (previous + step * shift);
        previous = t;
        float pr = length(p);
        float3 up = p / pr;
        Medium medium = mediumAt(pr - kGroundRadius);
        float lightCosine = dot(up, toSun);
        float3 through = lightReaching(pr, lightCosine);
        float3 single = (medium.rayleigh * rayleighPhaseSun + medium.mie * miePhaseSun) * through;
        float3 many = (medium.rayleigh + medium.mie) * multipleAt(pr, lightCosine);
        float3 scattered = (single + many) * air.sunColor.rgb;
        float3 stepThrough = exp(-medium.extinction * step);
        radiance += throughput * scattered * (1.0 - stepThrough) / max(medium.extinction, 1e-6);
        throughput *= stepThrough;
    }
    skyViewRough[id.xy] = float4(radiance * kSkyViewScale, 1.0);
}

// The sky-view picture, smoothed: each point a blend of the 5 by 5 around it, which takes out the
// fine noise its steps' offsets leave, rather than leaving it to show as soft blotches where one
// point of the picture spreads over many on screen. Across it wraps all the way round; up and down
// it never crosses the horizon, where the sky meets the ground.
[shader("compute")]
[numthreads(8, 8, 1)]
void skyViewSmoothMain(uint3 id: SV_DispatchThreadID) {
    uint width, height;
    skyViewOut.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;
    const float weights[5] = { 1.0, 4.0, 6.0, 4.0, 1.0 };
    int middle = int(height / 2);
    int lowest = int(id.y) < middle ? 0 : middle;
    int highest = int(id.y) < middle ? middle - 1 : int(height) - 1;
    float3 sum = 0.0;
    for (int dy = -2; dy <= 2; ++dy) {
        int y = clamp(int(id.y) + dy, lowest, highest);
        for (int dx = -2; dx <= 2; ++dx) {
            int x = (int(id.x) + dx + int(width)) % int(width);
            sum += skyViewRough[int2(x, y)].rgb * weights[dx + 2] * weights[dy + 2];
        }
    }
    skyViewOut[id.xy] = float4(sum / 256.0, 1.0);
}

// A light's brightness reaching the camera through the air, fading out as it sets behind the
// Earth's edge rather than vanishing at once.
float3 throughAir(float3 color, float3 toward, float r) {
    float horizon = -sqrt(max(1.0 - (kGroundRadius / r) * (kGroundRadius / r), 0.0));
    float setting = smoothstep(horizon - 0.005, horizon + 0.005, toward.y);
    // Read no lower than where it starts to set: the table is unreliable right at the horizon,
    // where a sight line only skims the ground.
    return color * transmittance.SampleLevel(transmittanceUv(r, max(toward.y, horizon + 0.005)), 0.0).rgb * setting;
}

groupshared float3 skyShares[64];

// The light on the ground: the sun through the air, the whole sky's light on a surface
// facing up, and the light the ground sends back on one facing down. It also sets the exposure
// this frame is drawn with.
[shader("compute")]
[numthreads(64, 1, 1)]
void skyLightMain(uint index: SV_GroupIndex) {
    // The upper half of the sky in a 16 by 16 grid, four cells to each thread.
    float3 sum = 0.0;
    const float latitudeStep = kPi * 0.5 / 16.0;
    const float azimuthStep = 2.0 * kPi / 16.0;
    for (uint k = 0; k < 4; ++k) {
        uint cell = index * 4 + k;
        float latitude = (float(cell / 16) + 0.5) * latitudeStep;
        float azimuth = (float(cell % 16) + 0.5) * azimuthStep;
        float3 direction = float3(cos(latitude) * cos(azimuth), sin(latitude), cos(latitude) * sin(azimuth));
        float3 radiance = skyLight(skyView, direction);
        sum += radiance * sin(latitude) * cos(latitude) * latitudeStep * azimuthStep;
    }
    skyShares[index] = sum;
    GroupMemoryBarrierWithGroupSync();
    for (uint stride = 32; stride > 0; stride /= 2) {
        if (index < stride) skyShares[index] += skyShares[index + stride];
        GroupMemoryBarrierWithGroupSync();
    }
    if (index != 0) return;

    float r = cameraRadius(air.settings.x);
    float3 toSun = normalize(air.sunDirection.xyz);
    float3 sun = throughAir(air.sunColor.rgb, toSun, r);
    // The sky's light, with the night sky's own faint glow, the same in every direction.
    float3 above = skyShares[0] + kAirglow * kPi;
    float3 onGround = sun * max(toSun.y, 0.0) + above;
    Lighting light = lighting[0];
    light.sun = float4(sun, 0.0);
    light.skyAbove = float4(above, 0.0);
    light.skyBelow = float4(kGroundAlbedo * onGround, 0.0);
    // Drawn at the exposure adapted to the last frame; settling at once, at a guess from the light
    // on the ground, which the measure after drawing then corrects in this same frame.
    float guessed = targetExposure(dot(onGround, kLuminance) * 0.15 / kPi, air.settings.w);
    light.exposure.x = air.settings.y > 0.5 ? guessed : light.exposure.y;
    if (air.settings.y > 0.5) light.exposure.y = guessed;
    lighting[0] = light;
}
