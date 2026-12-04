#include "vfx/editor/UnityExport.h"
#include "vfx/editor/Impact.h"
#include "vfx/editor/Lights.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <cstdint>
#include <cstring>
#include <memory>
#include <set>
#include <string_view>

#include <nlohmann/json.hpp>

#include "vfx/FileIO.h"
#include "vfx/Program.h"
#include "vfx/editor/Audio.h"
#include "vfx/editor/Image.h"
#include "vfx/editor/SoundLibrary.h"
#include "vfx/editor/Session.h"
#include "vfx/editor/ShapeLibrary.h"
#include "vfx/editor/Shapes.h"
#include "vfx/editor/UnityFiles.h"

namespace vfx::editor {

namespace {

using J = nlohmann::ordered_json;

constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = 180.0 / kPi;
constexpr double kFullCircle = 179.5;  // degrees of spread treated as "every direction"

double round6(double v) { return std::round(v * 1e6) / 1e6; }

// ------------------------------------------------------------- curves

struct Key {
    double t = 0, v = 0;
};

// Unity curves are smooth by default; VFX Forge's are straight lines between
// keys, so each key carries the slopes that make Unity draw straight lines.
J curveJson(const std::vector<Key>& keys, double& multiplier) {
    double most = 0.0;
    for (const Key& k : keys) {
        most = std::max(most, std::fabs(k.v));
    }
    multiplier = most > 1e-9 ? most : 1.0;
    J out = J::array();
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const double v = keys[i].v / multiplier;
        auto slope = [&](std::size_t a, std::size_t b) {
            const double dt = keys[b].t - keys[a].t;
            return dt > 1e-9 ? (keys[b].v - keys[a].v) / multiplier / dt : 0.0;
        };
        const double in = i > 0 ? slope(i - 1, i) : 0.0;
        const double outSlope = i + 1 < keys.size() ? slope(i, i + 1) : 0.0;
        out.push_back(J::array({round6(keys[i].t), round6(v), round6(in), round6(outSlope)}));
    }
    return out;
}

J curveValue(const std::vector<Key>& keys) {
    double multiplier = 1.0;
    J curve = curveJson(keys, multiplier);
    J out = J::object();
    out["multiplier"] = round6(multiplier);
    out["keys"] = std::move(curve);
    return out;
}

// A number that may be fixed, random between two, or a curve. Curves in VFX
// Forge read across the layer's own time; Unity reads start values across
// the whole system's time, so curve times are moved from one to the other.
J minMax(const ScalarF& s, double scale, double layerStart, double layerLength, double total) {
    switch (s.mode) {
        case ScalarF::Mode::Constant:
            return round6(s.a * scale);
        case ScalarF::Mode::Random: {
            const double a = s.a * scale, b = s.b * scale;
            return J::array({round6(std::min(a, b)), round6(std::max(a, b))});
        }
        case ScalarF::Mode::Curve: {
            std::vector<Key> keys;
            for (const CurveKeyF& k : s.keys) {
                keys.push_back(Key{total > 0 ? (layerStart + k.t * layerLength) / total : k.t, k.v * scale});
            }
            if (keys.empty()) {
                return 0.0;
            }
            return curveValue(keys);
        }
    }
    return 0.0;
}

// A curve read across each particle's life: no change of time needed.
J lifeCurve(const ScalarF& s, double scale) { return minMax(s, scale, 0.0, 1.0, 1.0); }

double meanOf(const ScalarF& s) {
    switch (s.mode) {
        case ScalarF::Mode::Constant:
            return s.a;
        case ScalarF::Mode::Random:
            return 0.5 * (s.a + s.b);
        case ScalarF::Mode::Curve: {
            double sum = 0;
            for (int i = 0; i <= 16; ++i) {
                sum += evalCurve(s.keys, static_cast<float>(i) / 16.0f);
            }
            return sum / 17.0;
        }
    }
    return 0.0;
}

// Squash and stretch for Unity: its Size over Lifetime, with width and
// height on separate curves. Each is the size curve (or 1) times the
// stretch rule's factor, read at every key of either curve and a few
// places between, because the product of two straight lines is not one.
struct SquashCurves {
    std::vector<Key> across, along, plain;
    bool exact = true;
};

SquashCurves squashCurves(const EmitterProgram& e) {
    SquashCurves out;
    const bool sized = e.hasOverLife && e.sizeOverLife.isCurve();
    const ScalarF& squash = e.squashStretch;
    // One amount each, picked at random: Unity cannot be told to pick the
    // width and the height together, so every particle gets the middle one.
    out.exact = squash.mode != ScalarF::Mode::Random;
    std::vector<float> times = {0.0f, 1.0f};
    if (sized) {
        for (const CurveKeyF& k : e.sizeOverLife.keys) {
            times.push_back(std::clamp(k.t, 0.0f, 1.0f));
        }
    }
    if (squash.isCurve()) {
        for (const CurveKeyF& k : squash.keys) {
            times.push_back(std::clamp(k.t, 0.0f, 1.0f));
        }
    }
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end(), [](float a, float b) { return b - a < 1e-4f; }), times.end());
    const int between = squash.isCurve() ? 4 : 1;
    for (std::size_t i = 0; i < times.size(); ++i) {
        const int pieces = i + 1 < times.size() ? between : 1;
        for (int j = 0; j < pieces; ++j) {
            const float t = i + 1 < times.size()
                                ? times[i] + (times[i + 1] - times[i]) * static_cast<float>(j) / static_cast<float>(between)
                                : times[i];
            const float size = sized ? evalCurve(e.sizeOverLife.keys, t) : 1.0f;
            const float amount = squash.isCurve() ? evalCurve(squash.keys, t)
                                 : squash.mode == ScalarF::Mode::Random ? 0.5f * (squash.a + squash.b) : squash.a;
            float along = 1.0f, across = 1.0f;
            stretchFactors(std::clamp(amount, -64.0f, 64.0f), along, across);
            out.across.push_back(Key{t, size * across});
            out.along.push_back(Key{t, size * along});
            out.plain.push_back(Key{t, size});
        }
    }
    return out;
}

// ------------------------------------------------------------- shape

struct Rot {
    double x = 0, y = 0, z = 0;  // degrees, Unity's Euler order
};

// The rotation that turns Unity's emission axis (+Z) to face d.
Rot facing(double dx, double dy, double dz) {
    Rot r;
    const double length = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(length > 1e-9)) {
        return r;
    }
    dx /= length;
    dy /= length;
    dz /= length;
    r.x = -std::asin(std::clamp(dy, -1.0, 1.0)) * kDeg;
    r.y = (std::fabs(dx) > 1e-12 || std::fabs(dz) > 1e-12) ? std::atan2(dx, dz) * kDeg : 0.0;
    return r;
}

// Where a box's own axes point in the world, for a Unity Euler rotation:
// z first, then x, then y.
void boxAxes(const Rot& r, double axes[3][3]) {
    const double cx = std::cos(r.x / kDeg), sx = std::sin(r.x / kDeg);
    const double cy = std::cos(r.y / kDeg), sy = std::sin(r.y / kDeg);
    const double cz = std::cos(r.z / kDeg), sz = std::sin(r.z / kDeg);
    // R = Ry * Rx * Rz; column i is local axis i.
    const double m[3][3] = {
        {cy * cz + sy * sx * sz, -cy * sz + sy * sx * cz, sy * cx},
        {cx * sz, cx * cz, -sx},
        {-sy * cz + cy * sx * sz, sy * sz + cy * sx * cz, cy * cx},
    };
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            axes[i][j] = m[j][i];
        }
    }
}

// The size a rotated box needs along its own axes to cover a region that is
// ex by ey by ez along the world axes.
J boxScale(const Rot& r, double ex, double ey, double ez) {
    double axes[3][3];
    boxAxes(r, axes);
    J out = J::array();
    for (auto& axis : axes) {
        out.push_back(round6(std::fabs(axis[0]) * ex + std::fabs(axis[1]) * ey + std::fabs(axis[2]) * ez));
    }
    return out;
}

J rotJson(const Rot& r) { return J::array({round6(r.x), round6(r.y), round6(r.z)}); }

