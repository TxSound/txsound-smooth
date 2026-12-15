#include "AssistantPanel.h"
#include "ui/TXLookAndFeel.h"
#include "ui/Text.h"

using tx::T;
using txsm::u8;
using txsm::assist::Suggestion;

namespace
{
juce::String num (float v, int dec = 1)
{
    const auto t = juce::String (std::abs (v), dec).replace (".", ",");
    return v < 0.0f && t.containsAnyOf ("123456789") ? juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92")) + t : t;
}

// Margen para dar por bueno el ajuste del alumno: 0 = dentro, 1 = cerca, 2 = lejos
int verdict (const juce::String& id, float mine, float prop)
{
    auto within = [] (float d, float ok, float near) { d = std::abs (d); return d <= ok ? 0 : d <= near ? 1 : 2; };
    if (id.endsWith ("_freq") || id.startsWith ("zone"))
        return within (std::log2 (juce::jmax (1.0f, mine) / juce::jmax (1.0f, prop)), 1.0f / 3.0f, 2.0f / 3.0f);
    if (id == "attack" || id == "release")
        return within (std::log2 (juce::jmax (0.1f, mine) / juce::jmax (0.1f, prop)), 0.6f, 1.2f);
    if (id.endsWith ("_q")) return within (std::log2 (juce::jmax (0.01f, mine) / juce::jmax (0.01f, prop)), 0.5f, 1.0f);
    if (id == "sharpness") return within (mine - prop, 10.0f, 20.0f);
    if (id == "link" || id == "mix") return within (mine - prop, 15.0f, 30.0f);
    if (id == "depth" || id == "selectivity" || id.endsWith ("_gain")) return within (mine - prop, 1.5f, 3.0f);
    return std::abs (mine - prop) < 0.5f ? 0 : 2;   // selectores
}

juce::String valueText (juce::RangedAudioParameter* p, float v)
{
    auto t = p->getText (p->convertTo0to1 (v), 12);
    if (dynamic_cast<juce::AudioParameterBool*> (p) != nullptr) t = v > 0.5f ? T ("sí") : "no";
    const auto label = p->getLabel();
    return label.isNotEmpty() && ! t.endsWith (label) ? t + " " + label : t;
}

juce::Colour kindColour (const Suggestion& s)
{
    if (s.applied) return txui::ok;
    switch (s.kind)
    {
        case Suggestion::Action:   return txui::accent;
        case Suggestion::Optional: return txui::warm;
        case Suggestion::Warning:  return txui::hot;
        case Suggestion::Info:     return txui::text;
        case Suggestion::NotNeeded: break;
    }
    return txui::dim;
}

juce::String kindText (const Suggestion& s)
{
    if (s.dismissed) return T ("DESCARTADA");
    if (s.applied) return T ("APLICADA");
    switch (s.kind)
    {
        case Suggestion::Action:   return T ("PROPUESTA");
        case Suggestion::Optional: return T ("OPCIONAL");
        case Suggestion::Warning:  return T ("AVISO");
        case Suggestion::Info:     return T ("ANÁLISIS");
        case Suggestion::NotNeeded: break;
    }
    return T ("NO HACE FALTA");
}
}

//==============================================================================
class AssistantPanel::Card : public juce::Component
{
public:
    Card (AssistantPanel& o, int i) : owner (o), index (i)
    {
        for (auto* b : { &applyB, &dismissB, &showB }) addAndMakeVisible (b);
        applyB.onClick = [this] { if (auto* s = item()) owner.apply (*s); };
        dismissB.onClick = [this]
        {
            if (auto* s = item()) { s->dismissed = ! s->dismissed; owner.rebuildCards(); if (owner.onReportChanged) owner.onReportChanged(); }
        };
        showB.onClick = [this] { if (auto* s = item()) if (owner.onShowSection) owner.onShowSection (u8 (s->section)); };
        applyB.setTooltip (T ("Pone estos valores en Smooth (se puede deshacer con Ctrl+Z en el DAW)"));
        update();
    }

