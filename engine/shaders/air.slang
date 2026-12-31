// Earth's air and the light through it, after Sébastien Hillaire's "A Scalable and Production
// Ready Sky and Atmosphere Rendering Technique" (2020). Distances in kilometers. Included by the
// shaders that draw the sky, light surfaces through the air, or work the sky out.

static const float kPi = 3.14159265;
static const float kGroundRadius = 6360.0;
static const float kTopRadius = 6460.0;
// Air molecules scatter blue most (Rayleigh); haze and dust scatter every color alike, mostly
// forward (Mie); ozone, high up, takes some red and green. Each thins out with height.
// A screen's red, green and blue each take in a band of wavelengths, so what the air does to them
// isn't what it does at any one wavelength: these are fitted so the sky and the sun match the same
// air followed through the whole spectrum, at every height of the sun down to 6 degrees under the
// horizon. The often used values for 680, 550 and 440 nm give twilight about twice its red, a
// purple sky, as so deep a red passes ozone nearly untouched.
static const float3 kRayleighScattering = float3(7.147, 14.352, 34.751) * 1e-3;  // per km at the ground
static const float kRayleighHeight = 8.0;
// Haze two and a half times Hillaire's clear air: it dims sunlight passing straight up by about
// 1%, giving a paler band at the horizon and a glow over where the sun sets. Real summer air over
// the Gulf is hazier, at 8-15%; the owner chose this over realism, comparing it side by side with
// 5% and with none, as the more beautiful sky: deeper blues and colors kept apart.
static const float kMieScattering = 3.996e-3 * 2.5;
static const float kMieExtinction = 4.440e-3 * 2.5;
static const float kMieHeight = 1.2;
static const float kMieForward = 0.8;
static const float3 kOzoneAbsorption = float3(2.508, 1.747, 0.0) * 1e-3;
// How much light the ground (here mostly sea) sends back up.
static const float3 kGroundAlbedo = float3(0.08, 0.08, 0.08);
// The faint glow of the night sky itself, in candela per square meter: a few times the real sky's,
// so a night shows the horizon and the land against it.
static const float3 kAirglow = float3(0.6, 0.8, 1.2) * 8e-4;

// The light the renderer works out for the frame on the GPU, shared by every shader drawing it.
struct Lighting {
    // x: the exposure this frame is drawn with, by which every shader multiplies the light it
    // gives out; y: the exposure adapted to this frame, which the picture is shown at; z: the
    // scene's average brightness, in candela per square meter
    float4 exposure;
    float4 sun;        // rgb: the sun's light reaching the ground, through the air
    float4 skyAbove;   // rgb: the sky's light on a surface facing up
    float4 skyBelow;   // rgb: the ground's light on a surface facing down
};

struct Medium {
    float3 rayleigh;   // scattering
    float mie;         // scattering
    float3 extinction;
};

Medium mediumAt(float altitude) {
    float rayleighDensity = exp(-altitude / kRayleighHeight);
    float mieDensity = exp(-altitude / kMieHeight);
    float ozoneDensity = max(0.0, 1.0 - abs(altitude - 25.0) / 15.0);
    Medium medium;
    medium.rayleigh = kRayleighScattering * rayleighDensity;
    medium.mie = kMieScattering * mieDensity;
    medium.extinction = medium.rayleigh + kMieExtinction * mieDensity + kOzoneAbsorption * ozoneDensity;
    return medium;
}

float rayleighPhase(float cosine) { return 3.0 / (16.0 * kPi) * (1.0 + cosine * cosine); }

// Cornette and Shanks' phase function for haze.
float miePhase(float cosine) {
    float g = kMieForward;
    float k = 3.0 / (8.0 * kPi) * (1.0 - g * g) / (2.0 + g * g);
    return k * (1.0 + cosine * cosine) / pow(max(1.0 + g * g - 2.0 * g * cosine, 1e-4), 1.5);
}

// How far along a ray from `origin` it first meets a sphere around the Earth's middle, or -1.
// Differences of squared radii are taken as (a - b)(a + b): the radii are thousands of kilometers
// and the camera meters above the ground, so squaring them first would lose the difference.
float raySphere(float3 origin, float3 direction, float radius) {
    float b = dot(origin, direction);
    float r = length(origin);
    float c = (r - radius) * (r + radius);
    float discriminant = b * b - c;
    if (discriminant < 0.0) return -1.0;
    float root = sqrt(discriminant);
    float near = -b - root;
    float far = -b + root;
    if (near > 0.0) return near;
    return far > 0.0 ? far : -1.0;
}

// Whether a ray from radius r, at cosine mu from straight up, meets the ground: whether it passes
// closer to the Earth's middle than the ground.
bool meetsGround(float r, float mu) { return mu < 0.0 && r * sqrt(max(1.0 - mu * mu, 0.0)) <= kGroundRadius; }

