#include "PluginEditor.h"
#include "BinaryData.h"
#include "ui/HeaderTitle.h"
#include "ui/LicenceWindow.h"
#include "ui/Text.h"

using tx::T;

namespace
{
juce::String fmt (float v, int dec = 1) { return juce::String (v, dec).replaceCharacter ('.', ','); }

// Mandos de cada sección del Asistente (para «Ver»)
std::vector<const char*> sectionIds (const juce::String& s)
{
    if (s == "zona") return { "zone_lo", "zone_hi" };
    if (s == "deteccion") return { "selectivity", "sharpness" };
    if (s == "profundidad") return { "depth", "character" };
    if (s == "tiempos") return { "attack", "release" };
    if (s == "estereo") return { "stereo", "link" };
    if (s == "enfasis") return { "nodes" };
    if (s == "escucha") return { "delta" };
    return {};
}
}

SmoothPanel::SmoothPanel (SmoothProcessor& p)
    : proc (p), spectrum (p), assistantPanel (p), doctorHost (p), doctor (doctorHost)
{
    setLookAndFeel (&lnf);

    // Cabecera
    const char* tabNames[] = { "Proceso", "Asistente", "Analizador" };
    const char* tabIds[] = { "tab_process", "tab_assistant", "tab_analyser" };
    for (int i = 0; i < 3; ++i)
    {
        tabButtons[i].setButtonText (T (tabNames[i]));
        tabButtons[i].setComponentID (tabIds[i]);
        tabButtons[i].setClickingTogglesState (false);
        tabButtons[i].onClick = [this, i] { setTab (i); };
        addAndMakeVisible (tabButtons[i]);
    }
    presetBox.setTextWhenNothingSelected (T ("Preset…"));
    int idx = 1;
    for (auto& pr : SmoothProcessor::presets()) presetBox.addItem (T (pr.name), idx++);
    presetBox.onChange = [this]
    {
        const int i = presetBox.getSelectedId() - 1;
        if (i < 0) return;
        proc.applyPreset (i);
        helpId = {};
        helpTitle.setText (T ("Preset: ") + T (SmoothProcessor::presets()[(size_t) i].name), juce::dontSendNotification);
        helpText.setText (T (SmoothProcessor::presets()[(size_t) i].help), false);
        if (tx::kPro) presetBox.setTooltip (T (SmoothProcessor::presets()[(size_t) i].help));   // Pro: sin ayuda
    };
    presetBox.setComponentID ("presets");
    addAndMakeVisible (presetBox);
    addAndMakeVisible (aboutButton);

    licenceButton.onClick = [this]
    {
        tx::showLicenceWindow (*this, lnf, *proc.licence, proc.getName(),
                               [this] { tx::styleLicenceButton (licenceButton, *proc.licence); resized(); });
    };
    tx::styleLicenceButton (licenceButton, *proc.licence);
    licenceButton.setComponentID ("licence");
    addAndMakeVisible (licenceButton);
    addAndMakeVisible (footer);
    gainMatchBar.setComponentID ("gain_match");
    addAndMakeVisible (gainMatchBar);
    if (tx::kPro) addAndMakeVisible (abBar);

    // Vistas
    spectrum.onHelp = [this] (const juce::String& id) { showHelpFor (id); };
    spectrum.onMarkersChanged = [this] { assistantPanel.markersChanged(); };
    addAndMakeVisible (spectrum);
    assistantPanel.onReportChanged = [this] { updateGhosts(); spectrum.repaint(); };
    assistantPanel.onShowSection = [this] (const juce::String& s) { flashSection (s); };
    addChildComponent (assistantPanel);
    doctor.setComponentID ("analyser");
    addChildComponent (doctor);
    meters.setComponentID ("meters");
    addAndMakeVisible (meters);

    for (auto* id : { "selectivity", "sharpness", "depth", "attack", "release", "zone_lo", "zone_hi", "link", "mix", "output" })
        addKnob (id);
    addCombo ("character", characterBox, characterLabel);
    addCombo ("stereo", stereoBox, stereoLabel);
    addCombo ("detection", detectionBox, detectionLabel);
    deltaButton.setComponentID ("delta");
    deltaAtt = std::make_unique<ButtonAtt> (proc.state, "delta", deltaButton);
    addAndMakeVisible (deltaButton);

    // Ayuda
    helpTitle.setFont (juce::FontOptions (18.0f, juce::Font::bold));
    helpTitle.setColour (juce::Label::textColourId, txui::accent);
    addAndMakeVisible (helpTitle);
    helpText.setMultiLine (true, true);
    helpText.setReadOnly (true);
    helpText.setCaretVisible (false);
    helpText.setScrollbarsShown (true);
    helpText.setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
    helpText.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    helpText.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
    helpText.setColour (juce::TextEditor::textColourId, txui::text.withAlpha (0.92f));
    helpText.setFont (juce::FontOptions (14.0f));
    addAndMakeVisible (helpText);
    helpLive.setColour (juce::Label::textColourId, juce::Colours::white);
    helpLive.setColour (juce::Label::backgroundColourId, txui::accent.withAlpha (0.18f));
    addAndMakeVisible (helpLive);

    for (auto* c : getChildren())
        if (c != &spectrum)
            c->addMouseListener (this, true);

    addAndMakeVisible (edition);
    edition.allow ({ &footer, &licenceButton, &aboutButton, &helpText, &tabButtons[0], &tabButtons[1], &tabButtons[2], &doctor });
    edition.proOnly ({ &stereoBox, &detectionBox, knobs["link"].get() });       // en la EDU: L/R enlazado y deteccion interna
    edition.onHover = [this] (const juce::MouseEvent& e) { mouseEnter (e); };
    edition.onActivate = [this] { licenceButton.triggerClick(); };

    setSize (designWidth, designHeight);
    setTab (proc.uiTab);
    showHelpFor ("intro");
    updateGhosts();
    startTimerHz (20);
}

