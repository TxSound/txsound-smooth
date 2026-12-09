#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

/**
    Panel del Asistente de TxSound Smooth (columna derecha).

    Fuente y objetivo -> Aprender (captura la entrada mientras suena la pista) o analizar un
    archivo -> tabla Entrada / Tu ajuste / Propuesta y tarjetas con lo medido, la propuesta y el
    porqué. Modo alumno: oculta las propuestas y las resonancias; el alumno marca lo que oye en
    el espectro, ajusta Smooth y pulsa «Comparar con mi ajuste».
*/
class AssistantPanel : public juce::Component,
                       public juce::FileDragAndDropTarget,
                       private juce::ChangeListener,
                       private juce::Timer
{
public:
    explicit AssistantPanel (SmoothProcessor&);
    ~AssistantPanel() override;

    std::function<void()> onReportChanged;                    // valores fantasma, espectro
    std::function<void (const juce::String&)> onShowSection;  // «Ver»: resalta los mandos de esa sección

    void paint (juce::Graphics&) override;
    void resized() override;
    void markersChanged() { rebuildCards(); }

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dragOver = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragOver = false; repaint(); }
    void filesDropped (const juce::StringArray& files, int, int) override;

private:
    class Card;
    class CardList;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void rebuildCombos();
    void rebuildCards();
    void updateButtons();
    void apply (txsm::assist::Suggestion& s);
    void applyAll();
    void openRules();
    juce::String markersVerdict() const;

    SmoothProcessor& proc;
    txsm::AssistantEngine& engine;

    juce::Label sourceLabel, objLabel, status;
    juce::ComboBox sourceBox, objBox;
    juce::TextButton learnButton, fileButton { juce::String::fromUTF8 ("Analizar archivo…") }, rulesButton { "Editar reglas" };
    juce::ToggleButton studentToggle { "Modo alumno" }, ghostToggle { "Propuesta en mandos" }, markToggle { "Marcar resonancias" };
    juce::TextButton applyAllButton { "Aplicar todo" }, compareButton { "Comparar con mi ajuste" };
    juce::Viewport cardView;
    std::unique_ptr<CardList> cards;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Rectangle<int> summaryArea;
    bool dragOver = false;
};
