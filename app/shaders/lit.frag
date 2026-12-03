#version 440

// Effect lights on a picture (a backdrop, the target): each light brightens
// it by its colour, fading to nothing at its radius, as a point light lights
// a wall (vfx/editor/Lights.h, lightFalloff). Up to four lights.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec4 light0;  // where on the picture (0 to 1 across and down), and its reach across and down
    vec4 light1;
    vec4 light2;
    vec4 light3;
    vec4 color0;  // its colour times its strength
    vec4 color1;
    vec4 color2;
    vec4 color3;
    float pool;   // unused here (see pool.frag)
};
layout(binding = 1) uniform sampler2D source;

vec3 reach(vec4 light, vec4 color) {
    if (light.z <= 0.0 || light.w <= 0.0) {
        return vec3(0.0);
    }
    vec2 d = (qt_TexCoord0 - light.xy) / light.zw;
    float q = max(1.0 - dot(d, d), 0.0);
    return color.rgb * q * q;
}

void main() {
    vec3 add = reach(light0, color0) + reach(light1, color1) + reach(light2, color2) + reach(light3, color3);
    vec4 c = texture(source, qt_TexCoord0);
    fragColor = vec4(c.rgb * (vec3(1.0) + add), c.a) * qt_Opacity;
}
