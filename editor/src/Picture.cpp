#include "vfx/editor/Picture.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "vfx/FileIO.h"
#include "vfx/editor/Archive.h"
#include "vfx/editor/Blend.h"
#include "vfx/editor/Image.h"
#include "vfx/editor/Lighting.h"
#include "vfx/editor/Tonemap.h"
#include "vfx/editor/Fluid.h"
#include "vfx/editor/Model.h"
#include "vfx/editor/ShapeLibrary.h"
#include "vfx/editor/Shapes.h"

namespace vfx::editor {

namespace {

struct Edge {
    float a = 0, b = 0, c = 0;
    float at(float x, float y) const { return a * x + b * y + c; }
};

Edge edgeThrough(const SpriteVertex& p, const SpriteVertex& q) {
    return Edge{p.y - q.y, q.x - p.x, p.x * q.y - p.y * q.x};
}

// Draws one triangle of a particle. taken marks the pixels the particle's
// other triangle has already drawn, so the shared diagonal is drawn once.
void drawTriangle(std::vector<float>& canvas, int width, int height, const SpriteVertex& v0,
                  const SpriteVertex& v1, const SpriteVertex& v2, SpriteShape shape,
                  std::vector<std::uint32_t>& taken, std::uint32_t stamp, bool keepAlpha,
                  const MipChain* picture, const ShapeEdit& edit, const ModelPicture* model, BlendMode blend) {
    const float area = edgeThrough(v0, v1).at(v2.x, v2.y);
    if (!(std::fabs(area) > 1e-9f)) {
        return;
    }
    const Edge e0 = edgeThrough(v1, v2), e1 = edgeThrough(v2, v0), e2 = edgeThrough(v0, v1);

    // How many of the picture's pixels one screen pixel covers.
    float footprint = 1.0f;
    if (picture && !picture->levels.empty()) {
        const auto w = static_cast<float>(picture->levels[0].width);
        const auto h = static_cast<float>(picture->levels[0].height);
        const float dudx = (e0.a * v0.u + e1.a * v1.u + e2.a * v2.u) / area * w;
        const float dvdx = (e0.a * v0.v + e1.a * v1.v + e2.a * v2.v) / area * h;
        const float dudy = (e0.b * v0.u + e1.b * v1.u + e2.b * v2.u) / area * w;
        const float dvdy = (e0.b * v0.v + e1.b * v1.v + e2.b * v2.v) / area * h;
        footprint = std::max(std::sqrt(dudx * dudx + dvdx * dvdx),
                             std::sqrt(dudy * dudy + dvdy * dvdy));
    }

    // Lit particles (see Lighting.h) read how their coverage changes from
    // one screen pixel to the next, so where each point moves on the
    // particle for a step right and a step down.
    LightSetting light;
    const bool lit = v0.light[0] > 0.0f && v0.edge > -0.5f && v0.shape > -1.5f;
    float stepRightU = 0, stepRightV = 0, stepDownU = 0, stepDownV = 0, perPixel = 1;
    if (lit) {
        light.strength = v0.light[0];
        light.angle = v0.light[1];
        light.shadow = v0.light[2];
        light.rim = v0.light[3];
        light.under = v0.lightKey[3];
        for (int c = 0; c < 3; ++c) {
            light.key[c] = v0.lightKey[c];
            light.underRgb[c] = v0.lightUnder[c];
        }
        stepRightU = (e0.a * v0.u + e1.a * v1.u + e2.a * v2.u) / area;
        stepRightV = (e0.a * v0.v + e1.a * v1.v + e2.a * v2.v) / area;
        stepDownU = (e0.b * v0.u + e1.b * v1.u + e2.b * v2.u) / area;
        stepDownV = (e0.b * v0.v + e1.b * v1.v + e2.b * v2.v) / area;
        // One screen pixel, in the particle's own -1..1 units.
        perPixel = std::max(1e-6f, 0.5f * (std::hypot(2.0f * stepRightU, 2.0f * stepRightV) +
                                           std::hypot(2.0f * stepDownU, 2.0f * stepDownV)));
    }

    const float minX = std::min({v0.x, v1.x, v2.x}), maxX = std::max({v0.x, v1.x, v2.x});
    const float minY = std::min({v0.y, v1.y, v2.y}), maxY = std::max({v0.y, v1.y, v2.y});
    const int x0 = std::max(0, static_cast<int>(std::floor(minX)));
    const int x1 = std::min(width - 1, static_cast<int>(std::ceil(maxX)));
    const int y0 = std::max(0, static_cast<int>(std::floor(minY)));
    const int y1 = std::min(height - 1, static_cast<int>(std::ceil(maxY)));

    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const float cx = static_cast<float>(x) + 0.5f, cy = static_cast<float>(y) + 0.5f;
            float w0 = e0.at(cx, cy) / area, w1 = e1.at(cx, cy) / area, w2 = e2.at(cx, cy) / area;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) {
                continue;
            }
            const std::size_t index =
                static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
            if (taken[index] == stamp) {
                continue;
            }
            taken[index] = stamp;