J shapeJson(const EmitterProgram& e) {
    J s = J::object();
    const double spreadDeg = e.spread * kDeg;
    const bool everyWay = spreadDeg >= kFullCircle;
    const double heading = std::atan2(e.dirY, e.dirX) * kDeg;
    const double tiny = 0.0001;

    ShapeType shape = e.shape;
    if (e.flat && shape == ShapeType::Sphere) shape = ShapeType::Circle;
    if (e.flat && shape == ShapeType::Box) shape = ShapeType::Rectangle;

    // Spread that a Unity shape cannot express exactly is approximated by
    // mixing in random directions. How far Unity's Random Direction fans
    // particles out is not in proportion to the amount; in a flat effect it
    // was measured in Unity 6 (a flat box, 4000 particles per amount), and
    // this table gives the amount whose widest angle is the layer's spread.
    // Up to about 45 degrees Unity's angles are spread evenly, as VFX Forge's are.
    // An outline (the importer's Path shape, a mesh) was measured the same way;
    // its random directions also go into depth, so it fans out less per amount.
    using Table = std::vector<std::pair<double, double>>;
    static const Table boxTable = {{0.0, 0.0},   {5.8, 0.02},  {14.8, 0.05}, {23.6, 0.08},
                                   {29.2, 0.10}, {41.9, 0.15}, {52.2, 0.20}, {67.1, 0.30},
                                   {77.4, 0.40}, {89.9, 0.50}, {179.8, 0.70}, {180.0, 1.0}};
    static const Table pathTable = {{0.0, 0.0},   {1.2, 0.02},  {3.0, 0.05},  {6.3, 0.10},
                                    {10.1, 0.15}, {14.5, 0.20}, {24.9, 0.30}, {41.8, 0.40},
                                    {87.3, 0.50}, {179.1, 0.70}, {180.0, 1.0}};
    auto randomDirectionFor = [](const Table& table, double deg) {
        if (deg <= 0.0) return 0.0;
        for (std::size_t i = 1; i < table.size(); ++i) {
            if (deg <= table[i].first) {
                const double t = (deg - table[i - 1].first) / (table[i].first - table[i - 1].first);
                return table[i - 1].second + t * (table[i].second - table[i - 1].second);
            }
        }
        return 1.0;
    };
    const double mix = e.flat ? randomDirectionFor(boxTable, spreadDeg) : std::clamp(spreadDeg / 180.0, 0.0, 1.0);
    const double pathMix = e.flat ? randomDirectionFor(pathTable, spreadDeg) : mix;
    // A flat outline or area, standing up or lying on the ground, as a
    // mesh the importer builds. Unity's box would point its particles along
    // its own depth, which a flat box does not have.
    auto flat = [&](const std::vector<std::pair<double, double>>& outline, bool onGround, bool edge,
                    double randomDirection) {
        s["type"] = "path";
        J points = J::array();
        for (const auto& [px, py] : outline) {
            points.push_back(J::array({round6(px), round6(py)}));
        }
        s["points"] = std::move(points);
        s["closed"] = true;
        s["ground"] = onGround;
        s["fill"] = !edge;
        s["band"] = 0.0;
        s["outward"] = 1.0;
        s["aim"] = "direction";
        s["direction"] = J::array({round6(e.dirX), round6(e.dirY), round6(e.dirZ)});
        s["randomDirection"] = round6(randomDirection == mix ? pathMix : randomDirection);
        s["align"] = false;
        s["exact"] = randomDirection == 0.0;
    };
    auto rectangle = [](double w, double h) {
        return std::vector<std::pair<double, double>>{
            {-0.5 * w, -0.5 * h}, {0.5 * w, -0.5 * h}, {0.5 * w, 0.5 * h}, {-0.5 * w, 0.5 * h}};
    };
    auto ring = [](double radius) {
        std::vector<std::pair<double, double>> out;
        const int n = 64;
        for (int i = 0; i < n; ++i) {
            const double a = 2.0 * 3.14159265358979323846 * i / n;
            out.emplace_back(radius * std::cos(a), radius * std::sin(a));
        }
        return out;
    };
    auto box = [&](double ex, double ey, double ez, bool edge, double randomDirection) {
        const Rot r = facing(e.dirX, e.dirY, e.dirZ);
        // A flat box sending particles out of its own flat side has no depth
        // along its Z, and Unity then has no direction to send them in.
        const J scale = boxScale(r, ex, ey, ez);
        if (scale[2].get<double>() < 1e-6) {
            if (ez == 0.0 && ex > 0.0 && ey > 0.0) {
                flat(rectangle(ex, ey), false, edge, randomDirection);
                return;
            }
            if (ey == 0.0 && ex > 0.0 && ez > 0.0) {
                flat(rectangle(ex, ez), true, edge, randomDirection);
                return;
            }
        }
        s["type"] = "box";
        s["scale"] = boxScale(r, ex, ey, ez);
        s["rotation"] = rotJson(r);
        s["edge"] = edge;
        s["randomDirection"] = round6(randomDirection);
        s["exact"] = randomDirection == 0.0;
    };

    switch (shape) {
        case ShapeType::Point:
            if (e.flat) {
                // A circle of no size sends particles out along its radius:
                // its arc is exactly a 2D spread.
                s["type"] = "circle";
                s["radius"] = tiny;
                s["radiusThickness"] = 1.0;
                s["arc"] = everyWay ? 360.0 : round6(std::max(2.0 * spreadDeg, 0.001));
                s["rotation"] = rotJson(Rot{0, 0, everyWay ? 0.0 : heading - spreadDeg});
                s["exact"] = true;
            } else if (everyWay) {
                s["type"] = "sphere";
                s["radius"] = tiny;
                s["radiusThickness"] = 1.0;
                s["exact"] = true;
            } else {
                s["type"] = "cone";
                s["radius"] = tiny;
                s["radiusThickness"] = 1.0;
                s["angle"] = round6(std::min(spreadDeg, 90.0));
                s["rotation"] = rotJson(facing(e.dirX, e.dirY, e.dirZ));
                s["randomDirection"] = spreadDeg > 90.0 ? round6((spreadDeg - 90.0) / 90.0) : 0.0;
                s["exact"] = spreadDeg <= 90.0;
            }
            break;

        case ShapeType::Circle:
            if (everyWay) {
                s["type"] = "circle";
                s["radius"] = round6(std::max(static_cast<double>(e.radius), tiny));
                s["radiusThickness"] = e.fromEdge ? 0.0 : 1.0;
                s["arc"] = 360.0;
                // On the ground: Unity's circle lies across X and Y, so it is laid down.
                s["rotation"] = rotJson(e.ground ? Rot{90, 0, 0} : Rot{});
                s["exact"] = false;  // Unity sends them outward, not every which way
            } else {
                // The ring (or disc) itself, sending particles the layer's way.
                flat(ring(std::max(static_cast<double>(e.radius), tiny)), e.ground, e.fromEdge, mix);
            }
            break;

        case ShapeType::Rectangle:
            if (everyWay) {
                s["type"] = "box";
                s["scale"] = e.ground ? J::array({round6(e.sizeX), 0.0, round6(e.sizeY)})
                                      : J::array({round6(e.sizeX), round6(e.sizeY), 0.0});
                s["rotation"] = rotJson(Rot{});
                s["edge"] = e.fromEdge;
                s["sphericalDirection"] = 1.0;
                s["exact"] = false;
            } else if (e.ground) {
                box(e.sizeX, 0.0, e.sizeY, e.fromEdge, mix);
            } else {
                box(e.sizeX, e.sizeY, 0.0, e.fromEdge, mix);
            }
            break;

        case ShapeType::Sphere:
            if (everyWay) {
                s["type"] = "sphere";
                s["radius"] = round6(std::max(static_cast<double>(e.radius), tiny));
                s["radiusThickness"] = e.fromEdge ? 0.0 : 1.0;
                s["exact"] = false;
            } else {
                box(2.0 * e.radius, 2.0 * e.radius, 2.0 * e.radius, e.fromEdge, mix);
                s["exact"] = false;
            }
            break;

        case ShapeType::Box:
            box(e.sizeX, e.sizeY, e.sizeZ, e.fromEdge, mix);
            break;

        case ShapeType::Cone:
            s["type"] = "cone";
            s["radius"] = round6(std::max(static_cast<double>(e.radius), tiny));
            s["radiusThickness"] = e.fromEdge ? 0.0 : 1.0;
            s["angle"] = round6(std::min(e.coneAngle * kDeg, 90.0));
            s["rotation"] = rotJson(facing(e.dirX, e.dirY, e.dirZ));
            s["randomDirection"] = round6(mix);
            s["exact"] = !e.flat && spreadDeg == 0.0;
            break;

        case ShapeType::Mesh: {
            // A model's surface or edges: the importer builds a mesh from the
            // layer's own copy of the shape and emits from its triangles or
            // lines (Unity's Mesh shape, Triangle or Edge). The normals carry
            // the aim, as for a path. Z is mirrored for Unity, as the model's is.
            s["type"] = "mesh";
            s["part"] = e.meshEdges ? "edge" : "triangle";
            J verts = J::array();
            if (e.meshEdges) {
                for (std::size_t i = 0; i < e.segAx.size(); ++i) {
                    verts.push_back(round6(e.segAx[i]));
                    verts.push_back(round6(e.segAy[i]));
                    verts.push_back(round6(-e.segAz[i]));
                    verts.push_back(round6(e.segBx[i]));
                    verts.push_back(round6(e.segBy[i]));
                    verts.push_back(round6(-e.segBz[i]));
                }
            } else {
                // Mirroring Z turns a triangle inside out: its corners b and c swap back.
                for (std::size_t i = 0; i + 8 < e.meshTriangles.size(); i += 9) {
                    const float* t = &e.meshTriangles[i];
                    const int order[3] = {0, 2, 1};
                    for (int c : order) {
                        verts.push_back(round6(t[c * 3]));
                        verts.push_back(round6(t[c * 3 + 1]));
                        verts.push_back(round6(-t[c * 3 + 2]));
                    }
                }
            }
            s["vertices"] = std::move(verts);
            s["centre"] = J::array({round6(e.meshCx), round6(e.meshCy), round6(-e.meshCz)});
            s["aim"] = e.aim == 1 ? "outward" : "direction";
            s["direction"] = J::array({round6(e.dirX), round6(e.dirY), round6(-e.dirZ)});
            s["normalOffset"] = round6(e.meshOffset);
            s["randomDirection"] = round6(mix);
            // Unity's mesh shape cannot be limited to a moving band.
            s["exact"] = e.scanMode == 0;
            break;
        }

        case ShapeType::Path: {
            // The importer builds a mesh that follows the path and emits from
            // it: along its edges (evenly, stepping round them in order, as
            // VFX Forge spaces its dots), across a ribbon as wide as the
            // band, or over the inside of an outline. The mesh's normals
            // carry the aim: the layer's direction, out from the path, or
            // along it.
            s["type"] = "path";
            J points = J::array();
            for (std::size_t i = 0; i < e.pathX.size(); ++i) {
                points.push_back(J::array({round6(e.pathX[i]), round6(e.pathY[i])}));
            }
            s["points"] = std::move(points);
            s["closed"] = e.pathClosed;
            s["ground"] = e.ground;
            s["fill"] = !e.fromEdge && e.pathClosed;
            s["band"] = round6(e.pathThickness);
            s["outward"] = round6(e.pathOutward);
            s["aim"] = e.aim == 1 ? "outward" : (e.aim == 2 ? "along" : "direction");
            s["direction"] = J::array({round6(e.dirX), round6(e.dirY), round6(e.dirZ)});
            s["randomDirection"] = round6(mix);
            s["align"] = e.pathAlign;
            if (e.travel != 0.0f) {
                s["travel"] = round6(e.travel);
                s["draw"] = e.travelDraw;
                s["heads"] = e.travelHeads;
            }
            // Running round with several heads, or over a share of the path,
            // is one head at the front of the energy in Unity.
            s["exact"] = e.travel == 0.0f || e.travelDraw || e.travelHeads <= 1;
            break;
        }
    }
    if (e.offset) {
        s["position"] = J::array({round6(e.offsetX), round6(e.offsetY), round6(e.offsetZ)});
    }
    return s;
}