SmoothPanel::~SmoothPanel()
{
    setLookAndFeel (nullptr);
}

void SmoothPanel::setTab (int t)
{
    tab = juce::jlimit (0, 2, t);
    proc.uiTab = tab;
    for (int i = 0; i < 3; ++i)
        tabButtons[i].setColour (juce::TextButton::buttonColourId, i == tab ? txui::accent.withAlpha (0.55f) : juce::Colour (0xff2b3038));
    spectrum.assistantMode = tab == 1;
    assistantPanel.setVisible (tab == 1);
    doctor.setVisible (tab == 2);
    const bool body = tab != 2;
    spectrum.setVisible (body);
    for (auto& k : knobs) k.second->setVisible (body);
    for (auto& l : knobLabels) l.second->setVisible (body);
    for (juce::Component* c : { (juce::Component*) &characterBox, (juce::Component*) &stereoBox, (juce::Component*) &detectionBox,
                                (juce::Component*) &characterLabel, (juce::Component*) &stereoLabel, (juce::Component*) &detectionLabel,
                                (juce::Component*) &deltaButton, (juce::Component*) &meters,
                                (juce::Component*) &helpTitle, (juce::Component*) &helpText, (juce::Component*) &helpLive })
        c->setVisible (body);
    if (tx::kPro)   // edicion Pro: sin ayuda didactica
        for (auto* c : { (juce::Component*) &helpTitle, (juce::Component*) &helpText, (juce::Component*) &helpLive })
            c->setVisible (false);
    if (tab == 2) doctor.measure();
    updateGhosts();
    resized();
    repaint();
}

void SmoothPanel::addKnob (const char* id)
{
    auto s = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
    s->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 18);
    sliderAtts.push_back (std::make_unique<SliderAtt> (proc.state, id, *s));
    if (auto* prm = proc.state.getParameter (id))
    {
        s->setDoubleClickReturnValue (true, prm->convertFrom0to1 (prm->getDefaultValue()));
        auto l = std::make_unique<juce::Label> (id, prm->getName (40));
        l->setJustificationType (juce::Justification::centred);
        l->setFont (juce::FontOptions (12.5f));
        l->setColour (juce::Label::textColourId, txui::dim);
        l->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (*l);
        knobLabels[id] = std::move (l);
    }
    s->setComponentID (id);
    addAndMakeVisible (*s);
    knobs[id] = std::move (s);
}

