#include "Processor.h"

#include "Editor.h"

namespace {
juce::File defaultFolder() {
    if (const char* e = std::getenv("SCHMERZMEISTER_FIRMWARE")) return juce::File(juce::String(e));
    return juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile(".local/share/SCHMERZMEISTER/firmware");
}
}  // namespace

MeisterProcessor::MeisterProcessor()
    : AudioProcessor(BusesProperties().withInput("Input", juce::AudioChannelSet::stereo(), true).withOutput("Output", juce::AudioChannelSet::stereo(), true)
                                .withInput("Sidechain", juce::AudioChannelSet::stereo(), false)) {   // off until the host connects it
    juce::PropertiesFile::Options o;
    o.applicationName = "SCHMERZMEISTER"; o.filenameSuffix = "settings"; o.osxLibrarySubFolder = "Application Support"; o.folderName = "SCHMERZPUNKT/SCHMERZMEISTER";
    settings_.setStorageParameters(o);
    for (size_t i = 0; i < knobs_.size(); ++i) {
        knobs_[i] = new juce::AudioParameterFloat(juce::ParameterID{kKnobs[i].id, 1}, kKnobs[i].name, juce::NormalisableRange<float>(0.f, 1.f), kKnobs[i].initial,
            juce::AudioParameterFloatAttributes().withStringFromValueFunction([](float v, int) { return juce::String(juce::roundToInt(v * 100)) + " %"; }));
        addParameter(knobs_[i]);
    }
    for (int b = 0; b < 3; ++b) bank_[0][b] = knobs_[(size_t)kBandKnob[b]];
    static const char* bankId[2] = {"comp_", "ms_"}, *bankName[2] = {"Comp ", "M/S "}, *band[3] = {"low", "mid", "high"};
    for (int md = 1; md < 3; ++md) for (int b = 0; b < 3; ++b) {
        bank_[md][b] = new juce::AudioParameterFloat(juce::ParameterID{juce::String(bankId[md - 1]) + band[b], 1}, juce::String(bankName[md - 1]) + band[b] + " band", juce::NormalisableRange<float>(0.f, 1.f), 0.5f,
            juce::AudioParameterFloatAttributes().withStringFromValueFunction([](float v, int) { return juce::String(juce::roundToInt(v * 100)) + " %"; }));
        addParameter(bank_[md][b]);
    }
    static const char* scId[3] = {"sc_low", "sc_mid", "sc_high"}, *scName[3] = {"Sidechain low band", "Sidechain mid band", "Sidechain high band"};
    for (size_t i = 0; i < 3; ++i) {   // shown as the firmware keeps it: -100 % (ducks the most) to +100 % (boosts the most)
        sc_[i] = new juce::AudioParameterFloat(juce::ParameterID{scId[i], 1}, scName[i], juce::NormalisableRange<float>(0.f, 1.f), 0.5f,
            juce::AudioParameterFloatAttributes().withStringFromValueFunction([](float v, int) { const int p = juce::roundToInt((v * 2.f - 1.f) * 100.f); return (p > 0 ? "+" : "") + juce::String(p) + " %"; }));
        addParameter(sc_[i]);
    }
    bypass_ = new juce::AudioParameterBool(juce::ParameterID{"bypass", 1}, "Bypass", false);
    addParameter(bypass_);
    static const char* ids[3] = {"mute_low", "mute_mid", "mute_high"}, *names[3] = {"Mute low", "Mute mid", "Mute high"};
    for (size_t i = 0; i < 3; ++i) { mutes_[i] = new juce::AudioParameterBool(juce::ParameterID{ids[i], 1}, names[i], false); addParameter(mutes_[i]); }
    for (auto* p : getParameters()) p->addListener(this);
    startTimerHz(10);
}

MeisterProcessor::~MeisterProcessor() {
    stopTimer();
    for (auto* p : getParameters()) p->removeListener(this);
    if (starter_.joinable()) starter_.join();
    engine_.stop();
}

juce::File MeisterProcessor::firmware() const {
    auto* f = const_cast<juce::ApplicationProperties&>(settings_).getUserSettings();
    const auto s = f ? f->getValue("firmware") : juce::String();
    return s.isEmpty() ? juce::File() : juce::File(s);
}

void MeisterProcessor::setFirmware(const juce::File& file) {
    if (auto* f = settings_.getUserSettings()) { f->setValue("firmware", file.getFullPathName()); f->saveIfNeeded(); }
    startEngine(false);
}

