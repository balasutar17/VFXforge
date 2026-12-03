#version 440

// The light past full brightness, on its own: what the glow spreads widely
// round a white-hot core, as Bloom does in an HDR game. Its colour is the
// light's own, its strength how far past full it went.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
};
layout(binding = 1) uniform sampler2D source;

void main() {
    vec3 rgb = max(texture(source, qt_TexCoord0).rgb, vec3(0.0));
    float most = max(rgb.r, max(rgb.g, rgb.b));
    float over = max(most - 1.0, 0.0);
    vec3 hue = most > 1e-4 ? rgb / most : vec3(0.0);
    // Added light: no coverage of its own.
    fragColor = vec4(hue * (1.0 - exp(-over * 1.2)), 0.0) * qt_Opacity;
}