    Suggestion* item() const
    {
        auto* r = owner.engine.getReport();
        return r != nullptr && juce::isPositiveAndBelow (index, (int) r->items.size()) ? &r->items[(size_t) index] : nullptr;
    }

    bool hidden() const { return owner.engine.studentMode && ! owner.engine.compared; }

    void update()
    {
        auto* s = item();
        if (s == nullptr) return;
        const bool canApply = ! s->params.empty() && s->kind != Suggestion::Warning && s->kind != Suggestion::Info;
        applyB.setVisible (canApply && ! hidden());
        applyB.setButtonText (s->applied ? T ("Otra vez") : T ("Aplicar"));
        applyB.setEnabled (! s->dismissed);
        dismissB.setVisible (canApply && ! hidden());
        dismissB.setButtonText (s->dismissed ? "Recuperar" : "Descartar");
        showB.setVisible (s->section != "hallazgos" && s->section != "fijas" && s->section != "voz");
        layoutWidth = -1;
    }

    juce::AttributedString body() const
    {
        juce::AttributedString a;
        a.setWordWrap (juce::AttributedString::byWord);
        auto* s = item();
        if (s == nullptr) return a;
        const juce::FontOptions head (10.5f, juce::Font::bold), text (13.0f);
        const float alpha = s->dismissed ? 0.5f : 0.95f;
        auto section = [&] (const juce::String& label, const juce::String& t, juce::Colour c)
        {
            if (t.isEmpty()) return;
            a.append (label + "\n", head, c);
            a.append (t + "\n\n", text, txui::text.withAlpha (alpha));
        };
        auto& eng = owner.engine;
        if (s->section == "hallazgos" && hidden())
        {
            auto* rep = eng.getReport();
            section (T ("MEDIDO"), T ("Aspereza de la toma: ") + num (rep->base.harshnessDb) + T (" dB (p99 del exceso en la zona)."), txui::dim);
            section (T ("TU TURNO"), T ("Escucha la toma y activa «Marcar resonancias»: haz clic en el espectro donde oigas algo que pita, "
                                         "zumba o resuena (hasta 6). Después ajusta Smooth y pulsa «Comparar con mi ajuste»."), txui::warm);
            if (! eng.markers.empty())
            {
                juce::String m;
                for (float f : eng.markers) m << (m.isEmpty() ? "" : " · ") << SpectrumText (f);
                section (T ("TUS MARCAS"), m, txui::warm);
            }
            return a;
        }
        section (T ("MEDIDO"), u8 (s->measured), txui::dim);
        if (s->section == "hallazgos" && eng.studentMode && eng.compared)
            section (T ("TUS MARCAS"), owner.markersVerdict(), txui::warm);
        if (hidden())
        {
            if (s->kind != Suggestion::Warning)
                section (T ("TU TURNO"), T ("¿Qué harías aquí? Ajústalo en Smooth y pulsa «Comparar con mi ajuste»."), txui::warm);
            else
                section (T ("POR QUÉ"), u8 (s->reason), txui::dim);
            return a;
        }
        section (s->kind == Suggestion::Warning ? T ("RECOMENDACIÓN") : T ("PROPUESTA"), u8 (s->proposal), kindColour (*s));
        if (eng.studentMode && eng.compared && ! s->params.empty() && s->kind != Suggestion::Warning && s->kind != Suggestion::Optional)
        {
            juce::String lines;
            int good = 0, total = 0;
            for (auto& p : s->params)
            {
                const juce::String id = u8 (p.first);
                auto* param = dynamic_cast<juce::RangedAudioParameter*> (owner.proc.state.getParameter (id));
                if (param == nullptr) continue;
                const float mine = owner.proc.state.getRawParameterValue (id)->load();
                if (id.endsWith ("_freq") || id.endsWith ("_q"))
                {
                    // Frecuencia y Q de un nodo solo cuentan si ese nodo tiene sensibilidad propuesta
                    const auto node = id.upToFirstOccurrenceOf ("_", false, false);
                    float g = 0.0f;
                    for (auto& q : s->params) if (u8 (q.first) == node + "_gain") g = q.second;
                    if (std::abs (g) < 0.05f) continue;
                }
                if (id.endsWith ("_gain") && std::abs (p.second) < 0.05f && std::abs (mine) < 0.05f) continue;
                const int v = verdict (id, mine, p.second);
                ++total;
                good += v == 0 ? 1 : 0;
                const juce::String mark = v == 0 ? juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x93")) : v == 1 ? juce::String ("~")
                                                                                                             : juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x97"));
                lines << mark << "  " << param->getName (40) << T (": tú ") << valueText (param, mine) << T ("  ·  propuesta ") << valueText (param, p.second) << "\n";
            }
            if (total > 0)
                section (T ("TU AJUSTE  (") + juce::String (good) + " de " + juce::String (total) + T (" dentro de margen)"), lines.trimEnd(), txui::warm);
        }
        section (T ("POR QUÉ"), u8 (s->reason), txui::dim);
        return a;
    }