            const float u = w0 * v0.u + w1 * v1.u + w2 * v2.u;
            const float v = w0 * v0.v + w1 * v1.v + w2 * v2.v;
            // Colour is smoothed across the triangle (it changes along a trail).
            const float vr = w0 * v0.r + w1 * v1.r + w2 * v2.r;
            const float vg = w0 * v0.g + w1 * v1.g + w2 * v2.g;
            const float vb = w0 * v0.b + w1 * v1.b + w2 * v2.b;
            const float va = w0 * v0.a + w1 * v1.a + w2 * v2.a;
            // Being eaten away: what is left of this point, and the glow
            // along the eaten edge.
            Dissolved eaten;
            if (v0.dissolve > 0.0f) {
                eaten = dissolveAt(w0 * v0.ownX + w1 * v1.ownX + w2 * v2.ownX,
                                   w0 * v0.ownY + w1 * v1.ownY + w2 * v2.ownY, v0.dissolve, v0.seed, v0.soft,
                                   std::max(v0.edge, 0.0f));
                if (!(eaten.keep > 0.0f)) {
                    continue;
                }
            }
            if (model) {
                // Behind the model, pixel by pixel.
                const float depth = depthFromKey(w0 * v0.depth + w1 * v1.depth + w2 * v2.depth, model->flat);
                eaten.keep *= model->seen(cx, cy, depth, static_cast<float>(width), static_cast<float>(height));
                if (!(eaten.keep > 0.0f)) {
                    continue;
                }
            }
            if (picture) {
                // The painted picture, premultiplied, tinted by the particle.
                float t[4];
                sampleMips(*picture, u, v, footprint, t);
                if (!(t[3] > 0.0f) && !(t[0] + t[1] + t[2] > 0.0f)) {
                    continue;
                }
                // A distortion mask (edge below 0) takes only how much the
                // picture covers, not its colours.
                const bool maskOnly = v0.edge < -0.5f;
                float r = vr * (maskOnly ? t[3] : t[0]), g = vg * (maskOnly ? t[3] : t[1]), b = vb * (maskOnly ? t[3] : t[2]);
                if (lit) {
                    float right[4], down[4];
                    sampleMips(*picture, u + stepRightU, v + stepRightV, footprint, right);
                    sampleMips(*picture, u + stepDownU, v + stepDownV, footprint, down);
                    applyLight(r, g, b, t[3], (right[3] - t[3]) / perPixel, -(down[3] - t[3]) / perPixel,
                               w0 * v0.ballX + w1 * v1.ballX + w2 * v2.ballX, w0 * v0.ballY + w1 * v1.ballY + w2 * v2.ballY,
                               light);
                }
                const float pa = va * t[3] * eaten.keep;
                if (!maskOnly) {
                    applyShine(r, g, b, va * t[3], eaten.rim);
                }
                r *= eaten.keep;
                g *= eaten.keep;
                b *= eaten.keep;
                float* d = &canvas[index * 4u];
                blendOver(blend, r, g, b, pa, d, blendNoise(x, y));
                if (keepAlpha) {
                    const float own = va > 0.0f ? pa
                                                   : std::min(1.0f, std::max({r, g, b}));
                    d[3] = own + d[3] * (1.0f - own);
                }
                continue;
            }
            const ShapeSample sample =
                v0.shape < -1.5f ? ribbonSample(u, v)
                                 : sampleShapeEdited(static_cast<int>(shape), edit, 2.0f * u - 1.0f, 1.0f - 2.0f * v, v0.aaX,
                                                     v0.aaY);
            const float cover = sample.cover * eaten.keep;
            if (!(cover > 0.0f)) {
                continue;
            }
            float r = vr, g = vg, b = vb;
            if (v0.edge > -0.5f) {  // a distortion mask (edge below 0) is coverage only
                applyTone(r, g, b, sample.tone);
                if (lit) {
                    const auto coverAt = [&](float du, float dv) {
                        const float uu = u + du, vv = v + dv;
                        return sampleShapeEdited(static_cast<int>(shape), edit, 2.0f * uu - 1.0f, 1.0f - 2.0f * vv,
                                                 v0.aaX, v0.aaY).cover;
                    };
                    const float right = coverAt(stepRightU, stepRightV);
                    const float down = coverAt(stepDownU, stepDownV);
                    applyLight(r, g, b, sample.cover, (right - sample.cover) / perPixel,
                               -(down - sample.cover) / perPixel, w0 * v0.ballX + w1 * v1.ballX + w2 * v2.ballX,
                               w0 * v0.ballY + w1 * v1.ballY + w2 * v2.ballY, light);
                }
                applyShine(r, g, b, va, std::max(sample.shine, eaten.rim));
            }
            // Normal's rule is source + destination * (1 - source alpha); the
            // other modes are in Blend.h.
            float* d = &canvas[index * 4u];
            blendOver(blend, r * cover, g * cover, b * cover, va * cover, d, blendNoise(x, y));
            if (keepAlpha) {
                // Coverage, for pictures with a see-through background. Light
                // that is added (alpha 0) still has to show when the picture
                // is laid over something, so it counts by its brightness.
                const float own = va > 0.0f ? va * cover
                                               : std::min(1.0f, std::max({r, g, b})) * cover;
                d[3] = own + d[3] * (1.0f - own);
            }
        }
    }
}