// ------------------------------------------------------------- colour

double toScreen(double linear) { return std::clamp(linearToSrgb(linear), 0.0, 1.0); }

GradientKeyF gradientAt(const std::vector<GradientKeyF>& keys, float t) {
    if (keys.empty()) {
        return GradientKeyF{t, 1, 1, 1, 1};
    }
    if (t <= keys.front().t) {
        return keys.front();
    }
    if (t >= keys.back().t) {
        return keys.back();
    }
    for (std::size_t i = 1; i < keys.size(); ++i) {
        if (t <= keys[i].t) {
            const GradientKeyF& a = keys[i - 1];
            const GradientKeyF& b = keys[i];
            const float span = b.t - a.t;
            const float f = span > 1e-6f ? (t - a.t) / span : 0.0f;
            return GradientKeyF{t, a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f,
                                a.a + (b.a - a.a) * f};
        }
    }
    return keys.back();
}

// Unity gradients hold at most 8 keys of each kind.
std::vector<float> keyTimes(std::vector<float> times) {
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end(),
                            [](float a, float b) { return std::fabs(a - b) < 1e-5f; }),
                times.end());
    if (times.size() <= 8) {
        return times;
    }
    std::vector<float> even;
    for (int i = 0; i < 8; ++i) {
        even.push_back(static_cast<float>(i) / 7.0f);
    }
    return even;
}

// ------------------------------------------------------------- one layer

const UnityPicture* pictureFor(const std::vector<UnityPicture>& pictures, Id asset) {
    for (const UnityPicture& p : pictures) {
        if (p.asset == asset) {
            return &p;
        }
    }
    return nullptr;
}

// How Unity's Texture Sheet Animation plays a sprite sheet. Its "frame over
// time" runs from 0 to 1 across every cell of the sheet; its start frame
// counts cells.
J sheetJson(const EmitterProgram& e) {
    const int cells = e.columns * e.rows;
    const int frames = std::max(1, e.frames);
    J sheet = J::object();
    sheet["columns"] = e.columns;
    sheet["rows"] = e.rows;
    // Just short of the end, so the last moment never shows the next cell.
    const double end = (static_cast<double>(frames) - 0.01) / static_cast<double>(cells);
    J through = frames > 1 ? curveValue({Key{0.0, 0.0}, Key{1.0, end}}) : J(0.0);
    J randomCell = frames > 1 ? J::array({0.0, round6(static_cast<double>(frames) - 0.01)}) : J(0.0);
    switch (e.animate) {
        case Animate::Life:
            sheet["frameOverTime"] = std::move(through);
            sheet["startFrame"] = 0.0;
            sheet["cycles"] = 1;
            break;
        case Animate::Loop: {
            // Unity loops a whole number of times per life; pick the count
            // that comes closest to the frame rate for a typical particle.
            const double plays = meanOf(e.lifetime) * e.fps / frames;
            sheet["frameOverTime"] = std::move(through);
            sheet["startFrame"] = e.randomStart ? std::move(randomCell) : J(0.0);
            sheet["cycles"] = std::max(1, static_cast<int>(std::lround(plays)));
            break;
        }
        case Animate::Random:
            sheet["frameOverTime"] = 0.0;
            sheet["startFrame"] = std::move(randomCell);
            sheet["cycles"] = 1;
            break;
    }
    return sheet;
}

// When, in each pass, a layer's sound plays, for the runtime player.
J soundJson(const Effect& effect, const Layer& layer, const std::vector<UnityPicture>& sounds) {
    const Module* m = nullptr;
    for (const Module& candidate : layer.modules) {
        if (candidate.type == "sound") {
            m = &candidate;
        }
    }
    if (!m) {
        return nullptr;
    }
    const auto* ref = std::get_if<AssetRef>(m->find("sound"));
    const UnityPicture* clip = ref ? pictureFor(sounds, ref->id) : nullptr;
    if (!clip) {
        return nullptr;
    }
    const double duration = effect.duration > 0.01 ? effect.duration : 0.01;
    const bool loopEffect = effect.loop == "loop";
    J times = J::array(), skips = J::array();
    SoundEvent sample;
    bool any = false;
    for (const SoundEvent& e : soundEvents(effect, 0)) {
        if (e.layer != layer.id) {
            continue;
        }
        double t = e.time, skip = 0.0;
        if (loopEffect) {
            t = std::fmod(t, duration);
            if (t < 0.0) {
                t += duration;  // early enough to belong to the pass before
            }
        } else if (t < 0.0) {
            skip = -t;
            t = 0.0;
        }
        times.push_back(round6(t));
        skips.push_back(round6(skip));
        sample = e;
        any = true;
    }
    if (!any) {
        return nullptr;
    }
    auto num = [&](const char* key, double fallback) {
        const auto* v = std::get_if<double>(m->find(key));
        return v && std::isfinite(*v) ? *v : fallback;
    };
    J s = J::object();
    s["clip"] = clip->path;
    s["times"] = std::move(times);
    s["skips"] = std::move(skips);
    s["volume"] = round6(num("volume", 1.0));
    s["pitch"] = round6(num("pitch", 0.0));
    s["pan"] = round6(num("pan", 0.0));
    s["randomPitch"] = round6(num("randomPitch", 0.0));
    s["randomVolume"] = round6(num("randomVolume", 0.0));
    s["fadeIn"] = round6(num("fadeIn", 0.0));
    s["fadeOut"] = round6(num("fadeOut", 0.0));
    s["trimStart"] = round6(num("trimStart", 0.0));
    s["length"] = round6(num("length", 0.0));
    s["loop"] = sample.loop;
    s["loopEnd"] = sample.loop ? round6(std::min(sample.stop, duration)) : 0.0;
    return s;
}

