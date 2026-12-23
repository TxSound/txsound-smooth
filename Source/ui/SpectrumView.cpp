#include "SpectrumView.h"
#include "ui/TXLookAndFeel.h"
#include "ui/Text.h"

using tx::T;
using txsm::Engine;

namespace
{
constexpr float fMin = 20.0f, fMax = 20000.0f;
constexpr float specTop = -6.0f, specBottom = -96.0f;
constexpr float redMax = 24.0f, emphRange = 12.0f;

juce::String fmt (float v, int dec = 1) { return juce::String (v, dec).replaceCharacter ('.', ','); }

const juce::Colour inCol { 0xff7d8794 }, keyCol { 0xffb58cf0 }, ghostCol = txui::warm;
}

juce::String SpectrumView::freqText (float hz)
{
    return hz >= 1000.0f ? fmt (hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz" : juce::String (juce::roundToInt (hz)) + " Hz";
}

SpectrumView::SpectrumView (SmoothProcessor& p) : proc (p)
{
    setComponentID ("spectrum");
    inS.fill (-120.0f); outS.fill (-120.0f); keyS.fill (-120.0f); redS.fill (0.0f);
    startTimerHz (30);
}

float SpectrumView::pv (const char* id) const { return proc.state.getRawParameterValue (id)->load(); }

juce::Rectangle<float> SpectrumView::plot() const
{
    return getLocalBounds().toFloat().reduced (1.0f).withTrimmedLeft (36).withTrimmedRight (36).withTrimmedTop (22).withTrimmedBottom (20);
}

float SpectrumView::xFor (float hz) const
{
    const auto r = plot();
    return r.getX() + r.getWidth() * std::log (juce::jlimit (fMin, fMax, hz) / fMin) / std::log (fMax / fMin);
}

float SpectrumView::freqAt (float x) const
{
    const auto r = plot();
    return fMin * std::pow (fMax / fMin, juce::jlimit (0.0f, 1.0f, (x - r.getX()) / r.getWidth()));
}

float SpectrumView::ySpec (float db) const
{
    const auto r = plot();
    return r.getY() + r.getHeight() * (specTop - juce::jlimit (specBottom, specTop, db)) / (specTop - specBottom);
}

float SpectrumView::yRed (float db) const
{
    const auto r = plot();
    return r.getY() + r.getHeight() * 0.45f * juce::jlimit (0.0f, redMax, db) / redMax;
}

float SpectrumView::yEmph (float db) const
{
    const auto r = plot();
    return r.getY() + r.getHeight() * (0.72f - 0.2f * juce::jlimit (-emphRange, emphRange, db) / emphRange);
}

float SpectrumView::emphAt (float y) const
{
    const auto r = plot();
    return juce::jlimit (-emphRange, emphRange, (0.72f - (y - r.getY()) / r.getHeight()) / 0.2f * emphRange);
}

juce::Point<float> SpectrumView::nodePos (int i) const
{
    const juce::String n = "n" + juce::String (i + 1);
    return { xFor (proc.state.getRawParameterValue (n + "_freq")->load()), yEmph (proc.state.getRawParameterValue (n + "_gain")->load()) };
}

int SpectrumView::hitNode (juce::Point<float> p) const
{
    if (! tx::kPro) return -1;          // la curva de enfasis se ve y actua en las dos ediciones; se edita en la Pro
    int best = -1;
    float bd = 11.0f;
    for (int i = 0; i < txsm::kNodes; ++i)
        if (const float d = nodePos (i).getDistanceFrom (p); d < bd) { bd = d; best = i; }
    return best;
}

int SpectrumView::hitZone (juce::Point<float> p) const
{
    if (! plot().contains (p)) return -1;
    if (std::abs (p.x - xFor (pv ("zone_lo"))) < 5.0f) return 0;
    if (std::abs (p.x - xFor (pv ("zone_hi"))) < 5.0f) return 1;
    return -1;
}

int SpectrumView::hitMarker (juce::Point<float> p) const
{
    const auto& m = proc.assistant.markers;
    for (int i = 0; i < (int) m.size(); ++i)
        if (std::abs (xFor (m[(size_t) i]) - p.x) < 6.0f) return i;
    return -1;
}

bool SpectrumView::proposalVisible() const
{
    auto& a = proc.assistant;
    auto* rep = a.getReport();
    return assistantMode && rep != nullptr && rep->valid && a.showGhosts && ! (a.studentMode && ! a.compared);
}

void SpectrumView::timerCallback()
{
    if (proc.engine.readDisplay (disp))
    {
        for (int i = 0; i < Engine::displayPoints; ++i)
        {
            auto follow = [] (float& s, float v) { s = v > s ? v : s * 0.75f + v * 0.25f; };
            follow (inS[(size_t) i], disp.inDb[(size_t) i]);
            follow (outS[(size_t) i], disp.outDb[(size_t) i]);
            follow (keyS[(size_t) i], disp.keyDb[(size_t) i]);
            redS[(size_t) i] = juce::jmax (disp.redDb[(size_t) i], redS[(size_t) i] * 0.8f);
        }
        keyValid = disp.keyValid;
        hasData = true;
    }
    else
    {
        // Sin audio (transporte parado): todo cae poco a poco
        for (auto* a : { &inS, &outS, &keyS })
            for (auto& v : *a) v = juce::jmax (-120.0f, v - 1.5f);
        for (auto& v : redS) v *= 0.85f;
    }
    repaint();
}

void SpectrumView::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    txui::drawWell (g, bounds, 8.0f);
    const auto r = plot();

    // Rejilla
    g.setFont (juce::FontOptions (10.5f));
    for (float f : { 20.f, 50.f, 100.f, 200.f, 500.f, 1000.f, 2000.f, 5000.f, 10000.f, 20000.f })
    {
        const float x = xFor (f);
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.drawVerticalLine ((int) x, r.getY(), r.getBottom());
        g.setColour (txui::dim);
        g.drawText (f >= 1000 ? juce::String ((int) (f / 1000)) + "k" : juce::String ((int) f), (int) x - 20, (int) r.getBottom() + 2, 40, 14,
                    juce::Justification::centred);
    }
    for (float db = -90.0f; db <= -10.0f; db += 20.0f)
    {
        const float y = ySpec (db);
        g.setColour (juce::Colours::white.withAlpha (0.05f));
        g.drawHorizontalLine ((int) y, r.getX(), r.getRight());
        g.setColour (txui::dim.withAlpha (0.8f));
        g.drawText (juce::String ((int) db), (int) bounds.getX() + 2, (int) y - 7, 32, 14, juce::Justification::centredRight);
    }
    for (float d : { 6.0f, 12.0f, 18.0f, 24.0f })
    {
        g.setColour (txui::warm.withAlpha (0.7f));
        g.drawText ("-" + juce::String ((int) d), (int) r.getRight() + 3, (int) yRed (d) - 7, 30, 14, juce::Justification::centredLeft);
    }

    // Zona: lo de fuera, oscurecido
    const float zl = xFor (pv ("zone_lo")), zh = xFor (juce::jmax (pv ("zone_hi"), pv ("zone_lo") * 1.25f));
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillRect (juce::Rectangle<float> (r.getX(), r.getY(), zl - r.getX(), r.getHeight()));
    g.fillRect (juce::Rectangle<float> (zh, r.getY(), r.getRight() - zh, r.getHeight()));
    for (int i = 0; i < 2; ++i)
    {
        const float x = i == 0 ? zl : zh;
        g.setColour (txui::accent.withAlpha (hoverZone == i || (drag == ZoneLo && i == 0) || (drag == ZoneHi && i == 1) ? 0.9f : 0.45f));
        g.drawLine (x, r.getY(), x, r.getBottom(), 1.5f);
    }

    // Espectro medio de la toma analizada (Asistente)
    auto* rep = proc.assistant.getReport();
    if (assistantMode && rep != nullptr && rep->valid && ! rep->input.ltasHz.empty())
    {
        juce::Path pth;
        const float offset = 0.0f;
        for (size_t i = 0; i < rep->input.ltasHz.size(); ++i)
        {
            const float x = xFor (rep->input.ltasHz[i]), y = ySpec (rep->input.ltasDb[i] + offset);
            i == 0 ? pth.startNewSubPath (x, y) : pth.lineTo (x, y);
        }
        g.setColour (juce::Colours::white.withAlpha (0.28f));
        g.strokePath (pth, juce::PathStrokeType (1.2f));
    }

    // Espectros en vivo
    auto curve = [&] (const std::array<float, Engine::displayPoints>& a, bool closed)
    {
        juce::Path pth;
        for (int i = 0; i < Engine::displayPoints; ++i)
        {
            const float x = xFor (Engine::displayFreq (i)), y = ySpec (a[(size_t) i]);
            i == 0 ? pth.startNewSubPath (x, closed ? r.getBottom() : y) : pth.lineTo (x, y);
            if (i == 0 && closed) pth.lineTo (x, y);
        }
        if (closed) { pth.lineTo (r.getRight(), r.getBottom()); pth.closeSubPath(); }
        return pth;
    };
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (r.toNearestInt());
        if (keyValid)
        {
            g.setColour (keyCol.withAlpha (0.8f));
            g.strokePath (curve (keyS, false), juce::PathStrokeType (1.2f));
        }
        g.setColour (inCol.withAlpha (0.28f));
        g.fillPath (curve (inS, true));
        g.setColour (txui::accent.withAlpha (0.95f));
        g.strokePath (curve (outS, false), juce::PathStrokeType (1.5f));

        // Atenuación (cuelga de arriba)
        juce::Path red;
        red.startNewSubPath (r.getX(), r.getY());
        for (int i = 0; i < Engine::displayPoints; ++i)
            red.lineTo (xFor (Engine::displayFreq (i)), yRed (redS[(size_t) i]));
        red.lineTo (r.getRight(), r.getY());
        red.closeSubPath();
        g.setColour (txui::warm.withAlpha (0.35f));
        g.fillPath (red);
        g.setColour (txui::warm);
        g.strokePath (red, juce::PathStrokeType (1.3f));
        // Profundidad máxima
        g.setColour (txui::warm.withAlpha (0.35f));
        const float yd = yRed (pv ("depth"));
        const float dash[] = { 4.0f, 4.0f };
        g.drawDashedLine (juce::Line<float> (r.getX(), yd, r.getRight(), yd), dash, 2, 1.0f);
    }

    // Curva de énfasis
    const double sr = proc.currentRate.load();
    auto emphPath = [&] (const std::array<txsm::EmphNode, txsm::kNodes>& nodes)
    {
        juce::Path pth;
        for (int i = 0; i <= 200; ++i)
        {
            const float f = fMin * std::pow (fMax / fMin, i / 200.0f);
            const float y = yEmph (txsm::emphasisDb (nodes, f, juce::jmax (44100.0, sr)));
            i == 0 ? pth.startNewSubPath (xFor (f), y) : pth.lineTo (xFor (f), y);
        }
        return pth;
    };
    const auto cur = proc.currentParams();
    g.setColour (juce::Colours::white.withAlpha (0.12f));
    g.drawHorizontalLine ((int) yEmph (0.0f), r.getX(), r.getRight());
    if (proposalVisible())
    {
        const auto& P = rep->proposed;
        juce::Path pp;
        juce::PathStrokeType (1.4f).createDashedStroke (pp, emphPath (P.emph), std::array<float, 2> { 5.0f, 4.0f }.data(), 2);
        g.setColour (ghostCol.withAlpha (0.9f));
        g.fillPath (pp);
        const float dash[] = { 5.0f, 4.0f };
        for (float f : { P.zoneLoHz, P.zoneHiHz })
            g.drawDashedLine (juce::Line<float> (xFor (f), r.getY(), xFor (f), r.getBottom()), dash, 2, 1.4f);
    }
    g.setColour (juce::Colours::white.withAlpha (0.85f));
    g.strokePath (emphPath (cur.emph), juce::PathStrokeType (1.6f));
    for (int i = 0; i < txsm::kNodes; ++i)
    {
        const auto p = nodePos (i);
        const bool hot = i == hoverNode || (drag == Node && i == dragNode);
        g.setColour (juce::Colour (0xff0b0d10));
        g.fillEllipse (juce::Rectangle<float> (15.0f, 15.0f).withCentre (p));
        g.setColour (std::abs (cur.emph[(size_t) i].gainDb) > 0.05f ? juce::Colours::white : txui::dim);
        g.fillEllipse (juce::Rectangle<float> (hot ? 13.0f : 11.0f, hot ? 13.0f : 11.0f).withCentre (p));
        g.setColour (juce::Colour (0xff0b0d10));
        g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
        g.drawText (juce::String (i + 1), juce::Rectangle<float> (12.0f, 12.0f).withCentre (p), juce::Justification::centred);
    }

    // Resonancias detectadas y marcas del alumno
    if (assistantMode && rep != nullptr && rep->valid)
    {
        const bool reveal = ! proc.assistant.studentMode || proc.assistant.compared;
        if (reveal)
            for (auto& res : rep->input.resonances)
            {
                const float x = xFor (res.freqHz);
                juce::Path tri;
                tri.addTriangle (x - 6, r.getBottom() - 1, x + 6, r.getBottom() - 1, x, r.getBottom() - 12);
                g.setColour (res.fixed ? txui::hot : ghostCol);
                g.fillPath (tri);
                g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
                g.drawText (freqText (res.freqHz), (int) x - 30, (int) r.getBottom() - 26, 60, 12, juce::Justification::centred);
            }
        for (size_t i = 0; i < proc.assistant.markers.size(); ++i)
        {
            const float f = proc.assistant.markers[i], x = xFor (f);
            juce::Colour c = juce::Colours::white;
            if (proc.assistant.compared)
            {
                float best = 9.0f;
                for (auto& res : rep->input.resonances) best = juce::jmin (best, std::abs (std::log2 (f / res.freqHz)));
                c = best <= 1.0f / 6.0f ? txui::ok : best <= 1.0f / 3.0f ? txui::warm : txui::hot;
            }
            g.setColour (c);
            const float dash[] = { 3.0f, 3.0f };
            g.drawDashedLine (juce::Line<float> (x, r.getY(), x, r.getBottom()), dash, 2, 1.6f);
            g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
            g.drawText (T ("Tú: ") + freqText (f), (int) x + 3, (int) r.getY() + 2 + 14 * (int) (i % 3), 90, 13, juce::Justification::centredLeft);
        }
    }

    // Estado
    auto& e = proc.engine;
    g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
    g.setColour (txui::text);
    juce::String left = T ("Reducción media ") + fmt (e.meanReductionDb.load()) + T (" dB · máxima ") + fmt (e.maxReductionDb.load()) + " dB";
    if (e.peakFreqHz.load() > 0.0f && e.maxReductionDb.load() > 0.5f) left << T (" en ") << freqText (e.peakFreqHz.load());
    g.drawText (left, (int) r.getX(), 3, (int) r.getWidth() / 2 + 120, 16, juce::Justification::centredLeft);
    juce::String right;
    const double rate = juce::jmax (1.0, proc.currentRate.load());
    if (pv ("detection") > 0.5f && ! proc.keyConnected.load())
    {
        g.setColour (txui::hot);
        right = T ("Llave externa sin conectar: detecta con la propia señal");
    }
    else
    {
        g.setColour (txui::dim);
        right = T ("Latencia ") + fmt ((float) (1000.0 * proc.latencySamples.load() / rate)) + " ms";
        if (pv ("delta") > 0.5f) { g.setColour (txui::warm); right = T ("ESCUCHA DELTA: solo lo que se quita"); }
    }
    g.drawText (right, (int) r.getCentreX(), 3, (int) r.getWidth() / 2, 16, juce::Justification::centredRight);

    // Etiqueta del nodo o de la zona bajo el ratón
    if (hoverNode >= 0 || drag == Node)
    {
        const int i = drag == Node ? dragNode : hoverNode;
        const auto& n = cur.emph[(size_t) i];
        juce::String t = T ("Énfasis ") + juce::String (i + 1) + ": " + freqText (n.freqHz) + "  " + (n.gainDb > 0 ? "+" : "") + fmt (n.gainDb) + " dB";
        if (i > 0 && i < txsm::kNodes - 1) t << "  Q " << fmt (n.q, 2);
        const auto p = nodePos (i);
        auto box = juce::Rectangle<float> (190.0f, 20.0f).withCentre (p.translated (0, -22));
        box = box.constrainedWithin (r);
        g.setColour (juce::Colour (0xe0101317));
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (txui::text);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (t, box, juce::Justification::centred);
    }
    else if (proc.assistant.markMode && assistantMode && r.contains (hoverPos))
    {
        g.setColour (juce::Colours::white.withAlpha (0.5f));
        g.drawVerticalLine ((int) hoverPos.x, r.getY(), r.getBottom());
        g.setFont (juce::FontOptions (11.5f));
        g.drawText (freqText (freqAt (hoverPos.x)) + T ("  (clic para marcar)"), (int) hoverPos.x + 4, (int) r.getBottom() - 16, 160, 14, juce::Justification::centredLeft);
    }
}

