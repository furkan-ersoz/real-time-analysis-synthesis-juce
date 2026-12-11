#include "PluginProcessor.h"
#include "PluginEditor.h"
#if JUCE_MAC
 #include <mach/mach.h>
#elif JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <psapi.h>
 #pragma comment (lib, "psapi.lib")
#endif

// Resident memory of this process in MB, or -1 when unavailable.
static double residentMB()
{
   #if JUCE_MAC
    mach_task_basic_info info {};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info (mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t) &info, &count) != KERN_SUCCESS) return -1;
    return (double) info.resident_size / (1024.0 * 1024.0);
   #elif JUCE_WINDOWS
    PROCESS_MEMORY_COUNTERS pmc {};
    if (! GetProcessMemoryInfo (GetCurrentProcess(), &pmc, sizeof (pmc))) return -1;
    return (double) pmc.WorkingSetSize / (1024.0 * 1024.0);
   #else
    return -1;
   #endif
}

static const char* kModelLabels[] = { "STFT", "Sine", "Harmonic", "Stochastic", "SPR", "SPS", "HPR", "HPS" };

//==============================================================================
AudioPluginAudioProcessorEditor::AudioPluginAudioProcessorEditor (AudioPluginAudioProcessor& p)
    : AudioProcessorEditor (&p), proc (p), paramPanel (p), mixPanel (p.getPlayer(), p.getMix())
{
    const auto ids = sms::modelIds();
    for (size_t i = 0; i < ids.size(); ++i)
    {
        auto* b = modelTabs.add (new juce::TextButton (kModelLabels[i]));
        b->setRadioGroupId (1001);
        b->setClickingTogglesState (true);
        b->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff3d6fb6));
        const std::string id = ids[i];
        const bool impl = sms::isModelImplemented (id);
        b->setEnabled (impl);
        b->setTooltip (impl ? juce::String() : juce::String ("coming soon"));
        b->onClick = [this, id] { proc.setModel (id); };
        addAndMakeVisible (b);
    }
    fileLabel.setColour (juce::Label::textColourId, juce::Colours::white);
    fileLabel.setColour (juce::Label::backgroundColourId, juce::Colour (0xff2a2a34));
    fileLabel.setTooltip ("Drop a WAV/AIFF/FLAC file anywhere on the window. Stereo files are mixed to mono (sms-tools requires mono).");
    addAndMakeVisible (fileLabel);
    browseButton.onClick = [this] {
        chooser = std::make_unique<juce::FileChooser> ("Open sound", juce::File(), "*.wav;*.aif;*.aiff;*.flac");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc) {
                                  if (fc.getResult().existsAsFile()) proc.loadFile (fc.getResult());
                              });
    };
    addAndMakeVisible (browseButton);
    exampleButton.setTooltip ("Load the sms-tools default sound of this model");
    exampleButton.onClick = [this] { proc.loadExample (proc.defaultSoundFor (proc.getModelId())); };
    addAndMakeVisible (exampleButton);
    resetParamsButton.setTooltip ("Reset all parameters of this model to the sms-tools defaults (mix, file and MIDI are kept)");
    resetParamsButton.onClick = [this] { proc.resetModelParams(); };
    addAndMakeVisible (resetParamsButton);
    midiButton.setTooltip ("MIDI Learn: MiniLab knob/fader profile, clear mappings. Right-click any control to learn it.");
    midiButton.onClick = [this] { showMidiMenu(); };
    addAndMakeVisible (midiButton);
    backendBox.addItem ("smsPort", 1);
    backendBox.addItem ("Essentia", 2);
    backendBox.setSelectedId (1, juce::dontSendNotification);
    backendBox.setTooltip ("Analysis backend: smsPort = our 1:1 C++ port of sms-tools (reference). "
                           "Essentia = Essentia's own SprModel/SpsModel algorithms (Sine/SPR/SPS only), for comparison.");
    backendBox.onChange = [this] { proc.setBackend (backendBox.getSelectedId() == 2 ? "essentia" : "smsPort"); };
    addAndMakeVisible (backendBox);

    // display controls (display tier: redraw only)
    bgBox.onChange = [this] { updateDisplaySettings(); };
    bgBox.setTooltip ("Spectrogram background");
    addAndMakeVisible (bgBox);
    for (auto f : { 1000, 2000, 5000, 10000, 15000, 22050 }) maxFreqBox.addItem (juce::String (f) + " Hz", f);
    maxFreqBox.setSelectedId (5000, juce::dontSendNotification);
    maxFreqBox.setTooltip ("Max displayed frequency (capped at fs/2)");
    maxFreqBox.onChange = [this] { updateDisplaySettings(); };
    addAndMakeVisible (maxFreqBox);
    cmapBox.addItemList ({ "viridis", "magma", "inferno", "gray" }, 1);
    cmapBox.setSelectedId (1, juce::dontSendNotification);
    cmapBox.onChange = [this] { updateDisplaySettings(); };
    addAndMakeVisible (cmapBox);
    dbMin.setRange (-200.0, -20.0, 1.0);
    dbMin.setValue (-120.0, juce::dontSendNotification);
    dbMin.setTextValueSuffix (" dB");
    dbMin.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 18);
    dbMin.setTooltip ("Fixed dB range: lower limit (upper limit 0 dB)");
    dbMin.onValueChange = [this] { updateDisplaySettings(); };
    addAndMakeVisible (dbMin);
    dbLabel.setFont (juce::FontOptions (12.0f));
    dbLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (dbLabel);
    autoDb.setTooltip ("auto (sms-tools behaviour): colour scale follows the data; off by default for comparability");
    for (auto* t : { &autoDb, &whiteTracks, &sweepToggle }) { t->onClick = [this] { updateDisplaySettings(); }; addAndMakeVisible (t); }
    sweepToggle.setToggleState (true, juce::dontSendNotification);
    captureButton.setTooltip ("Open a copy of the current spectrogram and resynthesis in a separate window (for side-by-side comparison)");
    captureButton.onClick = [this] { openCapture(); };
    addAndMakeVisible (captureButton);

    paramViewport.setViewedComponent (&paramPanel, false);
    paramViewport.setScrollBarsShown (true, false);
    addAndMakeVisible (paramViewport);
    paramPanel.onContextMenu = [this] (const std::string& id, juce::Component& c) { showLearnMenu (id, c); };
    mixPanel.onContextMenu = [this] (const std::string& id, juce::Component& c) { showLearnMenu (id, c); };
    addAndMakeVisible (waveLane);
    addAndMakeVisible (specView);
    addAndMakeVisible (mixPanel);
    statusLabel.setFont (juce::FontOptions (12.0f));
    statusLabel.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    statusLabel.setColour (juce::Label::backgroundColourId, juce::Colour (0xff121218));
    addAndMakeVisible (statusLabel);
    auto seek = [this] (double s) { proc.getPlayer().seekSeconds (s); };
    specView.onSeek = seek;
    waveLane.onSeek = seek;

    setResizable (true, true);
    setResizeLimits (1100, 700, 3000, 2000);
    setSize (1280, 820);

    proc.addChangeListener (this);
    syncFromProcessor (false);
    startTimerHz (60);

    // Standalone self-check: `RTAnalSynth --snapshot <dir>` renders every model and writes PNGs
    if (proc.wrapperType == juce::AudioProcessor::wrapperType_Standalone)
    {
        auto args = juce::JUCEApplicationBase::getCommandLineParameterArray();
        const int i = args.indexOf ("--snapshot");
        if (i >= 0 && i + 1 < args.size())
        {
            const juce::File dir (args[i + 1]);
            juce::Timer::callAfterDelay (500, [this, dir] {
                runSnapshots (dir);
                juce::JUCEApplicationBase::quit();
            });
        }
        const int k = args.indexOf ("--selftest");
        if (k >= 0 && k + 1 < args.size())
        {
            const juce::File log (args[k + 1]);
            juce::Timer::callAfterDelay (300, [this, log] { runSelfTest (log); });
        }
        const int st = args.indexOf ("--stress");
        if (st >= 0 && st + 2 < args.size())
        {
            const juce::File log (args[st + 1]);
            const int secs = args[st + 2].getIntValue();
            juce::Timer::callAfterDelay (300, [this, log, secs] { runStress (log, secs); });
        }
    }
}