J layerJson(const Effect& effect, const Layer& layer, int order,
            const std::vector<UnityPicture>& pictures, const std::vector<UnityPicture>& sounds) {
    const std::shared_ptr<const EmitterProgram> program = compileLayer(effect, layer);
    // VFX Forge's space is right-handed, seen from +Z; Unity's is
    // left-handed, seen from -Z. Mirroring Z keeps everything where it is
    // as seen from the front, and turns stay the same way round on screen.
    EmitterProgram unitySide = *program;
    unitySide.offsetZ = 0.0f - unitySide.offsetZ;
    unitySide.dirZ = 0.0f - unitySide.dirZ;
    unitySide.gravityZ = 0.0f - unitySide.gravityZ;
    unitySide.forceZ = 0.0f - unitySide.forceZ;
    unitySide.driftZ = 0.0f - unitySide.driftZ;
    unitySide.zoneZ = 0.0f - unitySide.zoneZ;
    const EmitterProgram& e = unitySide;
    const double total = effect.duration > 0.0 ? effect.duration : 0.01;

    J out = J::object();
    out["name"] = layer.name;
    out["enabled"] = layer.enabled;
    out["drawn"] = e.drawn;
    out["seed"] = static_cast<std::uint32_t>(e.key & 0xffffffffu);
    out["maxParticles"] = e.maxParticles > 0 ? e.maxParticles : std::max<std::uint32_t>(e.capacity + 16u, 16u);
    out["prewarm"] = e.prewarm;
    out["ringBuffer"] = e.ringBuffer;
    out["simulationSpeed"] = round6(e.simulationSpeed);
    out["simulationSpace"] = e.simulationSpace;
    out["scalingMode"] = e.scalingMode;
    out["stopAction"] = e.stopAction;
    out["cullingMode"] = e.cullingMode;

    // ---- start values
    out["startLifetime"] = minMax(e.lifetime, 1.0, e.start, e.duration, total);
    out["startSpeed"] = minMax(e.speed, 1.0, e.start, e.duration, total);

    // A size or opacity "over life" that is a fixed number or a random range
    // is really a per-particle multiplier chosen at birth: fold it into the
    // start value, where Unity can express it.
    ScalarF size = e.size;
    double alphaLow = e.color[3], alphaHigh = e.color[3];
    if (e.hasOverLife && !e.sizeOverLife.isCurve()) {
        const double low = e.sizeOverLife.mode == ScalarF::Mode::Random ? e.sizeOverLife.a : e.sizeOverLife.a;
        const double high = e.sizeOverLife.mode == ScalarF::Mode::Random ? e.sizeOverLife.b : e.sizeOverLife.a;
        if (size.mode == ScalarF::Mode::Curve) {
            for (CurveKeyF& k : size.keys) {
                k.v *= static_cast<float>(0.5 * (low + high));
            }
        } else {
            const float a = size.a, b = size.mode == ScalarF::Mode::Random ? size.b : size.a;
            size.mode = low == high && a == b ? ScalarF::Mode::Constant : ScalarF::Mode::Random;
            size.a = static_cast<float>(a * low);
            size.b = static_cast<float>(b * high);
        }
    }
    // Opacity over the layer's time: a fixed or random multiplier folds into
    // the start colour; a curve becomes the start colour's alpha over the
    // system's time (Unity reads a start-colour gradient across the
    // system's duration), at most eight keys, as Unity allows.
    J alphaOverTime;
    if (e.opacity.mode == ScalarF::Mode::Random) {
        alphaLow *= std::clamp(static_cast<double>(e.opacity.a), 0.0, 1.0);
        alphaHigh *= std::clamp(static_cast<double>(e.opacity.b), 0.0, 1.0);
    } else if (e.opacity.isCurve() && !e.opacity.keys.empty()) {
        alphaOverTime = J::array();
        constexpr int kKeys = 8;
        for (int k = 0; k < kKeys; ++k) {
            const double t = static_cast<double>(k) / (kKeys - 1);  // of the system's duration
            const double layerT = e.duration > 0.0 ? (t * total - e.start) / e.duration : 0.0;
            const double v = std::clamp(static_cast<double>(evalCurve(e.opacity.keys, static_cast<float>(
                                                                std::clamp(layerT, 0.0, 1.0)))),
                                        0.0, 1.0);
            alphaOverTime.push_back(J::array({round6(t), round6(v)}));
        }
    } else {
        alphaLow *= std::clamp(static_cast<double>(e.opacity.a), 0.0, 1.0);
        alphaHigh *= std::clamp(static_cast<double>(e.opacity.a), 0.0, 1.0);
    }
    if (e.hasOverLife && !e.opacityOverLife.isCurve()) {
        const double low = e.opacityOverLife.a;
        const double high = e.opacityOverLife.mode == ScalarF::Mode::Random ? e.opacityOverLife.b : low;
        alphaLow *= low;
        alphaHigh *= high;
    }
    out["startSize"] = minMax(size, 1.0, e.start, e.duration, total);

    // Unity turns particles clockwise for positive angles; VFX Forge turns
    // them counter-clockwise. Unity also wants radians.
    out["startRotation"] = minMax(e.rotation, -1.0 / kDeg, e.start, e.duration, total);

    const double r = toScreen(e.color[0]), g = toScreen(e.color[1]), b = toScreen(e.color[2]);
    if (!alphaOverTime.is_null()) {
        out["startAlphaOverTime"] = std::move(alphaOverTime);
    }
    if (alphaLow == alphaHigh) {
        out["startColor"] = J::array({round6(r), round6(g), round6(b), round6(std::clamp(alphaLow, 0.0, 1.0))});
    } else {
        out["startColor"] = J::array(
            {J::array({round6(r), round6(g), round6(b), round6(std::clamp(alphaLow, 0.0, 1.0))}),
             J::array({round6(r), round6(g), round6(b), round6(std::clamp(alphaHigh, 0.0, 1.0))})});
    }

    // ---- emission, across the whole system's time
    const double start = e.start / total;
    const double end = (e.start + e.duration) / total;
    const bool whole = e.start <= 1e-9 && std::fabs(e.start + e.duration - total) < 1e-6;
    if (!e.emits) {
        out["rate"] = 0.0;
    } else if (whole) {
        out["rate"] = minMax(e.rate, 1.0, 0.0, total, total);
    } else {
        // Zero outside the layer's time, its rate inside, with sharp steps.
        const double eps = 1e-4;
        std::vector<Key> keys;
        auto rateAt = [&](float t) {
            return e.rate.isCurve() ? static_cast<double>(evalCurve(e.rate.keys, t)) : meanOf(e.rate);
        };
        if (start > eps) {
            keys.push_back(Key{0.0, 0.0});
            keys.push_back(Key{start - eps, 0.0});
        }
        keys.push_back(Key{start, rateAt(0.0f)});
        if (e.rate.isCurve()) {
            for (const CurveKeyF& k : e.rate.keys) {
                if (k.t > 0.0f && k.t < 1.0f) {
                    keys.push_back(Key{start + k.t * (end - start), k.v});
                }
            }
        }
        keys.push_back(Key{std::max(end - eps, start + eps * 0.5), rateAt(1.0f)});
        if (end < 1.0 - eps) {
            keys.push_back(Key{end, 0.0});
            keys.push_back(Key{1.0, 0.0});
        }
        out["rate"] = curveValue(keys);
    }
    J bursts = J::array();
    if (e.emits) {
        for (const BurstF& burst : e.bursts) {
            bursts.push_back(J::array({round6(e.start + burst.time), burst.count}));
        }
    }
    out["bursts"] = std::move(bursts);
    if (e.subTrigger != 0 && e.subParent) {
        // A sub emitter: Unity starts it when the parent's particle is born, dies or bounces. What it
        // releases each time is its own burst at time 0.
        std::string parentName;
        for (const Layer& other : effect.layers) {
            if (other.id == e.subParent->layer) {
                parentName = other.name;
            }
        }
        J sub = J::object();
        sub["parent"] = parentName;
        sub["trigger"] = e.subTrigger == 1 ? "birth" : (e.subTrigger == 2 ? "death" : "collision");
        sub["count"] = e.subCount;
        sub["chance"] = round6(e.subChance);
        sub["inheritColor"] = e.subInheritColor;
        sub["inheritMotion"] = round6(e.subInheritMotion);
        out["subEmitter"] = std::move(sub);
        out["bursts"] = J::array({J::array({0.0, e.subCount})});
    } else {
        out["subEmitter"] = nullptr;
    }

    out["shape"] = shapeJson(e);

    // ---- movement
    if (e.gravityX != 0.0f || e.gravityY != 0.0f || e.gravityZ != 0.0f) {
        out["force"] = J::array({round6(e.gravityX), round6(e.gravityY), e.flat ? 0.0 : round6(e.gravityZ)});
    } else {
        out["force"] = nullptr;
    }
    out["drag"] = e.drag > 0.0f ? J(round6(e.drag)) : J(nullptr);
    // VFX Forge's drag slows a particle in proportion to its speed. Each step
    // divides the speed by (1 + drag x step), which over a second is the same as
    // losing speed at this steady rate. Unity's own Drag takes a fixed amount off
    // instead, so the importer turns this into Limit Velocity's Dampen.
    out["dragRate"] = e.drag > 0.0f ? J(round6(std::log1p(double(e.drag) * e.step) / e.step)) : J(nullptr);
    // Force over Lifetime (on top of gravity), Velocity over Lifetime, Limit Velocity, Inherit Velocity.
    if (e.hasForce) {
        out["extraForce"] = J::array({round6(e.forceX), round6(e.forceY), e.flat ? 0.0 : round6(e.forceZ)});
        out["extraForceRamp"] = e.forceRamp.isCurve() ? lifeCurve(e.forceRamp, 1.0) : J(round6(e.forceRamp.a));
    } else {
        out["extraForce"] = nullptr;
        out["extraForceRamp"] = nullptr;
    }
    if (e.driftX != 0.0f || e.driftY != 0.0f || e.driftZ != 0.0f) {
        out["drift"] = J::array({round6(e.driftX), round6(e.driftY), e.flat ? 0.0 : round6(e.driftZ)});
    } else {
        out["drift"] = nullptr;
    }
    if (e.speedLimit > 0.0f) {
        J limit = J::object();
        limit["limit"] = round6(e.speedLimit);
        limit["dampen"] = round6(e.speedLimitDampen);
        out["speedLimit"] = std::move(limit);
    } else {
        out["speedLimit"] = nullptr;
    }
    if (e.collide) {
        J hit = J::object();
        hit["floor"] = round6(e.floorY);
        hit["bounce"] = round6(e.bounce);
        hit["dampen"] = round6(e.collDampen);
        hit["lifetimeLoss"] = round6(e.collLifeLoss);
        hit["minKillSpeed"] = round6(e.collMinSpeed);
        out["collision"] = std::move(hit);
    } else {
        out["collision"] = nullptr;
    }
    if (e.zone != 0) {
        J zone = J::object();
        zone["kill"] = e.zone == 1 ? "inside" : "outside";
        zone["center"] = J::array({round6(e.zoneX), round6(e.zoneY), round6(e.zoneZ)});
        zone["size"] = J::array({round6(e.zoneSX), round6(e.zoneSY), e.flat ? 1000.0 : round6(e.zoneSZ)});
        out["zone"] = std::move(zone);
    } else {
        out["zone"] = nullptr;
    }
    out["inheritVelocity"] = e.inheritVelocity > 0.0f ? J(round6(e.inheritVelocity)) : J(nullptr);
    // By Speed: Unity reads these across a Range of speeds, as here.
    if (e.spinBySpeed != 0.0f || e.hasSizeBySpeed || !e.colorBySpeed.empty()) {
        J by = J::object();
        by["range"] = J::array({round6(e.speedMin), round6(e.speedMax)});
        by["spin"] = e.spinBySpeed != 0.0f ? J(round6(-e.spinBySpeed / kDeg)) : J(nullptr);
        by["size"] = e.hasSizeBySpeed ? lifeCurve(e.sizeBySpeed, 1.0) : J(nullptr);
        if (!e.colorBySpeed.empty()) {
            std::vector<float> times;
            for (const GradientKeyF& k : e.colorBySpeed) times.push_back(k.t);
            J colours = J::array(), alphas = J::array();
            for (const float t : keyTimes(times)) {
                const GradientKeyF c = gradientAt(e.colorBySpeed, t);
                colours.push_back(J::array({round6(t), round6(toScreen(std::min(c.r, 1.0f))),
                                            round6(toScreen(std::min(c.g, 1.0f))), round6(toScreen(std::min(c.b, 1.0f)))}));
                alphas.push_back(J::array({round6(t), round6(std::clamp(static_cast<double>(c.a), 0.0, 1.0))}));
            }
            J gradient = J::object();
            gradient["colors"] = std::move(colours);
            gradient["alphas"] = std::move(alphas);
            by["color"] = std::move(gradient);
        } else {
            by["color"] = nullptr;
        }
        out["bySpeed"] = std::move(by);
    } else {
        out["bySpeed"] = nullptr;
    }
    if (e.turbulence > 0.0f) {
        // Unity's own Noise module does this job. Its swirls are not the same
        // swirls, so the particles wander as much and as widely, not along
        // the same paths. Unity's strength is the most the noise can push,
        // about twice the usual push that Turbulence is measured in.
        J noise = J::object();
        noise["strength"] = round6(2.0 * e.turbulence);
        noise["frequency"] = round6(e.turbulencePerUnit);
        noise["scrollSpeed"] = round6(e.turbulenceChange);
        noise["flat"] = e.flat;
        noise["exact"] = false;
        out["noise"] = std::move(noise);
    } else {
        out["noise"] = nullptr;
    }
    const bool spins = e.spin.mode != ScalarF::Mode::Constant || e.spin.a != 0.0f;
    out["spin"] = spins ? lifeCurve(e.spin, -1.0 / kDeg) : J(nullptr);
    // Speed over Life is Unity's Speed Modifier (Velocity over Lifetime): a
    // multiplier on how fast the particle travels, read across its life. A
    // random range is one pick each, as here.
    out["speedModifier"] = e.eases ? lifeCurve(e.speedOverLife, 1.0) : J(nullptr);
    if (e.orbit != 0.0f) {
        // Unity's Orbital velocity about Z, in radians a second, about the
        // layer's own Position. Unity has its own way of mixing a turn with
        // gravity and drag, so paths are alike rather than the same.
        // A layer on the ground turns about the upright (Y) instead.
        J orbit = J::object();
        // About Y, mirroring Z turns the other way round in numbers.
        orbit[e.ground ? "y" : "z"] = round6(e.ground ? -e.orbit : e.orbit);
        orbit["center"] = J::array({round6(e.offsetX), round6(e.offsetY), round6(e.offsetZ)});
        orbit["exact"] = false;
        out["orbit"] = std::move(orbit);
    } else {
        out["orbit"] = nullptr;
    }
    // Hold Frames is done by the VFXForgeHold script, which moves the
    // layer's Particle System on only when a new drawing is due.
    out["hold"] = e.hold > 0.0f ? J(round6(e.hold)) : J(nullptr);
    // Keyframes: played by the VFXForgeKeyframes component, with the same
    // sums as VFX Forge. Times are seconds from the layer's start; Unity's
    // depth runs the other way, so Z is turned round.
    if (e.animated) {
        J tracks = J::array();
        for (int c = 0; c < kChannelCount; ++c) {
            const auto& keys = e.tracks[static_cast<std::size_t>(c)];
            if (keys.empty()) {
                continue;
            }
            const double sign = c == kChannelZ ? -1.0 : 1.0;
            J list = J::array();
            for (const Keyframe& k : keys) {
                J ko = J::object();
                ko["t"] = round6(k.time);
                ko["v"] = round6(sign * k.value);
                ko["in"] = k.in == KeyInterp::Bezier ? 1 : 0;
                ko["out"] = k.out == KeyInterp::Bezier ? 1 : (k.out == KeyInterp::Hold ? 2 : 0);
                ko["inSpeed"] = round6(sign * k.inSpeed);
                ko["inInfluence"] = round6(k.inInfluence);
                ko["outSpeed"] = round6(sign * k.outSpeed);
                ko["outInfluence"] = round6(k.outInfluence);
                list.push_back(std::move(ko));
            }
            J track = J::object();
            track["channel"] = keyframeChannels()[static_cast<std::size_t>(c)].key;
            track["keys"] = std::move(list);
            tracks.push_back(std::move(track));
        }
        out["keyframes"] = std::move(tracks);
        out["layerStart"] = round6(e.start);
    }

    // Effect light: a point light the VFXForgeLight component plays, with the
    // same sums as VFX Forge (vfx/editor/Lights.h). Times are seconds of the
    // pass; the colour is linear light; height is toward the camera, which
    // in Unity is -Z.
    for (const LightSource& s : lightSources(effect)) {
        if (s.layer != layer.id) {
            continue;
        }
        J light = J::object();
        light["steady"] = s.steady;
        J flashes = J::array();
        for (const double t : s.flashes) {
            flashes.push_back(round6(t));
        }
        light["flashes"] = std::move(flashes);
        light["on"] = round6(s.on);
        light["off"] = round6(s.off);
        light["color"] = J::array({round6(s.color.r), round6(s.color.g), round6(s.color.b)});
        light["intensity"] = round6(s.intensity);
        light["radius"] = round6(s.radius);
        light["fade"] = round6(s.fade);
        light["flicker"] = round6(s.flicker);
        light["height"] = round6(s.height);
        light["phase"] = J::array({round6(s.phase[0]), round6(s.phase[1]), round6(s.phase[2])});
        out["light"] = std::move(light);
    }

    // ---- over life
    out["sizeOverLife"] = e.hasOverLife && e.sizeOverLife.isCurve() ? lifeCurve(e.sizeOverLife, 1.0) : J(nullptr);
    const bool onPlaneForSquash = !e.flat && e.facing == Facing::Plane;
    const bool streaked = e.alongMotion && !onPlaneForSquash;
    double streakLength = 1.0;
    if (e.hasOverLife && e.squashStretches && !streaked) {
        // Width and height on separate curves; these replace sizeOverLife.
        const SquashCurves curves = squashCurves(e);
        J squash = J::object();
        squash["x"] = curveValue(curves.across);
        squash["y"] = curveValue(curves.along);
        squash["z"] = curveValue(curves.plain);
        squash["exact"] = curves.exact;
        out["squash"] = std::move(squash);
    } else if (e.hasOverLife && e.squashStretches) {
        // A streak in Unity has one length for its whole life: the middle
        // of what the particle goes through here.
        float along = 1.0f, across = 1.0f;
        stretchFactors(std::clamp(static_cast<float>(meanOf(e.squashStretch)), -64.0f, 64.0f), along, across);
        streakLength = static_cast<double>(along) / static_cast<double>(across);
        J squash = J::object();
        squash["lengthScale"] = round6(streakLength);
        squash["exact"] = false;
        out["squash"] = std::move(squash);
    } else {
        out["squash"] = nullptr;
    }

    double glow = e.glow;
    const bool tints = !e.colorOverLife.empty();
    const bool fades = e.hasOverLife && e.opacityOverLife.isCurve();
    if (tints || fades) {
        // Unity gradient colours cannot go above 1. Anything brighter is
        // divided down here and the difference moved into the glow.
        double brightest = 1.0;
        for (const GradientKeyF& k : e.colorOverLife) {
            brightest = std::max({brightest, static_cast<double>(k.r), static_cast<double>(k.g),
                                  static_cast<double>(k.b)});
        }
        glow *= brightest;

        std::vector<float> colourTimes, alphaTimes;
        for (const GradientKeyF& k : e.colorOverLife) {
            colourTimes.push_back(k.t);
            alphaTimes.push_back(k.t);
        }
        if (fades) {
            for (const CurveKeyF& k : e.opacityOverLife.keys) {
                alphaTimes.push_back(k.t);
            }
        }
        if (colourTimes.empty()) {
            colourTimes = {0.0f, 1.0f};
        }
        if (alphaTimes.empty()) {
            alphaTimes = {0.0f, 1.0f};
        }
        J colours = J::array(), alphas = J::array();
        for (const float t : keyTimes(colourTimes)) {
            const GradientKeyF c = gradientAt(e.colorOverLife, t);
            colours.push_back(J::array({round6(t), round6(toScreen(c.r / brightest)),
                                        round6(toScreen(c.g / brightest)), round6(toScreen(c.b / brightest))}));
        }
        for (const float t : keyTimes(alphaTimes)) {
            double a = gradientAt(e.colorOverLife, t).a;
            if (fades) {
                a *= evalCurve(e.opacityOverLife.keys, t);
            }
            alphas.push_back(J::array({round6(t), round6(std::clamp(a, 0.0, 1.0))}));
        }
        J gradient = J::object();
        gradient["colors"] = std::move(colours);
        gradient["alphas"] = std::move(alphas);
        out["colorOverLife"] = std::move(gradient);
    } else {
        out["colorOverLife"] = nullptr;
    }

    // ---- drawing
    J render = J::object();
    const bool onPlane = !e.flat && e.facing == Facing::Plane;
    // Motion blur. Unity's particles cannot blur, but a streak can grow by
    // the shutter's share of its speed, which is what the blur draws. That
    // suits streaks, and round particles that look the same whichever way
    // they point; any other shape stays sharp in Unity.
    const double shutter = e.hold > 0.0f ? 0.0 : shutterSeconds(effect);
    const bool round = !e.texture.valid() && e.shapeEdit == ShapeEdit{} &&
                       (e.spriteShape == SpriteShape::Soft || e.spriteShape == SpriteShape::Disc ||
                        e.spriteShape == SpriteShape::Orb || e.spriteShape == SpriteShape::Bubble);
    // (Not smoke: a streak in Unity cannot spin, and smoke puffs turn.)
    const bool blurAsStreak = shutter > 0.0 && round && !onPlane && !(e.flat && e.tilt > 0.0f);
    if (e.alongMotion && !onPlane) {
        render["mode"] = "stretched";
        render["velocityScale"] = round6(e.stretch + shutter);
        render["lengthScale"] = round6(streakLength);
    } else if (blurAsStreak) {
        render["mode"] = "stretched";
        render["velocityScale"] = round6(shutter);
        render["lengthScale"] = 1.0;
        render["blurOnly"] = true;  // round, so pointing along its way changes nothing but the blur
    } else {
        render["mode"] = onPlane ? "plane" : "billboard";
        if (e.flat && e.tilt > 0.0f) {
            // Lying back, in degrees. Unity turns the particle about its own
            // face first and leans it back second, as the preview does.
            render["tilt"] = round6(e.tilt);
        } else if (onPlane && e.ground) {
            // Lying on the ground in a 3D effect: leaned back all the way.
            render["tilt"] = 90.0;
        }
    }
    // In 3D, ordinary particles are drawn far ones first, as the preview
    // draws them. Glowing ones add their light, so their order does not show.
    // Unity draws two blends, Normal and Linear Dodge (Add): any other mode
    // is given the nearer of the two (see blendForUnity).
    const BlendMode unityBlend = blendForUnity(e.blend);
    if (!e.flat && unityBlend != BlendMode::Additive) {
        render["sort"] = "distance";
    }
    const int shapeNumber = static_cast<int>(e.spriteShape);
    const bool ownPicture = drawnFromPicture(shapeNumber, e.shapeEdit);
    render["shape"] = ownPicture ? 0 : shapeNumber;
    render["shapeName"] = shapeName(e.spriteShape);
    if (const UnityPicture* picture = e.texture.valid() ? pictureFor(pictures, e.texture) : nullptr) {
        render["picture"] = picture->path;
        if (e.columns * e.rows > 1) {
            render["sheet"] = sheetJson(e);
        }
    } else if (ownPicture) {
        // A shape from the library, or one that has been changed, is not in
        // the atlas: it comes as a picture of its own, which Unity draws as
        // an atlas of one tile.
        render["shapePicture"] = unityShapePicturePath(shapeNumber, e.shapeEdit);
    }
    if (e.trail > 0.0f && e.trailWidth > 0.0f) {
        // Unity measures a trail in shares of the particle's life.
        J trail = J::object();
        const double life = std::max(meanOf(e.lifetime), 1e-3);
        trail["ratio"] = round6(std::clamp(e.trail / life, 0.02, 1.0));
        trail["width"] = round6(e.trailWidth);
        trail["share"] = round6(e.trailRatio);
        trail["taper"] = round6(e.trailTaper);
        trail["fade"] = e.trailFade;
        trail["minDistance"] = round6(e.trailMinDistance);
        trail["tile"] = e.trailTile;
        trail["worldSpace"] = e.trailWorld;
        render["trail"] = std::move(trail);
    }
    if (e.lightShare > 0.0f && e.lightIntensity > 0.0f) {
        J light = J::object();
        light["share"] = round6(e.lightShare);
        light["intensity"] = round6(e.lightIntensity);
        light["range"] = round6(e.lightRange);
        light["sizeAffectsRange"] = e.lightSize;
        light["alphaAffectsIntensity"] = e.lightFade;
        light["max"] = e.lightMax;
        render["light"] = std::move(light);
    }
    if (e.hasOverLife && e.dissolve > 0.0f) {
        // Drawn by the VFX Forge shader in Unity with the same pattern, from
        // each particle's age and its own random number.
        J dissolve = J::object();
        dissolve["share"] = round6(e.dissolve);
        dissolve["soft"] = round6(e.dissolveSoft);
        dissolve["edge"] = round6(e.dissolveEdge);
        render["dissolve"] = std::move(dissolve);
    }
    if (e.distortion > 0.0f) {
        // Drawn by the VFX Forge distortion shader: it bends the scene
        // behind it instead of drawing a colour.
        J distortion = J::object();
        distortion["strength"] = round6(e.distortion);
        distortion["lens"] = e.distortionLens;
        render["distortion"] = std::move(distortion);
    }
    if (e.lighting > 0.0f && e.distortion <= 0.0f) {
        // Lit smoke, by the particle shader: colours as the screen shows them.
        J lit = J::object();
        lit["strength"] = round6(e.lighting);
        lit["angle"] = round6(e.lightAngle * 3.14159265358979 / 180.0);
        lit["shadow"] = round6(e.shadowSide);
        lit["rim"] = round6(e.rimLight);
        lit["under"] = round6(e.underLight);
        lit["color"] = J::array({round6(linearToSrgb(e.lightColor[0])), round6(linearToSrgb(e.lightColor[1])),
                                 round6(linearToSrgb(e.lightColor[2]))});
        lit["underColor"] = J::array({round6(linearToSrgb(e.underColor[0])), round6(linearToSrgb(e.underColor[1])),
                                      round6(linearToSrgb(e.underColor[2]))});
        render["lit"] = std::move(lit);
    }
    render["additive"] = unityBlend == BlendMode::Additive;
    render["glow"] = round6(glow);
    render["order"] = order;
    out["render"] = std::move(render);
    if (J sound = soundJson(effect, layer, sounds); !sound.is_null()) {
        out["sound"] = std::move(sound);
    }
    return out;
}

