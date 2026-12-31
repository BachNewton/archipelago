// What the shore's shaders share: the water of the last stretch before land, worked out on the GPU
// (shore.slang), and how the water (water.slang) and the ground (lit.slang) draw it.
//
// Near land the sea's main waves stop being a pattern laid over the water and become water that
// flows: it runs up a slope as a thin sheet and drains back, piles into bores where it shoals,
// swills round boulders, slaps against a rock face and comes back off it. That's worked out as
// shallow water over the ground's own heights, in squares of points that follow the camera, a fine
// one inside a wider, coarser one. Offshore the squares are held to the sea's main waves, their
// height and their flow, and let go near land; what the land sends back is soaked up where they're
// held again. What the water leaves is remembered in the same squares: the foam it churns up, carried
// with it; how long ago each bit of ground was under it; and how high it reached.

// The renderer's ShoreData matches it.
struct ShoreData {
    float4 levels[2];  // each square, the finer first. xy: its middle, in x and z, on one of its points; z: meters between its points; w: 1 while it's worked out
    float4 sea;        // x: the calm water's level; y: the waves' height; z: how far above the calm level they wet the ground, meters; w: the time, seconds
    float4 waves;      // x: the largest wave patch's size, meters; y: the sea's main waves' frequency, radians a second; z: their wavenumber in deep water
    float4 hold;       // x: the depth within which the water is left to itself; y: the depth beyond which it's held to the sea's waves; z: how near land, meters, it's left to itself at any depth; w: seconds it takes to come to what it's held to
    float4 carried;    // x: seconds a pattern is carried by the flow before it starts afresh; y: how far through that the first of the two patterns is, 0 to 1; zw: 1 when the first, the second, starts afresh this frame
    float4 map;        // the ground's height map. xy: its corner; z: its size, meters; w: its points along each side, 0 without one
};

static const uint kShoreLevels = 2;
static const uint kShorePoints = 512;
// A square's outermost points are given over to what's around it, and it takes over from that across
// the next ones in. Its water is held to what's around it less and less firmly from its edge to
// kShoreHeld points in, so the two agree all across where one hands over to the other: a bore's
// front in the fine square otherwise parts company with the coarse square's.
static const float kShoreEdge = 8.0;
static const float kShoreBlend = 24.0;
static const float kShoreHeld = 64.0;
// Ground counts as under water once the water over it is this deep, meters.
static const float kShoreDry = 1e-4;
// Water thinner than this, meters, shows as a film on the ground rather than as water: the surface
// as it's drawn stands this much lower than the water does, the water's own look fades in across as
// much depth again, and the wet ground's fades out the same way, so one hands over to the other
// with no line between them.
static const float kShoreFilm = 0.012;
// How long ago ground was under water is drawn from a clock that runs from 0 to 1 over this many
// seconds, quickly at first and ever slower, so both the film that shines for a moment and the
// ground's drying over minutes read finely from it, and it blends evenly between a point just wet
// and one long dry.
static const float kDrySeconds = 600.0;
float shoreClock(float seconds) { return saturate(log2(1.0 + seconds) / log2(1.0 + kDrySeconds)); }
float shoreSeconds(float clock) { return exp2(clock * log2(1.0 + kDrySeconds)) - 1.0; }
// The foam's pattern: the meters of water it spans, and its points along a side.
static const float kLaceTile = 1.2;
static const uint kLacePoints = 512;

// How far along each side a square reaches, meters.
float shoreSpan(float4 level) { return float(kShorePoints) * level.z; }

// How much a square counts at a point: 1 well inside it, 0 at its edge and beyond.
float shoreInside(float4 level, float2 xz) {
    float2 from = abs(xz - level.xy);
    float edge = 0.5 * shoreSpan(level) - max(from.x, from.y);
    return level.w * saturate((edge - kShoreEdge * level.z) / (kShoreBlend * level.z));
}

// Where a point falls in the ground's height map, whose first point is at its corner and last at
// its far edge. Outside it, `inside` is false.
float2 shoreMapUv(float4 map, float2 xz, out bool inside) {
    float2 at = (xz - map.xy) / map.z;
    inside = map.w > 0.5 && all(at >= 0.0) && all(at <= 1.0);
    return (at * (map.w - 1.0) + 0.5) / map.w;
}

// How much of two patterns, each carried by the flow for a while and then started afresh half a
// turn apart, shows of each: none of one as it starts afresh, so its jump doesn't show.
float2 carriedShares(float through) {
    float first = 1.0 - abs(2.0 * through - 1.0);
    return float2(first, 1.0 - first);
}