    int bodyTop() const { return applyB.isVisible() || dismissB.isVisible() || showB.isVisible() ? 68 : 44; }

    static juce::String SpectrumText (float hz)
    {
        return hz >= 1000.0f ? num (hz / 1000.0f, 2) + " kHz" : juce::String (juce::roundToInt (hz)) + " Hz";
    }

    int heightFor (int w)
    {
        if (w != layoutWidth)
        {
            layout.createLayout (body(), (float) (w - 26));
            layoutWidth = w;
        }
        return bodyTop() + (int) std::ceil (layout.getHeight());
    }

    void paint (juce::Graphics& g) override
    {
        auto* s = item();
        if (s == nullptr) return;
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        txui::drawWell (g, r, 8.0f);
        const auto col = kindColour (*s);
        g.setColour (col.withAlpha (s->dismissed ? 0.3f : 0.9f));
        g.fillRoundedRectangle (r.removeFromLeft (4.0f).withTrimmedTop (6).withTrimmedBottom (6), 2.0f);

        g.setColour (txui::text.withAlpha (s->dismissed ? 0.5f : 1.0f));
        g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        g.drawText (u8 (s->title), 14, 6, getWidth() - 24, 20, juce::Justification::centredLeft);
        g.setColour (col.withAlpha (s->dismissed ? 0.5f : 1.0f));
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText (kindText (*s), 14, 26, 140, 12, juce::Justification::centredLeft);

        heightFor (getWidth());
        layout.draw (g, juce::Rectangle<float> (14.0f, (float) bodyTop(), (float) getWidth() - 26.0f, layout.getHeight()));
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10, 0).withTrimmedTop (40).removeFromTop (24);
        if (showB.isVisible()) { showB.setBounds (r.removeFromRight (64)); r.removeFromRight (6); }
        if (dismissB.isVisible()) { dismissB.setBounds (r.removeFromRight (88)); r.removeFromRight (6); }
        if (applyB.isVisible()) applyB.setBounds (r.removeFromRight (78));
    }

private:
    AssistantPanel& owner;
    int index;
    juce::TextButton applyB { "Aplicar" }, dismissB { "Descartar" }, showB { "Ver" };
    juce::TextLayout layout;
    int layoutWidth = -1;
};

class AssistantPanel::CardList : public juce::Component
{
public:
    explicit CardList (AssistantPanel& o) : owner (o) {}

    void rebuild()
    {
        cards.clear();
        if (auto* r = owner.engine.getReport(); r != nullptr && r->valid)
            for (int i = 0; i < (int) r->items.size(); ++i)
                addAndMakeVisible (*cards.emplace_back (std::make_unique<Card> (owner, i)));
        layout (getWidth());
    }