// Unity wants a 32-digit hex GUID per asset. A hash of the path keeps it the
// same from one export to the next.
std::string guidFor(const std::string& path) {
    std::uint64_t a = 0x9e3779b97f4a7c15ull, b = 0xc2b2ae3d27d4eb4full;
    for (const char c : path) {
        a = (a ^ static_cast<std::uint8_t>(c)) * 0x100000001b3ull;
        b = (b + static_cast<std::uint8_t>(c)) * 0xff51afd7ed558ccdull;
        b ^= b >> 29;
    }
    static const char* digits = "0123456789abcdef";
    std::string out;
    for (const std::uint64_t part : {a, b}) {
        for (int i = 60; i >= 0; i -= 4) {
            out.push_back(digits[(part >> i) & 0xfu]);
        }
    }
    return out;
}

}  // namespace

std::vector<UnityPicture> unityPictures(const Effect& effect, const std::filesystem::path& folder) {
    std::vector<UnityPicture> out;
    if (folder.empty()) {
        return out;
    }
    for (const Asset& asset : effect.assets) {
        if (asset.kind != "texture" || !isAssetReferenced(effect, asset.id)) {
            continue;
        }
        auto bytes = readFile(folder / pathFromUtf8(asset.path));
        if (!bytes || !decodePng(bytes.value())) {
            continue;
        }
        std::string file = asset.path.substr(asset.path.find_last_of('/') + 1);
        out.push_back(UnityPicture{asset.id, "Assets/VFXForge/Images/" + file, std::move(bytes.value())});
    }
    return out;
}

