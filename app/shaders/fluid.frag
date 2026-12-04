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
    vec2 textureSizePx; // the field, in its own pixels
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

// Whole-number hashing in floats, as editor/src/Fluid.cpp does (OpenGL ES 2
// has no integer arithmetic).
float wrap289(float x) { return x - 289.0 * floor((x + 0.5) / 289.0); }
float permute(float x) { return wrap289((x * 34.0 + 1.0) * x); }
float hashCell(float i, float j) { return permute(wrap289(permute(wrap289(i)) + wrap289(j))) / 288.0; }

float noise(vec2 p) {
    vec2 f = floor(p);
    vec2 t = p - f;
    t = t * t * (3.0 - 2.0 * t);
    float a = hashCell(f.x, f.y), b = hashCell(f.x + 1.0, f.y);
    float d = hashCell(f.x, f.y + 1.0), e = hashCell(f.x + 1.0, f.y + 1.0);
    return a + (b - a) * t.x + (d - a) * t.y + (a - b - d + e) * t.x * t.y;
}

void main() {
    vec2 texel = 1.0 / textureSizePx;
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
