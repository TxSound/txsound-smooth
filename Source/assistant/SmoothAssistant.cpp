#include "SmoothAssistant.h"
#include "learn/Analysis.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numeric>

namespace txsm::assist
{
namespace
{
constexpr float histLo = -30.0f, histStep = 0.1f;
constexpr int histBins = 700;              // −30 … +40 dB
constexpr float binHistLo = -10.0f, binHistStep = 0.5f;
constexpr int binHistBins = 100;           // −10 … +40 dB (por bin)

std::string fmt (double v, int dec = 1)
{
    char b[48];
    std::snprintf (b, sizeof b, "%.*f", dec, v);
    std::string s (b);
    for (auto& c : s) if (c == '.') c = ',';
    if (s.rfind ("-", 0) == 0) s = "\xe2\x88\x92" + s.substr (1);
    return s;
}

std::string hz (double f)
{
    if (f >= 1000.0) return fmt (f / 1000.0, f >= 10000.0 ? 1 : 2) + " kHz";
    return std::to_string ((int) std::lround (f)) + " Hz";
}

std::string pct (double v) { return std::to_string ((int) std::lround (v)) + " %"; }

std::vector<float> monoOf (const Audio& a)
{
    if (a.empty()) return {};
    std::vector<float> m (a[0].size(), 0.0f);
    const float g = 1.0f / (float) a.size();
    for (auto& c : a)
        for (size_t i = 0; i < m.size() && i < c.size(); ++i) m[i] += c[i] * g;
    return m;
}

float histPercentile (const std::vector<float>& h, float lo, float step, float pctv)
{
    double total = std::accumulate (h.begin(), h.end(), 0.0);
    if (total <= 0.0) return lo;
    const double want = total * pctv / 100.0;
    double acc = 0.0;
    for (size_t i = 0; i < h.size(); ++i)
    {
        acc += h[i];
        if (acc >= want) return lo + step * ((float) i + 0.5f);
    }
    return lo + step * (float) h.size();
}

struct Stft
{
    int N = 2048, hop = 512, K = 1025;
    double sr = 48000.0;
    Fft fft;
    std::vector<float> win;
    float scale2 = 1.0f;
    std::vector<Cpx> buf;

