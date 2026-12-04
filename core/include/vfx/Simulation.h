// VFX Forge core: the CPU particle simulation.
//
// One rule holds everything together: the state at a given step depends only
// on the program and the step number. Never on how the simulation got there,
// how fast frames arrived, or which machine it runs on. Playing to a moment
// and scrubbing straight to it give the same particles, bit for bit.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "vfx/Id.h"
#include "vfx/Program.h"

namespace vfx {

// --------------------------------------------------------------- output

// One particle as the renderer needs it: plain numbers, nothing else.
struct SpriteInstance {
    float x = 0, y = 0, z = 0;
    float size = 0;
    float rotation = 0;  // radians
    float r = 1, g = 1, b = 1, a = 1;  // straight alpha, linear colour
    float vx = 0, vy = 0, vz = 0;      // units per second, for streaks
    float frame = 0;  // which sprite-sheet picture, a whole number from 0
    float age = 0;    // seconds since birth (limits how far back a trail reaches)
    // How far it has been eaten away, 0 (whole) to 1 (gone), and a number
    // of its own from 0 to 1 so that no two are eaten in the same pattern.
    // Both stay 0 in a layer that does not dissolve.
    float dissolve = 0;
    float seed = 0;
    // The animation principles. All three keep their defaults in a layer
    // that uses none of them.
    float squashStretch = 0;  // squash and stretch now (see stretchFactors); 0 is neither
    float ease = 1;     // how fast it is travelling its own path now, as a multiplier
    float life = 0;     // seconds it lives in all (a trail needs it to retrace an eased path)
    float trailPick = 0;  // a number of its own, 0 to 1, deciding whether it has a trail
};

// A run of instances drawn with the same settings: one per drawn layer.
struct RenderBatch {
    Id layer;
    Id texture;  // invalid means the built-in soft dot
    BlendMode blend = BlendMode::Alpha;
    Facing facing = Facing::Camera;
    float glow = 1;
    // Toon fluid (see EmitterProgram): drawn melted together, not one by one.
    bool fluid = false;
    float fluidErode = 0.5f, fluidHoles = 0.4f, fluidRim = 0.6f, fluidWobble = 0.3f;
    float fluidCore[3] = {1, 0.92f, 0.45f}, fluidBody[3] = {1, 0.33f, 0.04f};
    float fluidSmoke[3] = {0.07f, 0.025f, 0.018f}, fluidRimColor[3] = {1, 0.5f, 0.08f};
    // Lit as if it had volume (see EmitterProgram); 0 is flat colour.
    float lighting = 0;
    float lightAngle = 125;
    float lightColor[3] = {1, 1, 1};
    float shadowSide = 0.35f;
    float rimLight = 0.25f;
    float underLight = 0;
    float underColor[3] = {1, 0.2f, 0.02f};
    SpriteShape shape = SpriteShape::Soft;
    bool alongMotion = false;  // point each particle the way it is moving
    float stretch = 0;         // seconds of travel drawn as a streak
    // Degrees the sprite leans back from facing the viewer, as if it lay on
    // the ground and were seen from an angle. It still turns in its own
    // plane, so a spinning ring stays a level oval. Flat effects only.
    float tilt = 0;
    int columns = 1, rows = 1; // the texture's sprite-sheet grid
    bool dissolves = false;    // its particles are eaten away toward the end of their lives
    float dissolveEdge = 0;    // how brightly the eaten edge glows, 0 to 1
    float dissolveSoft = 0;    // how soft the eaten edge is, 0 (torn) to 1 (smoke)

    // Trails. The path a particle took is worked out backwards from where
    // it is, by undoing the simulation's own steps, so it needs no memory.
    float trail = 0;           // seconds of path drawn as a ribbon; 0 for none
    float trailWidth = 0;      // a share of the particle's size
    float trailRatio = 1;      // the share of particles that have one
    float trailTaper = 0;      // width at the far end, a share of the start
    bool trailFade = true;
    float gravityX = 0, gravityY = 0, gravityZ = 0;
    float drag = 0;
    float step = 0;            // the simulation step, seconds
    // The field of swirls that carried the particles (see det::turbulence),
    // so that a trail can follow the winding path and a streak can point
    // the way its particle is really going. 0 speed means none.
    float turbulence = 0;
    float turbulencePerUnit = 1;
    float turbulenceChange = 0;
    std::uint64_t turbulenceKey = 0;

    // The animation principles (see EmitterProgram for what each means).
    bool squashStretches = false;  // its particles carry a squash and stretch
    bool eases = false;      // its particles carry an ease and a life
    float orbit = 0;         // radians per second about (centerX, centerY)
    float orbitSin = 0, orbitCos = 1;  // of one whole step's turn
    float centerX = 0, centerY = 0, centerZ = 0;
    bool ground = false;  // 3D: its flat parts lie on the ground, and Orbit turns about the upright
    float hold = 0;          // drawings per second; 0 for every step
    ShapeEdit shapeEdit;     // changes to the shape's own design
    // The step its particles are shown at: the frame's own step, or for a
    // held layer the step its current drawing was taken at.
    std::int64_t shownStep = 0;
    // The layer's program, for anything else a renderer needs to retrace a
    // particle's path (the Speed over Life curve). May be null in a frame
    // put together by hand.
    std::shared_ptr<const EmitterProgram> program;