std::vector<UnityPicture> unitySounds(const Effect& effect, const std::filesystem::path& folder) {
    std::vector<UnityPicture> out;
    for (const Asset& asset : effect.assets) {
        if (asset.kind != "sound" || !isAssetReferenced(effect, asset.id)) {
            continue;
        }
        std::string bytes;
        auto read = folder.empty() ? Result<std::string>(makeError("no folder"))
                                   : readFile(folder / pathFromUtf8(asset.path));
        if (read.ok() && decodeSound(read.value()).ok()) {
            bytes = std::move(read.value());
        } else if (const std::string id = librarySoundId(asset.path); !id.empty()) {
            if (auto made = makeLibrarySound(id)) {
                bytes = encodeWav(made.value());
            }
        }
        if (bytes.empty()) {
            continue;
        }
        std::string file = asset.path.substr(asset.path.find_last_of('/') + 1);
        out.push_back(UnityPicture{asset.id, "Assets/VFXForge/Sounds/" + file, std::move(bytes)});
    }
    return out;
}

std::vector<std::string> unityMeshNotes(const Effect& effect) {
    std::vector<std::string> notes;
    for (const Layer& layer : effect.layers) {
        if (!layer.enabled) {
            continue;
        }
        for (const Module& m : layer.modules) {
            if (m.type != "shape" || !m.known()) {
                continue;
            }
            const auto word = [&m](const char* key) -> std::string {
                const Value* v = m.find(key);
                const auto* s = v ? std::get_if<std::string>(v) : nullptr;
                return s ? *s : std::string();
            };
            if (word("shape") != "mesh") {
                continue;
            }
            if (word("scanMode") != "none" && !word("scanMode").empty()) {
                notes.push_back(layer.name + ": Unity cannot limit emission to a moving band, so it emits over the whole surface");
            }
            if (word("meshKind") == "silhouette") {
                notes.push_back(layer.name + ": the outline is fixed to the camera it was made from; Unity does not follow the view");
            }
        }
    }
    return notes;
}

