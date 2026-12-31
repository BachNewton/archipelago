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
    float4 bands;       // x: the wavenumber between the largest patch's waves and the middle one's; y: between the middle and the smallest; radians a meter; z: how far the main waves lean downwind, times their height; w: the squeeze below which a crest spills, the two larger patches' together
    float4 peak;        // x: the spectrum's peak, radians a second; y: its strength (JONSWAP's alpha); z: the peak's wavenumber; w: the waves' height (Water::waveHeight)
    float4 gusts;       // x: how much gusts vary the shorter waves, 0 to 1; y: the gusts' size, meters; z: how fast they drift, meters a second; w: the slopes too fine for any patch, their variance
    float4 foam;        // x: which foam picture holds the newest foam, 0 or 1; y: seconds foam takes to fade to a third; z: the squeeze (Jacobian) below which a crest breaks, for this wind; w: how fast foam spreads, meters a second
    float4 foamLook;    // x: the share of light foam sends back; y: how brightly the bubbles under it glow; z: how far foam is drawn out in streaks along the wind, 0 to 1; w: how brightly the sun shines through thin crests
    float4 foamGlow;    // rgb: the bubbles' glow's color; w: how soft the white water's edges are, 0 crisp lace to 1 soft patches
    float4 debug;       // Water::Debug: x: the view, 0 lit, 1 clay, 2 height, 3 foam, 4 breaking, 5 wireframe; y: the patches shown, a bit each from the largest; z: which parts are on, 1 for the foam left behind, plus 2 for the white water on crests breaking right now, plus 4 for breaking crests steepening, plus 8 for the white water's body, plus 16 for the finest ripples; w: how far the main waves lean downwind, times their height
    float4 clumps;      // x: the chance a free clump of white water starts where a crest is breaking, each second; y: how big clumps are, times; z: meters from the camera they start within
    float4 oneWave;     // Water::Debug: xy: where the one wave breaks; z: 1 for it in place of the main waves; w: how white water is made, 0 pattern, 1 painted, 2 thick, 3 thick with spray, 4 spilling
    float4 white;       // xy: the middle of the square of water the spilling white water is worked out in; z: Water::Debug: how hard crests spill, times; w: how many squares there are, each about the last
};

// A clump of white water: thrown up where a main crest breaks, it rides the water, carried down the
// crest's front with the white water, and fades after a second or three. It lives on the water at
// rest, as the waves' pictures do, so it's drawn on the surface wherever the waves put that point.
//
// Spray is kept in it too, flying free of the water: then `place` is where it is in the world, x, z and
// how high above the calm water, and its age.
struct Clump {
    float4 place;   // xy: the point of the water at rest it's on; z: how high above the surface it is, meters; w: its age, seconds
    float4 motion;  // xy: its velocity over the water at rest, meters a second; z: its upward speed; w: how long it lives, seconds (0: free)
};
static const uint kClumps = 32768;

// Whether a patch's waves are shown, from WaterData's debug.y.
bool patchShown(float shown, uint patch) { return ((uint(shown) >> patch) & 1u) != 0u; }

// Foam builds up this much a second where a crest is breaking fully, and fully once it's this far
// past breaking, in squeeze.
static const float kFoamBirth = 6.0;
static const float kBreakingWidth = 0.04;
// White water builds up this much a second at the top of a crest breaking fully.
static const float kWhiteBirth = 8.0;
// The bubble pattern foam is drawn with: its points along a side, and the meters of water it spans.
static const uint kBubblePoints = 512;
static const float kBubbleTile = 6.0;
// Under it in the same picture, a block of billowing noise, as slices: how many, and the meters it spans.
static const uint kBillowSlices = 32;
static const float kBillowTile = 4.0;
// Under those, the pattern the foam a spilling crest leaves is torn into: the meters of water it spans.
static const float kTornTile = 8.0;

