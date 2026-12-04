#version 440

// Toon fluid: the same sums as editor/src/Fluid.cpp (fluidPixel). The fluid
// layers were drawn as soft dabs into a field of half floats: red how much
// fluid, green how hot. Here each pixel of it becomes a flat colour band, with
// burn holes, wearing away and a rim facing the blast. If you change one,
// change both.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 itemSize;     // the viewport, in its own pixels
    vec2 centre;       // the blast's middle, in the viewport's pixels
    float unit;        // pixels a world unit
    float erode;
    float holes;
    float rim;
    float wobble;
    vec4 core;
    vec4 body;
    vec4 smoke;
    vec4 rimColor;
};
layout(binding = 1) uniform sampler2D field;

const float kThreshold = 0.5;
const float kCoreHeat = 0.72;
const float kBodyHeat = 0.38;
const float kHeatFalloff = 0.22;
const float kEdgeCooling = 0.3;
const float kEdgeReach = 2.2;
const float kHollowReach = 2.2;

float hashCell(int i, int j) {
    uint h = uint(i) * 0x27d4eb2du ^ uint(j) * 0x165667b1u;
    h ^= h >> 15u;
    h *= 0x85ebca6bu;
    h ^= h >> 13u;
    h *= 0xc2b2ae35u;
    h ^= h >> 16u;
    return float(h & 0xffffffu) / 16777215.0;
}

float noise(vec2 p) {
    vec2 f = floor(p);
    ivec2 c = ivec2(f);
    vec2 t = p - f;
    t = t * t * (3.0 - 2.0 * t);
    float a = hashCell(c.x, c.y), b = hashCell(c.x + 1, c.y);
    float d = hashCell(c.x, c.y + 1), e = hashCell(c.x + 1, c.y + 1);
    return a + (b - a) * t.x + (d - a) * t.y + (a - b - d + e) * t.x * t.y;
}

void main() {
    vec2 texel = 1.0 / vec2(textureSize(field, 0));
    vec4 here = texture(field, qt_TexCoord0);
    float density = here.r;
    if (!(density > 0.02)) {
        fragColor = vec4(0.0);
        return;
    }
    float gx = 0.5 * (texture(field, qt_TexCoord0 + vec2(texel.x, 0.0)).r - texture(field, qt_TexCoord0 - vec2(texel.x, 0.0)).r);
    float gy = 0.5 * (texture(field, qt_TexCoord0 + vec2(0.0, texel.y)).r - texture(field, qt_TexCoord0 - vec2(0.0, texel.y)).r);

    vec2 p = qt_TexCoord0 * itemSize;
    vec2 q = (p - centre) / max(unit, 1.0);
    float own = clamp(here.g / density, 0.0, 1.0);
    float cool = 1.0 - own;
    float heat = clamp(own - kHeatFalloff * length(q), 0.0, 1.0);
    float lumps = noise(q * 1.7 + vec2(7.3, 3.1));
    float spots = noise(q * 2.6 + vec2(31.7, 11.9));

    float inner = max(0.0, 1.0 - length(q) / kHollowReach);
    float threshold = kThreshold * (1.0 + erode * (1.6 * cool * cool + 2.4 * cool * inner)) *
                      (1.0 + 0.7 * wobble * (lumps - 0.5));
    float slope = max(length(vec2(gx, gy)), 1e-4);
    float coverage = smoothstep(threshold - slope, threshold + slope, density);
    if (!(coverage > 0.0)) {
        fragColor = vec4(0.0);
        return;
    }

    float edge = 1.0 - smoothstep(threshold, threshold * kEdgeReach, density);
    float band = heat - kEdgeCooling * edge;
    vec3 colour = band > kCoreHeat ? core.rgb : (band > kBodyHeat ? body.rgb : smoke.rgb);
    if (heat <= kCoreHeat && spots > 1.0 - holes * 1.3 * (1.0 - heat)) {
        colour = smoke.rgb;
    }
    float inside = 1.0 - smoothstep(threshold, threshold * (1.0 + 0.9 * rim), density);
    if (rim > 0.0 && inside > 0.5 && heat <= kCoreHeat) {
        vec2 toward = centre - p;
        float cl = length(toward);
        if (cl > 1e-3) {
            toward /= cl;
            float facing = (-gx * toward.x - gy * toward.y) / slope;
            if (facing > 0.2) {
                colour = rimColor.rgb;
            }
        }
    }
    fragColor = vec4(colour * coverage, coverage) * qt_Opacity;
}