AudioPluginAudioProcessorEditor::~AudioPluginAudioProcessorEditor()
{
    proc.removeChangeListener (this);
}

//==============================================================================
void AudioPluginAudioProcessorEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    syncFromProcessor (true);
}

void AudioPluginAudioProcessorEditor::syncFromProcessor (bool animate)
{
    // tabs
    const auto ids = sms::modelIds();
    for (size_t i = 0; i < ids.size(); ++i)
        modelTabs[(int) i]->setToggleState (ids[i] == proc.getModelId(), juce::dontSendNotification);
    const auto& a = proc.getAudio();
    juce::String fl = "  " + a.name;
    if (a.x) fl << "   (" << juce::String (a.fs / 1000.0, 1) << " kHz, " << juce::String (a.x->size() / a.fs, 2) << " s"
                << (a.channels > 1 ? ", stereo -> mono" : "") << (a.truncated ? ", truncated to 30 s" : "") << ")";
    fileLabel.setText (fl, juce::dontSendNotification);
    backendBox.setItemEnabled (2, AudioPluginAudioProcessor::essentiaAvailable()
                                      && AudioPluginAudioProcessor::backendSupports ("essentia", proc.getModelId()));
    backendBox.setSelectedId (proc.getBackend() == "essentia" ? 2 : 1, juce::dontSendNotification);
    const auto def = proc.defaultSoundFor (proc.getModelId());
    exampleButton.setButtonText ("Load example (" + juce::String (def) + ")");
    exampleButton.setEnabled (a.name != juce::String (def));
    resetParamsButton.setEnabled (! proc.modelParamsAreDefault());

    if (shownModel != proc.getModelId())
    {
        shownModel = proc.getModelId();
        // sms-tools plot ranges: 10 kHz for Stochastic/SPS, 15 kHz for HPS, 5 kHz otherwise
        const int mf = (shownModel == "stochastic" || shownModel == "sps") ? 10000 : shownModel == "hps" ? 15000 : 5000;
        maxFreqBox.setSelectedId (mf, juce::dontSendNotification);
        updateDisplaySettings();
        paramPanel.rebuild();
        if (auto m = sms::createModel (shownModel)) mixPanel.setComponents (m->components());
        resized();
    }
    else paramPanel.refresh();
    {
        const auto& lt = proc.getMidiMap().learningTarget();
        paramPanel.setLearnHighlight (lt.rfind ("param:", 0) == 0 ? lt.substr (6) : std::string());
    }

    // new result -> swap image (with sweep), waveforms, background list
    if (auto* rr = proc.getReady(); rr && proc.getResultSerial() != shownSerial && rr->result)
    {
        shownSerial = proc.getResultSerial();
        const auto& r = *rr->result;
        const auto cur = proc.getDisplaySettings();
        juce::Image img = rr->image;
        if (rr->imageSettings != cur) img = proc.rebuildImage (cur); // settings changed while rendering
        specView.setImage (img, r.numSamples / r.fs, effectiveMaxFreq (r, cur), animate, proc.getPlayer().positionSeconds());
        // background choices of this result
        // keep the user's background choice within a model; the model default after a switch
        const auto prev = (bgModel == r.modelId) ? bgBox.getText() : juce::String();
        bgModel = r.modelId;
        bgBox.clear (juce::dontSendNotification);
        int id = 1, sel = 0;
        for (auto& [name, sp] : r.spectrograms)
        {
            bgBox.addItem (name, id);
            if (name == prev.toStdString() || (prev.isEmpty() && name == r.defaultBackground)) sel = id;
            if (sel == 0 && name == r.defaultBackground) sel = id;
            ++id;
        }
        bgBox.setSelectedId (sel, juce::dontSendNotification);
        std::vector<float> inF;
        if (a.x) { inF.resize (a.x->size()); for (size_t i = 0; i < inF.size(); ++i) inF[i] = (float) (*a.x)[i]; }
        auto it = r.components.find (sms::Component::output);
        waveLane.setData (&inF, it != r.components.end() ? it->second.get() : nullptr, r.numSamples / r.fs);
    }

    juce::String st;
    if (proc.getError().isNotEmpty()) st << "ERROR: " << proc.getError() << "   ";
    if (proc.getBackend() == "essentia" && ! AudioPluginAudioProcessor::backendSupports ("essentia", proc.getModelId()))
        st << "[Essentia has no " << juce::String (proc.getModelId()) << " model: smsPort used]  ";
    if (proc.isRendering()) st << "[rendering...]  ";
    if (proc.getMidiActivity().isNotEmpty()) st << proc.getMidiActivity() << "   ";
    st << proc.getStatus();
    for (auto& w : proc.currentWarnings()) st << "   | warning: " << w.message;
    if (auto r = proc.getResult())
        for (auto& w : r->warnings)
            if (w.id == "window" || w.id == "minf0") st << "   | " << w.message;
    statusLabel.setText (st, juce::dontSendNotification);
    specView.setMessage (proc.getResult() ? juce::String() : (proc.getError().isNotEmpty() ? proc.getError() : juce::String ("rendering...")));
    mixPanel.syncFromSettings();
}