// A file is used as it is; a folder yields its newest file that looks like a published image (found by content, not by name).
std::vector<uint8_t> MeisterProcessor::findImage() const {
    juce::File where = firmware(); if (where == juce::File()) where = defaultFolder();
    juce::Array<juce::File> candidates;
    if (where.isDirectory()) { for (auto& f : where.findChildFiles(juce::File::findFiles, false, "*")) if (f.getSize() > 0x10100 && f.getSize() <= (1 << 20)) candidates.add(f); }   // any name: recognised by content
    else if (where.existsAsFile()) candidates.add(where);
    std::sort(candidates.begin(), candidates.end(), [](const juce::File& a, const juce::File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
    for (auto& c : candidates) {
        juce::MemoryBlock mb;
        if (!c.loadFileAsData(mb)) continue;
        std::vector<uint8_t> bytes((const uint8_t*)mb.getData(), (const uint8_t*)mb.getData() + mb.getSize());
        if (sm::Engine::looksLikeImage(bytes)) return bytes;
    }
    return {};
}

void MeisterProcessor::startEngine(bool wait) {
    if (starter_.joinable()) starter_.join();
    failed_ = false;
    auto job = [this] {
        auto image = findImage();
        const bool ok = !image.empty() && engine_.start(image, userFlash_);
        if (!ok) failed_ = true;
        else switchDirty_ = true;                    // bring the firmware's switches in line with the parameters
    };
    if (wait) job(); else starter_ = std::thread(job);
}

void MeisterProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    const bool changed = sampleRate != rate_ || !engine_.running();
    rate_ = sampleRate; block_ = samplesPerBlock;
    engine_.prepare(sampleRate, samplesPerBlock);
    scMono_.assign((size_t)std::max(samplesPerBlock, 8192), 0.f);                 // the sidechain mixed to one channel, allocated here and not in the audio callback
    setLatencySamples(sm::Engine::latencyFor(sampleRate));
    calls_ = 0; gapAverage_ = 1e9; looksOffline_ = false;
    if (changed) { if (starter_.joinable()) starter_.join(); engine_.stop(); startEngine(isNonRealtime()); }   // an offline render waits for the boot
}

void MeisterProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    juce::ScopedNoDenormals noDenormals;
    // A host that bounces without saying it is offline calls processBlock much faster than real time: noticed from the gaps between calls.
    const auto now = std::chrono::steady_clock::now();
    if (calls_ > 0) {
        const double gap = std::chrono::duration<double>(now - lastCall_).count(), blockSeconds = buffer.getNumSamples() / rate_;
        gapAverage_ = calls_ == 1 ? gap : gapAverage_ * 0.8 + gap * 0.2;
        if (calls_ >= 4 && gapAverage_ < 0.25 * blockSeconds) looksOffline_ = true;
    }
    lastCall_ = now; if (calls_ < 1000000) ++calls_;
    if (!engine_.running() && (isNonRealtime() || looksOffline_)) for (int i = 0; i < 1500 && !engine_.running() && !failed_; ++i) juce::Thread::sleep(10);   // offline: the boot is waited for
    for (size_t k = 0; k < knobs_.size(); ++k) engine_.setKnob((int)k, knobs_[k]->get());
    for (int md = 0; md < 3; ++md) for (int b = 0; b < 3; ++b) engine_.setBank(md, b, bank_[md][b]->get());
    for (int b = 0; b < 3; ++b) engine_.setSidechainAmount(b, sc_[(size_t)b]->get());
    if (engine_.running() && switchDirty_.exchange(false)) requestSwitches();
    if (buffer.getNumChannels() < 2) return;
    float* l = buffer.getWritePointer(0); float* r = buffer.getWritePointer(1);
    // The sidechain input, if the host has connected one: to the firmware's expression / sidechain jack as one channel (a block longer than the reserve goes without).
    const float* sidechain = nullptr;
    if (auto* bus = getBus(true, 1); bus != nullptr && bus->isEnabled() && buffer.getNumSamples() <= (int)scMono_.size() && buffer.getNumChannels() >= getTotalNumInputChannels()) {
        auto side = getBusBuffer(buffer, true, 1);
        if (side.getNumChannels() > 0) {
            const float* a = side.getReadPointer(0); const float* b = side.getNumChannels() > 1 ? side.getReadPointer(1) : a;
            for (int i = 0; i < buffer.getNumSamples(); ++i) scMono_[(size_t)i] = 0.5f * (a[i] + b[i]);
            sidechain = scMono_.data();
        }
    }
    engine_.process(l, r, l, r, buffer.getNumSamples(), sidechain);
}

void MeisterProcessor::requestSwitches() {
    engine_.wantEngaged(bypass_->get() ? 0 : 1);
    for (int b = 0; b < 3; ++b) engine_.wantMuted(b, mutes_[(size_t)b]->get() ? 1 : 0);
}

