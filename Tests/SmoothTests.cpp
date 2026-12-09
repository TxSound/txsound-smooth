// Pruebas de medición del motor de TxSound Smooth (consola, sin JUCE).
#include "dsp/Smooth.h"
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

using namespace txsm;

namespace
{
int failures = 0;

void check (bool ok, const std::string& name, const std::string& detail)
{
    std::printf ("%s  %-58s %s\n", ok ? "OK  " : "FALLO", name.c_str(), detail.c_str());
    if (! ok) ++failures;
}

std::string f1 (double v, const char* unit = "") { char b[64]; std::snprintf (b, sizeof b, "%.2f%s", v, unit); return b; }

using Sig = std::vector<std::vector<float>>;

Sig run (Engine& e, Sig in, const Sig* key = nullptr, int block = 333)
{
    const int nc = (int) in.size(), n = (int) in[0].size();
    for (int s = 0; s < n; s += block)
    {
        const int len = std::min (block, n - s);
        float* io[2] {};
        const float* k[2] {};
        for (int c = 0; c < nc; ++c) io[c] = in[(size_t) c].data() + s;
        int nk = 0;
        if (key != nullptr) { nk = (int) key->size(); for (int c = 0; c < nk; ++c) k[c] = (*key)[(size_t) c].data() + s; }
        e.process (io, nc, nk > 0 ? k : nullptr, nk, len);
    }
    return in;
}

std::vector<float> noise (int n, unsigned seed, float amp = 0.1f)
{
    std::mt19937 g (seed);
    std::normal_distribution<float> d (0.0f, amp);
    std::vector<float> x ((size_t) n);
    for (auto& v : x) v = d (g);
    return x;
}

// Ruido rosa aproximado (filtro de Kellet)
std::vector<float> pink (int n, unsigned seed, float amp = 0.1f)
{
    auto w = noise (n, seed, 1.0f);
    double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
    std::vector<float> y ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        const double x = w[(size_t) i];
        b0 = 0.99886 * b0 + x * 0.0555179; b1 = 0.99332 * b1 + x * 0.0750759; b2 = 0.96900 * b2 + x * 0.1538520;
        b3 = 0.86650 * b3 + x * 0.3104856; b4 = 0.55000 * b4 + x * 0.5329522; b5 = -0.7616 * b5 - x * 0.0168980;
        y[(size_t) i] = (float) ((b0 + b1 + b2 + b3 + b4 + b5 + b6 + x * 0.5362) * 0.11 * amp);
        b6 = x * 0.115926;
    }
    return y;
}

// Resonancia: ruido filtrado por un resonador de 2.º orden (Q alto)
std::vector<float> resonance (int n, double sr, double f0, double q, unsigned seed, float amp)
{
    auto w = noise (n, seed, 1.0f);
    const double w0 = 2 * kPi * f0 / sr, alpha = std::sin (w0) / (2 * q);
    const double b0 = alpha, b2 = -alpha, a0 = 1 + alpha, a1 = -2 * std::cos (w0), a2 = 1 - alpha;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    std::vector<float> y ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        const double x = w[(size_t) i];
        const double v = (b0 * x + b2 * x2 - a1 * y1 - a2 * y2) / a0;
        x2 = x1; x1 = x; y2 = y1; y1 = v;
        y[(size_t) i] = (float) (v * amp);
    }
    return y;
}

// Nivel de una banda (dB) con FFT por tramas, desde 'start'
double bandDb (const std::vector<float>& x, double sr, double lo, double hi, int start)
{
    const int N = 4096;
    Fft f;
    f.prepare (N);
    std::vector<Cpx> b ((size_t) N);
    double e = 0.0;
    int frames = 0;
    for (int s = start; s + N <= (int) x.size(); s += N / 2, ++frames)
    {
        for (int i = 0; i < N; ++i)
            b[(size_t) i] = Cpx (x[(size_t) (s + i)] * (float) (0.5 - 0.5 * std::cos (2 * kPi * i / N)), 0.0f);
        f.transform (b.data(), false);
        for (int k = (int) (lo * N / sr); k <= (int) (hi * N / sr); ++k) e += std::norm (b[(size_t) k]);
    }
    return 10.0 * std::log10 (e / std::max (1, frames) + 1e-30);
}

double maxErrDb (const std::vector<float>& a, const std::vector<float>& ref, int lag)
{
    double err = 0.0, sig = 0.0;
    for (size_t i = (size_t) lag; i < a.size(); ++i)
    {
        const double d = a[i] - ref[i - (size_t) lag];
        err = std::max (err, std::abs (d));
        sig = std::max (sig, (double) std::abs (ref[i - (size_t) lag]));
    }
    return 20.0 * std::log10 (err / std::max (1e-30, sig) + 1e-30);
}

