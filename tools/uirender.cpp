// Renders the editor panel off screen from the manifest, with no plugin or firmware involved.
//   uirender <out dir> [reference.png]
// Writes sample.png (the manifest's sample state at 1120 x 1120, LED glow off, as the design's reference picture has none), and if a
// reference is given also compare.png (reference | render | amplified difference) and prints how far they differ; then stress.png:
// every button pressed, every LED and illuminated button on, knobs at -145, 0 and +145 degrees, LED glow on.
#include <cstdio>

#include <juce_gui_basics/juce_gui_basics.h>

#include "PanelPaint.h"

namespace {
constexpr int kPixels = 1120;

juce::Image render(const ui::Model& model) {
    ui::PanelPainter painter(ui::Assets::get());
    juce::Image image(juce::Image::ARGB, kPixels, kPixels, true);
    juce::Graphics g(image);
    g.addTransform(juce::AffineTransform::scale(kPixels / ui::kDesignSize));
    painter.paint(g, model, kPixels / ui::kDesignSize);
    return image;
}

bool save(const juce::Image& image, const juce::File& file) {
    file.deleteFile();
    if (auto stream = file.createOutputStream()) { juce::PNGImageFormat png; return png.writeImageToStream(image, *stream); }
    return false;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: uirender <out dir> [reference.png]\n"); return 2; }
    juce::ScopedJuceInitialiser_GUI init;
    const auto& assets = ui::Assets::get();
    if (!assets.ok()) { std::fprintf(stderr, "the editor resources are incomplete\n"); return 1; }
    const juce::File out(argv[1]);
    out.createDirectory();

    auto sample = ui::Model::sample(assets);
    sample.glow = false;
    const auto sampleImage = render(sample);
    save(sampleImage, out.getChildFile("sample.png"));
    std::printf("wrote sample.png (%d x %d), %d controls\n", sampleImage.getWidth(), sampleImage.getHeight(), (int)assets.controls().size());

    if (argc > 2) {
        const auto reference = juce::ImageFileFormat::loadFrom(juce::File(argv[2]));
        if (reference.isNull() || reference.getWidth() != kPixels || reference.getHeight() != kPixels) { std::fprintf(stderr, "cannot use the reference picture\n"); return 1; }
        juce::Image diff(juce::Image::RGB, kPixels, kPixels, false), both(juce::Image::RGB, kPixels * 3, kPixels, false);
        double sum = 0; long over = 0, bigger = 0;
        for (int y = 0; y < kPixels; ++y) for (int x = 0; x < kPixels; ++x) {
            const auto a = reference.getPixelAt(x, y).withAlpha(1.0f), b = sampleImage.getPixelAt(x, y).withAlpha(1.0f);
            // the render is premultiplied over transparent: composite it on the design's backdrop before comparing
            const auto backdrop = juce::Colour(0xff141416);
            const auto bc = backdrop.overlaidWith(sampleImage.getPixelAt(x, y));
            const int d = juce::jmax(std::abs((int)a.getRed() - (int)bc.getRed()), std::abs((int)a.getGreen() - (int)bc.getGreen()), std::abs((int)a.getBlue() - (int)bc.getBlue()));
            sum += d; over += d > 16; bigger += d > 64;
            diff.setPixelAt(x, y, juce::Colour((juce::uint8)juce::jmin(255, d * 4), (juce::uint8)juce::jmin(255, d * 4), (juce::uint8)juce::jmin(255, d * 4)));
            both.setPixelAt(x, y, a); both.setPixelAt(x + kPixels, y, bc); both.setPixelAt(x + 2 * kPixels, y, diff.getPixelAt(x, y));
            (void)b;
        }
        save(both, out.getChildFile("compare.png"));
        const double n = (double)kPixels * kPixels;
        std::printf("against the reference: mean difference %.2f of 255, %.2f %% of pixels differ by more than 16, %.2f %% by more than 64 (compare.png: reference | render | difference x4)\n",
                    sum / n, 100.0 * over / n, 100.0 * bigger / n);
    }

    auto stress = ui::Model::sample(assets);
    int knob = 0;
    static const float angles[3] = {-145.f, 0.f, 145.f};
    for (size_t i = 0; i < assets.controls().size(); ++i) {
        const auto& c = assets.controls()[i];
        if (c.type == ui::Type::knob) stress.value[i] = angles[knob++ % 3];
        else if (c.type == ui::Type::led) stress.value[i] = 1.f;
        else { stress.value[i] = 1.f; stress.lit[i] = c.frames >= 4 ? 1.f : 0.f; }   // pressed, and lit where the button can be
    }
    save(render(stress), out.getChildFile("stress.png"));
    std::printf("wrote stress.png\n");
    return 0;
}
