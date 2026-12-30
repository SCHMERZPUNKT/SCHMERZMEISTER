#include "PanelPaint.h"

#include <algorithm>

namespace ui {

Model Model::sample(const Assets& assets) {
    Model m;
    for (const auto& c : assets.controls()) {
        const bool illuminated = c.frames >= 4 && (c.type == Type::button || c.type == Type::footswitch);   // frames: released_off, pressed_off, released_on, pressed_on
        m.value.push_back(c.type == Type::knob ? c.defaultAngle : illuminated ? (float)(c.defaultFrame & 1) : (float)c.defaultFrame);
        m.lit.push_back(illuminated ? (float)((c.defaultFrame >> 1) & 1) : 0.f);
    }
    m.showPointers = assets.showPointers();
    return m;
}

void PanelPainter::rebuild(int pixels) {
    cachedPixels_ = pixels;
    const auto quality = juce::Graphics::highResamplingQuality;
    enclosure_ = assets_.enclosure().isNull() ? juce::Image() : assets_.enclosure().rescaled(pixels, pixels, quality);
    print_ = juce::Image();
    if (auto* svg = assets_.printSvg()) {
        print_ = juce::Image(juce::Image::ARGB, pixels, pixels, true);
        juce::Graphics g(print_);
        g.setImageResamplingQuality(quality);
        // The SVG's view box is the 560 x 560 panel; drawWithin would fit the drawing's content bounds instead, so scale it directly.
        svg->draw(g, 1.0f, juce::AffineTransform::scale((float)pixels / kDesignSize));
    } else if (!assets_.printPng().isNull()) {
        print_ = assets_.printPng().rescaled(pixels, pixels, quality);
    }
}

void PanelPainter::paint(juce::Graphics& g, const Model& model, double pixelScale) {
    const int pixels = juce::jmax(1, juce::roundToInt(kDesignSize * pixelScale));
    if (pixels != cachedPixels_) rebuild(pixels);
    const auto controls = assets_.controls();
    jassert(model.value.size() == controls.size() && model.lit.size() == controls.size());
    const juce::Rectangle<float> whole(0, 0, kDesignSize, kDesignSize);
    g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);

    g.fillAll(juce::Colour(0xff141416));
    if (!enclosure_.isNull()) g.drawImage(enclosure_, whole, juce::RectanglePlacement::stretchToFit);

    // The light a lit LED spills on the panel: solid out to solidRadius, fading to nothing at fadeRadius.
    if (model.glow) {
        const auto& glow = assets_.glow();
        for (size_t i = 0; i < controls.size(); ++i) {
            const auto& c = controls[i];
            if (c.type != Type::led || model.value[i] < 0.5f || c.ledColour < 0) continue;
            const auto colour = glow.colours[(size_t)c.ledColour];
            juce::ColourGradient gradient(colour.withAlpha(glow.alpha), c.centre, colour.withAlpha(0.f), c.centre.translated(glow.fadeRadius, 0), true);
            gradient.addColour(glow.solidRadius / glow.fadeRadius, colour.withAlpha(glow.alpha));
            g.setGradientFill(gradient);
            g.fillEllipse(c.centre.x - glow.fadeRadius, c.centre.y - glow.fadeRadius, glow.fadeRadius * 2, glow.fadeRadius * 2);
        }
    }

    // One sprite cell: source x = frame * cellPx.x, source y = row * cellPx.y; drawn at "draw", sized to "cell". Straight alpha, nothing added.
    const auto sprite = [&](const Control& c, int frame) {
        const int f = juce::jlimit(0, juce::jmax(0, c.frames - 1), frame);
        const auto& sheet = assets_.sheet(c.sheet);
        if (sheet.isNull()) return;
        const auto source = sheet.getClippedImage({f * c.cellPx.x, c.row * c.cellPx.y, c.cellPx.x, c.cellPx.y});
        g.drawImageTransformed(source, juce::AffineTransform::scale(c.cell.x / (float)c.cellPx.x, c.cell.y / (float)c.cellPx.y).translated(c.draw.x, c.draw.y));
    };

    std::vector<size_t> knobs;
    for (size_t i = 0; i < controls.size(); ++i) if (controls[i].type == Type::knob) knobs.push_back(i);
    std::stable_sort(knobs.begin(), knobs.end(), [&](size_t a, size_t b) { return controls[a].centre.y > controls[b].centre.y; });   // lower row first
    for (auto i : knobs) sprite(controls[i], 0);                                                                                      // the body is one static frame
    for (size_t i = 0; i < controls.size(); ++i) {
        const auto& c = controls[i];
        if (c.type != Type::button && c.type != Type::footswitch) continue;
        const int pressed = model.value[i] >= 0.5f ? 1 : 0;
        const float lit = c.frames >= 4 ? juce::jlimit(0.f, 1.f, model.lit[i]) : 0.f;
        if (lit < 0.02f) sprite(c, pressed);
        else if (lit > 0.98f) sprite(c, pressed + 2);
        else { sprite(c, pressed); g.setOpacity(lit); sprite(c, pressed + 2); g.setOpacity(1.0f); }   // half lit: the off and on frames cross-faded
    }
    for (size_t i = 0; i < controls.size(); ++i) if (controls[i].type == Type::led) sprite(controls[i], model.value[i] >= 0.5f ? 1 : 0);

    // Pointers: a bar about the pointer's own pivot, from innerRadius to outerRadius.
    if (model.showPointers) {
        for (auto i : knobs) {
            const auto& c = controls[i];
            if (!c.pointer) continue;
            juce::Path bar;
            bar.addRoundedRectangle(-c.pointerWidth / 2, -c.outerRadius, c.pointerWidth, c.outerRadius - c.innerRadius, 0.4f);
            g.setColour(c.pointerColour);
            g.fillPath(bar, juce::AffineTransform::rotation(juce::degreesToRadians(model.value[i])).translated(c.pivot.x, c.pivot.y));
        }
    }

    if (!print_.isNull()) g.drawImage(print_, whole, juce::RectanglePlacement::stretchToFit);
}

}  // namespace ui
