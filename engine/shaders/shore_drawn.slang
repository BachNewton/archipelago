// The shore's water as the shaders that draw it read it (see shore_data.slang): the water's own
// (water.slang) and the ground's (lit.slang). It sits in the scene's frame data.

#include "shore_data.slang"

[[vk::binding(7, 0)]] ConstantBuffer<ShoreData> shore;
// Per square: the surface's height above the calm level, carried on level into dry ground; its
// slope along x and z; and how far the water is left to itself, 0 where it's held to the sea's waves.
[[vk::binding(8, 0)]] Sampler2DArray shoreSurface;
// Per square: foam; the clock since the ground was under water, 0 to 1 (shoreClock); a count the
// shore keeps for itself; and the highest the water reached lately, above the calm level.
[[vk::binding(9, 0)]] Sampler2DArray shoreLeft;
// Per square: how far the water has come since each of two patterns started afresh.
[[vk::binding(10, 0)]] Sampler2DArray shoreCarried;
// The foam's pattern (shore.slang's laceMain).
[[vk::binding(11, 0)]] Sampler2D shoreLace;
[[vk::binding(12, 0)]] Sampler2D shoreHeights;

// The ground's height above the calm water at a point, as the shore's water has it; deep where
// there's no map.
float shoreGroundAt(float2 xz) {
    bool inside;
    float2 uv = shoreMapUv(shore.map, xz, inside);
    return inside ? shoreHeights.SampleLevel(uv, 0.0).r - shore.sea.x : -30.0;
}

// The shore's water at a point.
struct ShoreWater {
    float held;    // how much the squares hold of this point at all, 0 outside them to 1
    float share;   // how much the shore's water counts here against the open sea's, 0 to 1
    float top;     // its surface, above the calm level
    float2 slope;
};

// A square's surface read averaged over what a pixel covers; and up close, where each of its
// points spans many pixels, on a smooth curve through them (a cubic B-spline, four blended reads):
// straight-line blending leaves a crease along every row of points, and a wave front running
// aslant to the rows comes out in steps.
float4 shoreSurfaceAt(float2 xz, float2 acrossX, float2 acrossY, uint level) {
    float4 square = shore.levels[level];
    float span = shoreSpan(square);
    float2 uv = xz / span;
    float4 surface = shoreSurface.SampleGrad(float3(uv, float(level)), acrossX / span, acrossY / span);
    float smooth = saturate(1.5 - max(length(acrossX), length(acrossY)) / square.z);
    if (smooth <= 0.0) return surface;
    float2 at = uv * float(kShorePoints) - 0.5;
    float2 index = floor(at);
    float2 f = at - index;
    float2 f2 = f * f, f3 = f2 * f;
    float2 w0 = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0;
    float2 w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
    float2 w2 = (1.0 + 3.0 * f + 3.0 * f2 - 3.0 * f3) / 6.0;
    float2 w3 = f3 / 6.0;
    float2 g0 = w0 + w1, g1 = w2 + w3;
    float2 h0 = (index - 0.5 + w1 / g0) / float(kShorePoints);
    float2 h1 = (index + 1.5 + w3 / g1) / float(kShorePoints);
    float layer = float(level);
    float4 a = shoreSurface.SampleLevel(float3(h0.x, h0.y, layer), 0.0), b = shoreSurface.SampleLevel(float3(h1.x, h0.y, layer), 0.0);
    float4 c = shoreSurface.SampleLevel(float3(h0.x, h1.y, layer), 0.0), d = shoreSurface.SampleLevel(float3(h1.x, h1.y, layer), 0.0);
    return lerp(surface, g0.y * (g0.x * a + g1.x * b) + g1.y * (g0.x * c + g1.x * d), smooth);
}

ShoreWater shoreWaterAt(float2 xz, float2 acrossX, float2 acrossY) {
    ShoreWater water = { 0.0, 0.0, 0.0, float2(0.0, 0.0) };
    float fine = shoreInside(shore.levels[0], xz), coarse = shoreInside(shore.levels[1], xz);
    water.held = max(fine, coarse);
    if (water.held <= 0.0) return water;
    float4 surface = 0.0;
    if (fine < 1.0) surface = shoreSurfaceAt(xz, acrossX, acrossY, 1u);
    if (fine > 0.0) surface = lerp(surface, shoreSurfaceAt(xz, acrossX, acrossY, 0u), fine);
    water.top = surface.x;
    water.slope = surface.yz;
    water.share = water.held * surface.w;
    return water;
}