// A fixed pattern of values from -0.5 to 0.5, different at every pixel.
// Nudging each pixel by less than one step before rounding hides the bands
// that a faint, wide glow would otherwise show.
float ditherAt(int x, int y) {
    const float n = 0.06711056f * static_cast<float>(x) + 0.00583715f * static_cast<float>(y);
    const float m = 52.9829189f * (n - std::floor(n));
    return m - std::floor(m) - 0.5f;
}

std::uint8_t toByte(float v, float nudge) {
    v = v * 255.0f + nudge;
    v = v < 0.0f ? 0.0f : (v > 255.0f ? 255.0f : v);
    return static_cast<std::uint8_t>(std::lround(v));
}

}  // namespace

namespace {

// Soft multi-scale bloom on a float rgba canvas (rgb read and written; alpha untouched).
void bloomCanvas(std::vector<float>& canvas, int W, int H, const PostFx& fx) {
    struct Level { int w, h; std::vector<float> px; };
    std::vector<Level> lv;
    {
        Level base{W, H, std::vector<float>(static_cast<std::size_t>(W) * static_cast<std::size_t>(H) * 3u)};
        for (std::size_t i = 0; i < static_cast<std::size_t>(W) * static_cast<std::size_t>(H); ++i) {
            for (std::size_t k = 0; k < 3; ++k) {
                const float v = canvas[i * 4u + k];
                // Soft knee: nothing below the threshold, a smooth rise above it.
                const float x = std::max(v - fx.threshold, 0.0f);
                base.px[i * 3u + k] = x * x / (x + 0.35f);
            }
        }
        lv.push_back(std::move(base));
    }
    for (int i = 1; i < 7; ++i) {
        const Level& s = lv.back();
        if (s.w < 4 || s.h < 4) break;
        Level n{(s.w + 1) / 2, (s.h + 1) / 2, {}};
        n.px.assign(static_cast<std::size_t>(n.w) * static_cast<std::size_t>(n.h) * 3u, 0.0f);
        for (int y = 0; y < n.h; ++y)
            for (int x = 0; x < n.w; ++x)
                for (int k = 0; k < 3; ++k) {
                    float sum = 0;
                    for (int j = 0; j < 2; ++j)
                        for (int d = 0; d < 2; ++d)
                            sum += s.px[(static_cast<std::size_t>(std::min(y * 2 + j, s.h - 1)) * static_cast<std::size_t>(s.w) +
                                         static_cast<std::size_t>(std::min(x * 2 + d, s.w - 1))) * 3u + static_cast<std::size_t>(k)];
                    n.px[(static_cast<std::size_t>(y) * static_cast<std::size_t>(n.w) + static_cast<std::size_t>(x)) * 3u + static_cast<std::size_t>(k)] = sum * 0.25f;
                }
        lv.push_back(std::move(n));
    }
    // Blur every level a little (5 taps, both ways).
    static const float tap[5] = {0.0625f, 0.25f, 0.375f, 0.25f, 0.0625f};
    for (std::size_t li = 1; li < lv.size(); ++li) {
        Level& l = lv[li];
        std::vector<float> tmp(l.px.size());
        for (int pass = 0; pass < 2; ++pass) {
            for (int y = 0; y < l.h; ++y)
                for (int x = 0; x < l.w; ++x)
                    for (int k = 0; k < 3; ++k) {
                        float s = 0;
                        for (int d = -2; d <= 2; ++d) {
                            const int xx = std::clamp(x + d, 0, l.w - 1), yy = std::clamp(y + d, 0, l.h - 1);
                            s += tap[d + 2] * l.px[(static_cast<std::size_t>(pass == 0 ? y : yy) * static_cast<std::size_t>(l.w) + static_cast<std::size_t>(pass == 0 ? xx : x)) * 3u + static_cast<std::size_t>(k)];
                        }
                        tmp[(static_cast<std::size_t>(y) * static_cast<std::size_t>(l.w) + static_cast<std::size_t>(x)) * 3u + static_cast<std::size_t>(k)] = s;
                    }
            l.px.swap(tmp);
        }
    }
    static const float weight[7] = {0.0f, 0.5f, 0.7f, 0.85f, 0.85f, 0.7f, 0.5f};
    float wsum = 0;
    for (std::size_t li = 1; li < lv.size(); ++li) wsum += weight[li];
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            for (int k = 0; k < 3; ++k) {
                float add = 0;
                for (std::size_t li = 1; li < lv.size(); ++li) {
                    const Level& l = lv[li];
                    const float sc = static_cast<float>(1 << li);
                    const float gx = (static_cast<float>(x) + 0.5f) / sc - 0.5f, gy = (static_cast<float>(y) + 0.5f) / sc - 0.5f;
                    const int x0 = std::clamp(static_cast<int>(std::floor(gx)), 0, l.w - 1), y0 = std::clamp(static_cast<int>(std::floor(gy)), 0, l.h - 1);
                    const int x1 = std::min(x0 + 1, l.w - 1), y1 = std::min(y0 + 1, l.h - 1);
                    const float fx2 = std::clamp(gx - static_cast<float>(x0), 0.0f, 1.0f), fy2 = std::clamp(gy - static_cast<float>(y0), 0.0f, 1.0f);
                    auto s = [&](int xx, int yy) { return l.px[(static_cast<std::size_t>(yy) * static_cast<std::size_t>(l.w) + static_cast<std::size_t>(xx)) * 3u + static_cast<std::size_t>(k)]; };
                    const float v = (s(x0, y0) * (1 - fx2) + s(x1, y0) * fx2) * (1 - fy2) + (s(x0, y1) * (1 - fx2) + s(x1, y1) * fx2) * fy2;
                    add += v * weight[li];
                }
                canvas[(static_cast<std::size_t>(y) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x)) * 4u + static_cast<std::size_t>(k)] += fx.bloom * add / wsum * 3.0f;
            }
}