    void layout (int w)
    {
        int y = 0;
        for (auto& c : cards)
        {
            c->update();
            const int h = c->heightFor (w);
            c->setBounds (0, y, w, h);
            y += h + 8;
        }
        setSize (w, juce::jmax (10, y));
    }

private:
    AssistantPanel& owner;
    std::vector<std::unique_ptr<Card>> cards;
};

//==============================================================================
AssistantPanel::AssistantPanel (SmoothProcessor& p) : proc (p), engine (p.assistant)
{
    setComponentID ("assistant");
    sourceLabel.setText (T ("Fuente"), juce::dontSendNotification);
    objLabel.setText (T ("Objetivo"), juce::dontSendNotification);
    for (auto* l : { &sourceLabel, &objLabel })
    {
        l->setColour (juce::Label::textColourId, txui::dim);
        l->setFont (juce::FontOptions (13.0f));
        addAndMakeVisible (l);
    }
    sourceBox.setComponentID ("assistant_source");
    objBox.setComponentID ("assistant_objective");
    addAndMakeVisible (sourceBox);
    addAndMakeVisible (objBox);
    sourceBox.onChange = [this] { const int i = sourceBox.getSelectedItemIndex(); if (i >= 0) engine.sourceId = u8 (engine.profiles[(size_t) i].id); };
    objBox.onChange = [this] { const int i = objBox.getSelectedItemIndex(); if (i >= 0) engine.objectiveId = u8 (engine.objectives[(size_t) i].id); };

    learnButton.setComponentID ("assistant_learn");
    fileButton.setComponentID ("assistant_file");
    rulesButton.setComponentID ("assistant_rules");
    studentToggle.setComponentID ("assistant_student");
    ghostToggle.setComponentID ("assistant_ghosts");
    markToggle.setComponentID ("assistant_mark");
    applyAllButton.setComponentID ("assistant_applyall");
    compareButton.setComponentID ("assistant_compare");
    for (juce::Component* c : { (juce::Component*) &learnButton, (juce::Component*) &fileButton, (juce::Component*) &rulesButton,
                                (juce::Component*) &studentToggle, (juce::Component*) &ghostToggle, (juce::Component*) &markToggle,
                                (juce::Component*) &applyAllButton, (juce::Component*) &compareButton, (juce::Component*) &status })
        addAndMakeVisible (c);
    if (tx::kPro)   // la Pro no tiene modo alumno
    {
        engine.studentMode = false;
        engine.markMode = false;
        studentToggle.setVisible (false);
    }

    learnButton.onClick = [this]
    {
        if (engine.isCapturing())
            engine.analyseCapture (proc.currentParams());
        else
            engine.startCapture();
        updateButtons();
    };
    fileButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> (T ("Elige una toma para analizar"), juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
        {
            if (fc.getResult().existsAsFile()) engine.analyseFile (fc.getResult(), proc.currentParams());
        });
    };
    rulesButton.onClick = [this] { openRules(); };
    studentToggle.setToggleState (engine.studentMode, juce::dontSendNotification);
    studentToggle.onClick = [this]
    {
        engine.studentMode = studentToggle.getToggleState();
        engine.compared = false;
        if (! engine.studentMode) engine.markMode = false;
        markToggle.setToggleState (engine.markMode, juce::dontSendNotification);
        rebuildCards();
        if (onReportChanged) onReportChanged();
    };
    ghostToggle.setToggleState (engine.showGhosts, juce::dontSendNotification);
    ghostToggle.onClick = [this] { engine.showGhosts = ghostToggle.getToggleState(); if (onReportChanged) onReportChanged(); };
    markToggle.setToggleState (engine.markMode, juce::dontSendNotification);
    markToggle.onClick = [this] { engine.markMode = markToggle.getToggleState(); updateButtons(); };
    applyAllButton.onClick = [this] { applyAll(); };
    compareButton.onClick = [this]
    {
        if (engine.compareCurrent (proc.currentParams()))
        {
            engine.compared = true;
            rebuildCards();
            if (onReportChanged) onReportChanged();
        }
    };

    status.setColour (juce::Label::textColourId, txui::warm);
    status.setFont (juce::FontOptions (12.5f));
    status.setJustificationType (juce::Justification::centredLeft);

    cards = std::make_unique<CardList> (*this);
    cardView.setViewedComponent (cards.get(), false);
    cardView.setScrollBarsShown (true, false);
    cardView.setComponentID ("assistant_cards");
    addAndMakeVisible (cardView);

    rebuildCombos();
    engine.addChangeListener (this);
    rebuildCards();
    updateButtons();
    startTimerHz (4);
}