    void prepare (double rate)
    {
        sr = rate;
        N = fftSizeFor (rate);
        hop = N / 4;
        K = N / 2 + 1;
        fft.prepare (N);
        win.resize ((size_t) N);
        double s = 0.0;
        for (int i = 0; i < N; ++i) { win[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * kPi * i / N)); s += win[(size_t) i]; }
        scale2 = (float) ((2.0 / s) * (2.0 / s));
        buf.resize ((size_t) N);
    }
    int frames (int n) const { return n < N ? 0 : 1 + (n - N) / hop; }
    // potencia en dBFS-lineal (senoidal a fondo de escala = 1)
    void power (const float* x, float* p)
    {
        for (int i = 0; i < N; ++i) buf[(size_t) i] = Cpx (x[i] * win[(size_t) i], 0.0f);
        fft.transform (buf.data(), false);
        for (int k = 0; k < K; ++k) p[k] = std::norm (buf[(size_t) k]) * scale2;
    }
};

// Celdas «con señal»: tramas por encima del suelo y a menos de 45 dB del máximo
std::vector<char> activeFrames (const std::vector<float>& frameDb)
{
    std::vector<char> on (frameDb.size(), 0);
    if (frameDb.empty()) return on;
    const float peak = *std::max_element (frameDb.begin(), frameDb.end());
    const float noise = tx::learn::percentile (frameDb, 10.0f), mid = tx::learn::percentile (frameDb, 50.0f);
    // Con pausas, el umbral queda 6 dB sobre el ruido; con señal continua (mezclas, pads), 3 dB bajo la mediana
    const float gate = std::max ({ std::min (noise + 6.0f, mid - 3.0f), peak - 45.0f, -80.0f });
    for (size_t i = 0; i < on.size(); ++i) on[i] = frameDb[i] > gate ? 1 : 0;
    return on;
}

struct MeasureFull
{
    Measure m;
    double eLow = 0, eMid = 0, eHigh = 0, eZone = 0;
    std::vector<std::vector<float>> binHists;   // para los bins pedidos
};

MeasureFull measureFull (const std::vector<float>& x, double sr, float lo, float hi, float sharp,
                         const std::vector<int>& trackBins, const std::vector<char>* forcedActive, const ExitFn& exit)
{
    MeasureFull r;
    Stft st;
    st.prepare (sr);
    const int F = st.frames ((int) x.size());
    if (F < 4) return r;
    Detector det;
    det.prepare (st.N, sr);
    det.setShape (sharp);

    std::vector<float> frameDb ((size_t) F);
    for (int f = 0; f < F; ++f)
    {
        double e = 0.0;
        const float* p = x.data() + (size_t) f * (size_t) st.hop;
        for (int i = 0; i < st.N; ++i) e += (double) p[i] * p[i];
        frameDb[(size_t) f] = (float) (10.0 * std::log10 (e / st.N + 1e-20) + 3.01);
    }
    const auto on = forcedActive != nullptr && forcedActive->size() == (size_t) F ? *forcedActive : activeFrames (frameDb);

    std::vector<float> zw ((size_t) st.K);
    for (int k = 0; k < st.K; ++k) zw[(size_t) k] = zoneWeight ((float) (k * sr / st.N), lo, hi);

    std::vector<float> p ((size_t) st.K), fine ((size_t) st.K), exc ((size_t) st.K), raw ((size_t) st.K);
    r.m.excessHist.assign (histBins, 0.0f);
    r.binHists.assign (trackBins.size(), std::vector<float> (binHistBins, 0.0f));
    double cells = 0, over6 = 0, rms = 0;
    int nAct = 0;
    for (int f = 0; f < F; ++f)
    {
        if (! on[(size_t) f]) continue;
        if (exit && (f & 63) == 0 && exit()) return r;
        st.power (x.data() + (size_t) f * (size_t) st.hop, p.data());
        det.excess (p.data(), fine.data(), exc.data(), raw.data());
        float mx = -200.0f;
        for (int k = 1; k < st.K; ++k) mx = std::max (mx, fine[(size_t) k]);
        for (int k = 1; k < st.K; ++k)
        {
            const double fq = k * sr / st.N;
            const double pw = p[(size_t) k];
            (fq < 500.0 ? r.eLow : fq < 4000.0 ? r.eMid : r.eHigh) += pw;
            r.eZone += pw * zw[(size_t) k];
            if (zw[(size_t) k] < 0.5f || fine[(size_t) k] < mx - 60.0f) continue;
            const float e = raw[(size_t) k];
            const int hb = std::clamp ((int) ((e - histLo) / histStep), 0, histBins - 1);
            r.m.excessHist[(size_t) hb] += 1.0f;
            cells += 1.0;
            if (e > 6.0f) over6 += 1.0;
        }
        for (size_t t = 0; t < trackBins.size(); ++t)
        {
            const int k = trackBins[t];
            const int hb = std::clamp ((int) ((raw[(size_t) k] - binHistLo) / binHistStep), 0, binHistBins - 1);
            r.binHists[t][(size_t) hb] += 1.0f;
        }
        rms += std::pow (10.0, frameDb[(size_t) f] / 10.0);
        ++nAct;
    }
    if (nAct == 0 || cells == 0) return r;
    r.m.valid = true;
    r.m.harshnessDb = r.m.percentile (99.0f);
    r.m.peakDb = r.m.percentile (99.9f);
    r.m.treatedPercent = (float) (100.0 * over6 / cells);
    r.m.activeRmsDb = (float) (10.0 * std::log10 (rms / nAct));
    return r;
}

std::vector<char> activeOf (const std::vector<float>& x, double sr)
{
    Stft st;
    st.prepare (sr);
    const int F = st.frames ((int) x.size());
    std::vector<float> frameDb ((size_t) std::max (0, F));
    for (int f = 0; f < F; ++f)
    {
        double e = 0.0;
        const float* p = x.data() + (size_t) f * (size_t) st.hop;
        for (int i = 0; i < st.N; ++i) e += (double) p[i] * p[i];
        frameDb[(size_t) f] = (float) (10.0 * std::log10 (e / st.N + 1e-20) + 3.01);
    }
    return activeFrames (frameDb);
}

Audio runEngine (const Audio& in, double sr, const Params& p, const ExitFn& exit)
{
    const int nc = (int) std::min<size_t> (2, in.size());
    const int n = (int) in[0].size();
    Engine e;
    e.setParams (p);
    e.prepare (sr, nc);
    const int L = e.getLatency();
    Audio out ((size_t) nc, std::vector<float> ((size_t) n + (size_t) L, 0.0f));
    for (int c = 0; c < nc; ++c) std::copy (in[(size_t) c].begin(), in[(size_t) c].end(), out[(size_t) c].begin());
    const int total = n + L;
    for (int s = 0; s < total; s += 512)
    {
        if (exit && (s & 0xFFFF) == 0 && exit()) return {};
        float* io[2] {};
        for (int c = 0; c < nc; ++c) io[c] = out[(size_t) c].data() + s;
        e.process (io, nc, nullptr, 0, std::min (512, total - s));
    }
    for (auto& c : out) c.erase (c.begin(), c.begin() + L);
    return out;
}

int binOf (float f, double sr) { return std::clamp ((int) std::lround (f * fftSizeFor (sr) / sr), 1, fftSizeFor (sr) / 2); }

float roundTo (float v, float step) { return std::round (v / step) * step; }

float median (std::vector<float> v)
{
    if (v.empty()) return 0.0f;
    std::sort (v.begin(), v.end());
    return v[v.size() / 2];
}
} // namespace

Audio excerpt (const Audio& a, double sr, double seconds)
{
    const int n = a.empty() ? 0 : (int) a[0].size();
    const int len = (int) (sr * seconds);
    if (n <= len) return a;
    const auto m = monoOf (a);
    const int blk = (int) sr;
    std::vector<double> e ((size_t) (n / blk + 1), 0.0);
    for (int i = 0; i < n; ++i) e[(size_t) (i / blk)] += (double) m[(size_t) i] * m[(size_t) i];
    const int w = len / blk;
    double best = -1.0, acc = 0.0;
    int bestStart = 0;
    for (int b = 0; b < (int) e.size(); ++b)
    {
        acc += e[(size_t) b];
        if (b >= w) acc -= e[(size_t) (b - w)];
        if (b >= w - 1 && acc > best) { best = acc; bestStart = b - w + 1; }
    }
    Audio out (a.size());
    const int s0 = std::min (bestStart * blk, n - len);
    for (size_t c = 0; c < a.size(); ++c) out[c].assign (a[c].begin() + s0, a[c].begin() + s0 + len);
    return out;
}

float Measure::percentile (float p) const { return histPercentile (excessHist, histLo, histStep, p); }

std::string noteName (float f)
{
    if (f <= 0.0f) return "";
    static const char* names[] = { "Do", "Do#", "Re", "Re#", "Mi", "Fa", "Fa#", "Sol", "Sol#", "La", "La#", "Si" };
    const int midi = (int) std::lround (69.0 + 12.0 * std::log2 (f / 440.0));
    return std::string (names[(midi % 12 + 12) % 12]) + std::to_string (midi / 12 - 1);
}

bool Report::proposedValue (const std::string& id, float& value) const
{
    for (auto& s : items)
    {
        if (s.dismissed || s.kind == Suggestion::Warning || s.kind == Suggestion::Info || s.kind == Suggestion::Optional) continue;
        for (auto& p : s.params)
            if (p.first == id) { value = p.second; return true; }
    }
    return false;
}

