#include "PreviewItems.h"

#include "UserLibraryPath.h"
#include "vfx/editor/UserLibrary.h"

#include <algorithm>
#include <cmath>
#include <string>

#include <QImage>
#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <QSGTexture>

#include "SpriteNode.h"
#include "vfx/Id.h"
#include "vfx/editor/Fluid.h"
#include "vfx/Metadata.h"
#include "vfx/Program.h"
#include "vfx/editor/Session.h"
#include "vfx/editor/ShapeLibrary.h"

// ---------------------------------------------------------- PresetPreview

PresetPreview::PresetPreview(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
    setClip(true);
}

PresetPreview::~PresetPreview() = default;

void PresetPreview::setPreset(const QString& id) {
    if (id == preset_) {
        return;
    }
    preset_ = id;
    simulation_.reset();
    frame_ = vfx::RenderFrame{};

    const std::string key = id.toStdString();
    if (id.startsWith(QStringLiteral("user:"))) {
        // One of the artist's own effects: its card has the camera and the moment.
        const std::string entry = key.substr(5);
        auto card = vfx::editor::userEffectInfo(userLibraryRoot(), entry);
        auto loaded = vfx::editor::loadUserEffect(userLibraryRoot(), entry);
        if (card && loaded) {
            info_ = vfx::editor::PresetInfo{};
            info_.viewX = card.value().viewX;
            info_.viewY = card.value().viewY;
            info_.viewHeight = card.value().viewHeight;
            info_.previewTime = card.value().previewTime;
            simulation_ = std::make_unique<vfx::Simulation>(vfx::compileEffect(loaded.value()));
            duration_ = loaded.value().duration;
            time_ = info_.previewTime;
            simulation_->seek(static_cast<std::int64_t>(time_ / vfx::kSimulationStep));
            simulation_->extract(frame_);
        }
    } else if (const vfx::editor::PresetInfo* info = vfx::editor::findPreset(key)) {
        info_ = *info;
        // Fixed IDs: every showing of a preview looks the same.
        vfx::IdGenerator ids(2026);
        const vfx::IdSource newId = [&ids]() { return ids.next(); };
        auto made = vfx::editor::makePreset(key, newId);
        if (made) {
            simulation_ = std::make_unique<vfx::Simulation>(vfx::compileEffect(made.value()));
            duration_ = made.value().duration;
            // Start at a moment where the effect looks like itself, so a
            // card is never empty when the library opens.
            time_ = info_.previewTime;
            simulation_->seek(static_cast<std::int64_t>(time_ / vfx::kSimulationStep));
            simulation_->extract(frame_);
        }
    }
    emit presetChanged();
    update();
}

void PresetPreview::advance(double seconds) {
    if (!simulation_ || !std::isfinite(seconds) || seconds <= 0.0) {
        return;
    }
    // A quick burst (a hit, a flash) is over before the eye finds it: each
    // time round, its card stops on the moment it looks most like itself
    // for a while before it plays again.
    if (hold_ > 0.0) {
        hold_ -= seconds;
        if (hold_ <= 0.0) {
            time_ = 0.0;
            simulation_->seek(0);
        }
        return;
    }
    const bool quick = duration_ > 0.0 && duration_ <= 1.2;
    if (quick && time_ + seconds >= duration_) {
        time_ = info_.previewTime;
        simulation_->seek(static_cast<std::int64_t>(time_ / vfx::kSimulationStep));
        simulation_->extract(frame_);
        hold_ = 0.8;
        update();
        return;
    }
    time_ += seconds < 0.1 ? seconds : 0.1;
    const auto target = static_cast<std::int64_t>(time_ / vfx::kSimulationStep);
    const std::int64_t behind = target - simulation_->step();
    if (behind > 0 && behind <= 12) {
        for (std::int64_t i = 0; i < behind; ++i) {
            simulation_->advance();
        }
    } else if (behind != 0) {
        simulation_->seek(target);
    }
    simulation_->extract(frame_);

    // A short burst is over in half a second and then waits out the rest of
    // its loop. In the gallery that would leave the card empty most of the
    // time, so here it starts again soon after it has gone quiet.
    if (frame_.instances.empty()) {
        quiet_ += seconds;
        if (quiet_ > 0.35) {
            quiet_ = 0.0;
            time_ = 0.0;
            simulation_->seek(0);
        }
    } else {
        quiet_ = 0.0;
    }
    update();
}

namespace {

// A card: its particles, and over them any toon fluid, coloured on the
// processor at the card's size (as vfx/editor/Fluid.h does for frames).
struct CardNode : QSGNode {
    QSGNode* sprites = nullptr;
    QSGSimpleTextureNode* fluid = nullptr;
    std::unique_ptr<QSGTexture> fluidTexture;
};

}  // namespace

