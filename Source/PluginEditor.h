#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "ui/HelpLibrary.h"
#include "ui/SmoothLookAndFeel.h"
#include "ui/SpectrumView.h"
#include "ui/AssistantPanel.h"
#include "ui/SmoothDoctor.h"
#include "ui/DoctorView.h"
#include "ui/LevelMeters.h"
#include "ui/AboutWindow.h"
#include "ui/LicenceWindow.h"
#include "ui/LicenceFooter.h"
#include "ui/GainMatchBar.h"
#include "ui/ABBar.h"
#include "ui/EditionLayer.h"
#include <map>
#include "ui/Logo.h"

/** Contenido del plugin a tamaño de diseño; el editor lo escala. */
class SmoothPanel : public juce::Component, private juce::Timer
{
public:
    static constexpr int footerHeight = tx::LicenceFooter::preferredHeight;
    static constexpr int designWidth = 1280, designHeight = 840 + footerHeight + tx::EditionLayer::stripHeight;

    explicit SmoothPanel (SmoothProcessor&);
    ~SmoothPanel() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseEnter (const juce::MouseEvent&) override;

    void setTab (int tab);
    tx::AboutButton aboutButton;

private:
    using SliderAtt = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAtt  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAtt = juce::AudioProcessorValueTreeState::ButtonAttachment;

    void timerCallback() override;
    void showHelpFor (const juce::String& id);
    void addKnob (const char* id);
    void addCombo (const char* id, juce::ComboBox& box, juce::Label& label);
    void layoutKnobs (juce::Rectangle<int> area, std::initializer_list<const char*> ids);
    void updateGhosts();
    void flashSection (const juce::String& section);

    SmoothProcessor& proc;
    SmoothLookAndFeel lnf;
    HelpLibrary help;
    tx::Logo logo;

    juce::TextButton tabButtons[3];
    juce::ComboBox presetBox, characterBox, stereoBox, detectionBox;
    juce::Label characterLabel, stereoLabel, detectionLabel;
    juce::ToggleButton deltaButton { juce::String::fromUTF8 ("Delta: escuchar lo que se quita") };
    juce::TextButton licenceButton;

    SpectrumView spectrum;
    AssistantPanel assistantPanel;
    SmoothDoctorHost doctorHost;
    tx::DoctorView doctor;
    LevelMeters meters;

    std::map<juce::String, std::unique_ptr<juce::Slider>> knobs;
    std::map<juce::String, std::unique_ptr<juce::Label>> knobLabels;
    std::vector<std::unique_ptr<SliderAtt>> sliderAtts;
    std::vector<std::unique_ptr<ComboAtt>> comboAtts;
    std::unique_ptr<ButtonAtt> deltaAtt;

    juce::Label helpTitle, helpLive;
    juce::TextEditor helpText;
    juce::String helpId;
    int tab = 0, flashTicks = 0;

    juce::Rectangle<int> headerArea, detArea, actArea, zoneArea, modeArea, outArea, meterArea, helpArea;

    // Pie de ventana con el estado de la licencia (comun a la suite)
    tx::LicenceFooter footer { *proc.licence, [this] { tx::styleLicenceButton (licenceButton, *proc.licence); resized(); } };
    tx::GainMatchBar gainMatchBar { proc.state, proc.gainMatch };
    tx::ABBar abBar { proc.ab };          // solo Pro
    tx::EditionLayer edition { *this, *proc.licence, proc.transport, proc.getName() };   // franja EDU, bloqueo y cartel: el ultimo

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SmoothPanel)
};

class SmoothEditor : public juce::AudioProcessorEditor
{
public:
    explicit SmoothEditor (SmoothProcessor&);
    void resized() override;

private:
    SmoothProcessor& proc;
    SmoothPanel panel;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SmoothEditor)
};
