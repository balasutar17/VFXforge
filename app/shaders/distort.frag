#version 440

// Bends the picture behind distortion layers (see vfx/editor/Distortion.h,
// whose sums this repeats): red in the mask is heat haze, ripples drifting
// with time; green is a lens, pushing the picture across the mask's edges.

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float time;    // seconds into the effect
    float aspect;  // width over height
};
layout(binding = 1) uniform sampler2D scene;
layout(binding = 2) uniform sampler2D mask;

const float hazeReach = 0.010;
const float lensReach = 0.06;
const float lensStep = 0.02;

void main() {
    vec2 uv = qt_TexCoord0;
    vec4 m = texture(mask, uv);
    float haze = min(m.r, 1.0);
    vec2 sx = vec2(lensStep / aspect, 0.0);
    vec2 sy = vec2(0.0, lensStep);
    float lensX = texture(mask, uv + sx).g - texture(mask, uv - sx).g;
    float lensY = texture(mask, uv + sy).g - texture(mask, uv - sy).g;

    // Measured in picture heights, as the C++ does.
    float x = uv.x * aspect;
    float y = uv.y;
    float rise = y + 0.35 * time;
    float hx = 0.6 * sin(38.0 * rise + 9.0 * time) + 0.4 * sin(51.0 * x - 7.0 * time);
    float hy = 0.6 * sin(45.0 * x + 11.0 * time) + 0.4 * sin(29.0 * rise - 6.0 * time);
    vec2 push = vec2(hazeReach * haze * hx + lensReach * 0.5 * lensX,
                     hazeReach * haze * hy + lensReach * 0.5 * lensY);
    // From heights back to the texture's own units across.
    push.x /= aspect;
    fragColor = texture(scene, uv - push) * qt_Opacity;
}
