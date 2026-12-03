#version 440

// Effect lights falling faintly on the plain background, when there is no
// backdrop picture for them to light: the same reach as lit.frag.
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
    float pool;   // 0: light a picture; above 0: light falling on plain background, this faint
};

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
    fragColor = vec4(add * pool, 0.0) * qt_Opacity;
}