    std::uint32_t first = 0;
    std::uint32_t count = 0;
    bool blurCopies = false;  // motion-blur copies of the next batch's particles, not particles
    // Drawn as distortion, not colour (see EmitterProgram::distortion).
    float distortion = 0;
    bool distortionLens = false;
};

// Everything needed to draw one moment of an effect. The renderer reads this
// and knows nothing about documents, layers or modules. Reuse one frame
// object across calls and no memory is allocated after the first few.
struct RenderFrame {
    std::int64_t step = 0;
    double time = 0;
    bool flat = true;
    // Motion blur: seconds the shutter is open. Each moving particle is drawn
    // smeared over this much of its travel (see addMotionBlur). 0 for none.
    float shutter = 0;
    std::vector<SpriteInstance> instances;  // oldest particle first within a batch
    std::vector<RenderBatch> batches;       // in layer stack order
};

std::uint64_t hashFrame(const RenderFrame& frame);

// Motion blur, as a camera's shutter makes it: every particle that moves far
// enough while the shutter is open is drawn as several fainter copies along
// its path, centred on where it is, so the copies together look like one
// smear. Copies go into their own batch, drawn just before the particles'
// own, and never draw trails. A held layer (drawn on twos and the like) is
// left sharp, as is a frame whose shutter is 0. Writes into `out`; reuse it
// from frame to frame and nothing is allocated once it has grown.
//
// pixelsPerUnit, when given, says how many pixels a unit is where a particle
// is drawn, so copies can be laid about a pixel and a half apart and a
// crisp shape smears smoothly. Without it they are laid by the particle's size.
void addMotionBlur(const RenderFrame& frame, RenderFrame& out,
                   const std::function<float(const SpriteInstance&)>& pixelsPerUnit = {});

// How many copies a particle is drawn as: 1 (none) when it hardly moves
// while the shutter is open, at most 31, always odd so that the middle copy
// is the particle itself. pixelsPerUnit 0 lays them by the particle's size.
int motionBlurSamples(const SpriteInstance& p, float shutter, float pixelsPerUnit = 0.0f);

struct EmitterStats {
    Id layer;
    std::uint32_t alive = 0;
    std::uint32_t capacity = 0;
    std::uint64_t dropped = 0;  // particles not created because the layer was full
};

// Read-only view of one layer's live particles, oldest first. Valid until
// the simulation is next changed. For tests and debug views.
struct ParticleView {
    std::uint32_t count = 0;
    const float* x = nullptr;
    const float* y = nullptr;
    const float* z = nullptr;
    const float* vx = nullptr;
    const float* vy = nullptr;
    const float* vz = nullptr;
    const float* age = nullptr;       // seconds since birth
    const float* lifetime = nullptr;  // seconds
    const float* size = nullptr;      // before any over-lifetime curve
    const float* rotation = nullptr;  // degrees
};

// ----------------------------------------------------------- simulation

class Simulation {
public:
    explicit Simulation(std::shared_ptr<const Program> program);
    ~Simulation();

    Simulation(Simulation&&) noexcept;
    Simulation& operator=(Simulation&&) noexcept;

    const Program& program() const { return *program_; }

    // Swaps in an edited program without losing the current moment. Layers
    // whose EmitterProgram object is unchanged keep their particles. Changed
    // layers restart and catch up to the current step, so what is on screen
    // is always exactly what the new settings produce at this time.
    void setProgram(std::shared_ptr<const Program> program);

    // How many steps have been simulated. The state is the effect at time
    // step() * program().step seconds.
    std::int64_t step() const { return step_; }
    double time() const { return static_cast<double>(step_) * program_->step; }

    void advance();                 // one step forward
    void seek(std::int64_t step);   // any step, forward or back
    void reset() { seek(0); }

    std::uint32_t aliveCount() const;
    std::vector<EmitterStats> stats() const;
    std::size_t emitterCount() const;
    ParticleView particles(std::size_t emitter) const;

    // Fills a frame for the renderer. Size, colour and opacity over lifetime
    // are worked out here, only when a frame is actually wanted.
    void extract(RenderFrame& frame) const;

    // A fingerprint of the complete state. Equal fingerprints mean equal
    // particles, to the last bit.
    std::uint64_t stateHash() const;

    // A copy of the complete state, for a checkpoint cache.
    class Snapshot;
    Snapshot snapshot() const;
    void restore(const Snapshot& snapshot);

private:
    struct Emitter;

    std::shared_ptr<const Program> program_;
    std::vector<Emitter> emitters_;
    std::int64_t step_ = 0;
};

class Simulation::Snapshot {
public:
    Snapshot();
    ~Snapshot();
    Snapshot(const Snapshot&);
    Snapshot& operator=(const Snapshot&);
    Snapshot(Snapshot&&) noexcept;
    Snapshot& operator=(Snapshot&&) noexcept;

    std::int64_t step() const { return step_; }

private:
    friend class Simulation;
    std::shared_ptr<const Program> program_;
    std::shared_ptr<const std::vector<Simulation::Emitter>> emitters_;
    std::int64_t step_ = 0;
};

}  // namespace vfx