void SmoothPanel::addCombo (const char* id, juce::ComboBox& cb, juce::Label& lb)
{
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (proc.state.getParameter (id)))
    {
        cb.addItemList (choice->choices, 1);
        lb.setText (choice->getName (40), juce::dontSendNotification);
    }
    comboAtts.push_back (std::make_unique<ComboAtt> (proc.state, id, cb));
    cb.setComponentID (id);
    lb.setColour (juce::Label::textColourId, txui::dim);
    lb.setJustificationType (juce::Justification::centredLeft);
    lb.setFont (juce::FontOptions (13.0f));
    lb.setComponentID (id);
    addAndMakeVisible (cb);
    addAndMakeVisible (lb);
}

void SmoothPanel::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (txui::bgTop, 0, 0, txui::bgBottom, 0, (float) getHeight(), false));
    g.fillAll();

    logo.draw (g, { 16.0f, 11.0f + tx::EditionLayer::stripHeight, 42.0f, 42.0f });
    g.setColour (txui::text);
    g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
    const int titleEnd = tx::drawHeaderTitle (g, proc.getName(), headerArea.withTrimmedLeft (58).withWidth (230));
    g.setColour (txui::dim);
    g.setFont (juce::FontOptions (12.0f));
    g.drawText (juce::String ("v") + JucePlugin_VersionString, headerArea.withLeft (juce::jmax (headerArea.getX() + 238, titleEnd + 8)).withWidth (50).withTrimmedTop (6), juce::Justification::centredLeft);

    if (tab == 2) return;
    for (auto a : { detArea, actArea, zoneArea, modeArea, outArea, meterArea })
        txui::drawPanel (g, a, 10.0f);
    if (! tx::kPro && (tab == 0 || ! helpArea.isEmpty()))
        txui::drawPanel (g, helpArea, 10.0f);

    g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    g.setColour (txui::text);
    auto title = [&] (juce::Rectangle<int> a, const char* t) { g.drawText (T (t), a.reduced (12, 6).removeFromTop (18), juce::Justification::centredLeft); };
    title (detArea, "Detección");
    title (actArea, "Acción");
    title (zoneArea, "Zona");
    title (modeArea, "Modo");
    title (outArea, "Estéreo y salida");
    title (meterArea, "Medidores");
}

void SmoothPanel::layoutKnobs (juce::Rectangle<int> area, std::initializer_list<const char*> ids)
{
    const int count = (int) ids.size();
    const int cw = area.getWidth() / juce::jmax (1, count);
    int i = 0;
    for (auto* id : ids)
    {
        juce::Rectangle<int> cell (area.getX() + i * cw, area.getY(), cw, area.getHeight());
        knobLabels[id]->setBounds (cell.removeFromTop (16));
        knobs[id]->setBounds (cell.reduced (6, 2));
        ++i;
    }
}

