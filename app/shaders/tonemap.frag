#version 440

// Light past full brightness burns to white: the same sums as
// editor/include/vfx/editor/Tonemap.h. The particles were drawn into a
// picture of half floats, where stacked light can pass 1; here it is
// brought back within what the screen shows.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
};
layout(binding = 1) uniform sampler2D source;

void main() {
    vec4 c = texture(source, qt_TexCoord0);
    vec3 rgb = max(c.rgb, vec3(0.0));
    float most = max(rgb.r, max(rgb.g, rgb.b));
    if (most > 1.0) {
        rgb /= most;
        float heat = 1.0 - exp(-(most - 1.0) * 0.8);
        rgb += (vec3(1.0) - rgb) * heat;
    }
    fragColor = vec4(rgb, min(c.a, 1.0)) * qt_Opacity;
}