void AudioPluginAudioProcessorEditor::updateDisplaySettings()
{
    auto s = proc.getDisplaySettings();
    const auto pa = specView.plotArea();
    s.width = juce::jmax (16, pa.getWidth());
    s.height = juce::jmax (16, pa.getHeight());
    s.background = bgBox.getText().toStdString();
    s.maxFreq = maxFreqBox.getSelectedId() > 0 ? maxFreqBox.getSelectedId() : 5000;
    s.colormap = cmapBox.getSelectedId() - 1;
    s.dbMin = (float) dbMin.getValue();
    s.autoDb = autoDb.getToggleState();
    s.whiteTracks = whiteTracks.getToggleState();
    specView.sweepEnabled = sweepToggle.getToggleState();
    if (s == proc.getDisplaySettings() && specView.isShowing()) return;
    proc.setDisplaySettings (s);
    if (auto r = proc.getResult())
        specView.setImage (proc.rebuildImage (s), r->numSamples / r->fs, effectiveMaxFreq (*r, s), false, 0);
}

void AudioPluginAudioProcessorEditor::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    const double dt = lastTickMs > 0 ? now - lastTickMs : 16.0;
    lastTickMs = now;
    const double pos = proc.getPlayer().positionSeconds();
    specView.setCursor (pos);
    waveLane.setCursor (pos);
    specView.advanceSweep (dt);
    specView.repaint();
    waveLane.repaint();
    mixPanel.updateMeter();
    if (resizeRebuildCountdown > 0 && --resizeRebuildCountdown == 0) updateDisplaySettings();
}