void SmoothPanel::resized()
{
    auto full = getLocalBounds();
    edition.setBounds (full);
    full.removeFromTop (tx::EditionLayer::stripHeight);
    auto foot = full.removeFromBottom (footerHeight);
    gainMatchBar.setBounds (foot.removeFromLeft (tx::GainMatchBar::preferredWidth));
    if (tx::kPro) abBar.setBounds (foot.removeFromLeft (tx::ABBar::preferredWidth));
    footer.setBounds (foot);
    auto r = full.reduced (12, 8);
    headerArea = r.removeFromTop (44);
    {
        auto h = headerArea;
        licenceButton.setBounds (h.removeFromRight (proc.licence->isLicensed() ? 96 : 130).reduced (0, 6));
        h.removeFromRight (6);
        aboutButton.setBounds (h.removeFromRight (32).reduced (0, 6));
        h.removeFromRight (12);
        presetBox.setBounds (h.removeFromRight (270).reduced (0, 7));
        h.removeFromLeft (392);
        for (auto& b : tabButtons) { b.setBounds (h.removeFromLeft (112).reduced (2, 6)); }
    }
    r.removeFromTop (8);

    if (tab == 2)
    {
        doctor.setBounds (r);
        return;
    }

    // Pro: sin ayuda; en la pestana principal el espectro y los mandos ocupan todo el ancho
    const bool wide = tx::kPro && tab == 0;
    auto left = wide ? r : r.removeFromLeft (780);
    if (! wide) r.removeFromLeft (12);
    auto right = wide ? juce::Rectangle<int>() : r;

    spectrum.setBounds (left.removeFromTop (430));
    left.removeFromTop (8);
    auto row1 = left.removeFromTop (150);
    left.removeFromTop (8);
    auto row2 = left;

    detArea = row1.removeFromLeft (232);
    row1.removeFromLeft (8);
    actArea = row1.removeFromLeft (318);
    row1.removeFromLeft (8);
    zoneArea = row1;

    modeArea = row2.removeFromLeft (272);
    row2.removeFromLeft (8);
    outArea = row2.removeFromLeft (222);
    row2.removeFromLeft (8);
    meterArea = row2;

    auto inner = [] (juce::Rectangle<int> a) { a = a.reduced (10, 6); a.removeFromTop (22); return a; };
    layoutKnobs (inner (detArea), { "selectivity", "sharpness" });
    layoutKnobs (inner (actArea), { "depth", "attack", "release" });
    layoutKnobs (inner (zoneArea), { "zone_lo", "zone_hi" });
    layoutKnobs (inner (outArea), { "link", "mix", "output" });
    {
        auto m = inner (modeArea);
        auto rowC = [&] (juce::ComboBox& cb, juce::Label& lb)
        {
            auto rw = m.removeFromTop (30);
            lb.setBounds (rw.removeFromLeft (86));
            cb.setBounds (rw.reduced (0, 2));
            m.removeFromTop (4);
        };
        rowC (characterBox, characterLabel);
        rowC (detectionBox, detectionLabel);
        rowC (stereoBox, stereoLabel);
        deltaButton.setBounds (m.removeFromTop (28));
    }
    {
        auto m = inner (meterArea);
        meters.setBounds (m.reduced (0, 2));
    }

    if (tab == 1)
    {
        assistantPanel.setBounds (tx::kPro ? right : right.removeFromTop (624));
        right.removeFromTop (8);
    }
    helpArea = tx::kPro ? juce::Rectangle<int>() : right;
    {
        auto h = helpArea.reduced (14, 10);
        helpTitle.setBounds (h.removeFromTop (24));
        helpLive.setBounds (h.removeFromBottom (22));
        h.removeFromBottom (4);
        helpText.setBounds (h);
    }
}

void SmoothPanel::mouseEnter (const juce::MouseEvent& e)
{
    for (auto* c = e.eventComponent; c != nullptr && c != this; c = c->getParentComponent())
        if (c->getComponentID().isNotEmpty() && c->getComponentID() != "assistant_cards")
        {
            showHelpFor (c->getComponentID());
            return;
        }
}

void SmoothPanel::showHelpFor (const juce::String& id)
{
    if (id == helpId) return;
    const auto title = help.paramTitle (id);
    if (title.isEmpty()) return;
    helpId = id;
    juce::String model;
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (proc.state.getParameter (id)))
        model = choice->getCurrentChoiceName();
    helpTitle.setText (title, juce::dontSendNotification);
    helpText.setText (help.paramText (id, model, true), false);
    helpText.moveCaretToTop (false);
}

void SmoothPanel::updateGhosts()
{
    auto& a = proc.assistant;
    auto* rep = a.getReport();
    const bool show = tab == 1 && rep != nullptr && rep->valid && a.showGhosts && ! (a.studentMode && ! a.compared);
    for (auto& [id, s] : knobs)
    {
        float v = 0.0f;
        auto* prm = dynamic_cast<juce::RangedAudioParameter*> (proc.state.getParameter (id));
        if (show && prm != nullptr && rep->proposedValue (id.toStdString(), v))
            s->getProperties().set (SmoothLookAndFeel::ghostProperty, prm->convertTo0to1 (v));
        else
            s->getProperties().remove (SmoothLookAndFeel::ghostProperty);
        s->repaint();
    }
}

void SmoothPanel::flashSection (const juce::String& section)
{
    const auto ids = sectionIds (section);
    for (auto& [id, s] : knobs) s->getProperties().remove (SmoothLookAndFeel::flashProperty);
    for (auto* id : ids)
        if (auto it = knobs.find (id); it != knobs.end())
            it->second->getProperties().set (SmoothLookAndFeel::flashProperty, true);
    if (! ids.empty())
    {
        helpId = {};
        showHelpFor (ids.front());
    }
    flashTicks = 30;
    for (auto& k : knobs) k.second->repaint();
}

