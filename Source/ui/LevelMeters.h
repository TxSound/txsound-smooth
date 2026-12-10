#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "ui/TXLookAndFeel.h"

/**
    Panel de medidores de Smooth: entrada L/R, reducción de ganancia y salida L/R.
    - Barras de nivel: relleno = RMS (integración de 300 ms), marca = pico con retención.
    - Barra de reducción (naranja, colgada desde arriba): relleno = reducción media, marca = máxima.
    - Lecturas numéricas bajo cada barra; clic en el panel para borrar las retenciones.
    Todo el dibujo se adapta al tamaño del componente (sin proporciones fijas).
*/
class LevelMeters : public juce::Component
{
public:
    struct Snapshot
    {
        float inPeak[2] { -120.0f, -120.0f }, inRms[2] { -120.0f, -120.0f };
        float outPeak[2] { -120.0f, -120.0f }, outRms[2] { -120.0f, -120.0f };
        float grMean = 0.0f, grMax = 0.0f;
        int channels = 2;
    };

    /** Llamar desde el temporizador del editor (~20 Hz). */
    void update (const Snapshot& s, float dtSeconds)
    {
        channels = s.channels;
        const float fall = 22.0f * dtSeconds;       // dB/s de caída del RMS
        const float peakFall = 16.0f * dtSeconds;   // dB/s de caída de la marca de pico (tras la retención)
        auto follow = [fall] (float& d, float v) { d = v > d ? v : juce::jmax (v, d - fall); };

        for (int c = 0; c < 2; ++c)
        {
            follow (bars[c].rms, s.inRms[c]);
            follow (bars[2 + c].rms, s.outRms[c]);
            const float pk[2] { s.inPeak[c], s.outPeak[c] };
            for (int k = 0; k < 2; ++k)
            {
                auto& b = bars[k * 2 + c];
                if (pk[k] >= b.peak) { b.peak = pk[k]; b.hold = 1.5f; }
                else if ((b.hold -= dtSeconds) <= 0.0f) b.peak = juce::jmax (pk[k], b.peak - peakFall);
                b.maxPeak = juce::jmax (b.maxPeak, pk[k]);
                if (pk[k] > -0.1f) b.clip = true;
            }
        }
        follow (grMeanDisp, s.grMean);
        if (s.grMax >= grMaxDisp) { grMaxDisp = s.grMax; grHold = 1.5f; }
        else if ((grHold -= dtSeconds) <= 0.0f) grMaxDisp = juce::jmax (s.grMax, grMaxDisp - peakFall);
        grMaxEver = juce::jmax (grMaxEver, s.grMax);
        repaint();
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        for (auto& b : bars) { b.maxPeak = -120.0f; b.clip = false; }
        grMaxEver = 0.0f;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        using namespace juce;
        auto area = getLocalBounds().toFloat();
        const float labelH = 14.0f, valueH = 14.0f;
        auto bottom = area.removeFromBottom (labelH + valueH);
        auto valueRow = bottom.removeFromTop (valueH);
        auto nameRow = bottom;

        // Cinco columnas: IN L, IN R, GR, OUT L, OUT R (escala dB en el hueco central de la reducción)
        const float scaleW = 24.0f;
        const float colW = (area.getWidth() - scaleW) / 5.0f;
        auto colX = [&] (int i) { return area.getX() + colW * i + (i >= 3 ? scaleW : 0.0f); };

        const float top = area.getY() + 4.0f, bot = area.getBottom() - 2.0f;
        auto yFor = [&] (float db)   // nivel: -60..0 dBFS
        {
            return jmap (jlimit (-60.0f, 0.0f, db), -60.0f, 0.0f, bot, top);
        };

        struct Col { int slot; int bar; };   // bar: 0 IN L, 1 IN R, -1 reducción, 2 OUT L, 3 OUT R
        const Col cols[] { { 0, 0 }, { 1, 1 }, { 2, -1 }, { 3, 2 }, { 4, 3 } };

        auto num = [] (float v) { return String (v, 1).replace (".", ","); };
        g.setFont (FontOptions (10.5f));
        for (auto& col : cols)
        {
            auto cell = Rectangle<float> (colX (col.slot), area.getY(), colW, area.getHeight()).reduced (3.0f, 0.0f);
            auto well = cell.withTrimmedTop (2.0f).withTrimmedBottom (0.0f);
            txui::drawWell (g, well, 3.0f);
            auto inner = well.reduced (3.0f, 3.0f);

            if (col.bar < 0)
            {
                // Reducción: 0 dB arriba, -24 dB abajo
                const float maxDb = 24.0f;
                auto yGr = [&] (float db) { return jmap (jlimit (0.0f, maxDb, db), 0.0f, maxDb, inner.getY(), inner.getBottom()); };
                for (float db : { 3.0f, 6.0f, 12.0f, 18.0f })
                {
                    g.setColour (Colours::white.withAlpha (0.08f));
                    g.drawHorizontalLine ((int) yGr (db), inner.getX(), inner.getRight());
                }
                g.setColour (txui::warm.withAlpha (0.85f));
                g.fillRect (Rectangle<float> (inner.getX(), inner.getY(), inner.getWidth(), jmax (0.0f, yGr (grMeanDisp) - inner.getY())));
                g.setColour (txui::warm.brighter (0.5f));
                const float ym = yGr (grMaxDisp);
                g.fillRect (Rectangle<float> (inner.getX() - 1.0f, ym - 1.0f, inner.getWidth() + 2.0f, 2.0f));
                g.setColour (txui::warm);
                g.drawText ("GR", nameRow.withX (cell.getX()).withWidth (cell.getWidth()), Justification::centred);
                g.setColour (grMaxEver > 0.05f ? txui::text : txui::dim);
                g.drawText (grMaxDisp > 0.05f ? "-" + num (grMaxDisp) : String ("0,0"),
                            valueRow.withX (cell.getX() - 2.0f).withWidth (cell.getWidth() + 4.0f), Justification::centred);
                continue;
            }

            auto& b = bars[col.bar];
            const bool inactive = (col.bar % 2 == 1) && channels < 2;
            const float alpha = inactive ? 0.25f : 1.0f;
            for (float db : { -6.0f, -12.0f, -18.0f, -24.0f, -36.0f, -48.0f })
            {
                g.setColour (Colours::white.withAlpha (0.06f));
                g.drawHorizontalLine ((int) yFor (db), inner.getX(), inner.getRight());
            }
            // Relleno RMS con degradado verde → ámbar → rojo en la escala absoluta
            const float yRms = yFor (b.rms);
            ColourGradient grad (txui::hot, 0.0f, yFor (0.0f), txui::ok, 0.0f, yFor (-24.0f), false);
            grad.addColour (0.12, txui::warm);
            g.setGradientFill (grad);
            g.setOpacity (alpha);
            g.fillRect (Rectangle<float> (inner.getX(), yRms, inner.getWidth(), jmax (0.0f, inner.getBottom() - yRms)));
            // Marca de pico
            const float yPk = yFor (b.peak);
            g.setColour ((b.peak > -1.0f ? txui::hot : txui::text).withAlpha (alpha));
            g.fillRect (Rectangle<float> (inner.getX() - 1.0f, yPk - 1.0f, inner.getWidth() + 2.0f, 2.0f));
            // Aviso de saturación
            if (b.clip)
            {
                g.setColour (txui::hot);
                g.fillRect (Rectangle<float> (inner.getX(), well.getY() + 0.5f, inner.getWidth(), 3.0f));
            }

            g.setColour (txui::dim.withAlpha (alpha));
            const String name = col.bar < 2 ? String (col.bar == 0 ? "IN L" : "IN R") : String (col.bar == 2 ? "OUT L" : "OUT R");
            g.drawText (name, nameRow.withX (cell.getX() - 3.0f).withWidth (cell.getWidth() + 6.0f), Justification::centred);
            g.setColour ((b.clip ? txui::hot : txui::text).withAlpha (alpha));
            g.drawText (b.maxPeak > -100.0f ? num (b.maxPeak) : String ("--"),
                        valueRow.withX (cell.getX() - 4.0f).withWidth (cell.getWidth() + 8.0f), Justification::centred);
        }

        // Escala dBFS, entre la reducción y la salida
        g.setColour (txui::dim);
        g.setFont (FontOptions (9.5f));
        const float sx = colX (3) - scaleW * 0.5f - 2.0f + 2.0f;
        for (float db : { 0.0f, -12.0f, -24.0f, -36.0f, -48.0f })
            g.drawText (String ((int) db), Rectangle<float> (sx - 11.0f, yFor (db) - 6.0f, 22.0f, 12.0f), Justification::centred);
    }

private:
    struct Bar { float rms = -120.0f, peak = -120.0f, hold = 0.0f, maxPeak = -120.0f; bool clip = false; };
    Bar bars[4];                   // 0 IN L, 1 IN R, 2 OUT L, 3 OUT R
    float grMeanDisp = 0.0f, grMaxDisp = 0.0f, grHold = 0.0f, grMaxEver = 0.0f;
    int channels = 2;
};