AssistantPanel::~AssistantPanel()
{
    engine.removeChangeListener (this);
}

void AssistantPanel::rebuildCombos()
{
    sourceBox.clear (juce::dontSendNotification);
    objBox.clear (juce::dontSendNotification);
    for (size_t i = 0; i < engine.profiles.size(); ++i)
    {
        sourceBox.addItem (u8 (engine.profiles[i].name), (int) i + 1);
        if (u8 (engine.profiles[i].id) == engine.sourceId) sourceBox.setSelectedId ((int) i + 1, juce::dontSendNotification);
    }
    for (size_t i = 0; i < engine.objectives.size(); ++i)
    {
        objBox.addItem (u8 (engine.objectives[i].name), (int) i + 1);
        if (u8 (engine.objectives[i].id) == engine.objectiveId) objBox.setSelectedId ((int) i + 1, juce::dontSendNotification);
    }
}

void AssistantPanel::openRules()
{
    const auto f = txsm::Rules::userFile();
    if (! f.existsAsFile())
    {
        f.getParentDirectory().createDirectory();
        f.replaceWithText (juce::JSON::toString (txsm::Rules::load(), false));
    }
    engine.reloadRules();
    rebuildCombos();
    f.startAsProcess();
    status.setText (T ("Reglas en ") + f.getFullPathName() + T (". Se recargan en cada análisis."), juce::dontSendNotification);
}

juce::String AssistantPanel::markersVerdict() const
{
    auto* rep = engine.getReport();
    if (rep == nullptr) return {};
    const auto& res = rep->input.resonances;
    juce::String out;
    int hits = 0;
    for (float f : engine.markers)
    {
        float best = 9.0f;
        const txsm::assist::Resonance* near = nullptr;
        for (auto& r : res)
            if (const float d = std::abs (std::log2 (f / r.freqHz)); d < best) { best = d; near = &r; }
        const juce::String mark = best <= 1.0f / 6.0f ? juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x93"))
                                : best <= 1.0f / 3.0f ? juce::String ("~") : juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x97"));
        hits += best <= 1.0f / 6.0f ? 1 : 0;
        out << mark << "  " << Card::SpectrumText (f);
        if (near != nullptr && best <= 1.0f / 3.0f) out << T ("  ·  detectada en ") << Card::SpectrumText (near->freqHz) << (near->fixed ? T (" (fija)") : T (" (móvil)"));
        else out << T ("  ·  ahí no he medido una resonancia");
        out << "\n";
    }
    juce::String missed;
    for (auto& r : res)
    {
        bool found = false;
        for (float f : engine.markers) found |= std::abs (std::log2 (f / r.freqHz)) <= 1.0f / 3.0f;
        if (! found) missed << (missed.isEmpty() ? "" : " · ") << Card::SpectrumText (r.freqHz);
    }
    if (engine.markers.empty()) out = T ("No has marcado ninguna.\n");
    out << juce::String (hits) << " de " << juce::String ((int) engine.markers.size()) << T (" marcas a menos de 1/6 de octava.");
    if (missed.isNotEmpty()) out << T ("\nNo has marcado: ") << missed;
    return out;
}

void AssistantPanel::apply (Suggestion& s)
{
    for (auto& p : s.params) proc.setParam (u8 (p.first), p.second);
    s.applied = true;
    rebuildCards();
    if (onReportChanged) onReportChanged();
}