Params base()
{
    Params p;
    p.zoneLoHz = 100.0f;
    p.zoneHiHz = 18000.0f;
    return p;
}
}

int main()
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const std::string at = " @" + std::to_string ((int) sr);
        const int n = (int) (sr * 6.0);

        // 1. Nulo con profundidad 0 y latencia
        {
            Engine e;
            auto p = base(); p.depthDb = 0.0f;
            e.setParams (p);
            e.prepare (sr, 2);
            Sig in { pink (n, 1), pink (n, 2) };
            auto out = run (e, in);
            const int L = e.getLatency();
            const double err = std::max (maxErrDb (out[0], in[0], L), maxErrDb (out[1], in[1], L));
            check (err < -110.0, "Profundidad 0: nulo con la entrada retrasada" + at, f1 (err, " dB"));
            // Latencia medida con un impulso
            Engine e2; e2.setParams (p); e2.prepare (sr, 1);
            Sig imp { std::vector<float> ((size_t) (L * 3), 0.0f) };
            imp[0][100] = 1.0f;
            auto o = run (e2, imp);
            int peak = 0;
            for (int i = 0; i < (int) o[0].size(); ++i) if (std::abs (o[0][(size_t) i]) > std::abs (o[0][(size_t) peak])) peak = i;
            check (peak - 100 == L, "Latencia medida = comunicada" + at, std::to_string (peak - 100) + " / " + std::to_string (L) + " muestras");
        }

        // 2. Ruido rosa + resonancia intermitente a 3 kHz
        {
            auto bg = pink (n, 3, 0.2f);
            auto res = resonance (n, sr, 3000.0, 40.0, 4, 0.6f);
            std::vector<float> x ((size_t) n), mask ((size_t) n);
            for (int i = 0; i < n; ++i)
            {
                const bool on = ((int) (i / (sr * 0.5))) % 2 == 1;   // medio segundo sí, medio no
                x[(size_t) i] = bg[(size_t) i] + (on ? res[(size_t) i] : 0.0f);
            }
            Engine e;
            auto p = base(); p.depthDb = 12.0f; p.selectivityDb = 4.0f; p.sharpness = 60.0f;
            e.setParams (p);
            e.prepare (sr, 1);
            Sig in { x };
            auto out = run (e, in);
            const int L = e.getLatency(), st = (int) sr;
            std::vector<float> ref ((size_t) n, 0.0f);
            for (int i = L; i < n; ++i) ref[(size_t) i] = x[(size_t) (i - L)];
            const double resIn = bandDb (ref, sr, 2850, 3150, st), resOut = bandDb (out[0], sr, 2850, 3150, st);
            const double loIn = bandDb (ref, sr, 300, 1500, st), loOut = bandDb (out[0], sr, 300, 1500, st);
            const double hiIn = bandDb (ref, sr, 6000, 12000, st), hiOut = bandDb (out[0], sr, 6000, 12000, st);
            check (resIn - resOut > 4.0, "Resonancia a 3 kHz atenuada" + at, f1 (resIn - resOut, " dB"));
            check (std::abs (loIn - loOut) < 0.8 && std::abs (hiIn - hiOut) < 0.8, "Resto del espectro intacto" + at,
                   "300-1500 Hz " + f1 (loIn - loOut, " dB") + ", 6-12 kHz " + f1 (hiIn - hiOut, " dB"));

            // Escucha delta: normal + delta = seca
            Engine ed; auto pd = p; pd.delta = true; ed.setParams (pd); ed.prepare (sr, 1);
            auto d = run (ed, Sig { x });
            std::vector<float> sum ((size_t) n);
            for (int i = 0; i < n; ++i) sum[(size_t) i] = out[0][(size_t) i] + d[0][(size_t) i];
            check (maxErrDb (sum, x, L) < -100.0, "Salida + delta = entrada" + at, f1 (maxErrDb (sum, x, L), " dB"));
            check (bandDb (d[0], sr, 2850, 3150, st) > bandDb (d[0], sr, 300, 1500, st) + 10.0,
                   "Delta: suena sobre todo la resonancia" + at, f1 (bandDb (d[0], sr, 2850, 3150, st) - bandDb (d[0], sr, 300, 1500, st), " dB"));

            // Zona: con la zona por encima de 5 kHz no se toca la resonancia
            Engine ez; auto pz = p; pz.zoneLoHz = 5000.0f; ez.setParams (pz); ez.prepare (sr, 1);
            auto oz = run (ez, Sig { x });
            const double rz = resIn - bandDb (oz[0], sr, 2850, 3150, st);
            check (std::abs (rz) < 0.5, "Zona desde 5 kHz: la de 3 kHz no se toca" + at, f1 (rz, " dB"));

            // Énfasis −12 dB en 3 kHz: no actúa; +6 dB con selectividad alta: sí
            Engine ee; auto pe = p; pe.emph[2] = { 3000.0f, -12.0f, 1.0f }; ee.setParams (pe); ee.prepare (sr, 1);
            auto oe = run (ee, Sig { x });
            const double re = resIn - bandDb (oe[0], sr, 2850, 3150, st);
            check (re < (resIn - resOut) * 0.6, "Énfasis −12 dB en 3 kHz reduce la acción" + at, f1 (re, " dB"));

            // Mezcla 0 = seca
            Engine em; auto pm = p; pm.mix = 0.0f; em.setParams (pm); em.prepare (sr, 1);
            auto om = run (em, Sig { x });
            check (maxErrDb (om[0], x, L) < -120.0, "Mezcla 0 %: salida = entrada retrasada" + at, f1 (maxErrDb (om[0], x, L), " dB"));
        }

        // 3. Ruido rosa sin resonancias: casi no actúa
        {
            Engine e; auto p = base(); p.depthDb = 12.0f; p.selectivityDb = 6.0f; e.setParams (p); e.prepare (sr, 1);
            auto x = pink (n, 7, 0.2f);
            auto out = run (e, Sig { x });
            const int L = e.getLatency();
            std::vector<float> ref ((size_t) n, 0.0f);
            for (int i = L; i < n; ++i) ref[(size_t) i] = x[(size_t) (i - L)];
            const double d = bandDb (ref, sr, 100, 18000, (int) sr) - bandDb (out[0], sr, 100, 18000, (int) sr);
            check (d < 1.0, "Ruido rosa sin resonancias: reducción media < 1 dB" + at, f1 (d, " dB"));
        }

        // 4. Llave externa: ruido en la pista, tono a 2 kHz en la llave
        {
            Engine e; auto p = base(); p.external = true; p.depthDb = 10.0f; e.setParams (p); e.prepare (sr, 1);
            auto x = pink (n, 8, 0.2f);
            auto kn = pink (n, 9, 0.05f);
            auto tone = resonance (n, sr, 2000.0, 60.0, 10, 0.8f);
            for (int i = 0; i < n; ++i) kn[(size_t) i] += tone[(size_t) i];
            Sig key { kn };
            auto out = run (e, Sig { x }, &key);
            const int L = e.getLatency();
            std::vector<float> ref ((size_t) n, 0.0f);
            for (int i = L; i < n; ++i) ref[(size_t) i] = x[(size_t) (i - L)];
            const double r2k = bandDb (ref, sr, 1900, 2100, (int) sr) - bandDb (out[0], sr, 1900, 2100, (int) sr);
            const double r500 = bandDb (ref, sr, 400, 600, (int) sr) - bandDb (out[0], sr, 400, 600, (int) sr);
            check (r2k > 4.0 && r500 < 0.8, "Llave: atenúa la pista donde resuena la llave" + at,
                   "2 kHz " + f1 (r2k, " dB") + ", 500 Hz " + f1 (r500, " dB"));
        }

        // 5. Solo Side con señal mono (L = R): no cambia nada
        {
            Engine e; auto p = base(); p.stereo = Stereo::SideOnly; p.depthDb = 12.0f; e.setParams (p); e.prepare (sr, 2);
            auto x = pink (n, 11, 0.2f);
            auto r = resonance (n, sr, 3000.0, 40.0, 12, 0.6f);
            for (int i = 0; i < n; ++i) x[(size_t) i] += r[(size_t) i];
            auto out = run (e, Sig { x, x });
            const int L = e.getLatency();
            check (maxErrDb (out[0], x, L) < -100.0 && maxErrDb (out[1], x, L) < -100.0,
                   "Solo Side con señal mono: salida = entrada" + at, f1 (maxErrDb (out[0], x, L), " dB"));

            // Solo Mid sí actúa, y L y R quedan idénticos
            Engine m; auto pm = p; pm.stereo = Stereo::MidOnly; m.setParams (pm); m.prepare (sr, 2);
            auto om = run (m, Sig { x, x });
            double diff = 0.0;
            for (int i = 0; i < n; ++i) diff = std::max (diff, (double) std::abs (om[0][(size_t) i] - om[1][(size_t) i]));
            std::vector<float> ref ((size_t) n, 0.0f);
            for (int i = L; i < n; ++i) ref[(size_t) i] = x[(size_t) (i - L)];
            const double red = bandDb (ref, sr, 2850, 3150, (int) sr) - bandDb (om[0], sr, 2850, 3150, (int) sr);
            check (red > 5.0 && diff < 1e-6, "Solo Mid: atenúa y conserva L = R" + at, f1 (red, " dB"));
        }

        // 6. Enlace: resonancia solo en L; con enlace 100 % también se atenúa R a 3 kHz
        {
            auto l = pink (n, 13, 0.2f), r = pink (n, 14, 0.2f);
            auto res = resonance (n, sr, 3000.0, 40.0, 15, 0.6f);
            for (int i = 0; i < n; ++i) l[(size_t) i] += res[(size_t) i];
            auto measureR = [&] (float link)
            {
                Engine e; auto p = base(); p.depthDb = 12.0f; p.link = link; e.setParams (p); e.prepare (sr, 2);
                auto o = run (e, Sig { l, r });
                const int L = e.getLatency();
                std::vector<float> ref ((size_t) n, 0.0f);
                for (int i = L; i < n; ++i) ref[(size_t) i] = r[(size_t) (i - L)];
                return bandDb (ref, sr, 2850, 3150, (int) sr) - bandDb (o[1], sr, 2850, 3150, (int) sr);
            };
            const double r0 = measureR (0.0f), r1 = measureR (1.0f);
            check (r0 < 0.8 && r1 > 4.0, "Enlace 0 % / 100 %: R sigue a L" + at, f1 (r0, " dB") + " / " + f1 (r1, " dB"));
        }

        // 7. Silencio -> silencio
        {
            Engine e; e.setParams (base()); e.prepare (sr, 2);
            auto out = run (e, Sig { std::vector<float> ((size_t) n / 4, 0.0f), std::vector<float> ((size_t) n / 4, 0.0f) });
            float m = 0.0f;
            for (auto& c : out) for (float v : c) m = std::max (m, std::abs (v));
            check (m == 0.0f, "Silencio -> silencio" + at, f1 (m));
        }
    }

    // 8. Tiempos: ataque y release sobre una ráfaga resonante (48 kHz)
    {
        const double sr = 48000.0;
        const int n = (int) (sr * 3);
        auto bg = pink (n, 20, 0.1f);
        auto res = resonance (n, sr, 2500.0, 40.0, 21, 0.8f);
        std::vector<float> x ((size_t) n);
        for (int i = 0; i < n; ++i) x[(size_t) i] = bg[(size_t) i] + (i >= sr && i < 2 * sr ? res[(size_t) i] : 0.0f);
        auto timeToRelease = [&] (float relMs)
        {
            Engine e; auto p = base(); p.depthDb = 12.0f; p.releaseMs = relMs; e.setParams (p); e.prepare (sr, 1);
            float* io[1];
            std::vector<float> buf (x);
            double t = -1.0;
            for (int s = 0; s < n; s += 256)
            {
                io[0] = buf.data() + s;
                e.process (io, 1, nullptr, 0, std::min (256, n - s));
                if (s > 2 * sr && t < 0.0 && e.maxReductionDb.load() < 3.0f) t = (s - 2 * sr) / sr * 1000.0;
            }
            return t;
        };
        const double fast = timeToRelease (30.0f), slow = timeToRelease (300.0f);
        check (fast > 0 && slow > fast * 3.0, "Release 30 ms frente a 300 ms (hasta quedar por debajo de 3 dB)", f1 (fast, " ms") + " / " + f1 (slow, " ms"));
    }

    // 9. Curva de énfasis: nodo campana +6 dB a 1 kHz = +6 dB en 1 kHz
    {
        std::array<EmphNode, kNodes> nodes = Params().emph;
        nodes[2] = { 1000.0f, 6.0f, 1.0f };
        const float at1k = emphasisDb (nodes, 1000.0, 48000.0), at100 = emphasisDb (nodes, 100.0, 48000.0);
        check (std::abs (at1k - 6.0f) < 0.05f && std::abs (at100) < 0.3f, "Énfasis: campana +6 dB en 1 kHz", f1 (at1k, " dB"));
    }

    std::printf ("\n%s (%d fallos)\n", failures == 0 ? "TODAS LAS PRUEBAS SUPERADAS" : "HAY FALLOS", failures);
    return failures == 0 ? 0 : 1;
}