// A filmic shoulder: linear to 0.7, then a smooth roll-off toward 1.
float shoulder(float v, float amount) {
    if (amount <= 0.0f || v <= 0.7f) return v;
    const float rolled = 0.7f + 0.3f * (1.0f - std::exp(-(v - 0.7f) / 0.3f));
    return v + (rolled - v) * amount;
}

}  // namespace

PostFx& postFx() {
    static PostFx fx;
    return fx;
}

namespace {

// Draws every particle of `mesh` onto `canvas` (four floats a pixel,
// premultiplied), with nothing added afterwards.
void rasterize(std::vector<float>& canvas, int width, int height, const SpriteMesh& mesh, const ImageSet* images,
               bool transparent, const ModelPicture* hideBehind) {
    const std::size_t pixels = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    std::vector<std::uint32_t> taken(pixels, 0u);
    std::uint32_t stamp = 0;
    // Which picture each particle uses, from the runs.
    std::size_t run = 0;
    for (std::size_t i = 0; i + 5 < mesh.indices.size(); i += 6) {
        ++stamp;
        while (run < mesh.runs.size() &&
               i >= static_cast<std::size_t>(mesh.runs[run].firstIndex) + mesh.runs[run].indexCount) {
            ++run;
        }
        const MipChain* picture = nullptr;
        if (run < mesh.runs.size() && mesh.runs[run].texture.valid() && images &&
            mesh.vertices[mesh.indices[i]].shape == kPictureShape) {
            picture = images->mips(mesh.runs[run].texture);
        }
        // A shape that has been changed says how in the ID of its run.
        ShapeEdit edit;
        if (run < mesh.runs.size() && mesh.runs[run].texture.valid()) {
            shapeFromTextureId(mesh.runs[run].texture, &edit);
        }
        const BlendMode blend = run < mesh.runs.size() ? mesh.runs[run].blend : BlendMode::Alpha;
        for (std::size_t t = 0; t < 2; ++t) {
            const SpriteVertex& v0 = mesh.vertices[mesh.indices[i + t * 3]];
            const SpriteVertex& v1 = mesh.vertices[mesh.indices[i + t * 3 + 1]];
            const SpriteVertex& v2 = mesh.vertices[mesh.indices[i + t * 3 + 2]];
            const int number = static_cast<int>(std::lround(v0.shape));
            const auto shape = static_cast<SpriteShape>(number >= 0 && number < shapeCount() ? number : 0);
            drawTriangle(canvas, width, height, v0, v1, v2, shape, taken, stamp,
                         transparent, picture, edit, hideBehind, blend);
        }
    }

}

Picture render(const SpriteMesh& mesh, int width, int height, ScreenColor background, bool transparent,
               const ImageSet* images, const Picture* under = nullptr, const ModelPicture* hideBehind = nullptr) {
    Picture out;
    out.width = width > 0 ? width : 0;
    out.height = height > 0 ? height : 0;
    const std::size_t pixels =
        static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height);
    out.rgba.resize(pixels * 4u);
    if (pixels == 0) {
        return out;
    }