std::vector<std::string> unityBlendNotes(const Effect& effect) {
    std::vector<std::string> notes;
    for (const Layer& layer : effect.layers) {
        if (!layer.enabled) {
            continue;
        }
        for (const Module& m : layer.modules) {
            if (m.type != "sprite" || !m.known()) {
                continue;
            }
            const Value* fluid = m.find("fluid");
            const auto* fluidOn = fluid ? std::get_if<bool>(fluid) : nullptr;
            if (fluidOn && *fluidOn) {
                notes.push_back(layer.name +
                                ": toon fluid is drawn as plain soft particles in Unity; export it as frames "
                                "(a sprite sheet) to keep the hand-drawn look");
            }
            const Value* blend = m.find("blend");
            const auto* word = blend ? std::get_if<std::string>(blend) : nullptr;
            if (!word) {
                continue;
            }
            const BlendMode mode = blendFromName(*word);
            const BlendMode used = blendForUnity(mode);
            if (used != mode) {
                notes.push_back(layer.name + ": " + blendLabel(mode) + " is drawn as " + blendLabel(used) +
                                " in Unity");
            }
        }
    }
    return notes;
}

std::string unityModelPath(const Effect& effect) {
    return "Assets/VFXForge/Models/" + unityFileStem(effect) + ".vfxmodel";
}

std::string unityModelBytes(const UnityModel& in) {
    const Model* m = in.model;
    if (m == nullptr || m->triangles.empty() || m->triangleCount() > kUnityMaxModelTriangles ||
        m->normals.size() != m->positions.size() || m->colors.size() != m->positions.size()) {
        return {};
    }
    const std::size_t n = m->corners();
    // Fitted as drawModel does: scaled to stand `height` tall, feet at y,
    // the middle of its footprint at x, z, then turned about its upright.
    const float tall = m->maxY - m->minY;
    const float scale = (in.place.height > 0.0f ? in.place.height : 1.0f) / (tall > 1e-6f ? tall : 1.0f);
    const float midX = 0.5f * (m->minX + m->maxX), midZ = 0.5f * (m->minZ + m->maxZ);
    const float turn = in.place.turn * static_cast<float>(kPi) / 180.0f;
    const float ct = std::cos(turn), st = std::sin(turn);

    std::string out;
    out.reserve(16 + n * 28 + m->triangles.size() * 4);
    const auto put32 = [&out](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>((v >> (8 * i)) & 0xFFu));
    };
    const auto putF = [&](float f) {
        std::uint32_t bits;
        static_assert(sizeof bits == sizeof f);
        std::memcpy(&bits, &f, sizeof bits);
        put32(bits);
    };
    out += "VFXM";
    put32(1);
    put32(static_cast<std::uint32_t>(n));
    put32(static_cast<std::uint32_t>(m->triangles.size()));
    for (std::size_t i = 0; i < n; ++i) {
        const float px = (m->positions[i * 3] - midX) * scale;
        const float py = (m->positions[i * 3 + 1] - m->minY) * scale;
        const float pz = (m->positions[i * 3 + 2] - midZ) * scale;
        putF(ct * px + st * pz + in.place.x);
        putF(py + in.place.y);
        putF(0.0f - (-st * px + ct * pz + in.place.z));  // Unity's Z points the other way
    }
    for (std::size_t i = 0; i < n; ++i) {
        const float nx = m->normals[i * 3], ny = m->normals[i * 3 + 1], nz = m->normals[i * 3 + 2];
        putF(ct * nx + st * nz);
        putF(ny);
        putF(0.0f - (-st * nx + ct * nz));
    }
    for (std::size_t i = 0; i < n * 3; ++i) {
        out.push_back(static_cast<char>(std::lround(std::clamp(m->colors[i], 0.0f, 1.0f) * 255.0f)));
    }
    while (out.size() % 4 != 0) out.push_back('\0');
    // Mirroring Z turns every triangle inside out; swapping two corners turns it back.
    for (std::size_t t = 0; t + 2 < m->triangles.size(); t += 3) {
        put32(m->triangles[t]);
        put32(m->triangles[t + 2]);
        put32(m->triangles[t + 1]);
    }
    return out;
}

std::string unityDescription(const Effect& effect, const std::vector<UnityPicture>& pictures,
                             const std::vector<UnityPicture>& sounds, const std::string& modelPath) {
    J root = J::object();
    root["format"] = "vfxforge.unity";
    root["formatVersion"] = kUnityFormatVersion;
    root["name"] = effect.name;
    root["space"] = effect.space;
    root["duration"] = round6(effect.duration);
    root["loop"] = effect.loop == "loop";
    root["frameRate"] = round6(effect.frameRate);
    root["motionBlur"] = round6(std::clamp(effect.motionBlur, 0.0, 1.0));
    // Camera impacts: played by the VFXForgeImpact script on the effect's top
    // object, with the same moments and formulas as the preview.
    if (const std::vector<ImpactEvent> hits = impactEvents(effect); !hits.empty()) {
        J impacts = J::array();
        for (const ImpactEvent& hit : hits) {
            J h = J::object();
            h["time"] = round6(hit.time);
            h["shake"] = round6(hit.shake);
            h["shakeTime"] = round6(hit.shakeTime);
            h["shakeSpeed"] = round6(hit.shakeSpeed);
            h["shakeTurn"] = round6(hit.shakeTurn);
            h["flash"] = round6(hit.flash);
            h["flashColor"] = J::array({round6(toScreen(hit.flashColor.r)), round6(toScreen(hit.flashColor.g)),
                                        round6(toScreen(hit.flashColor.b))});
            h["flashFrames"] = hit.flashFrames;
            h["flashBehind"] = hit.flashBehind;
            J phases = J::array();
            for (const float p : hit.phase) {
                phases.push_back(round6(p));
            }
            h["phases"] = std::move(phases);
            impacts.push_back(std::move(h));
        }
        root["impacts"] = std::move(impacts);
    }
    J atlas = J::object();
    atlas["columns"] = kAtlasColumns;
    atlas["rows"] = kAtlasRows;
    root["atlas"] = std::move(atlas);
    J layers = J::array();
    int order = 0;
    for (const Layer& layer : effect.layers) {
        layers.push_back(layerJson(effect, layer, order++, pictures, sounds));
    }
    root["layers"] = std::move(layers);
    if (!modelPath.empty()) {
        J model = J::object();
        model["file"] = modelPath;
        root["model"] = std::move(model);
    }
    return root.dump(2) + "\n";
}

std::string unityFileStem(const Effect& effect) {
    std::string out;
    for (const char c : effect.name) {
        const auto u = static_cast<unsigned char>(c);
        const bool plain = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') ||
                           c == ' ' || c == '-' || c == '_' || u >= 0x80;
        out.push_back(plain ? c : '_');
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) {
        out.pop_back();
    }
    while (!out.empty() && out.front() == ' ') {
        out.erase(out.begin());
    }
    return out.empty() ? std::string("Effect") : out.substr(0, 80);
}