void MeisterProcessor::parameterValueChanged(int index, float) {
    lastChange_ = juce::Time::getMillisecondCounter();
    if (getParameters()[index] == bypass_ || getParameters()[index] == mutes_[0] || getParameters()[index] == mutes_[1] || getParameters()[index] == mutes_[2]) switchDirty_ = true;
}

void MeisterProcessor::button(int b, bool down) {
    lastChange_ = juce::Time::getMillisecondCounter();
    engine_.setButton(b, down);
}

// After the user has used a switch on the panel (or a request has been carried out), the parameters take on what the firmware shows.
void MeisterProcessor::timerCallback() {
    if (!engine_.running()) haveSeen_ = false;
    if (!engine_.running() || juce::Time::getMillisecondCounter() - lastChange_ < 1500 || switchDirty_) return;
    // A preset recall (or anything else the firmware does by itself) changes its stored bank values: the parameters take them on, as the knobs would
    // if they could move. A bank edited from the host is left alone, since the firmware's stored value did not change.
    for (int md = 0; md < 3; ++md) for (int b = 0; b < 3; ++b) {
        const float s = engine_.stored(md, b);
        if (haveSeen_ && std::fabs(s - seenStored_[md][b]) > 0.004f && std::fabs(s - bank_[md][b]->get()) > 0.004f) bank_[md][b]->setValueNotifyingHost(s);
        seenStored_[md][b] = s;
    }
    for (int b = 0; b < 3; ++b) {   // the same for the sidechain amounts (a preset recall changes them)
        const float s = engine_.storedSidechainAmount(b);
        if (haveSeen_ && std::fabs(s - seenAmount_[b]) > 0.004f && std::fabs(s - sc_[(size_t)b]->get()) > 0.012f) sc_[(size_t)b]->setValueNotifyingHost(s);
        seenAmount_[b] = s;
    }
    haveSeen_ = true;
    const bool engaged = engine_.engaged();
    if (bypass_->get() == engaged) bypass_->setValueNotifyingHost(engaged ? 0.f : 1.f);
    for (int b = 0; b < 3; ++b) if (mutes_[(size_t)b]->get() != engine_.muted(b)) mutes_[(size_t)b]->setValueNotifyingHost(engine_.muted(b) ? 1.f : 0.f);
}

juce::String MeisterProcessor::statusText() const {
    if (failed_) return "No firmware image found: choose the folder or file with FIRMWARE";
    if (!engine_.running()) return "Starting";
    return "Running   Load " + juce::String(juce::roundToInt(engine_.cpuLoad() * 100)) + " %";
}

juce::String MeisterProcessor::latencyText() const { return "Latency " + juce::String(1000.0 * engine_.latencySamples() / rate_, 1) + " ms"; }

void MeisterProcessor::getStateInformation(juce::MemoryBlock& dest) {
    juce::ValueTree s("SCHMERZMEISTER");
    if (editorWidth_.load() > 0) s.setProperty("editorWidth", editorWidth_.load(), nullptr);
    for (auto* p : getParameters()) if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(p)) s.setProperty(withId->paramID, p->getValue(), nullptr);
    auto flash = engine_.running() ? engine_.saveFlash() : userFlash_;
    bool blank = true; for (auto v : flash) if (v != 0xFF) { blank = false; break; }
    if (!flash.empty() && !blank) s.setProperty("flash", juce::var(juce::MemoryBlock(flash.data(), flash.size())), nullptr);   // what the firmware saved (its settings)
    juce::MemoryOutputStream out(dest, false); s.writeToStream(out);
}

void MeisterProcessor::setStateInformation(const void* data, int size) {
    auto s = juce::ValueTree::readFromData(data, (size_t)size);
    if (!s.isValid()) return;
    if (s.hasProperty("editorWidth")) editorWidth_.store((int)s["editorWidth"]);
    for (auto* p : getParameters()) if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(p)) if (s.hasProperty(withId->paramID)) p->setValueNotifyingHost((float)(double)s[withId->paramID]);
    if (auto* mb = s["flash"].getBinaryData()) {
        userFlash_.assign((const uint8_t*)mb->getData(), (const uint8_t*)mb->getData() + mb->getSize());
        if (engine_.running()) { if (starter_.joinable()) starter_.join(); engine_.stop(); startEngine(false); }   // the saved settings are loaded when the firmware boots
    }
    switchDirty_ = true;
}

juce::AudioProcessorEditor* MeisterProcessor::createEditor() { return new MeisterEditor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new MeisterProcessor(); }