// How fast white water is carried downwind where the main wave stands this high, against the waves'
// height, as times the crest's own speed. Out at sea a wave spills only off its top: the white slips a
// little way down the front, keeps up with the crest there, and is left behind once it's lower.
float whiteCarried(float high) { return lerp(0.1, 1.2, smoothstep(0.0, 0.5, high)); }

// Where on a breaking wave's front the water spilling from its lip churns up more white, 0 to 1, by the
// same height: just under the lip.
float whiteLands(float high) { return smoothstep(0.22, 0.38, high) * (1.0 - smoothstep(0.5, 0.65, high)); }
// Of the wisps of white water in the air, one in this many is splashed up where the lip lands; the
// rest are spray.
static const uint kSplashOneIn = 4;

// Spilling white water (waves.slang's spillMain) is worked out point by point over a square of the
// water at rest, far finer than the patches' pictures: its points along a side, and the meters
// between them. The square's picture wraps round, each point of the water keeping its own place in
// it wherever the square's middle goes. About it are wider squares, each this many times the size of the
// last with its points as much further apart, for the crests breaking further off.
static const uint kSpillPoints = 512;
static const float kSpillStep = 0.125;
static const float kSpillWider = 4.0;
float spillStepOf(uint square) { return kSpillStep * pow(kSpillWider, float(square)); }
// The middle of a square, on one of its points, from the middle of the first (WaterData's white.xy).
float2 spillMiddle(float2 first, uint square) {
    float step = spillStepOf(square);
    return floor(first / step) * step;
}
// A crest's front counts as squeezed further by this times its slope down the wind (waves.slang's
// spillingAt), which puts its white water on its front; and the breaking point is this soft, in
// squeeze, so a crest comes into breaking by degrees.
static const float kSpillAhead = 0.6;
static const float kSpillSoft = 0.07;
// A crest already spilling goes on until its squeeze is this much short of the breaking point.
static const float kSpillHolds = 0.05;
// Seconds a spilling front takes to turn the water under it white, and the white takes to dissolve
// where it lies once the crest has passed. Gone much sooner, small whitecaps pop up and vanish one
// beside another, and seem to dart about over the water.
static const float kSpillComes = 0.15;
static const float kSpillGoes = 1.1;
// Seconds it takes to pile up to its full height under a spilling front, and to thin out after it. A long
// wave's front takes most of a second to pass a point of the water and a wavelet's a tenth, so a
// long wave's white water stands high and a wavelet's hardly at all.
static const float kSpillRises = 0.4;
static const float kSpillFalls = 1.1;
// How a crest breaks for the ways of making white water still being chosen between: its front as steep
// as measured on breakers at sea, 0.3 to 0.8, with no nose hanging out ahead of it. How far it leans
// downwind, times its height; how much further its points crowd toward it; and the squeeze its top is
// held at, short of folding.
static const float kChosenSpill = 0.9;
static const float kChosenPeaking = 2.2;
static const float kChosenSharpest = 0.3;
// Of the bits of white water in the air over a spilling crest, one in this many is a splash, thrown;
// the rest are spray, which the wind takes.
static const uint kThrownOneIn = 4;

// How much each of four points in a row counts toward a smooth curve (a cubic B-spline) through them, at
// `f` of the way from the second to the third. Read along straight lines between the pictures' points,
// some 2 m apart, a crest running aslant to them would go in steps, and its white water in teeth.
float4 curveWeights(float f) {
    float g = 1.0 - f;
    return float4(g * g * g, 4.0 - 6.0 * f * f + 3.0 * f * f * f, 4.0 - 6.0 * g * g + 3.0 * g * g * g, f * f * f) / 6.0;
}

static const uint kWavePoints = 256;
static const uint kPatches = 3;
static const float kGravity = 9.81;
// The waves repeat in time after this many seconds: their frequencies are whole multiples of its,
// so time can wrap round without a jump, while staying precise in 32 bits.
static const float kWaveRepeat = 1000.0;