    std::vector<float> canvas(pixels * 4u, 0.0f);
    if (!transparent) {
        for (std::size_t i = 0; i < pixels; ++i) {
            canvas[i * 4u] = background.r;
            canvas[i * 4u + 1] = background.g;
            canvas[i * 4u + 2] = background.b;
        }
        if (under && under->width == out.width && under->height == out.height) {
            // The picture underneath, laid over the background.
            for (std::size_t i = 0; i < pixels; ++i) {
                const float a = static_cast<float>(under->rgba[i * 4u + 3]) / 255.0f;
                for (std::size_t c = 0; c < 3; ++c) {
                    canvas[i * 4u + c] += (static_cast<float>(under->rgba[i * 4u + c]) / 255.0f - canvas[i * 4u + c]) * a;
                }
            }
        }
    }

    rasterize(canvas, out.width, out.height, mesh, images, transparent, hideBehind);

    {
        const PostFx& fx = postFx();
        if (fx.bloom > 0.0f && out.width > 8 && out.height > 8) {
            bloomCanvas(canvas, out.width, out.height, fx);
        }
        if (fx.shoulder > 0.0f) {
            for (std::size_t i = 0; i < pixels; ++i)
                for (std::size_t k = 0; k < 3; ++k) canvas[i * 4u + k] = shoulder(canvas[i * 4u + k], fx.shoulder);
        }
    }
    // Light past full burns to white, as in the preview and an HDR game (see Tonemap.h).
    if (postFx().burn) {
        for (std::size_t i = 0; i < pixels; ++i) {
            burnToWhite(canvas[i * 4u], canvas[i * 4u + 1], canvas[i * 4u + 2]);
        }
    }
    for (std::size_t i = 0; i < pixels; ++i) {
        const float nudge = ditherAt(static_cast<int>(i % static_cast<std::size_t>(out.width)),
                                     static_cast<int>(i / static_cast<std::size_t>(out.width)));
        float r = canvas[i * 4u], g = canvas[i * 4u + 1], b = canvas[i * 4u + 2];
        float a = 1.0f;
        if (transparent) {
            // Stored colours are premultiplied; PNG wants them straight.
            a = std::min(canvas[i * 4u + 3], 1.0f);
            if (a > 1e-4f) {
                r /= a;
                g /= a;
                b /= a;
            } else {
                r = g = b = a = 0.0f;
            }
        }
        out.rgba[i * 4u] = toByte(r, nudge);
        out.rgba[i * 4u + 1] = toByte(g, nudge);
        out.rgba[i * 4u + 2] = toByte(b, nudge);
        out.rgba[i * 4u + 3] = transparent ? toByte(a, a > 0.0f && a < 1.0f ? nudge : 0.0f) : 255;
    }
    return out;
}

}  // namespace