// Right-click on a control: MIDI Learn menu (absolute / relative encoder modes)
void AudioPluginAudioProcessorEditor::showLearnMenu (const std::string& id, juce::Component& src)
{
    const std::string target = id.rfind ("mix.", 0) == 0 ? id : "param:" + id;
    juce::PopupMenu m;
    const auto cur = proc.midiLabelFor (target);
    m.addSectionHeader ("MIDI Learn" + (cur.isNotEmpty() ? "  (mapped: " + cur + ")" : juce::String()));
    m.addItem (1, "Learn (absolute)");
    m.addItem (2, "Learn (relative encoder 64 +/- n)");
    m.addItem (3, "Learn (relative encoder, two's complement)");
    m.addItem (4, "Forget mapping", cur.isNotEmpty());
    if (proc.getMidiMap().isLearning()) m.addItem (5, "Cancel learn");
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&src), [this, target] (int r) {
        if (r >= 1 && r <= 3) proc.startMidiLearn (target, (sms::CcMode) (r - 1));
        else if (r == 4) proc.clearMidiMapping (target);
        else if (r == 5) proc.cancelMidiLearn();
    });
}

// MiniLab profile: knobs 1-8 -> the 8 most important parameters of the active model, faders -> mix.
// CC numbers come from Learn, never assumed.
void AudioPluginAudioProcessorEditor::showMidiMenu()
{
    juce::PopupMenu knobs, faders, m;
    const auto imp = sms::importantParams (proc.getModelId());
    for (int k = 1; k <= 8; ++k)
    {
        const std::string target = "slot:" + std::to_string (k);
        juce::String name = "Knob " + juce::String (k);
        if (k <= (int) imp.size()) name << "  -> " << imp[(size_t) k - 1];
        const auto cur = proc.midiLabelFor (target);
        if (cur.isNotEmpty()) name << "  [" << cur << "]";
        knobs.addItem (100 + k, name);
    }
    const char* fnames[] = { "Sines gain", "Residual gain", "Stochastic gain", "Dry/Wet" };
    const char* ftargets[] = { "mix.gain0", "mix.gain1", "mix.gain2", "mix.dryWet" };
    for (int f = 0; f < 4; ++f)
    {
        juce::String name = "Fader " + juce::String (f + 1) + "  -> " + fnames[f];
        const auto cur = proc.midiLabelFor (ftargets[f]);
        if (cur.isNotEmpty()) name << "  [" << cur << "]";
        faders.addItem (200 + f, name);
    }
    m.addSectionHeader ("MiniLab profile (learn each control once)");
    m.addSubMenu ("Learn knob slot (relative 64 +/- n)", knobs);
    m.addSubMenu ("Learn fader (absolute)", faders);
    m.addSeparator();
    if (proc.getMidiMap().isLearning()) m.addItem (2, "Cancel learn");
    m.addItem (3, "Clear all mappings (" + juce::String ((int) proc.getMidiMap().mappings.size()) + ")", ! proc.getMidiMap().mappings.empty());
    m.addItem (4, "Tip: Standalone -> Options -> Audio/MIDI Settings selects the MIDI input", false);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&midiButton), [this] (int r) {
        static const char* ft[] = { "mix.gain0", "mix.gain1", "mix.gain2", "mix.dryWet" };
        if (r > 100 && r <= 108) proc.startMidiLearn ("slot:" + std::to_string (r - 100), sms::CcMode::Relative64);
        else if (r >= 200 && r < 204) proc.startMidiLearn (ft[r - 200], sms::CcMode::Absolute);
        else if (r == 2) proc.cancelMidiLearn();
        else if (r == 3) proc.clearAllMidiMappings();
    });
}