void SmoothPanel::timerCallback()
{
    {
        LevelMeters::Snapshot snap;
        for (int c = 0; c < 2; ++c)
        {
            snap.inPeak[c] = proc.inPeakDb[c].exchange (-120.0f);
            snap.outPeak[c] = proc.outPeakDb[c].exchange (-120.0f);
            snap.inRms[c] = proc.inRmsDb[c].load();
            snap.outRms[c] = proc.outRmsDb[c].load();
        }
        snap.grMean = proc.engine.meanReductionDb.load();
        snap.grMax = proc.engine.maxReductionDb.load();
        snap.channels = proc.meterChannels.load();
        meters.update (snap, 1.0f / 20.0f);
    }
    if (flashTicks > 0 && --flashTicks == 0)
        for (auto& [id, s] : knobs) { s->getProperties().remove (SmoothLookAndFeel::flashProperty); s->repaint(); }

    auto& e = proc.engine;
    const bool external = proc.state.getRawParameterValue ("detection")->load() > 0.5f;
    detectionLabel.setColour (juce::Label::textColourId, external && ! proc.keyConnected.load() ? txui::hot : txui::dim);
    knobs["link"]->setAlpha (proc.getTotalNumOutputChannels() >= 2 && ! external ? 1.0f : 0.4f);

    juce::String live;
    if (helpId == "depth" || helpId == "spectrum")
        live = T ("Ahora: reducción media ") + fmt (e.meanReductionDb.load()) + T (" dB · máxima ") + fmt (e.maxReductionDb.load()) + " dB"
             + (e.peakFreqHz.load() > 0.0f ? T (" en ") + SpectrumView::freqText (e.peakFreqHz.load()) : juce::String());
    else if (helpId == "detection")
        live = proc.keyConnected.load() ? T ("Llave conectada") : T ("Llave sin conectar (activa la entrada lateral en el DAW)");
    else if (helpId == "sharpness")
        live = T ("Ventana del detector: 1/") + fmt (1.0f / txsm::fineWidthOct (proc.state.getRawParameterValue ("sharpness")->load()), 0) + T (" de octava");
    else if (helpId == "attack" || helpId == "release")
        live = T ("El motor revisa el espectro cada ") + fmt ((float) (1000.0 * e.getFftSize() / 8.0 / juce::jmax (1.0, e.getSampleRate()))) + " ms";
    else if (helpId == "intro" || helpId == "meters")
        live = T ("Latencia fija: ") + juce::String (proc.latencySamples.load()) + T (" muestras (")
             + fmt ((float) (1000.0 * proc.latencySamples.load() / juce::jmax (1.0, proc.currentRate.load()))) + " ms)";
    helpLive.setText (live.isEmpty() ? juce::String() : "  " + live, juce::dontSendNotification);
    helpLive.setVisible (! tx::kPro && tab != 2 && live.isNotEmpty());
}

//==============================================================================
SmoothEditor::SmoothEditor (SmoothProcessor& p)
    : AudioProcessorEditor (p), proc (p), panel (p)
{
    addAndMakeVisible (panel);
    const float s = juce::jlimit (0.5f, 2.0f, proc.uiScale);       // antes de los limites: al ponerlos se llama a resized(), que lo cambia
    setResizable (true, true);
    getConstrainer()->setFixedAspectRatio ((double) SmoothPanel::designWidth / SmoothPanel::designHeight);
    setResizeLimits (SmoothPanel::designWidth / 2, SmoothPanel::designHeight / 2,
                     SmoothPanel::designWidth * 2, SmoothPanel::designHeight * 2);
    setSize (juce::roundToInt (SmoothPanel::designWidth * s), juce::roundToInt (SmoothPanel::designHeight * s));
}

void SmoothEditor::resized()
{
    const float scale = (float) getWidth() / (float) SmoothPanel::designWidth;
    proc.uiScale = juce::jlimit (0.5f, 2.0f, scale);
    panel.setTransform (juce::AffineTransform::scale (scale));
}
