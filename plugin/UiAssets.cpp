#include "UiAssets.h"

#include <BinaryData.h>

namespace ui {

void fail(const juce::String& message) {
    DBG("SCHMERZMEISTER editor resources: " << message);
    std::fprintf(stderr, "SCHMERZMEISTER editor resources: %s\n", message.toRawUTF8());
    jassertfalse;
}

namespace {

// The embedded file whose original name matches (the manifest names files with a folder, the binary data keeps the file name only).
const char* embedded(const juce::String& path, int& size) {
    const auto wanted = juce::File::createFileWithoutCheckingPath("/" + path).getFileName();
    for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
        if (wanted == BinaryData::originalFilenames[i]) return BinaryData::getNamedResource(BinaryData::namedResourceList[i], size);
    size = 0;
    return nullptr;
}

juce::Image loadImage(const juce::String& path) {
    int size = 0;
    const char* data = embedded(path, size);
    if (data == nullptr) { fail("missing file " + path); return {}; }
    auto image = juce::ImageFileFormat::loadFrom(data, (size_t)size);
    if (image.isNull()) fail("cannot decode " + path);
    return image;
}

juce::Point<float> point(const juce::var& v) { return {(float)(double)v[0], (float)(double)v[1]}; }
juce::Colour hexColour(const juce::String& s) { return juce::Colour(0xff000000u | (juce::uint32)s.trimCharactersAtStart("#").getHexValue32()); }
juce::Colour rgbColour(const juce::String& s) {
    const auto parts = juce::StringArray::fromTokens(s, ",", "");
    return parts.size() == 3 ? juce::Colour((juce::uint8)parts[0].getIntValue(), (juce::uint8)parts[1].getIntValue(), (juce::uint8)parts[2].getIntValue()) : juce::Colours::white;
}

}  // namespace

const Assets& Assets::get() { static const Assets assets; return assets; }

int Assets::indexOf(const juce::String& name) const {
    for (size_t i = 0; i < controls_.size(); ++i) if (controls_[i].name == name) return (int)i;
    return -1;
}

Assets::Assets() {
    int size = 0;
    const char* text = embedded("manifest.json", size);
    if (text == nullptr) { fail("missing file manifest.json"); ok_ = false; return; }
    const auto root = juce::JSON::parse(juce::String::fromUTF8(text, size));
    if (!root.isObject()) { fail("manifest.json is not valid JSON"); ok_ = false; return; }
    if ((int)(double)root["editor"][0] != (int)kDesignSize || (int)(double)root["editor"][1] != (int)kDesignSize) fail("the manifest's editor size is not 560 x 560");
    showPointers_ = root.getProperty("showPointers", true);

    const auto g = root["ledGlow"];
    glow_.alpha = (float)(double)g["alpha"]; glow_.solidRadius = (float)(double)g["solidRadius"]; glow_.fadeRadius = (float)(double)g["fadeRadius"];
    juce::StringArray colourNames;
    if (auto* colours = g["colours"].getDynamicObject())
        for (auto& p : colours->getProperties()) { colourNames.add(p.name.toString()); glow_.colours.push_back(rgbColour(p.value.toString())); }
    if (glow_.fadeRadius <= glow_.solidRadius || colourNames.isEmpty()) fail("the manifest's ledGlow is incomplete");

    enclosure_ = loadImage(root["enclosure"]["file"].toString());
    {
        int n = 0;
        const char* svg = embedded(root["print"]["file"].toString(), n);
        if (svg != nullptr) printSvg_ = juce::Drawable::createFromImageData(svg, (size_t)n);
        printPng_ = loadImage(root["print"]["png"].toString());
        if (printSvg_ == nullptr && printPng_.isNull()) fail("no panel print");
    }

    juce::StringArray sheetFiles;
    const auto* list = root["controls"].getArray();
    if (list == nullptr || list->isEmpty()) { fail("the manifest has no controls"); ok_ = false; return; }
    for (const auto& c : *list) {
        Control k;
        k.name = c["name"].toString(); k.label = c["label"].toString();
        const auto type = c["type"].toString();
        k.type = type == "knob" ? Type::knob : type == "footswitch" ? Type::footswitch : type == "led" ? Type::led : Type::button;
        const auto file = c["sheet"].toString();
        int sheet = sheetFiles.indexOf(file);
        if (sheet < 0) { sheet = sheetFiles.size(); sheetFiles.add(file); sheets_.push_back(loadImage(file)); }
        k.sheet = sheet; k.row = (int)(double)c["row"];
        k.centre = point(c["centre"]); k.draw = point(c["draw"]); k.cell = point(c["cell"]);
        k.cellPx = {(int)(double)c["cellPx"][0], (int)(double)c["cellPx"][1]};
        k.pointer = c["pointer"]; k.hitRadius = (float)(double)c["hitRadius"];
        k.frames = c["frames"].size(); k.defaultFrame = (int)(double)c["defaultFrame"];
        if (k.type == Type::knob) {
            const auto p = c["pointerGeometry"];
            k.pivot = point(p["centre"]); k.innerRadius = (float)(double)p["innerRadius"]; k.outerRadius = (float)(double)p["outerRadius"];
            k.pointerWidth = (float)(double)p["width"]; k.pointerColour = hexColour(p["colour"].toString());
            k.angleMin = (float)(double)c["angleRange"][0]; k.angleMax = (float)(double)c["angleRange"][1]; k.defaultAngle = (float)(double)c["defaultAngle"];
        }
        if (k.type == Type::led) {
            k.ledColour = colourNames.indexOf(c["colour"].toString());
            if (k.ledColour < 0) fail("LED " + k.name + " has no glow colour");
        }
        // Every frame must lie inside its sheet.
        if (!sheets_[(size_t)sheet].isNull()) {
            const auto& image = sheets_[(size_t)sheet];
            if ((k.frames) * k.cellPx.x > image.getWidth() || (k.row + 1) * k.cellPx.y > image.getHeight()) fail("control " + k.name + " has a frame outside " + file);
        }
        if (k.frames < 1) fail("control " + k.name + " has no frames");
        controls_.push_back(k);
    }
    for (const auto& s : sheets_) if (s.isNull()) ok_ = false;
}

}  // namespace ui
