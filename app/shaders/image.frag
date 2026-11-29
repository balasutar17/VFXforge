#version 440

// Draws from a picture: the artist's own, or a shape from the shape library.
//
// The artist's picture arrives premultiplied, and so does the particle's
// colour, so one multiply tints the picture and fades it, and additive
// particles (alpha 0) add the picture as light. The picture renderer in
// editor/src/Picture.cpp does the same sums.
//
// A library shape's picture is not colours but a map (see ShapeLibrary.h):
// red is the toon tone (128 for none), green the shine, blue how much of the
// pixel the shape covers. It is coloured here exactly as sprite.frag colours
// the shapes it works out from formulas.

layout(location = 0) in vec2 vTexCoord;  // where in the picture
layout(location = 1) in vec4 vColor;
layout(location = 2) in vec4 vShape;     // which shape, a pixel across and down it, dissolve edge glow
layout(location = 3) in vec4 vExtra;     // own position (x, y), how far eaten away, own random number
layout(location = 4) in float vSoft;     // how soft a dissolving edge is, 0 to 1
layout(location = 5) in float vDepth;    // how far away (see sprite.vert)
layout(location = 6) in vec2 vScreen;    // where on the viewport, 0 to 1
layout(location = 7) in vec4 vLight;       // lit: strength, light angle, shadow side, rim light
layout(location = 8) in vec4 vLightKey;    // lit: the light's colour, the under light's strength
layout(location = 9) in vec4 vLightUnder;  // lit: the under light's colour
layout(location = 10) in vec2 vBall;       // lit: where on the particle seen as a ball

layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float modelOn;       // 1: what is behind the model is hidden
    float perspective;   // 1: a corner's depth comes as one over the distance (3D)
    float fade;          // how far behind the model's surface a particle fades out, in world units
    vec2 itemSize;       // the viewport, in its own pixels
    vec2 depthRange;     // the nearest and furthest of the model's surface
};
// The model the effect is made on (see vfx/editor/Model.h) hides what is
// behind it, pixel by pixel: its distance at each pixel comes in a picture,
// sixteen bits of it in red and green, with blue set where there is any
// model at all. The picture renderer does the same sums in Picture.cpp.
layout(binding = 2) uniform sampler2D modelDepth;

// Lit particles: the same sums as editor/include/vfx/editor/Lighting.h.
// The slope of the cover on the screen, per particle radius, toward the
// right and the top. Measured through the viewport position's own slopes,
// so it comes out the same whichever way up the graphics card counts.
vec2 coverSlope(float cover) {
    vec2 p = vScreen * itemSize;
    mat2 j = mat2(dFdx(p), dFdy(p));
    vec2 g = vec2(dFdx(cover), dFdy(cover));
    float det = j[0][0] * j[1][1] - j[0][1] * j[1][0];
    if (abs(det) < 1e-8) {
        return vec2(0.0);
    }
    vec2 view = inverse(transpose(j)) * g;
    float aa = max(0.5 * (vShape.y + vShape.z), 1e-6);
    return vec2(view.x, -view.y) / aa;
}

vec3 applyLight(vec3 rgb, float cover, vec2 slope) {
    float strength = vLight.x;
    vec2 ball = vBall;
    float bz = sqrt(max(0.0, 1.0 - dot(ball, ball)));
    vec3 n = normalize(vec3(ball - slope * 0.8, bz + 0.35));
    vec3 l = normalize(vec3(cos(vLight.y), sin(vLight.y), 0.55));
    float key = min(1.6, max(0.0, dot(n, l) + 0.6) / (l.z + 0.6));
    float rim = vLight.w * (1.0 - cover) * (1.0 - cover) * key;
    float under = vLightKey.w * min(1.0, max(0.0, -n.y + 0.15) / 1.15);
    vec3 light = vec3(vLight.z) + (1.0 - vLight.z) * key * vLightKey.rgb + rim * vLightKey.rgb +
                 under * vLightUnder.rgb;
    return max(rgb * (vec3(1.0) + (light - vec3(1.0)) * strength), vec3(0.0));
}

float seenHere() {
    if (modelOn < 0.5) {
        return 1.0;
    }
    vec4 m = textureLod(modelDepth, vScreen, 0.0);
    if (m.b < 0.5) {
        return 1.0;
    }
    float surface = depthRange.x + (m.r * 65280.0 + m.g * 255.0) / 65535.0 * (depthRange.y - depthRange.x);
    float here = perspective > 0.5 ? 1.0 / max(vDepth, 1e-6) : vDepth;
    return clamp(1.0 - (here - surface) / max(fade, 1e-4), 0.0, 1.0);
}


layout(binding = 1) uniform sampler2D picture;