void AudioPluginAudioProcessorEditor::openCapture()
{
    auto win = CaptureWindow::create (proc, ++captureCount, specView.plotArea());
    if (win == nullptr) { --captureCount; return; }
    win->onClose = [safe = juce::Component::SafePointer<AudioPluginAudioProcessorEditor> (this)] (CaptureWindow* w) {
        juce::MessageManager::callAsync ([safe, w] { if (safe != nullptr) safe->captures.removeObject (w); });
    };
    // cascade the windows so several captures do not hide each other
    const auto origin = getScreenPosition() + juce::Point<int> (380 + 30 * ((captureCount - 1) % 8), 110 + 30 * ((captureCount - 1) % 8));
    win->setTopLeftPosition (origin);
    win->setVisible (true);
    captures.add (win.release());
}

//==============================================================================
void AudioPluginAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff181820));
}

void AudioPluginAudioProcessorEditor::layoutTopBar (juce::Rectangle<int> b)
{
    auto row1 = b.removeFromTop (34).reduced (6, 4);
    for (auto* t : modelTabs) t->setBounds (row1.removeFromLeft (86).reduced (1, 0));
    row1.removeFromLeft (10);
    backendBox.setBounds (row1.removeFromRight (150));
    row1.removeFromRight (6);
    midiButton.setBounds (row1.removeFromRight (70));
    row1.removeFromRight (6);
    captureButton.setBounds (row1.removeFromRight (80));
    auto row2 = b.removeFromTop (32).reduced (6, 4);
    exampleButton.setBounds (row2.removeFromRight (230));
    row2.removeFromRight (6);
    resetParamsButton.setBounds (row2.removeFromRight (110));
    row2.removeFromRight (6);
    browseButton.setBounds (row2.removeFromRight (90));
    row2.removeFromRight (6);
    fileLabel.setBounds (row2);
}