Picture drawPicture(const SpriteMesh& mesh, int width, int height, ScreenColor background,
                    const ImageSet* images) {
    return render(mesh, width, height, background, false, images);
}

Picture drawPictureOver(const SpriteMesh& mesh, const ModelPicture& model, bool hideBehind, int width, int height,
                        ScreenColor background, const ImageSet* images) {
    // The model's picture may be sharper than the result: laid over it at
    // the result's size.
    Picture under;
    const Picture* use = &model.picture;
    if (model.picture.width != width || model.picture.height != height) {
        under.width = width;
        under.height = height;
        under.rgba.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u, 0);
        if (!model.empty()) {
            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x) {
                    const int sx = x * model.picture.width / width, sy = y * model.picture.height / height;
                    std::memcpy(&under.rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                                             static_cast<std::size_t>(x)) * 4u],
                                model.picture.pixel(sx, sy), 4);
                }
            }
        }
        use = &under;
    }
    return render(mesh, width, height, background, false, images, use,
                  hideBehind && !model.empty() ? &model : nullptr);
}

Picture drawPictureClear(const SpriteMesh& mesh, int width, int height, const ImageSet* images) {
    return render(mesh, width, height, ScreenColor{0, 0, 0}, true, images);
}

void paste(Picture& onto, const Picture& piece, int left, int top) {
    for (int y = 0; y < piece.height; ++y) {
        const int oy = top + y;
        if (oy < 0 || oy >= onto.height) {
            continue;
        }
        for (int x = 0; x < piece.width; ++x) {
            const int ox = left + x;
            if (ox < 0 || ox >= onto.width) {
                continue;
            }
            const std::uint8_t* from = piece.pixel(x, y);
            std::uint8_t* to = &onto.rgba[(static_cast<std::size_t>(oy) * static_cast<std::size_t>(onto.width) +
                                           static_cast<std::size_t>(ox)) * 4u];
            std::copy(from, from + 4, to);
        }
    }
}

std::string encodePng(const Picture& picture) {
    return encodePngImage(picture.width, picture.height, 4,
                          std::string_view(reinterpret_cast<const char*>(picture.rgba.data()),
                                           picture.rgba.size()));
}

Status writePng(const std::filesystem::path& path, const Picture& picture) {
    if (picture.width <= 0 || picture.height <= 0) {
        return makeError("There is no picture to save.");
    }
    return writeFileAtomic(path, encodePng(picture));
}

std::vector<float> drawFluidField(const SpriteMesh& mesh, int width, int height) {
    std::vector<float> canvas(
        static_cast<std::size_t>(std::max(width, 0)) * static_cast<std::size_t>(std::max(height, 0)) * 4u, 0.0f);
    if (!canvas.empty()) {
        rasterize(canvas, width, height, mesh, nullptr, true, nullptr);
    }
    return canvas;
}

}  // namespace vfx::editor
