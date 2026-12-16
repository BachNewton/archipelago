// What the water's two shaders share: the waves worked out on the GPU (waves.slang) and the
// surface drawn from them (water.slang).
//
// Whitecaps: where the largest patch's crests, the sea's main waves, squeeze past breaking, foam
// builds up in a picture of that patch kept from frame to frame, spreading a little and fading
// where it was born as the crest that made it runs on.
//
// The waves are three square patches of ocean, each repeating, of unrelated sizes so their
// repeats never line up: the longest waves in the largest, the shortest in the smallest. The
// largest is sized to hold the sea's main waves, about 15 of them across. Each
// is worked out from a spectrum of wind waves (JONSWAP, for a sea limited by its fetch) by an
// inverse Fourier transform, 256 by 256 points, giving its heights, how far its points move
// sideways, and their slopes.

// The renderer's WaterData matches it.
struct WaterData {
    float4 surface;     // x: level; y: the waves' time, seconds, repeating every kWaveRepeat; z: meters from the camera that the surface moves up to; w: how far points move sideways, 0 to 1
    float4 absorption;  // rgb, per meter
    float4 scattering;  // rgb, per meter
    float4 ground;      // xy: the height map's corner; z: its size, meters; w: its points along each side, 0 without one
    float4 placement;   // xy: where the rings around the camera are centered, in x and z; z: the time, seconds, for what drifts
    float4 wind;        // xy: the way it blows, across the water; z: its speed, meters a second; w: the fetch, meters
    float4 sizes;       // xyz: each patch's size, meters, for this sea
    float4 bands;       // x: the wavenumber between the largest patch's waves and the middle one's; y: between the middle and the smallest; radians a meter
    float4 peak;        // x: the spectrum's peak, radians a second; y: its strength (JONSWAP's alpha); z: the peak's wavenumber; w: the waves' height (Water::waveHeight)
    float4 gusts;       // x: how much gusts vary the shorter waves, 0 to 1; y: the gusts' size, meters; z: how fast they drift, meters a second; w: the slopes too fine for any patch, their variance
    float4 foam;        // x: which foam picture holds the newest foam, 0 or 1; y: seconds foam takes to fade to a third; z: the squeeze (Jacobian) below which a crest breaks, for this wind; w: how fast foam spreads, meters a second
    float4 foamLook;    // x: the share of light foam sends back; y: how brightly the bubbles under it glow; z: how far foam is drawn out in streaks along the wind, 0 to 1; w: how brightly the sun shines through thin crests
    float4 foamGlow;    // rgb: the bubbles' glow's color
    float4 debug;       // Water::Debug: x: the view, 0 lit, 1 clay, 2 height, 3 foam; y: the patches shown, a bit each from the largest; z: foam drawn, 1 or 0; w: how far the main waves lean downwind, times their height
};

// Whether a patch's waves are shown, from WaterData's debug.y.
bool patchShown(float shown, uint patch) { return ((uint(shown) >> patch) & 1u) != 0u; }

// Foam builds up this much a second where a crest is breaking fully, and fully once it's this far
// past breaking, in squeeze.
static const float kFoamBirth = 6.0;
static const float kBreakingWidth = 0.04;
// The bubble pattern foam is drawn with: its points along a side, and the meters of water it spans.
static const uint kBubblePoints = 512;
static const float kBubbleTile = 6.0;

static const uint kWavePoints = 256;
static const uint kPatches = 3;
static const float kGravity = 9.81;
// The waves repeat in time after this many seconds: their frequencies are whole multiples of its,
// so time can wrap round without a jump, while staying precise in 32 bits.
static const float kWaveRepeat = 1000.0;