// Read at the detail a mesh whose points are `spacing` meters apart can carry.
ShoreWater shoreWaterNear(float2 xz, float spacing) {
    ShoreWater water = { 0.0, 0.0, 0.0, float2(0.0, 0.0) };
    float fine = shoreInside(shore.levels[0], xz), coarse = shoreInside(shore.levels[1], xz);
    water.held = max(fine, coarse);
    if (water.held <= 0.0) return water;
    float4 surface = 0.0;
    if (fine < 1.0) {
        float4 square = shore.levels[1];
        surface = shoreSurface.SampleLevel(float3(xz / shoreSpan(square), 1.0), max(0.0, log2(spacing / square.z)));
    }
    if (fine > 0.0) {
        float4 square = shore.levels[0];
        surface = lerp(surface, shoreSurface.SampleLevel(float3(xz / shoreSpan(square), 0.0), max(0.0, log2(spacing / square.z))), fine);
    }
    water.top = surface.x;
    water.slope = surface.yz;
    water.share = water.held * surface.w;
    return water;
}

// What the water has left at a point: read averaged over what a pixel covers.
struct ShoreLeft {
    float foam;      // how much foam, 0 none to 1 and over, thick
    float since;     // seconds since the ground was last under water
    float reached;   // the highest the water reached lately, above the calm level
    float4 carried;  // how far the water here has come since each of the two patterns started afresh
};
ShoreLeft shoreLeftAt(float2 xz, float2 acrossX, float2 acrossY) {
    float fine = shoreInside(shore.levels[0], xz);
    float4 left = 0.0, carried = 0.0;
    if (fine < 1.0) {
        float span = shoreSpan(shore.levels[1]);
        left = shoreLeft.SampleGrad(float3(xz / span, 1.0), acrossX / span, acrossY / span);
        carried = shoreCarried.SampleLevel(float3(xz / span, 1.0), 0.0);
    }
    if (fine > 0.0) {
        float span = shoreSpan(shore.levels[0]);
        left = lerp(left, shoreLeft.SampleGrad(float3(xz / span, 0.0), acrossX / span, acrossY / span), fine);
        carried = lerp(carried, shoreCarried.SampleLevel(float3(xz / span, 0.0), 0.0), fine);
    }
    ShoreLeft result;
    result.foam = left.x;
    result.since = shoreSeconds(left.y);
    result.reached = left.w;
    result.carried = carried;
    return result;
}

// Foam as it's drawn, from how much there is: a raft of bubbles torn open into lace. Thick, it's a
// sheet with small round holes; as it thins the holes grow until the film between them is strands
// and islets, with single bubbles strung off their edges. It's drawn by the lace pattern twice over,
// each carried with the water since it last started afresh, so the lace drifts, stretches and tears
// as the water does.
struct ShoreFoam {
    float cover;  // how much of the pixel foam covers, 0 to 1
    float thick;  // how thick it is where it covers, 0 a single film to 1
};
float laceShown(float4 lace, float amount, float far, out float thick) {
    // The slow unevenness tears it: where that's low, even thick foam stays open.
    float here = saturate(amount * (0.35 + 1.3 * lace.a));
    // Each size of hole reaches this far toward its rim (holesAt): past 1, holes run together.
    float film = min(2.0 * lace.r - lerp(1.3, 0.3, here), 2.0 * lace.g - lerp(1.2, 0.45, here));
    thick = saturate(film * 1.6) * (0.7 + 0.3 * lace.b);
    // Single bubbles fringe it, a little way out from its edge.
    float shows = max(film, lace.b * 0.5 - 0.42 + min(film, 0.0) * 1.6);
    // Its edges about a pixel wide, however far off.
    return saturate(shows / lerp(max(fwidth(shows), 0.04), 0.8, far) + 0.5);
}
ShoreFoam shoreFoamAt(float2 xz, float2 acrossX, float2 acrossY, ShoreLeft left) {
    ShoreFoam foam = { 0.0, 0.0 };
    if (left.foam <= 0.01) return foam;
    float2 shares = carriedShares(shore.carried.y);
    float2 dx = acrossX / kLaceTile, dy = acrossY / kLaceTile;
    // How much of the pattern a pixel spans: past a few of its smallest marks, it's their average.
    float spans = max(length(acrossX), length(acrossY));
    float far = saturate((spans - 0.012) / 0.05);
    float thickFirst, thickSecond;
    float4 first = shoreLace.SampleGrad((xz + left.carried.xy) / kLaceTile, dx, dy);
    float4 second = shoreLace.SampleGrad((xz + left.carried.zw) / kLaceTile + 0.37, dx, dy);
    float cover = shares.x * laceShown(first, left.foam, far, thickFirst) + shares.y * laceShown(second, left.foam, far, thickSecond);
    float thick = shares.x * thickFirst + shares.y * thickSecond;
    if (far > 0.0) {
        // From further off the same lace eight times the size stands in for it, as foam is torn
        // into patches and streaks at every size; and from far off, its average.
        float further = saturate((spans - 0.1) / 0.4);
        float4 wideFirst = shoreLace.SampleGrad((xz + left.carried.xy) / (8.0 * kLaceTile) + 0.19, dx / 8.0, dy / 8.0);
        float4 wideSecond = shoreLace.SampleGrad((xz + left.carried.zw) / (8.0 * kLaceTile) + 0.61, dx / 8.0, dy / 8.0);
        float wide = shares.x * laceShown(wideFirst, left.foam, further, thickFirst) + shares.y * laceShown(wideSecond, left.foam, further, thickSecond);
        cover = lerp(cover, lerp(wide, saturate(left.foam * 0.7), further), far);
        thick = lerp(thick, lerp(shares.x * thickFirst + shares.y * thickSecond, saturate(left.foam), further), far);
    }
    foam.cover = cover * saturate(left.foam * 12.0);
    foam.thick = thick;
    return foam;
}