QSGNode* PresetPreview::updatePaintNode(QSGNode* old, UpdatePaintNodeData*) {
    auto* root = static_cast<CardNode*>(old);
    if (!root) {
        root = new CardNode;
    }
    mesh_.vertices.clear();
    mesh_.indices.clear();
    mesh_.drawn = 0;
    vfx::editor::View view;
    const bool drawn = simulation_ && width() > 0 && height() > 0;
    if (drawn) {
        view.width = static_cast<float>(width());
        view.height = static_cast<float>(height());
        view.centerX = info_.viewX;
        view.centerY = info_.viewY;
        view.unitsHigh = info_.viewHeight;
        // A 3D preset is seen by the camera the viewport starts with.
        view.targetX = info_.viewX;
        view.targetY = info_.viewY;
        view.distance = info_.viewHeight * 1.45f;
        if (info_.viewPitch > 0.0f) {
            view.pitch = info_.viewPitch;
        }
        vfx::editor::buildSpriteMesh(frame_, view, mesh_);
    }
    // A card is small: shapes from the library are drawn from small pictures.
    QSGNode* sprites = updateSpriteNode(root->sprites, mesh_, nullptr, window(), 128, size());
    if (sprites != root->sprites) {
        if (root->sprites) {
            root->removeChildNode(root->sprites);
            delete root->sprites;
        }
        root->sprites = sprites;
        if (sprites) {
            root->prependChildNode(sprites);
        }
    }

    const bool fluid = drawn && vfx::editor::hasFluid(frame_);
    if (fluid && window()) {
        vfx::editor::SpriteMesh field;
        vfx::editor::buildSpriteMesh(frame_, view, field, nullptr, vfx::editor::SpritePass::FluidField);
        const int w = static_cast<int>(std::lround(width())), h = static_cast<int>(std::lround(height()));
        vfx::editor::Picture picture;
        picture.width = w;
        picture.height = h;
        picture.rgba.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u, 0);
        if (field.fluid.on) {
            vfx::editor::composeFluid(picture, vfx::editor::drawFluidField(field, w, h), field.fluid);
        }
        const QImage pixels(picture.rgba.data(), w, h, w * 4, QImage::Format_RGBA8888);
        QSGTexture* texture = window()->createTextureFromImage(
            pixels.convertToFormat(QImage::Format_RGBA8888_Premultiplied), QQuickWindow::TextureHasAlphaChannel);
        if (texture) {
            if (!root->fluid) {
                root->fluid = new QSGSimpleTextureNode;
                root->appendChildNode(root->fluid);
            }
            texture->setFiltering(QSGTexture::Linear);
            root->fluid->setTexture(texture);
            root->fluid->setRect(QRectF(0, 0, width(), height()));
            root->fluidTexture.reset(texture);  // the old one goes now that nothing uses it
        }
    } else if (root->fluid) {
        root->removeChildNode(root->fluid);
        delete root->fluid;
        root->fluid = nullptr;
        root->fluidTexture.reset();
    }
    return root;
}

// -------------------------------------------------------------- ShapeIcon

ShapeIcon::ShapeIcon(QQuickItem* parent) : QQuickItem(parent) { setFlag(ItemHasContents, true); }

void ShapeIcon::setShape(const QString& name) {
    if (name == shape_) {
        return;
    }
    shape_ = name;
    emit changed();
    update();
}

void ShapeIcon::setColor(const QColor& color) {
    if (color == color_) {
        return;
    }
    color_ = color;
    emit changed();
    update();
}

void ShapeIcon::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        update();
    }
}

QSGNode* ShapeIcon::updatePaintNode(QSGNode* old, UpdatePaintNodeData*) {
    mesh_.vertices.clear();
    mesh_.indices.clear();
    mesh_.drawn = 0;
    if (width() > 0 && height() > 0) {
        // The shape's number is its place in the property's list of options.
        const int number = std::max(0, vfx::editor::shapeNumber(shape_.toStdString()));

        vfx::RenderFrame frame;
        frame.flat = true;
        vfx::SpriteInstance particle;
        particle.size = 2.0f;
        particle.r = static_cast<float>(vfx::editor::srgbToLinear(static_cast<double>(color_.redF())));
        particle.g = static_cast<float>(vfx::editor::srgbToLinear(static_cast<double>(color_.greenF())));
        particle.b = static_cast<float>(vfx::editor::srgbToLinear(static_cast<double>(color_.blueF())));
        particle.a = static_cast<float>(color_.alphaF());
        frame.instances.push_back(particle);
        vfx::RenderBatch batch;
        batch.shape = static_cast<vfx::SpriteShape>(number);
        batch.count = 1;
        frame.batches.push_back(batch);

        vfx::editor::View view;
        view.width = static_cast<float>(width());
        view.height = static_cast<float>(height());
        view.centerX = 0;
        view.centerY = 0;
        view.unitsHigh = 2.0f;
        vfx::editor::buildSpriteMesh(frame, view, mesh_);
    }
    // An icon is tiny: a shape from the library is drawn from a tiny picture.
    return updateSpriteNode(old, mesh_, nullptr, window(), 64, size());
}