void SpectrumView::mouseMove (const juce::MouseEvent& e)
{
    hoverPos = e.position;
    hoverNode = hitNode (e.position);
    hoverZone = hoverNode < 0 ? hitZone (e.position) : -1;
    setMouseCursor (hoverNode >= 0 ? juce::MouseCursor::DraggingHandCursor
                    : hoverZone >= 0 ? juce::MouseCursor::LeftRightResizeCursor
                    : proc.assistant.markMode && assistantMode ? juce::MouseCursor::CrosshairCursor
                                                               : juce::MouseCursor::NormalCursor);
    if (onHelp)
        onHelp (hoverNode >= 0 ? "nodes" : hoverZone == 0 ? "zone_lo" : hoverZone == 1 ? "zone_hi"
                : proc.assistant.markMode && assistantMode ? "assistant_mark" : "spectrum");
}

void SpectrumView::mouseExit (const juce::MouseEvent&)
{
    hoverNode = hoverZone = -1;
    hoverPos = { -1.0f, -1.0f };
}

void SpectrumView::mouseDown (const juce::MouseEvent& e)
{
    const int n = hitNode (e.position);
    if (n >= 0 && ! e.mods.isPopupMenu())
    {
        drag = Node;
        dragNode = n;
        for (auto* s : { "_freq", "_gain" })
            if (auto* p = proc.state.getParameter ("n" + juce::String (n + 1) + s)) p->beginChangeGesture();
        return;
    }
    const int z = hitZone (e.position);
    if (z >= 0)
    {
        drag = z == 0 ? ZoneLo : ZoneHi;
        if (auto* p = proc.state.getParameter (z == 0 ? "zone_lo" : "zone_hi")) p->beginChangeGesture();
        return;
    }
    if (assistantMode && proc.assistant.markMode && plot().contains (e.position))
    {
        auto& m = proc.assistant.markers;
        if (e.mods.isPopupMenu())
        {
            if (const int i = hitMarker (e.position); i >= 0) m.erase (m.begin() + i);
        }
        else if (m.size() < 6)
            m.push_back (freqAt (e.position.x));
        if (onMarkersChanged) onMarkersChanged();
    }
}