std::string unityShapeAtlasPng() {
    const int width = kAtlasColumns * kAtlasTile, height = kAtlasRows * kAtlasTile;
    std::string pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u, '\0');
    const float pixel = 2.0f / static_cast<float>(kAtlasTile);
    for (int i = 0; i < kSpriteShapeCount; ++i) {
        const int col = i % kAtlasColumns, row = i / kAtlasColumns;
        for (int y = 0; y < kAtlasTile; ++y) {
            for (int x = 0; x < kAtlasTile; ++x) {
                const float px = (static_cast<float>(x) + 0.5f) * pixel - 1.0f;
                const float py = 1.0f - (static_cast<float>(y) + 0.5f) * pixel;
                const ShapeSample s = sampleShape(static_cast<SpriteShape>(i), px, py, pixel, pixel);
                const std::size_t at = (static_cast<std::size_t>(row * kAtlasTile + y) * static_cast<std::size_t>(width) +
                                        static_cast<std::size_t>(col * kAtlasTile + x)) * 4u;
                const float tone = std::clamp(s.tone * 0.5f + 0.5f, 0.0f, 1.0f);
                pixels[at] = static_cast<char>(std::lround(tone * 255.0f));
                pixels[at + 1] = static_cast<char>(std::lround(std::clamp(s.shine, 0.0f, 1.0f) * 255.0f));
                pixels[at + 2] = static_cast<char>(std::lround(tone * 255.0f));
                pixels[at + 3] = static_cast<char>(std::lround(std::clamp(s.cover, 0.0f, 1.0f) * 255.0f));
            }
        }
    }
    return encodePngImage(width, height, 4, pixels);
}

std::string unityShapePicturePath(int shape, const ShapeEdit& asked) {
    std::string path = std::string("Assets/VFXForge/Shapes/") + shapeInfo(shape).name;
    const ShapeEdit edit = usableEdit(shape, asked);
    if (edit.any()) {
        // A changed shape is another picture: its settings are in its name,
        // the count first and then each amount in whole steps.
        const auto steps = [](float v) { return std::to_string(std::lround(v * static_cast<float>(kShapeEditSteps))); };
        path += "_" + std::to_string(edit.count) + "_" + steps(edit.thickness) + "_" + steps(edit.sharpness) + "_" +
                steps(edit.round);
    }
    return path + ".png";
}

std::string unityShapePicturePng(int shape, const ShapeEdit& edit) {
    const std::shared_ptr<const Image> picture = shapePicture(shape, kShapePictureSize, edit);
    const int size = picture->width;
    std::string pixels(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u, '\0');
    // The library keeps tone, shine and coverage in red, green and blue;
    // the atlas wants the tone in red and blue and the coverage in alpha.
    for (std::size_t i = 0; i < pixels.size(); i += 4) {
        pixels[i] = static_cast<char>(picture->rgba[i]);
        pixels[i + 1] = static_cast<char>(picture->rgba[i + 1]);
        pixels[i + 2] = static_cast<char>(picture->rgba[i]);
        pixels[i + 3] = static_cast<char>(picture->rgba[i + 2]);
    }
    return encodePngImage(size, size, 4, pixels);
}

std::vector<UnityShape> unityShapePictures(const Effect& effect) {
    std::vector<UnityShape> used;
    for (const Layer& layer : effect.layers) {
        const std::shared_ptr<const EmitterProgram> program = compileLayer(effect, layer);
        const int shape = static_cast<int>(program->spriteShape);
        if (!program->drawn || !drawnFromPicture(shape, program->shapeEdit)) {
            continue;
        }
        const UnityShape one{shape, usableEdit(shape, program->shapeEdit)};
        const std::string path = unityShapePicturePath(one.shape, one.edit);
        bool seen = false;
        for (const UnityShape& u : used) {
            seen = seen || unityShapePicturePath(u.shape, u.edit) == path;
        }
        if (!seen) {
            used.push_back(one);
        }
    }
    std::sort(used.begin(), used.end(), [](const UnityShape& a, const UnityShape& b) {
        return unityShapePicturePath(a.shape, a.edit) < unityShapePicturePath(b.shape, b.edit);
    });
    return used;
}

std::vector<TarEntry> unityExportFiles(const Effect& effect, const std::filesystem::path& pictureFolder,
                                       const UnityModel* model) {
    std::vector<TarEntry> files;
    for (const UnityFile& f : unityHelperSources()) {
        files.push_back(TarEntry{std::string("Assets/VFXForge/") + f.path, std::string(f.text)});
    }
    files.push_back(TarEntry{"Assets/VFXForge/Textures/VFXForgeShapes.png", unityShapeAtlasPng()});
    for (const UnityShape& shape : unityShapePictures(effect)) {
        files.push_back(TarEntry{unityShapePicturePath(shape.shape, shape.edit),
                                 unityShapePicturePng(shape.shape, shape.edit)});
    }
    const std::vector<UnityPicture> pictures = unityPictures(effect, pictureFolder);
    const std::vector<UnityPicture> sounds = unitySounds(effect, pictureFolder);
    // Pictures and sounds before the effect, so Unity has them when it
    // builds the prefab.
    for (const UnityPicture& p : pictures) {
        files.push_back(TarEntry{p.path, p.png});
    }
    for (const UnityPicture& s : sounds) {
        files.push_back(TarEntry{s.path, s.png});
    }
    std::string modelPath;
    if (model != nullptr) {
        std::string bytes = unityModelBytes(*model);
        if (!bytes.empty()) {
            modelPath = unityModelPath(effect);
            files.push_back(TarEntry{modelPath, std::move(bytes)});
        }
    }
    files.push_back(TarEntry{"Assets/VFXForge/Effects/" + unityFileStem(effect) + ".vfxforge",
                             unityDescription(effect, pictures, sounds, modelPath)});
    return files;
}

bool isUnityProject(const std::filesystem::path& folder) {
    std::error_code ec;
    return std::filesystem::is_directory(folder / "Assets", ec) &&
           std::filesystem::is_directory(folder / "ProjectSettings", ec);
}

Status exportToUnityProject(const Effect& effect, const std::filesystem::path& projectFolder,
                            std::filesystem::path* written, const std::filesystem::path& pictureFolder,
                            const UnityModel* model) {
    if (!isUnityProject(projectFolder)) {
        return makeError(
            "That folder is not a Unity project. Choose the project's own folder: the one that "
            "holds the Assets and ProjectSettings folders.");
    }
    for (const TarEntry& f : unityExportFiles(effect, pictureFolder, model)) {
        const std::filesystem::path target = projectFolder / pathFromUtf8(f.path);
        std::error_code ec;
        std::filesystem::create_directories(target.parent_path(), ec);
        if (ec) {
            return makeError("A folder could not be made inside the Unity project.", ec.message());
        }
        if (Status ok = writeFileAtomic(target, f.bytes); !ok) {
            return ok;
        }
        // The same GUID the .unitypackage gives it, so a file keeps one identity
        // however it arrives. Without it Unity makes up a new one each time the
        // file is new to the project, and anything that pointed at the old one
        // (the VFX Forge Colours feature in a URP renderer) is left pointing at
        // nothing. A .meta already there is Unity's and is left alone.
        std::filesystem::path meta = target;
        meta += ".meta";
        if (!std::filesystem::exists(meta, ec)) {
            if (Status ok = writeFileAtomic(meta, "fileFormatVersion: 2\nguid: " + guidFor(f.path) + "\n"); !ok) {
                return ok;
            }
        }
        if (written && f.path.size() > 9 && f.path.compare(f.path.size() - 9, 9, ".vfxforge") == 0) {
            *written = target;
        }
    }
    return {};
}

std::string makeUnityPackage(const std::vector<TarEntry>& files) {
    // A .unitypackage is a gzipped tar with one folder per asset, named by
    // its GUID, holding the asset, its .meta file and its path. Folders are
    // listed too, so Unity makes them with stable GUIDs.
    std::set<std::string> folders;
    for (const TarEntry& f : files) {
        for (std::size_t cut = f.path.find('/'); cut != std::string::npos; cut = f.path.find('/', cut + 1)) {
            const std::string folder = f.path.substr(0, cut);
            if (folder != "Assets") {
                folders.insert(folder);
            }
        }
    }
    std::vector<TarEntry> entries;
    for (const std::string& folder : folders) {
        const std::string guid = guidFor(folder);
        entries.push_back(TarEntry{guid + "/pathname", folder});
        entries.push_back(TarEntry{guid + "/asset.meta",
                                   "fileFormatVersion: 2\nguid: " + guid +
                                       "\nfolderAsset: yes\nDefaultImporter:\n  externalObjects: {}\n"
                                       "  userData: \n  assetBundleName: \n  assetBundleVariant: \n"});
    }
    for (const TarEntry& f : files) {
        const std::string guid = guidFor(f.path);
        entries.push_back(TarEntry{guid + "/pathname", f.path});
        entries.push_back(TarEntry{guid + "/asset", f.bytes});
        entries.push_back(TarEntry{guid + "/asset.meta", "fileFormatVersion: 2\nguid: " + guid + "\n"});
    }
    return gzipCompress(makeTar(entries));
}

Status exportUnityPackage(const Effect& effect, const std::filesystem::path& file,
                          const std::filesystem::path& pictureFolder, const UnityModel* model) {
    return writeFileAtomic(file, makeUnityPackage(unityExportFiles(effect, pictureFolder, model)));
}

}  // namespace vfx::editor