void AudioPluginAudioProcessorEditor::resized()
{
    auto b = getLocalBounds();
    layoutTopBar (b.removeFromTop (66));
    statusLabel.setBounds (b.removeFromBottom (22));
    mixPanel.setBounds (b.removeFromBottom (78));
    auto left = b.removeFromLeft (360);
    paramViewport.setBounds (left);
    paramPanel.setSize (left.getWidth() - 10, juce::jmax (left.getHeight(), paramPanel.preferredHeight()));
    auto viewBar = b.removeFromTop (30).reduced (6, 3);
    bgBox.setBounds (viewBar.removeFromLeft (120));
    viewBar.removeFromLeft (6);
    maxFreqBox.setBounds (viewBar.removeFromLeft (100));
    viewBar.removeFromLeft (6);
    cmapBox.setBounds (viewBar.removeFromLeft (90));
    viewBar.removeFromLeft (6);
    dbLabel.setBounds (viewBar.removeFromLeft (50));
    dbMin.setBounds (viewBar.removeFromLeft (190));
    viewBar.removeFromLeft (6);
    autoDb.setBounds (viewBar.removeFromLeft (80));
    whiteTracks.setBounds (viewBar.removeFromLeft (110));
    sweepToggle.setBounds (viewBar.removeFromLeft (70));
    waveLane.setBounds (b.removeFromTop (90));
    specView.setBounds (b);
    resizeRebuildCountdown = 10; // rebuild the image at the new size once resizing settles
}

bool AudioPluginAudioProcessorEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (f.endsWithIgnoreCase (".wav") || f.endsWithIgnoreCase (".aif") || f.endsWithIgnoreCase (".aiff") || f.endsWithIgnoreCase (".flac"))
            return true;
    return false;
}

void AudioPluginAudioProcessorEditor::filesDropped (const juce::StringArray& files, int, int)
{
    for (auto& f : files)
        if (isInterestedInFileDrag ({ f })) { proc.loadFile (juce::File (f)); break; }
}

//==============================================================================
void AudioPluginAudioProcessorEditor::runSnapshots (const juce::File& dir)
{
    dir.createDirectory();
    for (auto& id : sms::modelIds())
    {
        if (! sms::isModelImplemented (id)) continue;
        proc.setModel (id);
        proc.loadExample (proc.defaultSoundFor (id));
        proc.renderNowForSnapshot();
        updateDisplaySettings();
        syncFromProcessor (false);
        resized();
        updateDisplaySettings();
        syncFromProcessor (false);
        auto img = createComponentSnapshot (getLocalBounds(), true, 1.0f);
        juce::File out = dir.getChildFile ("model_" + juce::String (id) + ".png");
        out.deleteFile();
        juce::FileOutputStream fos (out);
        juce::PNGImageFormat png;
        if (fos.openedOk()) png.writeImageToStream (img, fos);
        DBG ("snapshot written: " << out.getFullPathName());
        if (id == "spr" && AudioPluginAudioProcessor::essentiaAvailable())
        {
            proc.setBackend ("essentia");
            proc.renderNowForSnapshot();
            syncFromProcessor (false);
            updateDisplaySettings();
            syncFromProcessor (false);
            auto img2 = createComponentSnapshot (getLocalBounds(), true, 1.0f);
            juce::File out2 = dir.getChildFile ("model_spr_essentia.png");
            out2.deleteFile();
            juce::FileOutputStream fos2 (out2);
            if (fos2.openedOk()) png.writeImageToStream (img2, fos2);
            proc.setBackend ("smsPort");
        }
    }
    proc.resetToDefaults(); // leave the saved Standalone state as a fresh start
}

//==============================================================================
// Asynchronous end-to-end check, driven by timers so the message loop keeps running.
struct SelfTest : public juce::Timer
{
    AudioPluginAudioProcessorEditor& ed;
    AudioPluginAudioProcessor& proc;
    juce::File log;
    juce::StringArray lines;
    int step = 0, ticks = 0, failures = 0;
    uint64_t serialAtStep = 0;
    double posAtStart = 0, hBefore = 0;