void AssistantPanel::applyAll()
{
    if (auto* r = engine.getReport(); r != nullptr && r->valid)
        for (auto& s : r->items)
            if (s.appliesWithAll() && ! s.dismissed)
            {
                for (auto& p : s.params) proc.setParam (u8 (p.first), p.second);
                s.applied = true;
            }
    rebuildCards();
    if (onReportChanged) onReportChanged();
}

void AssistantPanel::rebuildCards()
{
    cards->setSize (juce::jmax (100, cardView.getWidth() - cardView.getScrollBarThickness() - 2), 10);
    cards->rebuild();
    updateButtons();
    repaint();
}

void AssistantPanel::updateButtons()
{
    const bool busy = engine.isBusy();
    auto* rep = engine.getReport();
    const bool hasRep = rep != nullptr && rep->valid;
    if (engine.isCapturing())
        learnButton.setButtonText (T ("Parar y analizar (") + num ((float) engine.capturedSeconds(), 1) + " s)");
    else
        learnButton.setButtonText (busy ? T ("Analizando…") : T ("Aprender"));
    learnButton.setColour (juce::TextButton::buttonColourId, engine.isCapturing() ? txui::hot.withAlpha (0.6f) : juce::Colour (0xff2b3038));
    learnButton.setEnabled (! busy);
    fileButton.setEnabled (! busy && ! engine.isCapturing());
    applyAllButton.setEnabled (hasRep && ! busy && ! (engine.studentMode && ! engine.compared));
    compareButton.setEnabled (hasRep && ! busy);
    markToggle.setVisible (engine.studentMode);
    markToggle.setToggleState (engine.markMode, juce::dontSendNotification);
}

void AssistantPanel::changeListenerCallback (juce::ChangeBroadcaster*)
{
    status.setText (engine.getStatus(), juce::dontSendNotification);
    rebuildCards();
    if (onReportChanged) onReportChanged();
}

void AssistantPanel::timerCallback()
{
    if (engine.isCapturing())
    {
        updateButtons();
        status.setText (engine.captureFull() ? T ("Captura llena (45 s): pulsa «Parar y analizar».")
                                             : T ("Escuchando la entrada… reproduce la pista (mínimo 3 s con señal)."), juce::dontSendNotification);
    }
    else if (engine.isBusy())
        status.setText (engine.getStatus(), juce::dontSendNotification);
}

bool AssistantPanel::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;ogg")) return true;
    return false;
}

