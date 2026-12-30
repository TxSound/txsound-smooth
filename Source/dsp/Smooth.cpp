#include "Smooth.h"
#include <algorithm>
#include <cstring>

namespace txsm
{

Params::Params()
{
    emph[0] = { 150.0f, 0.0f, 0.71f };
    emph[1] = { 500.0f, 0.0f, 1.0f };
    emph[2] = { 1500.0f, 0.0f, 1.0f };
    emph[3] = { 4000.0f, 0.0f, 1.0f };
    emph[4] = { 8000.0f, 0.0f, 1.0f };
    emph[5] = { 12000.0f, 0.0f, 0.71f };
}

bool Params::sameEmphasis (const Params& o) const
{
    for (int i = 0; i < kNodes; ++i)
        if (emph[(size_t) i].freqHz != o.emph[(size_t) i].freqHz || emph[(size_t) i].gainDb != o.emph[(size_t) i].gainDb
            || emph[(size_t) i].q != o.emph[(size_t) i].q)
            return false;
    return true;
}

float fineWidthOct (float sharpness)
{
    const float s = std::clamp (sharpness, 0.0f, 100.0f) / 100.0f;
    return (1.0f / 3.0f) * std::pow (2.0f, -3.0f * s);
}

int fftSizeFor (double sampleRate)
{
    if (sampleRate > 150000.0) return 8192;
    if (sampleRate > 75000.0)  return 4096;
    return 2048;
}

namespace
{
// Respuesta en dB de un biquad RBJ en una frecuencia
float biquadDb (int type, double f0, double gainDb, double q, double f, double sr)
{
    f0 = std::clamp (f0, 10.0, sr * 0.49);
    const double A = std::pow (10.0, gainDb / 40.0), w0 = 2.0 * kPi * f0 / sr;
    const double cw = std::cos (w0), sw = std::sin (w0), alpha = sw / (2.0 * std::max (0.1, q));
    double b0, b1, b2, a0, a1, a2;
    if (type == 0)        // estante de graves
    {
        const double s = 2.0 * std::sqrt (A) * alpha;
        b0 = A * ((A + 1) - (A - 1) * cw + s);
        b1 = 2 * A * ((A - 1) - (A + 1) * cw);
        b2 = A * ((A + 1) - (A - 1) * cw - s);
        a0 = (A + 1) + (A - 1) * cw + s;
        a1 = -2 * ((A - 1) + (A + 1) * cw);
        a2 = (A + 1) + (A - 1) * cw - s;
    }
    else if (type == 2)   // estante de agudos
    {
        const double s = 2.0 * std::sqrt (A) * alpha;
        b0 = A * ((A + 1) + (A - 1) * cw + s);
        b1 = -2 * A * ((A - 1) + (A + 1) * cw);
        b2 = A * ((A + 1) + (A - 1) * cw - s);
        a0 = (A + 1) - (A - 1) * cw + s;
        a1 = 2 * ((A - 1) - (A + 1) * cw);
        a2 = (A + 1) - (A - 1) * cw - s;
    }
    else                  // campana
    {
        b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A;
        a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A;
    }
    const double w = 2.0 * kPi * std::clamp (f, 1.0, sr * 0.5) / sr;
    const std::complex<double> z1 = std::polar (1.0, -w), z2 = z1 * z1;
    const auto num = b0 + b1 * z1 + b2 * z2, den = a0 + a1 * z1 + a2 * z2;
    return (float) (20.0 * std::log10 (std::abs (num) / std::max (1e-30, std::abs (den))));
}
}

float emphasisDb (const std::array<EmphNode, kNodes>& nodes, double freqHz, double sampleRate)
{
    float sum = 0.0f;
    for (int i = 0; i < kNodes; ++i)
    {
        const auto& n = nodes[(size_t) i];
        if (std::abs (n.gainDb) < 0.01f) continue;
        sum += biquadDb (i == 0 ? 0 : i == kNodes - 1 ? 2 : 1, n.freqHz, n.gainDb, n.q, freqHz, sampleRate);
    }
    return sum;
}

float zoneWeight (float f, float lo, float hi)
{
    if (f <= 0.0f) return 0.0f;
    const float edge = 1.0f / 3.0f;   // octavas
    float w = 1.0f;
    if (f < lo)
    {
        const float d = std::log2 (lo / f) / edge;
        w = d >= 1.0f ? 0.0f : 0.5f + 0.5f * std::cos ((float) kPi * d);
    }
    if (f > hi)
    {
        const float d = std::log2 (f / hi) / edge;
        w *= d >= 1.0f ? 0.0f : 0.5f + 0.5f * std::cos ((float) kPi * d);
    }
    return w;
}

//==============================================================================
void Detector::prepare (int fftSize, double sampleRate)
{
    N = fftSize;
    K = N / 2 + 1;
    sr = sampleRate;
    fLo.assign ((size_t) K, 0); fHi.assign ((size_t) K, 0);
    bLo.assign ((size_t) K, 0); bHi.assign ((size_t) K, 0);
    cLo.assign ((size_t) K, 0); cHi.assign ((size_t) K, 0);
    prefix.assign ((size_t) K + 1, 0.0);
    emph.assign ((size_t) K, 0.0f);

    // Base: una octava centrada en cada bin
    for (int k = 0; k < K; ++k)
    {
        const double c = std::max (1, k);
        bLo[(size_t) k] = std::clamp ((int) std::floor (c * std::pow (2.0, -0.5)), 1, K - 1);
        bHi[(size_t) k] = std::clamp ((int) std::ceil (c * std::pow (2.0, 0.5)), 1, K - 1);
    }
    shapeFor = -1.0f;
    setShape (50.0f);
}

void Detector::setShape (float sharpness)
{
    if (sharpness == shapeFor) return;
    shapeFor = sharpness;
    const double w = fineWidthOct (sharpness);
    const double lo = std::pow (2.0, -w / 2.0), hi = std::pow (2.0, w / 2.0);
    for (int k = 0; k < K; ++k)
    {
        const double c = std::max (1, k);
        fLo[(size_t) k] = std::clamp ((int) std::lround (c * lo), 1, std::max (1, k));
        fHi[(size_t) k] = std::clamp ((int) std::lround (c * hi), std::max (1, k), K - 1);
    }
    // Zona central que no cuenta para la base: la ventana fina, con un mínimo de 1/8 de octava
    const double cw = std::clamp (w * 1.5, 1.0 / 8.0, 0.5);
    for (int k = 0; k < K; ++k)
    {
        const double c = std::max (1, k);
        cLo[(size_t) k] = std::clamp ((int) std::lround (c * std::pow (2.0, -cw / 2.0)), bLo[(size_t) k], std::max (1, k));
        cHi[(size_t) k] = std::clamp ((int) std::lround (c * std::pow (2.0, cw / 2.0)), std::max (1, k), bHi[(size_t) k]);
    }
}

void Detector::setEmphasis (const std::array<EmphNode, kNodes>& nodes)
{
    for (int k = 0; k < K; ++k)
        emph[(size_t) k] = emphasisDb (nodes, std::max (1.0, k * sr / N), sr);
}

void Detector::excess (const float* p, float* fineDb, float* excessDb, float* excessRaw)
{
    // Fino y base en potencia (no en dB): un peine de armónicos no se confunde con resonancias,
    // porque los valles entre armónicos no hunden la referencia.
    prefix[0] = 0.0;
    for (int k = 0; k < K; ++k) prefix[(size_t) k + 1] = prefix[(size_t) k] + p[k];
    for (int k = 0; k < K; ++k)
    {
        const int a = fLo[(size_t) k], b = fHi[(size_t) k];
        const double fine = (prefix[(size_t) b + 1] - prefix[(size_t) a]) / (double) (b - a + 1);
        const int ba = bLo[(size_t) k], bb = bHi[(size_t) k], ca = cLo[(size_t) k], cb = cHi[(size_t) k];
        const int count = (bb - ba + 1) - (cb - ca + 1);
        const double sum = (prefix[(size_t) bb + 1] - prefix[(size_t) ba]) - (prefix[(size_t) cb + 1] - prefix[(size_t) ca]);
        const double base = count >= 2 ? std::max (0.0, sum) / count
                                       : (prefix[(size_t) bb + 1] - prefix[(size_t) ba]) / (double) (bb - ba + 1);
        fineDb[k] = (float) (10.0 * std::log10 (fine + 1e-20));
        const float raw = (float) (10.0 * std::log10 ((fine + 1e-20) / (base + 1e-20)));
        if (excessRaw != nullptr) excessRaw[k] = raw;
        excessDb[k] = raw + emph[(size_t) k];
    }
}

//==============================================================================
float Engine::displayFreq (int i)
{
    return 20.0f * std::pow (1000.0f, (float) i / (float) (displayPoints - 1));
}

void Engine::prepare (double sampleRate, int numChannels)
{
    sr = sampleRate > 0.0 ? sampleRate : 48000.0;
    numCh = std::clamp (numChannels, 1, maxChannels);
    N = fftSizeFor (sr);
    hop = N / 8;
    K = N / 2 + 1;
    fft.prepare (N);
    det.prepare (N, sr);

    window.resize ((size_t) N);
    double sum = 0.0;
    for (int i = 0; i < N; ++i)
    {
        window[(size_t) i] = (float) std::sqrt (0.5 - 0.5 * std::cos (2.0 * kPi * i / N));   // raíz de Hann periódica
        sum += window[(size_t) i];
    }
    ampScale = (float) (2.0 / sum);
    // Normalización de la suma solapada: análisis × síntesis = Hann, y sum_m w²(n + m·hop) es
    // constante (4 con salto N/8); se calcula en n = 0
    {
        double c = 0.0;
        for (int m = 0; m < N / hop; ++m) { const double w = window[(size_t) (m * hop)]; c += w * w; }
        olaNorm = (float) (1.0 / c);
    }

    for (int c = 0; c < maxChannels; ++c)
    {
        inBuf[c].assign ((size_t) N, 0.0f);
        outBuf[c].assign ((size_t) N, 0.0f);
        dryRing[c].assign ((size_t) N, 0.0f);
        spec[c].assign ((size_t) K, {});
        power[c].assign ((size_t) K, 0.0f);
        target[c].assign ((size_t) K, 0.0f);
        smoothRed[c].assign ((size_t) K, 0.0f);
    }
    keyBuf.assign ((size_t) N, 0.0f);
    keyPower.assign ((size_t) K, 0.0f);
    work.assign ((size_t) N, {});
    tmp.assign ((size_t) K, 0.0f);
    tmp2.assign ((size_t) K, 0.0f);
    fine.assign ((size_t) K, 0.0f);
    exc.assign ((size_t) K, 0.0f);
    binZone.assign ((size_t) K, 1.0f);

    dispLo.resize (displayPoints);
    dispHi.resize (displayPoints);
    const float r = std::pow (1000.0f, 0.5f / (displayPoints - 1));
    for (int i = 0; i < displayPoints; ++i)
    {
        const float f = displayFreq (i);
        dispLo[(size_t) i] = std::clamp ((int) std::floor (f / r * N / sr), 1, K - 1);
        dispHi[(size_t) i] = std::clamp ((int) std::ceil (f * r * N / sr), dispLo[(size_t) i], K - 1);
    }

    const Params keep = params;
    params = Params();
    params.zoneLoHz = -1.0f;    // fuerza el recálculo de todo
    params.sharpness = -1.0f;
    params.emph[0].freqHz = -1.0f;
    setParams (keep);
    reset();
}

void Engine::reset()
{
    for (int c = 0; c < maxChannels; ++c)
    {
        std::fill (inBuf[c].begin(), inBuf[c].end(), 0.0f);
        std::fill (outBuf[c].begin(), outBuf[c].end(), 0.0f);
        std::fill (dryRing[c].begin(), dryRing[c].end(), 0.0f);
        std::fill (smoothRed[c].begin(), smoothRed[c].end(), 0.0f);
    }
    std::fill (keyBuf.begin(), keyBuf.end(), 0.0f);
    pos = 0;
    dryPos = 0;
    outNow = outGain;
    meanReductionDb = 0.0f;
    maxReductionDb = 0.0f;
}

void Engine::setParams (const Params& p)
{
    const bool emphChanged = ! p.sameEmphasis (params);
    const bool zoneChanged = p.zoneLoHz != params.zoneLoHz || p.zoneHiHz != params.zoneHiHz;
    const bool shapeChanged = p.sharpness != params.sharpness;
    params = p;
    if (K <= 1 || binZone.empty()) return;
    if (emphChanged) det.setEmphasis (params.emph);
    if (shapeChanged) det.setShape (params.sharpness);
    if (zoneChanged)
        for (int k = 0; k < K; ++k)
            binZone[(size_t) k] = zoneWeight ((float) (k * sr / N), params.zoneLoHz, std::max (params.zoneHiHz, params.zoneLoHz * 1.25f));
    const double hopT = hop / sr;
    attCoef = (float) (1.0 - std::exp (-hopT / std::max (1e-4, params.attackMs * 0.001)));
    relCoef = (float) (1.0 - std::exp (-hopT / std::max (1e-4, params.releaseMs * 0.001)));
    outGain = std::pow (10.0f, params.outputDb / 20.0f);
    outCoef = (float) (1.0 - std::exp (-1.0 / (0.005 * sr)));
}

void Engine::computeReduction (const float* pw, float* out)
{
    det.excess (pw, fine.data(), exc.data());

    float maxFine = -200.0f;
    for (int k = 1; k < K; ++k) maxFine = std::max (maxFine, fine[(size_t) k]);
    const float floorDb = std::max (-96.0f, maxFine - 70.0f);

    const float depth = std::max (0.0f, params.depthDb), T = params.selectivityDb;
    const bool soft = params.character == Character::Soft;
    const float knee = soft ? 6.0f : 2.0f, slope = soft ? 0.75f : 1.0f;

    for (int k = 0; k < K; ++k)
    {
        float r = 0.0f;
        if (k > 0 && fine[(size_t) k] > floorDb && depth > 0.0f && binZone[(size_t) k] > 0.0f)
        {
            const float x = exc[(size_t) k] - T;
            if (2.0f * x >= knee)            r = x;
            else if (2.0f * x > -knee)       r = (x + knee * 0.5f) * (x + knee * 0.5f) / (2.0f * knee);
            r *= slope;
            r = soft ? depth * std::tanh (r / depth) : std::min (depth, r);
            r *= binZone[(size_t) k];
        }
        tmp[(size_t) k] = r;
    }
    // Suavizado ligero entre bins para que la curva no tenga dientes
    out[0] = tmp[0];
    out[K - 1] = tmp[(size_t) K - 1];
    for (int k = 1; k < K - 1; ++k)
        out[k] = 0.25f * tmp[(size_t) k - 1] + 0.5f * tmp[(size_t) k] + 0.25f * tmp[(size_t) k + 1];
}

void Engine::process (float* const* io, int nc, const float* const* key, int numKey, int n)
{
    nc = std::min (nc, numCh);
    if (nc <= 0 || n <= 0) return;
    const bool useKey = params.external && key != nullptr && numKey > 0;
    keyActive.store (useKey);
    keyThisFrame = useKey;
    const bool stereo = nc == 2;
    const bool ms = stereo && params.stereo != Stereo::LR;
    const float mix = std::clamp (params.mix, 0.0f, 1.0f);
    const int write0 = N - hop;

    for (int i = 0; i < n; ++i)
    {
        float in[2] = { io[0][i], stereo ? io[1][i] : 0.0f };
        float a = in[0], b = in[1];
        if (ms) { a = 0.5f * (in[0] + in[1]); b = 0.5f * (in[0] - in[1]); }

        inBuf[0][(size_t) (write0 + pos)] = a;
        if (stereo) inBuf[1][(size_t) (write0 + pos)] = b;
        if (useKey)
        {
            float kv = 0.0f;
            for (int c = 0; c < numKey; ++c) kv += key[c][i];
            keyBuf[(size_t) (write0 + pos)] = kv / (float) numKey;
        }

        float wa = outBuf[0][(size_t) pos], wb = stereo ? outBuf[1][(size_t) pos] : 0.0f;
        float wet[2] = { wa, wb };
        if (ms) { wet[0] = wa + wb; wet[1] = wa - wb; }

        if (outNow != outGain)      // el mando de salida llega en unos ms, sin escalon
        {
            outNow += (outGain - outNow) * outCoef;
            if (std::abs (outGain - outNow) < 1.0e-5f * outGain) outNow = outGain;
        }
        for (int c = 0; c < nc; ++c)
        {
            const float dry = dryRing[c][(size_t) dryPos];
            dryRing[c][(size_t) dryPos] = in[c];
            float y = dry + mix * (wet[c] - dry);
            if (params.delta) y = dry - y;
            io[c][i] = y * outNow;
        }
        dryPos = dryPos + 1 == N ? 0 : dryPos + 1;

        if (++pos == hop)
        {
            processFrame();
            pos = 0;
        }
    }
}

void Engine::processFrame()
{
    const bool stereo = numCh == 2;
    const int chans = stereo ? 2 : 1;
    const float s2 = ampScale * ampScale;

    for (int c = 0; c < chans; ++c)
    {
        for (int j = 0; j < N; ++j) work[(size_t) j] = Cpx (inBuf[c][(size_t) j] * window[(size_t) j], 0.0f);
        fft.transform (work.data(), false);
        for (int k = 0; k < K; ++k)
        {
            spec[c][(size_t) k] = work[(size_t) k];
            power[c][(size_t) k] = std::norm (work[(size_t) k]) * s2;
        }
    }
    if (keyThisFrame)
    {
        for (int j = 0; j < N; ++j) work[(size_t) j] = Cpx (keyBuf[(size_t) j] * window[(size_t) j], 0.0f);
        fft.transform (work.data(), false);
        for (int k = 0; k < K; ++k) keyPower[(size_t) k] = std::norm (work[(size_t) k]) * s2;
    }

    // Qué canales se procesan
    bool active[2] = { true, stereo };
    if (stereo && params.stereo == Stereo::MidOnly) active[1] = false;
    if (stereo && params.stereo == Stereo::SideOnly) active[0] = false;

    if (keyThisFrame)
    {
        computeReduction (keyPower.data(), target[0].data());
        std::copy (target[0].begin(), target[0].end(), target[1].begin());
    }
    else
        for (int c = 0; c < chans; ++c)
            if (active[c]) computeReduction (power[c].data(), target[c].data());

    for (int c = 0; c < chans; ++c)
        if (! active[c]) std::fill (target[c].begin(), target[c].end(), 0.0f);

    if (stereo && active[0] && active[1] && params.link > 0.0f && ! keyThisFrame)
    {
        const float l = std::clamp (params.link, 0.0f, 1.0f);
        for (int k = 0; k < K; ++k)
        {
            const float m = std::max (target[0][(size_t) k], target[1][(size_t) k]);
            target[0][(size_t) k] += l * (m - target[0][(size_t) k]);
            target[1][(size_t) k] += l * (m - target[1][(size_t) k]);
        }
    }

    // Ataque / release por bin, ganancia y síntesis
    double eIn = 0.0, eOut = 0.0;
    float maxR = 0.0f;
    int maxK = 0;
    const float ln10_20 = 0.11512925f;
    for (int c = 0; c < chans; ++c)
    {
        auto& sR = smoothRed[c];
        auto& t = target[c];
        for (int k = 0; k < K; ++k)
        {
            float s = sR[(size_t) k];
            const float tv = t[(size_t) k];
            s += (tv - s) * (tv > s ? attCoef : relCoef);
            if (s < 1.0e-6f) s = 0.0f;
            sR[(size_t) k] = s;
            const float g = std::exp (-s * ln10_20);
            spec[c][(size_t) k] *= g;
            const double p = power[c][(size_t) k] * (double) binZone[(size_t) k];
            eIn += p;
            eOut += p * g * g;
            if (s > maxR) { maxR = s; maxK = k; }
        }

        for (int k = 0; k < K; ++k) work[(size_t) k] = spec[c][(size_t) k];
        for (int k = K; k < N; ++k) work[(size_t) k] = std::conj (spec[c][(size_t) (N - k)]);
        fft.transform (work.data(), true);

        auto& ob = outBuf[c];
        std::memmove (ob.data(), ob.data() + hop, sizeof (float) * (size_t) (N - hop));
        std::fill (ob.begin() + (N - hop), ob.end(), 0.0f);
        const float g = olaNorm / (float) N;
        for (int j = 0; j < N; ++j) ob[(size_t) j] += work[(size_t) j].real() * window[(size_t) j] * g;

        auto& ib = inBuf[c];
        std::memmove (ib.data(), ib.data() + hop, sizeof (float) * (size_t) (N - hop));
    }
    std::memmove (keyBuf.data(), keyBuf.data() + hop, sizeof (float) * (size_t) (N - hop));

    meanReductionDb.store (eIn > 1.0e-12 ? (float) (10.0 * std::log10 (eIn / std::max (1.0e-30, eOut))) : 0.0f);
    maxReductionDb.store (maxR);
    peakFreqHz.store (maxR > 0.05f ? (float) (maxK * sr / N) : 0.0f);

    // Pantalla (en el dominio de los canales procesados)
    for (int i = 0; i < displayPoints; ++i)
    {
        double pi = 0.0, po = 0.0, pk = 0.0;
        float r = 0.0f;
        const int a = dispLo[(size_t) i], b = dispHi[(size_t) i];
        for (int k = a; k <= b; ++k)
        {
            for (int c = 0; c < chans; ++c)
            {
                const double p = power[c][(size_t) k];
                const float s = smoothRed[c][(size_t) k];
                pi += p;
                po += p * std::exp (-2.0f * s * ln10_20);
                r = std::max (r, s);
            }
            if (keyThisFrame) pk += keyPower[(size_t) k];
        }
        const double cnt = (double) (b - a + 1) * chans;
        dispWork.inDb[(size_t) i] = (float) (10.0 * std::log10 (pi / cnt + 1e-20));
        dispWork.outDb[(size_t) i] = (float) (10.0 * std::log10 (po / cnt + 1e-20));
        dispWork.keyDb[(size_t) i] = (float) (10.0 * std::log10 (pk / (b - a + 1) + 1e-20));
        dispWork.redDb[(size_t) i] = r;
    }
    dispWork.keyValid = keyThisFrame;
    if (! dispLock.test_and_set (std::memory_order_acquire))
    {
        dispShared = dispWork;
        dispNew.store (true);
        dispLock.clear (std::memory_order_release);
    }
}

bool Engine::readDisplay (Display& out)
{
    if (! dispNew.load()) return false;
    if (dispLock.test_and_set (std::memory_order_acquire)) return false;
    out = dispShared;
    dispNew.store (false);
    dispLock.clear (std::memory_order_release);
    return true;
}

} // namespace txsm