    SelfTest (AudioPluginAudioProcessorEditor& e, AudioPluginAudioProcessor& p, juce::File l) : ed (e), proc (p), log (std::move (l)) { startTimer (50); }

    void check (bool ok, const juce::String& what)
    {
        lines.add (juce::String (ok ? "PASS " : "FAIL ") + what);
        if (! ok) ++failures;
    }
    bool newResult() const { return proc.getResultSerial() > serialAtStep && ! proc.isRendering(); }
    void next() { ++step; ticks = 0; serialAtStep = proc.getResultSerial(); }

    void timerCallback() override
    {
        ++ticks;
        const bool timeout = ticks > 200; // 10 s per step
        switch (step)
        {
            case 0: // initial render of bendir.wav with Sine
                if (proc.getResultSerial() > 0 && ! proc.isRendering())
                {
                    auto r = proc.getResult();
                    check (r && r->modelId == "sine", "startup renders Sine");
                    check (proc.getAudio().name == "bendir.wav", "bendir.wav loaded automatically");
                    check (r && r->trackFreq && r->stats.maxActiveTracks > 0, "tracks present");
                    posAtStart = proc.getPlayer().positionSeconds();
                    next();
                    proc.setParam ("t", -60);
                }
                else if (timeout) { check (false, "startup render timed out"); next(); }
                break;
            case 1: // parameter change -> coalesced async render
                if (newResult())
                {
                    auto r = proc.getResult();
                    check (r && std::lround (r->params.at ("t")) == -60, "t=-60 re-rendered");
                    {
                        const double pos = proc.getPlayer().positionSeconds();
                        check (! juce::exactlyEqual (pos, posAtStart), "playback cursor advances (" + juce::String (posAtStart, 3) + " -> " + juce::String (pos, 3) + " s)");
                    }
                    next();
                    // a burst of changes inside one coalescing window -> one render with the last value
                    for (int v : { -70, -75, -85, -90 }) proc.setParam ("t", v);
                }
                else if (timeout) { check (false, "t change render timed out"); next(); }
                break;
            case 2:
                if (newResult())
                {
                    auto r = proc.getResult();
                    check (r && std::lround (r->params.at ("t")) == -90, "latest-wins after a burst");
                    next();
                    proc.setModel ("spr");
                }
                else if (timeout) { check (false, "burst render timed out"); next(); }
                break;
            case 3:
                if (newResult())
                {
                    auto r = proc.getResult();
                    check (r && r->modelId == "spr" && r->components.count (sms::Component::residual) == 1, "SPR renders residual");
                    next();
                    proc.setParam ("M", 4001); // N must follow
                }
                else if (timeout) { check (false, "SPR render timed out"); next(); }
                break;
            case 4:
                if (newResult())
                {
                    auto& v = proc.getParams();
                    check (std::lround (v.at ("M")) == 4001 && std::lround (v.at ("N")) == 4096, "N follows M (4001 -> 4096)");
                    next();
                    proc.setModel ("stft");
                    proc.loadExample ("piano.wav");
                }
                else if (timeout) { check (false, "M change render timed out"); next(); }
                break;
            case 5:
                if (newResult() && proc.getResult()->modelId == "stft")
                {
                    check (proc.getAudio().name == "piano.wav", "piano.wav loaded");
                    check (proc.getError().isEmpty(), "no error");
                    next();
                    // MIDI Learn: relative encoder on H, then two increments
                    proc.startMidiLearn ("param:H", sms::CcMode::Relative64);
                    proc.handleMidiCc (1, 74, 65); // learn
                    hBefore = proc.getParams().at ("H");
                    proc.handleMidiCc (1, 74, 65);
                    proc.handleMidiCc (1, 74, 65);
                }
                else if (timeout) { check (false, "STFT render timed out"); next(); }
                break;
            case 6:
                if (newResult())
                {
                    const double h = proc.getParams().at ("H");
                    check (h > hBefore && std::lround (proc.getResult()->params.at ("H")) == std::lround (h), "MIDI CC (relative) moves H and re-renders");
                    // state save / restore keeps parameters and MIDI mappings
                    juce::MemoryBlock mb;
                    proc.getStateInformation (mb);
                    proc.setParam ("H", 100);
                    proc.clearAllMidiMappings();
                    proc.setStateInformation (mb.getData(), (int) mb.getSize());
                    check (std::lround (proc.getParams().at ("H")) == std::lround (h), "state restores parameters");
                    check (proc.midiLabelFor ("param:H").startsWith ("CC74"), "state restores MIDI mappings");
                    next();
                    proc.setModel ("spr");
                    proc.loadExample ("bendir.wav");
                    if (AudioPluginAudioProcessor::essentiaAvailable()) proc.setBackend ("essentia");
                }
                else if (timeout) { check (false, "MIDI render timed out"); next(); }
                break;
            case 7:
                if (! AudioPluginAudioProcessor::essentiaAvailable()) { next(); break; }
                if (newResult() && proc.getResult()->modelId == "essentia:spr")
                {
                    auto r = proc.getResult();
                    check (r->components.count (sms::Component::residual) == 1 && r->stats.maxActiveTracks > 0, "Essentia backend renders SPR");
                    next();
                }
                else if (timeout) { check (false, "Essentia render timed out"); next(); }
                break;
            default:
                stopTimer();
                lines.add (failures == 0 ? "SELFTEST OK" : "SELFTEST FAILED");
                proc.resetToDefaults(); // leave the saved Standalone state as a fresh start
                log.replaceWithText (lines.joinIntoString ("\n") + "\n");
                if (auto* app = juce::JUCEApplicationBase::getInstance()) app->setApplicationReturnValue (failures == 0 ? 0 : 1);
                juce::JUCEApplicationBase::quit();
                break;
        }
    }
};

