// How a surface reflects light: GGX microfacets with Smith's shadowing between them, and
// Schlick's Fresnel, the model physically based materials (glTF's among them) describe. Included
// by the shaders that light surfaces.

// How much light a surface reflects at an angle, from how much it reflects head-on (f0).
float3 fresnel(float cosine, float3 f0) { return f0 + (1.0 - f0) * pow(1.0 - saturate(cosine), 5.0); }

// The same over a rough surface's many facets, as for light from the whole sky: a rough surface's
// glancing reflections are weaker, its facets turned every way.
float3 fresnelRough(float cosine, float3 f0, float roughness) {
    return f0 + (max(1.0 - roughness, f0) - f0) * pow(1.0 - saturate(cosine), 5.0);
}

// The light a far light (its illuminance `light`) sends toward the camera off a surface's
// microfacets: their spread (GGX), how they shadow each other (Smith, height-correlated), and
// Fresnel. `roughness` is perceptual, squared into GGX's.
float3 specular(float3 normal, float3 toCamera, float3 toLight, float roughness, float3 f0, float3 light) {
    float3 halfway = normalize(toCamera + toLight);
    float nl = saturate(dot(normal, toLight));
    float nv = max(dot(normal, toCamera), 1e-3);
    float nh = saturate(dot(normal, halfway));
    float a = max(roughness * roughness, 2e-3);
    float a2 = a * a;
    float d = nh * nh * (a2 - 1.0) + 1.0;
    float distribution = a2 / (3.14159265 * d * d);
    float visibility = 0.5 / (nl * sqrt(nv * nv * (1.0 - a2) + a2) + nv * sqrt(nl * nl * (1.0 - a2) + a2) + 1e-5);
    return light * distribution * visibility * fresnel(dot(toCamera, halfway), f0) * nl;
}