std::vector<std::pair<std::string, float>> toParamList (const Params& p)
{
    std::vector<std::pair<std::string, float>> l = {
        { "depth", p.depthDb }, { "selectivity", p.selectivityDb }, { "sharpness", p.sharpness },
        { "attack", p.attackMs }, { "release", p.releaseMs }, { "zone_lo", p.zoneLoHz }, { "zone_hi", p.zoneHiHz },
        { "character", (float) p.character }, { "stereo", (float) p.stereo }, { "link", p.link * 100.0f },
        { "detection", p.external ? 1.0f : 0.0f }, { "delta", p.delta ? 1.0f : 0.0f }, { "mix", p.mix * 100.0f },
        { "output", p.outputDb } };
    for (int i = 0; i < kNodes; ++i)
    {
        const std::string n = "n" + std::to_string (i + 1);
        l.push_back ({ n + "_freq", p.emph[(size_t) i].freqHz });
        l.push_back ({ n + "_gain", p.emph[(size_t) i].gainDb });
        if (i > 0 && i < kNodes - 1) l.push_back ({ n + "_q", p.emph[(size_t) i].q });
    }
    return l;
}

//==============================================================================
Measure measureHarshness (const Audio& audio, double sr, float lo, float hi, float sharp, const ExitFn& exit)
{
    return measureFull (monoOf (audio), sr, lo, hi, sharp, {}, nullptr, exit).m;
}