// Where in the transmittance picture a point (its radius) and direction (cosine from straight up)
// go, after Bruneton: rows by height, columns by how far the ray travels to the top of the air.
float2 transmittanceUv(float r, float mu) {
    float H = sqrt(kTopRadius * kTopRadius - kGroundRadius * kGroundRadius);
    float rho = sqrt(max((r - kGroundRadius) * (r + kGroundRadius), 0.0));
    float discriminant = (kTopRadius - r) * (kTopRadius + r) + r * r * mu * mu;
    float d = max(0.0, -r * mu + sqrt(max(discriminant, 0.0)));
    float dMin = kTopRadius - r;
    float dMax = rho + H;
    return float2((d - dMin) / (dMax - dMin), rho / H);
}

void transmittanceRay(float2 uv, out float r, out float mu) {
    float H = sqrt(kTopRadius * kTopRadius - kGroundRadius * kGroundRadius);
    float rho = H * uv.y;
    r = sqrt(rho * rho + kGroundRadius * kGroundRadius);
    float dMin = kTopRadius - r;
    float dMax = rho + H;
    float d = dMin + uv.x * (dMax - dMin);
    mu = d == 0.0 ? 1.0 : (H * H - rho * rho - d * d) / (2.0 * r * d);
    mu = clamp(mu, -1.0, 1.0);
}

// How much light gets through the air from a point toward a direction, by color; none through
// the ground.
float3 transmittanceToward(Sampler2D transmittance, float r, float mu) {
    if (meetsGround(r, mu)) return 0.0;
    return transmittance.SampleLevel(transmittanceUv(r, mu), 0.0).rgb;
}

// The sky-view picture: every direction from the camera, by compass direction across (all the
// way round) and height above the horizon down, packed tighter toward the horizon, where the sky
// changes fastest.
float2 skyViewUv(float3 direction) {
    float latitude = asin(clamp(direction.y, -1.0, 1.0));
    float azimuth = atan2(direction.z, direction.x);
    float v = 0.5 + 0.5 * sign(latitude) * sqrt(abs(latitude) / (kPi * 0.5));
    return float2(azimuth / (2.0 * kPi) + 0.5, v);
}

// The sky-view picture holds light at this share of its real brightness, in candela per square
// meter: beside the sun, haze glows at millions, far past the most its half-precision numbers hold.
static const float kSkyViewScale = 1.0 / 1024.0;

// The sky's light from a direction, from the sky-view picture.
float3 skyLight(Sampler2D skyView, float3 direction) {
    return skyView.SampleLevel(skyViewUv(direction), 0.0).rgb / kSkyViewScale;
}

float3 skyViewDirection(float2 uv) {
    float v = uv.y * 2.0 - 1.0;
    float latitude = sign(v) * v * v * kPi * 0.5;
    float azimuth = (uv.x - 0.5) * 2.0 * kPi;
    return float3(cos(latitude) * cos(azimuth), sin(latitude), cos(latitude) * sin(azimuth));
}

// The camera's distance from the Earth's middle, in kilometers, from its height in meters.
float cameraRadius(float heightMeters) { return kGroundRadius + max(heightMeters, 2.0) * 0.001; }

static const float3 kLuminance = float3(0.2126, 0.7152, 0.0722);

// How far toward night vision a scene this bright is seen, 0 in daylight to 1 on a dark night: in
// the dark, eyes see by rods, which see no color and are most sensitive to blue-green.
float nightVision(float luminance) { return saturate((-log10(max(luminance, 1e-6)) - 1.0) / 2.0); }

// How bright the picture's middle grey is for a scene of this average brightness (candela per
// square meter): about a fifth of full in daylight, darker as the light fails, so night looks like
// night rather than a dim day.
float exposureKey(float luminance) {
    // From a bright night (about 0.01) to full daylight (1,000 and up), on a logarithmic scale,
    // and darkening faster as dusk deepens than as afternoon turns to evening.
    float daylight = saturate((log10(max(luminance, 1e-6)) + 2.0) / 5.0);
    return 0.18 * lerp(0.1, 1.0, daylight * daylight);
}

// The exposure that shows a scene of this average brightness well, `compensation` stops brighter.
// Below a starlit night's brightness it stops opening up, so a dark night stays dark.
float targetExposure(float luminance, float compensation) {
    float seen = max(luminance, 2e-4);
    return exposureKey(seen) / seen * exp2(compensation);
}

// What the shaders working the sky out are told, by push constant; the renderer's AirSettings
// matches it.
struct AirSettings {
    float4 sunDirection;   // xyz: toward the sun
    float4 sunColor;       // rgb: its light above the air
    // x: the camera's height in meters; y: 1 to settle the exposure at once rather than adapt;
    // z: seconds since the last frame; w: exposure compensation, in stops
    float4 settings;
};