// Dissolve: the particle eaten away in ragged patches as it dies. The same
// sums as dissolveAt in editor/include/vfx/editor/Shapes.h; if you change
// one, change the other (and the other fragment shader).
float dissolveSpeck(vec2 c) {
    vec3 q = fract(vec3(c.x, c.y, c.x) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

float dissolveLumps(vec2 q) {
    vec2 i = floor(q);
    vec2 f = q - i;
    f = f * f * (3.0 - 2.0 * f);
    float low = mix(dissolveSpeck(i), dissolveSpeck(i + vec2(1.0, 0.0)), f.x);
    float high = mix(dissolveSpeck(i + vec2(0.0, 1.0)), dissolveSpeck(i + vec2(1.0, 1.0)), f.x);
    return mix(low, high, f.y);
}

// x: how much of this point is left; y: how brightly it glows for being
// near the eaten edge.
vec2 dissolveAt(vec2 own, float amount, float seed, float soft, float edge) {
    if (!(amount > 0.0)) {
        return vec2(1.0, 0.0);
    }
    // Three sizes of lump, each turned against the others so no grid shows.
    vec2 q = own * 1.7 + vec2(seed * 37.0, seed * 91.0);
    vec2 q2 = vec2(0.8 * q.x - 0.6 * q.y, 0.6 * q.x + 0.8 * q.y) * 2.1 + vec2(5.3, 1.7);
    vec2 q3 = vec2(0.28 * q.x + 0.96 * q.y, -0.96 * q.x + 0.28 * q.y) * 4.3 + vec2(9.1, 3.3);
    float n = 0.5 * dissolveLumps(q) + 0.3 * dissolveLumps(q2) + 0.2 * dissolveLumps(q3);
    n += 0.1 * (0.5 - min(length(own), 1.0));
    n = clamp((n - 0.2033) / (0.7556 - 0.2033), 0.0, 1.0);
    n = n * n * (3.0 - 2.0 * n);
    float width = 0.03 + 0.6 * soft;
    float past = n - (amount * (1.0 + width) - width);
    float keep = clamp(past / width, 0.0, 1.0);
    float inner = clamp((past - width) / 0.2, 0.0, 1.0);
    float rim = edge * (1.0 - inner) * (1.0 - inner) * min(amount * 6.0, 1.0);
    return vec2(keep, rim);
}

void shade() {
    if (vShape.x < -1.5) {
        // A trail ribbon behind a picture particle: drawn as in sprite.frag.
        float c = abs(vTexCoord.y * 2.0 - 1.0);
        float cover = clamp((1.0 - c) * 2.2, 0.0, 1.0);
        float head = 1.0 - vTexCoord.x;
        float shine = max(1.0 - c * 2.5, 0.0) * head * head * head;
        vec3 rgb = vColor.rgb;
        float white = max(vColor.a, max(rgb.r, max(rgb.g, rgb.b)));
        rgb += (vec3(white) - rgb) * shine;
        fragColor = vec4(rgb, vColor.a) * (cover * qt_Opacity);
        return;
    }
    vec4 t = texture(picture, vTexCoord);
    if (vShape.x > -0.5) {
        // A shape from the library.
        float tone = clamp((t.r * 255.0 - 128.0) / 127.0, -1.0, 1.0);
        float shine = t.g;
        float cover = t.b;
        if (vExtra.z > 0.0) {
            vec2 eaten = dissolveAt(vExtra.xy, vExtra.z, vExtra.w, vSoft, max(vShape.w, 0.0));
            cover *= eaten.x;
            shine = max(shine, eaten.y);
        }
        vec2 slope = coverSlope(cover);
        // A distortion mask (edge below 0): how much the shape covers, nothing more.
        if (vShape.w < -0.5) {
            fragColor = vColor * (cover * qt_Opacity);
            return;
        }
        // Toon shading: a highlight moves toward white at the particle's own
        // brightness; a shadow dims.
        vec3 lit = vColor.rgb;
        if (tone > 0.004) {
            float most = max(lit.r, max(lit.g, lit.b));
            lit = (lit + (vec3(most) - lit) * (0.5 * tone)) * (1.0 + 0.3 * tone);
        } else if (tone < -0.004) {
            lit *= 1.0 + 0.5 * tone;
        }
        if (vLight.x > 0.0) {
            lit = applyLight(lit, cover, slope);
        }
        // Gloss: toward white at the particle's own brightness.
        if (shine > 0.0) {
            float white = max(vColor.a, max(lit.r, max(lit.g, lit.b)));
            lit += (vec3(white) - lit) * shine;
        }
        vec4 result = vec4(lit, vColor.a) * (cover * qt_Opacity);
        // A nudge of less than one colour step hides the bands a faint,
        // wide glow would otherwise show.
        vec2 where = gl_FragCoord.xy + vTexCoord * 61.0;
        float noise = fract(52.9829189 * fract(dot(where, vec2(0.06711056, 0.00583715)))) - 0.5;
        result.rgb = max(result.rgb + vec3(noise / 255.0) * clamp(cover * 40.0, 0.0, 1.0), vec3(0.0));
        fragColor = result;
        return;
    }
    if (vShape.w < -0.5) {
        // A distortion mask: how much the picture covers, not its colours.
        fragColor = vColor * (t.a * qt_Opacity);
        return;
    }
    vec2 slope = coverSlope(t.a);
    vec3 rgb = vColor.rgb * t.rgb;
    float alpha = vColor.a * t.a;
    if (vLight.x > 0.0) {
        // Painted smoke, lit by how its own see-through parts slope.
        rgb = applyLight(rgb, t.a, slope);
    }
    float keep = 1.0;
    if (vExtra.z > 0.0) {
        // Being eaten away as it dies, with a glow along the eaten edge.
        vec2 eaten = dissolveAt(vExtra.xy, vExtra.z, vExtra.w, vSoft, vShape.w);
        float white = max(alpha, max(rgb.r, max(rgb.g, rgb.b)));
        rgb += (vec3(white) - rgb) * eaten.y;
        keep = eaten.x;
    }
    fragColor = vec4(rgb, alpha) * (keep * qt_Opacity);
}

void main() {
    shade();
    fragColor *= seenHere();
}
