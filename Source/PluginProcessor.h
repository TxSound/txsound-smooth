#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "dsp/Smooth.h"
#include "dsp/DemoGate.h"
#include "assistant/AssistantEngine.h"
#include "licensing/License.h"
#include "ui/Text.h"

struct SmoothLicence : tx::lic::Manager
{
    SmoothLicence() : Manager ("smooth") {}
};

/**
    TxSound Smooth: supresor dinámico de resonancias (STFT). Detecta lo que sobresale de su
    entorno en cada instante y lo atenúa solo mientras sobresale. Asistente con modo alumno y
    Analizador (tipo Plugin Doctor) de txsound-common.
*/
class SmoothProcessor : public juce::AudioProcessor
{
public:
    SmoothProcessor();
    ~SmoothProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void reset() override { engine.reset(); }
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "TxSound Smooth"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    /** Ajustes actuales como Params del motor (para el Asistente y el Analizador). */
    txsm::Params currentParams() const;
    /** Pone un parámetro en su valor real, avisando al host. */
    void setParam (const juce::String& id, float value);

    struct Preset
    {
        const char* name;
        const char* help;
        std::vector<std::pair<const char*, float>> values;   // los que no aparecen vuelven a su valor por defecto
    };
    static const std::vector<Preset>& presets();
    void applyPreset (int index);

    juce::AudioProcessorValueTreeState state;
    juce::SharedResourcePointer<SmoothLicence> licence;

    /** Texto para el pie de ventana: cuenta atras de la gracia de 5 min o aviso de degradacion. */
    juce::String demoStatusText() const
    {
        if (licence->isLicensed()) return {};
        if (demoGate.graceActive())
        {
            const int s = demoGate.secondsLeftInGrace();
            return tx::T ("completo ") + juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2) + tx::T (" mas");
        }
        return tx::T ("degradado (silencio breve cada minuto)");
    }

    txsm::Engine engine;
    txsm::AssistantEngine assistant;

    std::atomic<float> inVu { -20.0f }, outVu { -20.0f };
    // Medidores por canal (dBFS): el pico se acumula desde la última lectura (la interfaz lo recoge con exchange)
    std::atomic<float> inPeakDb[2] { { -120.0f }, { -120.0f } }, outPeakDb[2] { { -120.0f }, { -120.0f } };
    std::atomic<float> inRmsDb[2] { { -120.0f }, { -120.0f } }, outRmsDb[2] { { -120.0f }, { -120.0f } };
    std::atomic<int> meterChannels { 2 };
    std::atomic<bool> keyConnected { false };
    std::atomic<int> latencySamples { 0 };
    std::atomic<double> currentRate { 48000.0 };
    float uiScale = 1.0f;
    int uiTab = 0;

private:
    txsm::Params readParams() const;

    // Punteros a los valores de los parámetros (el hilo de audio no crea cadenas)
    struct Raw
    {
        std::atomic<float>* depth = nullptr, *selectivity = nullptr, *sharpness = nullptr, *attack = nullptr, *release = nullptr,
                          * zoneLo = nullptr, *zoneHi = nullptr, *character = nullptr, *stereo = nullptr, *link = nullptr,
                          * detection = nullptr, *delta = nullptr, *mix = nullptr, *output = nullptr;
        std::atomic<float>* freq[txsm::kNodes] {}, *gain[txsm::kNodes] {}, *q[txsm::kNodes] {};
    } raw;

    tx::DemoGate demoGate;
    double vuIn = 0.0, vuOut = 0.0, vuCoef = 0.0;
    double rmsIn[2] {}, rmsOut[2] {};
    void measure (const juce::AudioBuffer<float>& b, int nc, int n, double* rmsState,
                  std::atomic<float>* peakDb, std::atomic<float>* rmsDb);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SmoothProcessor)
};
