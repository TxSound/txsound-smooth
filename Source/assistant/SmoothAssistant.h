// SmoothAssistant.h — análisis de resonancias y propuestas del Asistente de TxSound Smooth.
// C++ puro (sin JUCE): textos en UTF-8 (std::string). Lo usan el plugin y las pruebas.
#pragma once

#include "dsp/Smooth.h"
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace txsm::assist
{

using Audio = std::vector<std::vector<float>>;   // canales (1 o 2)
using ExitFn = std::function<bool()>;
using ProgressFn = std::function<void (const std::string&)>;

/** Perfil de fuente (Resources/assistant/perfiles.json, sección «fuentes»). */
struct Profile
{
    std::string id = "locucion", name = "Locución";
    bool voice = true;
    float zoneLo = 250.0f, zoneHi = 12000.0f;
    float sharpness = 45.0f, sharpMin = 25.0f, sharpMax = 70.0f;
    float attackMs = 5.0f, releaseMs = 60.0f;
    int character = 0;                                     // 0 suave, 1 duro
    float depthMin = 3.0f, depthMax = 9.0f;
    float selMin = 3.0f, selMax = 8.0f;
    float harshLo = 2000.0f, harshHi = 6000.0f;            // zona típica de aspereza de esta fuente
    bool sibilanceApart = true;                            // las sibilantes, mejor con un de-esser
    std::string note;
};

/** Objetivo (sección «objetivos»): cuánto se quiere notar el proceso. */
struct Objective
{
    std::string id = "equilibrado", name = "Equilibrado";
    float treatPercent = 6.0f;      // % de celdas tiempo-frecuencia de la zona que se tratan
    float residualDb = 6.0f;        // aspereza (p99 del exceso) que se quiere dejar como máximo
    float maxMeanReductionDb = 2.0f;
    float depthScale = 0.8f;
};

struct Resonance
{
    float freqHz = 0.0f, widthOct = 0.0f;
    float persistence = 0.0f;       // fracción del tiempo con señal en que sobresale
    float meanExcessDb = 0.0f;      // cuánto sobresale de media cuando aparece
    float peakExcessDb = 0.0f;      // p95 de su exceso
    bool fixed = false;             // casi siempre presente: mejor una EQ estática
};

/** Medida de aspereza con unos ajustes de detección fijos (para comparar antes y después). */
struct Measure
{
    bool valid = false;
    float harshnessDb = 0.0f;       // aspereza: p99 del exceso en la zona, partes con señal
    float peakDb = 0.0f;            // p99,9
    float treatedPercent = 0.0f;    // % de celdas con exceso > 6 dB
    float activeRmsDb = -200.0f;
    std::vector<float> excessHist;  // histograma del exceso (de −30 a +40 dB, pasos de 0,1)
    float percentile (float pct) const;
};

struct Analysis
{
    bool valid = false;
    std::string error;
    double seconds = 0.0, sampleRate = 48000.0;
    int channels = 1;
    float peakDb = -200.0f, activeRmsDb = -200.0f, noiseFloorDb = -200.0f, activeFraction = 0.0f;
    float f0LowHz = 0.0f, f0MedHz = 0.0f;       // voces
    float correlation = 1.0f, lrDiffDb = 0.0f;  // estéreo
    float sibilanceDb = -100.0f;                // voces: p95 de (5–11 kHz − 200 Hz–3 kHz)
    Measure measure;                            // con la zona y la nitidez del perfil
    std::vector<Resonance> resonances;          // ordenadas por importancia
    std::vector<float> ltasHz, ltasDb;          // espectro medio (para dibujar)
};

struct Outcome
{
    bool valid = false;
    float harshnessDb = 0.0f, peakDb = 0.0f, treatedPercent = 0.0f;
    float meanReductionDb = 0.0f;               // energía quitada en la zona
    float lowChangeDb = 0.0f, midChangeDb = 0.0f, highChangeDb = 0.0f;   // < 500 Hz, 0,5–4 kHz, > 4 kHz
    std::vector<float> worstAfterDb;            // exceso p95 de cada resonancia detectada, después
};

struct Suggestion
{
    enum Kind { Action, NotNeeded, Optional, Warning, Info };
    std::string section;    // zona, deteccion, profundidad, tiempos, estereo, enfasis, fijas, voz, hallazgos, escucha
    std::string title, measured, proposal, reason;
    std::vector<std::pair<std::string, float>> params;   // id del parámetro del plugin -> valor real
    Kind kind = Action;
    bool applied = false, dismissed = false;
    bool appliesWithAll() const { return (kind == Action || kind == NotNeeded) && ! params.empty(); }
};

struct Report
{
    bool valid = false;
    std::string error;
    std::string sourceId, objectiveId, sourceName, objectiveName, origin;
    Analysis input;
    Measure base;          // la entrada, medida con la zona y la nitidez de la propuesta
    Params proposed;
    Outcome now, prop;
    std::vector<Suggestion> items;
    bool proposedValue (const std::string& paramId, float& value) const;
};

/** Análisis de la toma (zona y nitidez de medida = las del perfil). */
Analysis analyse (const Audio& audio, double sampleRate, const Profile& profile, const ExitFn& shouldExit = nullptr);

/** Aspereza medida con una zona y nitidez fijas (mono, partes con señal). */
Measure measureHarshness (const Audio& audio, double sampleRate, float zoneLo, float zoneHi, float sharpness,
                          const ExitFn& shouldExit = nullptr);

/** Procesa la toma con unos ajustes y mide el resultado (con la zona y nitidez de medida dadas). */
Outcome simulate (const Audio& audio, double sampleRate, const Params& p, float zoneLo, float zoneHi, float sharpness,
                  const std::vector<Resonance>& res, const ExitFn& shouldExit = nullptr);

/** Propuesta completa, verificada por simulación. current = ajustes actuales del plugin. */
Report advise (const Audio& audio, double sampleRate, const Profile& profile, const Objective& objective,
               const Params& current, const ExitFn& shouldExit = nullptr, const ProgressFn& progress = nullptr);

/** Fragmento de hasta 'seconds' con más señal (la simulación no pasa de ahí). */
Audio excerpt (const Audio& audio, double sampleRate, double seconds);

/** Parámetros del plugin <-> Params (los ids son los del plugin). */
std::vector<std::pair<std::string, float>> toParamList (const Params& p);
std::string noteName (float hz);

} // namespace txsm::assist