void AssistantPanel::filesDropped (const juce::StringArray& files, int, int)
{
    dragOver = false;
    for (auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;ogg"))
        {
            engine.analyseFile (juce::File (f), proc.currentParams());
            break;
        }
    repaint();
}

void AssistantPanel::paint (juce::Graphics& g)
{
    txui::drawPanel (g, getLocalBounds(), 10.0f);
    g.setColour (txui::text);
    g.setFont (juce::FontOptions (17.0f, juce::Font::bold));
    g.drawText (T ("Asistente"), 14, 8, 200, 22, juce::Justification::centredLeft);

    auto* rep = engine.getReport();
    auto r = summaryArea.toFloat();
    txui::drawWell (g, r, 6.0f);
    if (rep == nullptr || ! rep->valid)
    {
        g.setColour (txui::dim);
        g.setFont (juce::FontOptions (13.0f));
        g.drawFittedText (T ("Elige la fuente y el objetivo, pulsa «Aprender» y reproduce la pista (o arrastra aquí un archivo de audio). "
                             "El análisis propone ajustes y comprueba por simulación que funcionan."),
                          summaryArea.reduced (10, 6), juce::Justification::centredLeft, 5);
    }
    else
    {
        const bool hide = engine.studentMode && ! engine.compared;
        const auto& now = engine.hasStudentOutcome() ? engine.getStudentOutcome() : rep->now;
        const float colW = (r.getWidth() - 130.0f) / 3.0f;
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.setColour (txui::dim);
        const char* heads[] = { "Entrada", "Tu ajuste", "Propuesta" };
        for (int c = 0; c < 3; ++c)
            g.drawText (T (heads[c]), (int) (r.getX() + 130 + c * colW), (int) r.getY() + 4, (int) colW, 14, juce::Justification::centred);
        struct Row { const char* name; float in, me, pr; bool showIn; };
        const Row rows[] = {
            { "Aspereza (p99)", rep->base.harshnessDb, now.harshnessDb, rep->prop.harshnessDb, true },
            { "Picos (p99,9)", rep->base.peakDb, now.peakDb, rep->prop.peakDb, true },
            { "Reducción media", 0.0f, now.meanReductionDb, rep->prop.meanReductionDb, true },
            { "Agudos (> 4 kHz)", 0.0f, now.highChangeDb, rep->prop.highChangeDb, false },
        };
        float y = r.getY() + 20.0f;
        for (auto& row : rows)
        {
            g.setFont (juce::FontOptions (12.5f));
            g.setColour (txui::text);
            g.drawText (T (row.name), (int) r.getX() + 10, (int) y, 120, 16, juce::Justification::centredLeft);
            g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
            const juce::String unit = " dB";
            g.drawText (row.showIn ? num (row.in) + unit : T ("—"), (int) (r.getX() + 130), (int) y, (int) colW, 16, juce::Justification::centred);
            g.setColour (now.valid ? txui::warm : txui::dim);
            g.drawText (now.valid ? num (row.me) + unit : T ("—"), (int) (r.getX() + 130 + colW), (int) y, (int) colW, 16, juce::Justification::centred);
            g.setColour (txui::accent);
            g.drawText (hide ? juce::String ("?") : rep->prop.valid ? num (row.pr) + unit : T ("—"),
                        (int) (r.getX() + 130 + 2 * colW), (int) y, (int) colW, 16, juce::Justification::centred);
            y += 17.0f;
        }
        g.setColour (txui::dim);
        g.setFont (juce::FontOptions (10.5f));
        g.drawText (u8 (rep->origin) + "  ·  " + u8 (rep->sourceName) + "  ·  " + u8 (rep->objectiveName),
                    (int) r.getX() + 10, (int) r.getBottom() - 15, (int) r.getWidth() - 20, 13, juce::Justification::centredLeft);
    }
    if (dragOver)
    {
        g.setColour (txui::accent.withAlpha (0.2f));
        g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (4), 10.0f);
        g.setColour (txui::accent);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (4), 10.0f, 2.0f);
    }
}

void AssistantPanel::resized()
{
    auto r = getLocalBounds().reduced (12, 8);
    r.removeFromTop (28);
    {
        auto row = r.removeFromTop (28);
        sourceLabel.setBounds (row.removeFromLeft (62));
        sourceBox.setBounds (row.reduced (0, 1));
    }
    r.removeFromTop (4);
    {
        auto row = r.removeFromTop (28);
        objLabel.setBounds (row.removeFromLeft (62));
        objBox.setBounds (row.reduced (0, 1));
    }
    r.removeFromTop (6);
    {
        auto row = r.removeFromTop (28);
        learnButton.setBounds (row.removeFromLeft (170));
        row.removeFromLeft (6);
        fileButton.setBounds (row.removeFromLeft (140));
        row.removeFromLeft (6);
        rulesButton.setBounds (row);
    }
    r.removeFromTop (6);
    {
        auto row = r.removeFromTop (24);
        if (! tx::kPro)
            studentToggle.setBounds (row.removeFromLeft (124));
        ghostToggle.setBounds (row.removeFromLeft (170));
        markToggle.setBounds (row);
    }
    status.setBounds (r.removeFromTop (20));
    summaryArea = r.removeFromTop (106);
    r.removeFromTop (6);
    {
        auto row = r.removeFromTop (28);
        applyAllButton.setBounds (row.removeFromLeft (130));
        row.removeFromLeft (6);
        compareButton.setBounds (row.removeFromLeft (190));
    }
    r.removeFromTop (8);
    cardView.setBounds (r);
    rebuildCards();
}