void AudioPluginAudioProcessorEditor::runSelfTest (const juce::File& log)
{
    static std::unique_ptr<SelfTest> t;
    t = std::make_unique<SelfTest> (*this, proc, log);
}

//==============================================================================
// Imitates a user turning knobs quickly: random parameter values, model/backend switches.
struct StressTest : public juce::Timer
{
    AudioPluginAudioProcessor& proc;
    juce::File log;
    int ticks = 0, total;
    juce::Random rnd { 1234 };
    juce::StringArray lines;
    double peak = 0;

    StressTest (AudioPluginAudioProcessor& p, juce::File l, int seconds) : proc (p), log (std::move (l)), total (seconds * 20) { startTimer (50); }

    void timerCallback() override
    {
        ++ticks;
        if (ticks % 60 == 0) // every 3 s: another model / backend
        {
            const auto ids = sms::modelIds();
            proc.setModel (ids[(size_t) rnd.nextInt ((int) ids.size())]);
            proc.setBackend (rnd.nextBool() ? "essentia" : "smsPort");
        }
        const auto& schema = proc.schemaFor (proc.getModelId());
        if (! schema.specs.empty())
        {
            const auto& spec = schema.specs[(size_t) rnd.nextInt ((int) schema.specs.size())];
            const auto r = sms::ConstraintSolver::dynamicRange (schema, proc.getParams(), spec, proc.constraintContext());
            proc.setParam (spec.id, sms::MidiMap::applyCc (spec, r, proc.getParams().at (spec.id), rnd.nextInt (128), sms::CcMode::Absolute));
        }
        if (ticks % 20 == 0)
        {
            const double mb = residentMB();
            peak = juce::jmax (peak, mb);
            lines.add (juce::String (ticks / 20) + " s  " + juce::String (mb, 0) + " MB  model " + juce::String (proc.getModelId()));
            log.replaceWithText (lines.joinIntoString ("\n") + "\n");
        }
        if (ticks >= total)
        {
            stopTimer();
            lines.add ("PEAK " + juce::String (peak, 0) + " MB");
            log.replaceWithText (lines.joinIntoString ("\n") + "\n");
            proc.resetToDefaults();
            juce::JUCEApplicationBase::quit();
        }
    }
};

void AudioPluginAudioProcessorEditor::runStress (const juce::File& log, int seconds)
{
    static std::unique_ptr<StressTest> t;
    t = std::make_unique<StressTest> (proc, log, seconds);
}
