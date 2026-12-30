// Smooth.h — núcleo DSP de TxSound Smooth (supresor dinámico de resonancias).
// C++ puro, sin JUCE: lo usan el plugin, el Asistente (simulación), el Analizador y las pruebas.
//
// Funcionamiento (por trama STFT, raíz de Hann, salto N/8):
//   1. Espectro fino: media de potencia en una ventana logarítmica estrecha (Nitidez).
//   2. Base: media de potencia en una octava alrededor, sin la zona central (así la propia
//      resonancia no levanta su referencia y los valles entre armónicos no la hunden).
//   3. Exceso = fino − base + curva de énfasis. Lo que pasa de la Selectividad es «resonancia».
//   4. Atenuación objetivo según el carácter (suave/duro), limitada a la Profundidad y a la Zona.
//   5. Enlace entre canales, ataque/release por bin y ganancia aplicada al espectro.
// Con Profundidad 0 (o Mezcla 0 %) la salida es la entrada retrasada la latencia, bit a bit
// salvo el redondeo de la FFT (−130 dB).
#pragma once

#include "Fft.h"
#include <array>
#include <atomic>
#include <vector>

namespace txsm
{

enum class Stereo : int { LR = 0, MS, MidOnly, SideOnly };
enum class Character : int { Soft = 0, Hard };

inline constexpr int kNodes = 6;   // nodo 1 = estante de graves, 2–5 = campanas, 6 = estante de agudos

struct EmphNode
{
    float freqHz = 1000.0f, gainDb = 0.0f, q = 1.0f;
};

struct Params
{
    float depthDb = 6.0f;          // atenuación máxima por bin
    float selectivityDb = 4.0f;    // cuánto tiene que sobresalir sobre su entorno para actuar
    float sharpness = 50.0f;       // 0..100: anchura de lo que se considera una resonancia
    float attackMs = 5.0f, releaseMs = 80.0f;
    float zoneLoHz = 300.0f, zoneHiHz = 16000.0f;
    Character character = Character::Soft;
    Stereo stereo = Stereo::LR;
    float link = 1.0f;             // 0..1
    bool external = false;         // detectar con la llave (entrada lateral)
    bool delta = false;            // escuchar solo lo que se quita
    float mix = 1.0f;              // 0..1
    float outputDb = 0.0f;
    std::array<EmphNode, kNodes> emph {};

    Params();
    bool sameEmphasis (const Params& o) const;
};

/** Ancho de la ventana fina (octavas) para una nitidez 0..100: de 1/3 oct. a 1/24 oct. */
float fineWidthOct (float sharpness);

/** Curva de énfasis en dB a una frecuencia (los 6 nodos sumados). */
float emphasisDb (const std::array<EmphNode, kNodes>& nodes, double freqHz, double sampleRate);

/** Peso de la zona (0..1) con flancos de 1/3 de octava fuera de los límites. */
float zoneWeight (float freqHz, float loHz, float hiHz);

/** Tamaño de FFT según la frecuencia de muestreo (~43–46 ms en todas). */
int fftSizeFor (double sampleRate);

//==============================================================================
/** Detector espectral (también lo usa el análisis del Asistente). Sin estado en el tiempo. */
class Detector
{
public:
    void prepare (int fftSize, double sampleRate);
    void setShape (float sharpness);                                  // recalcula ventanas si cambia
    void setEmphasis (const std::array<EmphNode, kNodes>& nodes);     // recalcula la curva por bin

    int numBins() const { return K; }
    float binHz (int k) const { return (float) (k * sr / N); }

    /** powerDb: potencia por bin en dBFS (senoidal a fondo de escala = 0 dB).
        Rellena fineDb y excessDb (sin énfasis en excessRaw si no es nulo). */
    void excess (const float* powerLin, float* fineDb, float* excessDb, float* excessRaw = nullptr);

    const std::vector<float>& emphasisCurve() const { return emph; }

private:
    int N = 2048, K = 1025;
    double sr = 48000.0;
    float shapeFor = -1.0f;
    std::vector<int> fLo, fHi, bLo, bHi, cLo, cHi;
    std::vector<double> prefix;
    std::vector<float> emph;
};

//==============================================================================
class Engine
{
public:
    static constexpr int maxChannels = 2;
    static constexpr int displayPoints = 240;   // puntos logarítmicos de 20 Hz a 20 kHz

    void prepare (double sampleRate, int numChannels);
    void reset();
    void setParams (const Params& p);           // hilo de audio: sin reservas de memoria
    const Params& getParams() const { return params; }

    /** io: canales de la pista (1 o 2), en su sitio. key: entrada lateral (puede ser nula). */
    void process (float* const* io, int numChannels, const float* const* key, int numKey, int numSamples);

    int getLatency() const { return N; }
    int getFftSize() const { return N; }
    double getSampleRate() const { return sr; }

    // ---- Para la interfaz (se leen desde el hilo de mensajes) ----------------------
    struct Display
    {
        std::array<float, displayPoints> inDb {}, outDb {}, redDb {}, keyDb {};
        bool keyValid = false;
    };
    /** Copia la última trama si hay una nueva (no bloquea al audio). */
    bool readDisplay (Display& out);
    static float displayFreq (int i);           // Hz del punto i

    std::atomic<float> meanReductionDb { 0.0f };   // ponderada por energía (zona)
    std::atomic<float> maxReductionDb { 0.0f };
    std::atomic<float> peakFreqHz { 0.0f };        // donde más atenúa ahora
    std::atomic<bool> keyActive { false };

private:
    void processFrame();
    void computeReduction (const float* power, float* target);

    Params params;
    double sr = 48000.0;
    int numCh = 2, N = 2048, hop = 256, K = 1025;
    Fft fft;
    Detector det;
    std::vector<float> window, binZone;
    float olaNorm = 1.0f, ampScale = 1.0f;

    // Señales a procesar (L/R o M/S) y llave, en anillos alineados
    std::vector<float> inBuf[maxChannels], outBuf[maxChannels], keyBuf;
    std::vector<float> dryRing[maxChannels];
    int pos = 0, dryPos = 0;
    bool keyThisFrame = false;

    std::vector<Cpx> spec[maxChannels], work;
    std::vector<float> power[maxChannels], keyPower, target[maxChannels], smoothRed[maxChannels], tmp, tmp2, fine, exc;
    float attCoef = 0.0f, relCoef = 0.0f, outGain = 1.0f, outNow = 1.0f, outCoef = 1.0f;

    // Pantalla
    std::vector<int> dispLo, dispHi;
    Display dispWork, dispShared;
    std::atomic_flag dispLock = ATOMIC_FLAG_INIT;
    std::atomic<bool> dispNew { false };
};

} // namespace txsm