void SpectrumView::mouseDrag (const juce::MouseEvent& e)
{
    auto set = [this] (const juce::String& id, float v)
    {
        if (auto* p = proc.state.getParameter (id)) p->setValueNotifyingHost (p->convertTo0to1 (v));
    };
    if (drag == Node)
    {
        const juce::String n = "n" + juce::String (dragNode + 1);
        set (n + "_freq", freqAt (e.position.x));
        set (n + "_gain", emphAt (e.position.y));
    }
    else if (drag == ZoneLo) set ("zone_lo", juce::jlimit (20.0f, 4000.0f, freqAt (e.position.x)));
    else if (drag == ZoneHi) set ("zone_hi", juce::jlimit (1000.0f, 20000.0f, freqAt (e.position.x)));
}

void SpectrumView::mouseUp (const juce::MouseEvent&)
{
    if (drag == Node)
        for (auto* s : { "_freq", "_gain" })
            if (auto* p = proc.state.getParameter ("n" + juce::String (dragNode + 1) + s)) p->endChangeGesture();
    if (drag == ZoneLo || drag == ZoneHi)
        if (auto* p = proc.state.getParameter (drag == ZoneLo ? "zone_lo" : "zone_hi")) p->endChangeGesture();
    drag = None;
    dragNode = -1;
}

void SpectrumView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (const int n = hitNode (e.position); n >= 0)
        proc.setParam ("n" + juce::String (n + 1) + "_gain", 0.0f);
}

void SpectrumView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const int n = hitNode (e.position);
    if (n <= 0 || n >= txsm::kNodes - 1) return;
    const juce::String id = "n" + juce::String (n + 1) + "_q";
    const float q = proc.state.getRawParameterValue (id)->load();
    proc.setParam (id, juce::jlimit (0.3f, 8.0f, q * std::pow (1.15f, w.deltaY * 4.0f)));
}
