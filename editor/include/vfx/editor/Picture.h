// VFX Forge editor: drawing a frame into a picture without a graphics card.
//
// This is the reference renderer. It draws exactly the triangles the app
// sends to the graphics card, with the same shape formulas and the same
// blending, into plain memory. It is slow and simple on purpose. It exists
// so effects can be looked at and tested anywhere, and it is the basis for
// exporting image sequences later.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "vfx/Result.h"
#include "vfx/editor/SpriteMesh.h"

namespace vfx::editor {

struct Picture {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;  // four bytes a pixel, top row first

    const std::uint8_t* pixel(int x, int y) const {
        return &rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                      static_cast<std::size_t>(x)) * 4u];
    }
};

// A screen colour, 0 to 1, as a colour picker shows it.
struct ScreenColor {
    float r = 0.043f, g = 0.047f, b = 0.059f;  // the app's viewport background
};

// Finishing applied to the float picture before it is rounded to bytes: bloom
// (bright light bleeding softly into its surroundings, over several widths)
// and a filmic shoulder, so hot cores roll off to white instead of clipping.
// All zero by default, so existing pictures stay as they were.
struct PostFx {
    float bloom = 0.0f;      // 0 off; about 0.6 to 1.2 is a strong, premium glow
    float threshold = 0.45f; // brightness above which light starts to bleed
    float shoulder = 0.0f;   // 0 off; 1 full filmic roll-off of highlights
    bool burn = true;        // light past full burns to white (see Tonemap.h); off clips each colour
};
PostFx& postFx();  // the finishing every drawPicture* call applies

// Draws a mesh over a plain background. The mesh's coordinates are pixels.
// Pictures for layers that draw the artist's own image come from images.
Picture drawPicture(const SpriteMesh& mesh, int width, int height, ScreenColor background = {},
                    const ImageSet* images = nullptr);

// Draws a mesh over nothing: where no particle is, the picture is fully
// see-through. Colours are stored straight (not premultiplied), as PNG
// expects. Light added by glowing particles counts toward coverage by its
// brightness, so it still shows when the picture is laid over a scene.
Picture drawPictureClear(const SpriteMesh& mesh, int width, int height,
                         const ImageSet* images = nullptr);

struct ModelPicture;

// Draws a mesh over a model (see Model.h), the model laid over the
// background colour first. With hideBehind, the particles behind the model
// are hidden pixel by pixel, fading just behind its surface. The model may
// have been drawn sharper than width by height.
Picture drawPictureOver(const SpriteMesh& mesh, const ModelPicture& model, bool hideBehind, int width, int height,
                        ScreenColor background = {}, const ImageSet* images = nullptr);

// Copies one picture into another at (left, top), clipped to fit.
void paste(Picture& onto, const Picture& piece, int left, int top);

// PNG encoding. The file is valid but not compressed.
std::string encodePng(const Picture& picture);
Status writePng(const std::filesystem::path& path, const Picture& picture);

}  // namespace vfx::editor
