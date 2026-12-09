#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

/**
    Vista principal de TxSound Smooth: espectro de entrada y salida, curva de atenuación en
    tiempo real (naranja, colgando de arriba), zona de actuación y curva de énfasis con sus seis
    nodos arrastrables. En el Asistente muestra además las resonancias detectadas, la propuesta
    (líneas naranjas discontinuas) y las marcas del alumno.

    Ratón: arrastrar un nodo (frecuencia y sensibilidad), rueda sobre un nodo (Q), doble clic
    (sensibilidad a 0 dB); arrastrar los bordes de la zona. En modo «Marcar»: clic = marca,
    clic derecho sobre una marca = quitarla.
*/
class SpectrumView : public juce::Component, private juce::Timer
{
public:
    explicit SpectrumView (SmoothProcessor&);

    std::function<void (const juce::String&)> onHelp;   // id de ayuda bajo el ratón
    std::function<void()> onMarkersChanged;
    bool assistantMode = false;                          // dibuja resonancias, propuesta y marcas

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseExit (const juce::MouseEvent&) override;

    static juce::String freqText (float hz);

private:
    void timerCallback() override;
    juce::Rectangle<float> plot() const;
    float xFor (float hz) const;
    float freqAt (float x) const;
    float ySpec (float db) const;
    float yRed (float db) const;
    float yEmph (float db) const;
    float emphAt (float y) const;
    float pv (const char* id) const;
    juce::Point<float> nodePos (int i) const;
    int hitNode (juce::Point<float>) const;
    int hitZone (juce::Point<float>) const;
    int hitMarker (juce::Point<float>) const;
    bool proposalVisible() const;

    SmoothProcessor& proc;
    txsm::Engine::Display disp;
    std::array<float, txsm::Engine::displayPoints> inS {}, outS {}, redS {}, keyS {};
    bool keyValid = false, hasData = false;

    enum Drag { None, Node, ZoneLo, ZoneHi };
    Drag drag = None;
    int dragNode = -1, hoverNode = -1, hoverZone = -1;
    juce::Point<float> hoverPos { -1.0f, -1.0f };
};