Analysis analyse (const Audio& audio, double sr, const Profile& prof, const ExitFn& exit)
{
    Analysis a;
    a.sampleRate = sr;
    if (audio.empty() || audio[0].empty()) { a.error = "No hay audio que analizar."; return a; }
    a.channels = (int) std::min<size_t> (2, audio.size());
    const auto x = monoOf (audio);
    const int n = (int) x.size();
    a.seconds = n / sr;

    const auto ls = tx::learn::levelStats (x.data(), n, sr);
    a.peakDb = ls.peakDb;
    a.activeRmsDb = ls.activeRmsDb;
    a.noiseFloorDb = ls.noiseFloorDb;
    a.activeFraction = ls.activeFraction;
    if (ls.peakDb < -60.0f)
    {
        a.error = "La toma está vacía o demasiado baja (pico por debajo de −60 dBFS).";
        return a;
    }

    const float zoneHi = std::min (prof.zoneHi, (float) (sr * 0.45));
    // Análisis por bin (persistencia y exceso)
    Stft st;
    st.prepare (sr);
    const int F = st.frames (n);
    if (F < 8) { a.error = "La toma es demasiado corta."; return a; }
    Detector det;
    det.prepare (st.N, sr);
    det.setShape (prof.sharpness);
    const auto on = activeOf (x, sr);
    a.activeFraction = on.empty() ? 0.0f : (float) std::count (on.begin(), on.end(), (char) 1) / (float) on.size();

    const int K = st.K;
    std::vector<float> p ((size_t) K), fine ((size_t) K), exc ((size_t) K), raw ((size_t) K);
    std::vector<float> pL ((size_t) K), pR ((size_t) K);
    std::vector<double> ltas ((size_t) K, 0.0), ltasL ((size_t) K, 0.0), ltasR ((size_t) K, 0.0);
    std::vector<int> above ((size_t) K, 0);
    std::vector<double> sumAbove ((size_t) K, 0.0);
    std::vector<std::vector<unsigned short>> bh ((size_t) K, std::vector<unsigned short> (binHistBins, 0));
    std::vector<float> sib;
    int nAct = 0;
    const bool st2 = a.channels == 2;
    for (int f = 0; f < F; ++f)
    {
        if (! on[(size_t) f]) continue;
        if (exit && (f & 31) == 0 && exit()) return a;
        const size_t off = (size_t) f * (size_t) st.hop;
        st.power (x.data() + off, p.data());
        det.excess (p.data(), fine.data(), exc.data(), raw.data());
        float mx = -200.0f;
        for (int k = 1; k < K; ++k) mx = std::max (mx, fine[(size_t) k]);
        double hf = 0, body = 0;
        for (int k = 1; k < K; ++k)
        {
            ltas[(size_t) k] += p[(size_t) k];
            const double fq = k * sr / st.N;
            if (fq >= 5000 && fq <= 11000) hf += p[(size_t) k];
            if (fq >= 200 && fq <= 3000) body += p[(size_t) k];
            if (fine[(size_t) k] < mx - 60.0f) continue;
            const float e = raw[(size_t) k];
            if (e > 4.0f) { ++above[(size_t) k]; sumAbove[(size_t) k] += e; }
            const int hb = std::clamp ((int) ((e - binHistLo) / binHistStep), 0, binHistBins - 1);
            auto& h = bh[(size_t) k][(size_t) hb];
            if (h < 65535) ++h;
        }
        if (body > 0) sib.push_back ((float) (10.0 * std::log10 (hf / body + 1e-12)));
        if (st2)
        {
            st.power (audio[0].data() + off, pL.data());
            st.power (audio[1].data() + off, pR.data());
            for (int k = 1; k < K; ++k) { ltasL[(size_t) k] += pL[(size_t) k]; ltasR[(size_t) k] += pR[(size_t) k]; }
        }
        ++nAct;
    }
    if (nAct < 8) { a.error = "Hay muy poca señal en la toma: reproduce un fragmento con más material."; return a; }

    // Espectro medio para dibujar (1/12 de octava)
    for (float f = 20.0f; f < sr * 0.5 && f <= 20000.0f; f *= std::pow (2.0f, 1.0f / 12.0f))
    {
        const int k0 = std::max (1, (int) (f * std::pow (2.0f, -1.0f / 24.0f) * st.N / sr));
        const int k1 = std::min (K - 1, std::max (k0, (int) (f * std::pow (2.0f, 1.0f / 24.0f) * st.N / sr)));
        double s = 0.0;
        for (int k = k0; k <= k1; ++k) s += ltas[(size_t) k];
        a.ltasHz.push_back (f);
        a.ltasDb.push_back ((float) (10.0 * std::log10 (s / (nAct * (k1 - k0 + 1)) + 1e-20)));
    }

    // Voces: fundamental (antes de buscar resonancias: por debajo de 2,5 × f0 grave es el cuerpo de la voz)
    if (prof.voice)
    {
        auto f0 = tx::learn::trackPitch (x.data(), n, sr, 10.0, 60.0f, 1100.0f);
        f0.erase (std::remove_if (f0.begin(), f0.end(), [] (float v) { return v <= 0.0f; }), f0.end());
        if (f0.size() > 20)
        {
            a.f0LowHz = tx::learn::percentile (f0, 10.0f);
            a.f0MedHz = tx::learn::percentile (f0, 50.0f);
        }
    }

    // Persistencia y exceso por bin -> resonancias
    std::vector<float> pers ((size_t) K, 0.0f), meanEx ((size_t) K, 0.0f), score ((size_t) K, 0.0f);
    for (int k = 1; k < K; ++k)
    {
        pers[(size_t) k] = (float) above[(size_t) k] / (float) nAct;
        meanEx[(size_t) k] = above[(size_t) k] > 0 ? (float) (sumAbove[(size_t) k] / above[(size_t) k]) : 0.0f;
        const float fq = (float) (k * sr / st.N);
        score[(size_t) k] = pers[(size_t) k] * meanEx[(size_t) k] * zoneWeight (fq, 60.0f, zoneHi);
    }
    // Suavizado de la puntuación en 1/24 oct.
    std::vector<float> sc ((size_t) K, 0.0f);
    for (int k = 1; k < K; ++k)
    {
        const int a0 = std::max (1, (int) (k * std::pow (2.0, -1.0 / 48.0))), a1 = std::min (K - 1, (int) std::ceil (k * std::pow (2.0, 1.0 / 48.0)));
        double s = 0;
        for (int j = a0; j <= a1; ++j) s += score[(size_t) j];
        sc[(size_t) k] = (float) (s / (a1 - a0 + 1));
    }
    // Una resonancia tiene que aparecer bastante más a menudo que lo que la rodea (en ruido,
    // cualquier bin sobresale de vez en cuando al azar, y más en graves, donde hay pocos bins)
    std::vector<double> pp ((size_t) K + 1, 0.0);
    for (int k = 0; k < K; ++k) pp[(size_t) k + 1] = pp[(size_t) k] + pers[(size_t) k];
    auto localPers = [&] (int k)
    {
        const int a0 = std::max (1, (int) (k * std::pow (2.0, -0.5))), a1 = std::min (K - 1, (int) std::ceil (k * std::pow (2.0, 0.5)));
        const int c0 = std::max (a0, (int) (k * std::pow (2.0, -1.0 / 12.0))), c1 = std::min (a1, (int) std::ceil (k * std::pow (2.0, 1.0 / 12.0)));
        const int cnt = (a1 - a0 + 1) - (c1 - c0 + 1);
        if (cnt < 2) return 1.0f;
        return (float) (((pp[(size_t) a1 + 1] - pp[(size_t) a0]) - (pp[(size_t) c1 + 1] - pp[(size_t) c0])) / cnt);
    };
    std::vector<int> peaks;
    for (int k = 2; k < K - 1; ++k)
        if (sc[(size_t) k] > 0.0f && sc[(size_t) k] >= sc[(size_t) k - 1] && sc[(size_t) k] > sc[(size_t) k + 1]
            && pers[(size_t) k] >= std::max (0.08f, 2.0f * localPers (k) + 0.05f) && meanEx[(size_t) k] >= 5.0f)
            peaks.push_back (k);
    std::sort (peaks.begin(), peaks.end(), [&] (int i, int j) { return sc[(size_t) i] > sc[(size_t) j]; });
    std::vector<int> chosen;
    const float bodyLimit = prof.voice && a.f0LowHz > 0.0f ? 2.5f * a.f0LowHz : 0.0f;
    for (int k : peaks)
    {
        if (k * sr / st.N < bodyLimit) continue;
        bool near = false;
        for (int c : chosen)
            if (std::abs (std::log2 ((double) k / c)) < 1.0 / 6.0) { near = true; break; }
        if (! near) chosen.push_back (k);
        if (chosen.size() >= 8) break;
    }
    for (int k : chosen)
    {
        Resonance r;
        r.freqHz = (float) (k * sr / st.N);
        const float half = sc[(size_t) k] * 0.5f;
        int l = k, h = k;
        while (l > 1 && sc[(size_t) l - 1] > half) --l;
        while (h < K - 1 && sc[(size_t) h + 1] > half) ++h;
        r.widthOct = (float) std::max (std::log2 ((h + 0.5) / std::max (0.5, l - 0.5)), 1.0 / 24.0);
        r.persistence = pers[(size_t) k];
        r.meanExcessDb = meanEx[(size_t) k];
        std::vector<float> hh (bh[(size_t) k].begin(), bh[(size_t) k].end());
        r.peakExcessDb = histPercentile (hh, binHistLo, binHistStep, 95.0f);
        r.fixed = r.persistence >= 0.6f;
        a.resonances.push_back (r);
    }

    // Voces: sibilantes
    if (prof.voice)
    {
        if (! sib.empty()) a.sibilanceDb = tx::learn::percentile (sib, 95.0f);
    }

    // Estéreo
    if (st2)
    {
        double sl = 0, sr2 = 0, slr = 0;
        for (int i = 0; i < n; ++i) { const double l = audio[0][(size_t) i], r = audio[1][(size_t) i]; sl += l * l; sr2 += r * r; slr += l * r; }
        a.correlation = (float) (slr / std::sqrt (std::max (1e-30, sl * sr2)));
        double d = 0;
        int cnt = 0;
        for (int k = 1; k < K; ++k)
        {
            const double fq = k * sr / st.N;
            if (fq < prof.zoneLo || fq > zoneHi) continue;
            d += std::abs (10.0 * std::log10 ((ltasL[(size_t) k] + 1e-20) / (ltasR[(size_t) k] + 1e-20)));
            ++cnt;
        }
        a.lrDiffDb = cnt > 0 ? (float) (d / cnt) : 0.0f;
    }

    a.measure = measureFull (x, sr, prof.zoneLo, zoneHi, prof.sharpness, {}, &on, exit).m;
    a.valid = a.measure.valid;
    if (! a.valid && a.error.empty()) a.error = "No he podido medir la toma.";
    return a;
}

