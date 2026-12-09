#pragma once

#include "SmoothAssistant.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

namespace txsm
{

/** Reglas del Asistente: perfiles.json incrustado o la copia del usuario en
    Documentos/TxSound/Smooth/Asistente/perfiles.json (si existe, manda la copia). */
struct Rules
{
    static juce::File userFile();
    static juce::var load (juce::String* originOut = nullptr);
    static std::vector<assist::Profile> profiles (const juce::var& rules);
    static std::vector<assist::Objective> objectives (const juce::var& rules);
};

inline juce::String u8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

/**
    Asistente de TxSound Smooth: captura la entrada del plugin (estéreo), analiza en un hilo
    aparte y guarda el último informe. Vive en el procesador: sobrevive a cerrar el editor.

    La memoria de la captura se reserva en el hilo de mensajes al pulsar «Aprender»; el hilo de
    audio solo copia muestras y se salta los bloques en silencio digital (transporte parado).
*/
class AssistantEngine : public juce::ChangeBroadcaster,
                        private juce::Thread,
                        private juce::AsyncUpdater
{
public:
    AssistantEngine();
    ~AssistantEngine() override;

    static constexpr double maxSeconds = 45.0, minSeconds = 3.0;

    // ---- Captura ---------------------------------------------------------------------
    void prepare (double sampleRate, int numChannels);
    void pushAudio (const float* const* channels, int numChannels, int numSamples);   // hilo de audio
    void startCapture();
    void stopCapture();
    bool isCapturing() const { return armed.load(); }
    double capturedSeconds() const;
    bool captureFull() const;

    // ---- Análisis (hilo de mensajes) -------------------------------------------------
    bool analyseCapture (const Params& current);
    bool analyseFile (const juce::File& file, const Params& current);
    bool compareCurrent (const Params& current);   // modo alumno
    bool isBusy() const { return isThreadRunning(); }
    juce::String getStatus() const;

    assist::Report* getReport() { return report.get(); }
    bool hasStudentOutcome() const { return studentValid; }
    const assist::Outcome& getStudentOutcome() const { return studentOutcome; }

    // Ajustes del panel (duran lo que dura el plugin)
    juce::String sourceId { "locucion" }, objectiveId { "equilibrado" };
    bool studentMode = false, showGhosts = true, compared = false, markMode = false;
    std::vector<float> markers;   // resonancias marcadas por el alumno (Hz)

    juce::var rules;
    juce::String rulesOrigin;
    std::vector<assist::Profile> profiles;
    std::vector<assist::Objective> objectives;
    void reloadRules();

private:
    enum class Job { None, Advise, AdviseFile, Compare };
    void run() override;
    void handleAsyncUpdate() override;
    bool launch (Job j, const Params& current);

    juce::AudioBuffer<float> capture;
    std::atomic<int> capPos { 0 };
    std::atomic<bool> armed { false }, writing { false };
    double captureRate = 48000.0, hostRate = 48000.0;
    int hostChannels = 2;

    Job job = Job::None;
    assist::Audio workAudio;
    double workRate = 48000.0;
    juce::File workFile;
    juce::String workOrigin;
    Params workParams;
    assist::Profile workProfile;
    assist::Objective workObjective;

    juce::CriticalSection resultLock;
    std::unique_ptr<assist::Report> pendingReport, report;
    assist::Outcome pendingStudent, studentOutcome;
    bool pendingStudentValid = false, studentValid = false;
    juce::String status;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AssistantEngine)
};

} // namespace txsm