// What the shore's water has done to a point of the ground, for the ground's own shader: how dark
// with water it is, how much of a film of water shines on it, and the foam left lying on it. Ground
// soaks up water (`soak` 1, as sand) or sheds it (0, as rock): sand goes darker, and its film sinks
// in within a couple of seconds; rock keeps a film for most of a minute. `up` is how far the ground
// faces upward, 1 level to 0 a wall.
struct ShoreGround {
    float wet;    // 0 dry to 1 dark with water
    float film;   // 0 none to 1 a mirror of water over it
    ShoreFoam foam;
};
ShoreGround shoreGroundLook(float3 world, float up, float2 acrossX, float2 acrossY, float soak) {
    ShoreGround ground = { 0.0, 0.0, { 0.0, 0.0 } };
    if (shore.map.w < 0.5) return ground;
    float above = world.y - shore.sea.x;
    float reach = shore.sea.z;
    if (above > max(4.0 * reach, 3.0)) return ground;
    // Far off, and wherever the water isn't worked out: wet as high as waves of this height reach.
    float wet = 1.0 - smoothstep(0.35 * reach, reach, above);
    float film = wet * (1.0 - soak);
    float mapped = shoreGroundAt(world.xz);
    float covered = step(-0.02, -mapped);  // under the water as it's drawn there
    ShoreWater water = shoreWaterAt(world.xz, acrossX, acrossY);
    if (water.held > 0.0) {
        ShoreLeft left = shoreLeftAt(world.xz, acrossX, acrossY);
        // Only as high as the water reached: a cliff is wet as far up as it was hit, the edge
        // softer the steeper the ground, where it would otherwise show each column's own height.
        float below = 1.0 - smoothstep(-0.01, lerp(0.35, 0.04, saturate(up * up)), above - left.reached);
        float dark = below * (1.0 - smoothstep(lerp(40.0, 150.0, soak), lerp(220.0, 560.0, soak), left.since));
        float shine = below * (1.0 - smoothstep(lerp(5.0, 0.3, soak), lerp(45.0, 2.2, soak), left.since));
        wet = lerp(wet, dark, water.held);
        film = lerp(film, shine, water.held);
        float deep = water.top - mapped;
        float drawn = lerp(-mapped, deep, water.share) > -0.02 * (1.0 - water.share) ? 1.0 : 0.0;
        covered = lerp(covered, drawn * lerp(1.0, smoothstep(0.0, kShoreFilm, deep), water.share), water.held);
        if (deep <= 0.0) {
            ground.foam = shoreFoamAt(world.xz, acrossX, acrossY, left);
            ground.foam.cover *= water.held * below;
        }
    }
    ground.wet = wet;
    ground.film = film * (1.0 - covered);
    return ground;
}