Outcome simulate (const Audio& audio, double sr, const Params& p, float lo, float hi, float sharp,
                  const std::vector<Resonance>& res, const ExitFn& exit)
{
    Outcome o;
    const auto out = runEngine (audio, sr, p, exit);
    if (out.empty()) return o;
    const auto xin = monoOf (audio), xout = monoOf (out);
    const auto on = activeOf (xin, sr);
    std::vector<int> bins;
    for (auto& r : res) bins.push_back (binOf (r.freqHz, sr));
    const auto a = measureFull (xin, sr, lo, hi, sharp, {}, &on, exit);
    const auto b = measureFull (xout, sr, lo, hi, sharp, bins, &on, exit);
    if (! a.m.valid || ! b.m.valid) return o;
    o.valid = true;
    o.harshnessDb = b.m.harshnessDb;
    o.peakDb = b.m.peakDb;
    o.treatedPercent = b.m.treatedPercent;
    auto ratio = [] (double x, double y) { return (float) (10.0 * std::log10 ((y + 1e-30) / (x + 1e-30))); };
    o.meanReductionDb = -ratio (a.eZone, b.eZone);
    o.lowChangeDb = ratio (a.eLow, b.eLow);
    o.midChangeDb = ratio (a.eMid, b.eMid);
    o.highChangeDb = ratio (a.eHigh, b.eHigh);
    for (auto& h : b.binHists) o.worstAfterDb.push_back (histPercentile (h, binHistLo, binHistStep, 95.0f));
    return o;
}

//==============================================================================
Report advise (const Audio& audio, double sr, const Profile& prof, const Objective& obj,
               const Params& current, const ExitFn& exit, const ProgressFn& progress)
{
    Report rep;
    rep.sourceId = prof.id; rep.sourceName = prof.name;
    rep.objectiveId = obj.id; rep.objectiveName = obj.name;
    if (progress) progress ("Analizando la toma…");
    rep.input = analyse (audio, sr, prof, exit);
    auto& A = rep.input;
    if (! A.valid) { rep.error = A.error; return rep; }
    if (A.seconds * A.activeFraction < 2.0)
    {
        rep.error = "Hay menos de 2 segundos con señal: reproduce un fragmento más largo.";
        return rep;
    }

    const float nyq = (float) (sr * 0.45);
    Params P;                               // propuesta: parte de los valores por defecto
    P.mix = 1.0f; P.outputDb = 0.0f; P.delta = false; P.external = false;

    // ---------------- Zona ----------------
    float lo = prof.zoneLo, hi = std::min (prof.zoneHi, nyq);
    std::string zoneWhy = "Perfil «" + prof.name + "»: " + hz (prof.zoneLo) + " – " + hz (std::min (prof.zoneHi, nyq)) + ".";
    if (prof.voice && A.f0LowHz > 0.0f && 2.5f * A.f0LowHz > lo)
    {
        lo = 2.5f * A.f0LowHz;
        zoneWhy += " La fundamental de esta voz baja hasta " + hz (A.f0LowHz) + ": por debajo de " + hz (lo)
                 + " solo hay fundamental y primeros armónicos, que son el cuerpo de la voz y no resonancias; si sobran, es trabajo de una EQ o un filtro.";
    }
    for (auto& r : A.resonances)
    {
        if (r.fixed || r.persistence < 0.1f || r.meanExcessDb < 6.0f) continue;
        if (r.freqHz < lo && r.freqHz >= 80.0f && ! (prof.voice && r.freqHz < 2.5f * A.f0LowHz))
        {
            lo = std::max (80.0f, r.freqHz * std::pow (2.0f, -1.0f / 3.0f));
            zoneWhy += " Bajo la zona aparece una resonancia que va y viene en " + hz (r.freqHz) + ": amplío el límite inferior para incluirla.";
        }
        if (r.freqHz > hi && r.freqHz < nyq)
        {
            hi = std::min (nyq, r.freqHz * std::pow (2.0f, 1.0f / 3.0f));
            zoneWhy += " Por encima aparece otra en " + hz (r.freqHz) + ": amplío el límite superior.";
        }
    }

    // ---------------- Nitidez ----------------
    std::vector<float> widths;
    for (auto& r : A.resonances)
        if (! r.fixed && r.freqHz >= lo && r.freqHz <= hi) widths.push_back (r.widthOct);
    float sharp = prof.sharpness;
    std::string sharpWhy;
    if (! widths.empty())
    {
        const float w = std::clamp (median (widths), 1.0f / 24.0f, 1.0f / 3.0f);
        sharp = std::clamp (100.0f / 3.0f * std::log2 ((1.0f / 3.0f) / w), prof.sharpMin, prof.sharpMax);
        sharpWhy = "Las resonancias que van y vienen miden de mediana " + fmt (1.0 / w, 0) + "ª de octava: la nitidez ajusta la ventana del detector a esa anchura.";
    }
    else
        sharpWhy = "No hay resonancias móviles claras: dejo la nitidez de partida del perfil.";
    if (prof.voice && A.f0MedHz > 0.0f)
    {
        // La ventana fina tiene que abarcar al menos dos armónicos en el borde inferior de la zona
        auto ok = [&] (float s, float f) { return fineWidthOct (s) * 0.6931f * f >= 1.0f * A.f0MedHz; };
        if (! ok (sharp, lo))
        {
            float s = sharp;
            while (s > prof.sharpMin && ! ok (s, lo)) s -= 1.0f;
            sharp = s;
            sharpWhy += " Con más nitidez el detector empezaría a ver los armónicos de la voz (uno cada " + hz (A.f0MedHz)
                      + ") como resonancias y la dejaría «hueca»: la dejo en " + fmt (sharp, 0) + ".";
            if (! ok (s, lo))
                sharpWhy += " Por debajo de " + hz (A.f0MedHz / (fineWidthOct (s) * 0.6931f)) + " la ventana sigue siendo más estrecha que la "
                            "separación entre armónicos; la base del detector, calculada en potencia, lo compensa en buena parte, pero "
                            "escucha la escucha delta en esa zona.";
        }
    }
    lo = roundTo (lo, lo < 1000.0f ? 10.0f : 50.0f);
    hi = roundTo (hi, 100.0f);
    sharp = std::round (sharp);

    // Medida de referencia con la zona y nitidez propuestas
    if (progress) progress ("Midiendo la aspereza…");
    const Measure mIn = measureHarshness (audio, sr, lo, hi, sharp, exit);
    if (! mIn.valid) { rep.error = "No he podido medir la toma con estos ajustes."; return rep; }
    rep.base = mIn;

    // ---------------- Selectividad y profundidad ----------------
    float T = std::clamp (roundTo (mIn.percentile (100.0f - obj.treatPercent), 0.5f), prof.selMin, prof.selMax);
    std::vector<float> peaks;
    for (auto& r : A.resonances)
        if (r.freqHz >= lo && r.freqHz <= hi) peaks.push_back (r.peakExcessDb - T);
    float depth = peaks.empty() ? prof.depthMin
                                : std::clamp (median (peaks) * obj.depthScale, prof.depthMin, prof.depthMax);
    depth = roundTo (depth, 0.5f);

    P.zoneLoHz = lo; P.zoneHiHz = hi; P.sharpness = sharp;
    P.selectivityDb = T; P.depthDb = depth;
    P.attackMs = prof.attackMs; P.releaseMs = prof.releaseMs;
    P.character = (Character) prof.character;

    // ---------------- Estéreo ----------------
    std::string stereoWhy;
    if (A.channels == 2)
    {
        if (A.correlation >= 0.85f && A.lrDiffDb < 2.0f)
        {
            P.stereo = Stereo::LR; P.link = 1.0f;
            stereoWhy = "Los dos canales son casi iguales (correlación " + fmt (A.correlation, 2) + ", diferencia espectral "
                      + fmt (A.lrDiffDb) + " dB): L y R enlazados al 100 % para que la imagen no se mueva.";
        }
        else if (A.correlation < 0.5f)
        {
            P.stereo = Stereo::MS; P.link = 0.5f;
            stereoWhy = "Estéreo ancho (correlación " + fmt (A.correlation, 2) + "): Mid/Side con enlace del 50 %. Lo del centro y lo de los lados se tratan por separado, sin que uno arrastre del todo al otro.";
        }
        else
        {
            P.stereo = Stereo::LR; P.link = 0.6f;
            stereoWhy = "Los canales se parecen pero no son iguales (correlación " + fmt (A.correlation, 2) + ", diferencia "
                      + fmt (A.lrDiffDb) + " dB): L/R con enlace del 60 %. Cada lado corrige lo suyo, pero sin bailar la imagen.";
        }
    }

    // ---------------- Énfasis ----------------
    const Resonance* top = nullptr;
    for (auto& r : A.resonances)
        if (! r.fixed && r.freqHz >= lo && r.freqHz <= hi && r.persistence >= 0.12f && (top == nullptr || r.meanExcessDb > top->meanExcessDb))
            top = &r;
    bool emphUsed = false;
    std::string emphWhy;
    if (top != nullptr && top->meanExcessDb >= 7.0f)
    {
        int best = 1;
        for (int i = 1; i < kNodes - 1; ++i)
            if (std::abs (std::log2 (P.emph[(size_t) i].freqHz / top->freqHz)) < std::abs (std::log2 (P.emph[(size_t) best].freqHz / top->freqHz)))
                best = i;
        const float g = obj.treatPercent >= 9.0f ? 4.5f : obj.treatPercent <= 4.0f ? 2.0f : 3.0f;
        P.emph[(size_t) best] = { roundTo (top->freqHz, top->freqHz < 1000.0f ? 10.0f : 50.0f), g,
                                  roundTo (std::clamp (1.4f / std::max (top->widthOct, 0.05f), 0.7f, 4.0f), 0.1f) };
        emphUsed = true;
        emphWhy = "La resonancia móvil más marcada está en " + hz (top->freqHz) + " (" + noteName (top->freqHz) + "): sobresale "
                + fmt (top->meanExcessDb) + " dB cuando aparece. Subir la sensibilidad solo ahí (+" + fmt (g) + " dB) la trata antes "
                + "sin tener que bajar la selectividad en todo el espectro.";
    }
    bool sibilant = prof.voice && A.sibilanceDb > 0.0f;
    if (sibilant && prof.sibilanceApart)
    {
        P.emph[4] = { 7500.0f, -4.0f, 0.8f };
        emphWhy += std::string (emphWhy.empty() ? "" : " ") + "Bajo la sensibilidad en las sibilantes (−4 dB en 7,5 kHz): son transitorios de la voz, no resonancias, y se controlan mejor con un de-esser.";
    }

    // ---------------- Verificación por simulación ----------------
    if (progress) progress ("Comprobando la propuesta por simulación…");
    const Audio ex = excerpt (audio, sr, 30.0);
    Outcome o;
    for (int it = 0; it < 5; ++it)
    {
        if (exit && exit()) return rep;
        o = simulate (ex, sr, P, lo, hi, sharp, A.resonances, exit);
        if (! o.valid) break;
        if (o.meanReductionDb > obj.maxMeanReductionDb + 0.2f && (P.selectivityDb < prof.selMax + 3.0f || P.depthDb > prof.depthMin))
        {
            P.selectivityDb = std::min (prof.selMax + 3.0f, P.selectivityDb + 1.0f);
            P.depthDb = std::max (prof.depthMin, P.depthDb - 1.0f);
            continue;
        }
        if (o.harshnessDb > obj.residualDb + 0.3f && P.depthDb < prof.depthMax && o.meanReductionDb < obj.maxMeanReductionDb)
        {
            P.depthDb = std::min (prof.depthMax, P.depthDb + 2.0f);
            P.selectivityDb = std::max (prof.selMin, P.selectivityDb - 0.5f);
            continue;
        }
        break;
    }
    rep.prop = o;
    rep.proposed = P;
    if (progress) progress ("Simulando tu ajuste actual…");
    rep.now = simulate (ex, sr, current, lo, hi, sharp, A.resonances, exit);

    // ================= Tarjetas =================
    using S = Suggestion;
    auto& items = rep.items;

    // Hallazgos
    {
        S s; s.section = "hallazgos"; s.kind = S::Info; s.title = "Lo que he encontrado";
        std::string m = "Aspereza (p99 del exceso en la zona): " + fmt (mIn.harshnessDb) + " dB · picos (p99,9): " + fmt (mIn.peakDb)
                      + " dB · celdas por encima de 6 dB: " + fmt (mIn.treatedPercent) + " %";
        if (A.resonances.empty()) m += "\nNo hay resonancias que se repitan: lo que sobresale aparece y desaparece al azar.";
        int shown = 0;
        for (auto& r : A.resonances)
        {
            if (shown++ >= 6) break;
            m += "\n• " + hz (r.freqHz) + " (" + noteName (r.freqHz) + ")  " + (r.fixed ? "FIJA" : "móvil") + " · presente el "
               + pct (r.persistence * 100.0f) + " del tiempo · sobresale " + fmt (r.meanExcessDb) + " dB (picos " + fmt (r.peakExcessDb)
               + ") · ancho 1/" + fmt (1.0 / r.widthOct, 0) + " oct.";
        }
        s.measured = m;
        s.reason = "Una resonancia es una zona estrecha que sobresale de su entorno. Si está casi siempre, es «fija» (sala, micro, cuerpo del "
                   "instrumento) y la trata mejor una EQ estática. Si va y viene (con las notas, las vocales o la dinámica), es trabajo de Smooth.";
        items.push_back (s);
    }

    // Zona
    {
        S s; s.section = "zona"; s.title = "Zona de actuación";
        s.measured = "Resonancias detectadas entre " + (A.resonances.empty() ? std::string ("—") : hz (std::min_element (A.resonances.begin(), A.resonances.end(), [] (auto& x, auto& y) { return x.freqHz < y.freqHz; })->freqHz)
                   + " y " + hz (std::max_element (A.resonances.begin(), A.resonances.end(), [] (auto& x, auto& y) { return x.freqHz < y.freqHz; })->freqHz));
        if (prof.voice && A.f0MedHz > 0.0f) s.measured += "\nFundamental de la voz: mediana " + hz (A.f0MedHz) + ", grave " + hz (A.f0LowHz);
        s.proposal = "Desde " + hz (lo) + " hasta " + hz (hi);
        s.reason = zoneWhy;
        s.params = { { "zone_lo", lo }, { "zone_hi", hi } };
        items.push_back (s);
    }

    // Detección
    {
        S s; s.section = "deteccion"; s.title = "Selectividad y nitidez";
        s.measured = "El " + fmt (obj.treatPercent, 0) + " % más saliente de la zona pasa de " + fmt (mIn.percentile (100.0f - obj.treatPercent)) + " dB sobre su entorno";
        s.proposal = "Selectividad " + fmt (P.selectivityDb) + " dB · nitidez " + fmt (sharp, 0);
        s.reason = "Objetivo «" + obj.name + "»: tratar solo el " + fmt (obj.treatPercent, 0) + " % de lo que más sobresale. La selectividad es ese "
                   "umbral: más alta, menos cosas cuentan como resonancia. " + sharpWhy;
        if (P.selectivityDb != T) s.reason += " La simulación la ha ajustado desde " + fmt (T) + " dB para cumplir el objetivo.";
        s.params = { { "selectivity", P.selectivityDb }, { "sharpness", sharp } };
        items.push_back (s);
    }

    // Profundidad y carácter
    const bool littleWork = mIn.harshnessDb <= obj.residualDb && A.resonances.empty();
    {
        S s; s.section = "profundidad"; s.title = littleWork ? "Profundidad: apenas hay trabajo" : "Profundidad y carácter";
        s.kind = littleWork ? S::NotNeeded : S::Action;
        s.measured = "Las resonancias de la zona sobresalen de mediana " + (peaks.empty() ? std::string ("—") : fmt (median (peaks) + T)) + " dB en sus picos";
        s.proposal = "Profundidad " + fmt (P.depthDb) + " dB · carácter " + (P.character == Character::Soft ? "suave" : "duro");
        s.reason = littleWork
            ? "La toma ya está por debajo de la aspereza del objetivo (" + fmt (mIn.harshnessDb) + " frente a " + fmt (obj.residualDb)
              + " dB) y no hay resonancias que se repitan. Basta con muy poca profundidad (o quitar el plugin): forzarlo solo apagaría el sonido."
            : "La profundidad es el máximo que se puede quitar en cada frecuencia. Con " + fmt (P.depthDb) + " dB las resonancias se quedan "
              "a su altura natural y no se convierten en agujeros. "
              + std::string (P.character == Character::Soft ? "Carácter suave: la atenuación crece poco a poco y se acerca a la profundidad sin llegar de golpe; suena más natural."
                                                            : "Carácter duro: quita todo lo que sobresale hasta la profundidad; más eficaz y más audible.");
        if (o.valid && o.meanReductionDb > obj.maxMeanReductionDb)
            s.reason += " Aviso: incluso así quita " + fmt (o.meanReductionDb) + " dB de media; la toma tiene mucho que tratar o la zona es demasiado ancha.";
        s.params = { { "depth", P.depthDb }, { "character", (float) P.character } };
        items.push_back (s);
    }

    // Tiempos
    {
        S s; s.section = "tiempos"; s.title = "Ataque y release";
        s.measured = "Fuente: " + prof.name;
        s.proposal = "Ataque " + fmt (P.attackMs, 0) + " ms · release " + fmt (P.releaseMs, 0) + " ms";
        s.reason = "Smooth es un compresor por frecuencia: el ataque decide cuánto tarda en agarrar una resonancia y el release cuánto tarda en soltarla. "
                   + std::string (prof.voice ? "En la voz, las resonancias cambian con cada vocal: tiempos cortos para seguirlas sin dejar la atenuación «colgada» en la siguiente sílaba."
                                             : "Con estos tiempos sigue a las notas sin bombear entre ellas.")
                   + " Unos 5 ms es el mínimo útil: el motor revisa el espectro cada " + fmt (1000.0 * fftSizeFor (sr) / 8 / sr) + " ms.";
        s.params = { { "attack", P.attackMs }, { "release", P.releaseMs } };
        items.push_back (s);
    }

    // Estéreo
    {
        S s; s.section = "estereo"; s.title = "Estéreo";
        if (A.channels == 2)
        {
            s.measured = "Correlación " + fmt (A.correlation, 2) + " · diferencia espectral L/R " + fmt (A.lrDiffDb) + " dB";
            s.proposal = std::string (P.stereo == Stereo::MS ? "Mid/Side" : "L/R") + " · enlace " + fmt (P.link * 100.0f, 0) + " %";
            s.reason = stereoWhy;
            s.params = { { "stereo", (float) P.stereo }, { "link", P.link * 100.0f } };
        }
        else
        {
            s.kind = S::NotNeeded;
            s.measured = "Toma mono";
            s.proposal = "Nada que ajustar";
            s.reason = "Con una sola señal, el modo estéreo y el enlace no intervienen.";
        }
        items.push_back (s);
    }

    // Énfasis
    {
        S s; s.section = "enfasis"; s.title = "Curva de énfasis";
        s.kind = (emphUsed || sibilant) ? S::Action : S::NotNeeded;
        s.measured = top != nullptr ? "Resonancia móvil principal: " + hz (top->freqHz) + ", sobresale " + fmt (top->meanExcessDb) + " dB" : "Sin una zona dominante";
        std::string pr;
        for (int i = 0; i < kNodes; ++i)
            if (std::abs (P.emph[(size_t) i].gainDb) > 0.01f)
                pr += (pr.empty() ? "" : " · ") + std::string ("Nodo ") + std::to_string (i + 1) + ": " + hz (P.emph[(size_t) i].freqHz) + " "
                    + (P.emph[(size_t) i].gainDb > 0 ? "+" : "") + fmt (P.emph[(size_t) i].gainDb) + " dB";
        s.proposal = pr.empty() ? "Curva plana" : pr;
        s.reason = emphWhy.empty() ? "Las resonancias están repartidas: la curva plana trata todas las zonas por igual." : emphWhy;
        for (int i = 0; i < kNodes; ++i)
        {
            const std::string nn = "n" + std::to_string (i + 1);
            s.params.push_back ({ nn + "_freq", P.emph[(size_t) i].freqHz });
            s.params.push_back ({ nn + "_gain", P.emph[(size_t) i].gainDb });
            if (i > 0 && i < kNodes - 1) s.params.push_back ({ nn + "_q", P.emph[(size_t) i].q });
        }
        items.push_back (s);
    }

    // Resonancias fijas
    for (auto& r : A.resonances)
    {
        if (! r.fixed || r.meanExcessDb < 4.0f) continue;
        S s; s.section = "fijas"; s.kind = S::Warning;
        s.title = "Resonancia fija en " + hz (r.freqHz);
        s.measured = "Presente el " + pct (r.persistence * 100.0f) + " del tiempo, sobresale " + fmt (r.meanExcessDb) + " dB, ancho 1/" + fmt (1.0 / r.widthOct, 0) + " oct.";
        s.proposal = "EQ estática antes de Smooth: campana de " + fmt (-roundTo (r.meanExcessDb * 0.6f, 0.5f)) + " dB en " + hz (r.freqHz)
                   + ", Q " + fmt (std::clamp (1.4f / r.widthOct, 0.7f, 8.0f), 1);
        s.reason = "Una resonancia que está siempre (la sala, el micro, el cuerpo del instrumento) no es dinámica: Smooth la atenuaría casi todo el "
                   "tiempo y gastaría su margen en ella. Una EQ la quita igual, sin modular, y deja a Smooth lo que de verdad va y viene.";
        items.push_back (s);
    }

    // Sibilantes
    if (sibilant)
    {
        S s; s.section = "voz"; s.kind = S::Warning; s.title = "Sibilantes fuertes";
        s.measured = "En las eses, 5–11 kHz supera al cuerpo de la voz en " + fmt (A.sibilanceDb) + " dB (p95)";
        s.proposal = "De-esser antes o después de Smooth (el del Channel Strip, por ejemplo)";
        s.reason = "Las sibilantes son ráfagas de ruido de banda ancha, no resonancias estrechas. Smooth puede limarlas, pero un de-esser las controla "
                   "mejor y sin tocar el brillo de las vocales.";
        items.push_back (s);
    }

    // Escucha
    {
        S s; s.section = "escucha"; s.kind = S::Optional; s.title = "Escucha lo que se quita";
        s.proposal = "Activa «Delta» unos segundos";
        s.reason = "Con la escucha delta solo suena lo que Smooth está quitando. Debería sonar a «pitidos» y zumbidos estrechos; si se oye la voz o el "
                   "instrumento entero, la selectividad está baja o la profundidad alta. Vuelve a apagarlo antes de seguir.";
        s.params = { { "delta", 1.0f } };
        items.push_back (s);
    }

    rep.valid = true;
    return rep;
}

} // namespace txsm::assist
