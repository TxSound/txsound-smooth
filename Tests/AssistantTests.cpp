// Pruebas del Asistente de TxSound Smooth: voz sintética con resonancia móvil, resonancia fija
// y sibilantes; mezcla estéreo; ruido sin resonancias.
#include "assistant/SmoothAssistant.h"
#include <cmath>
#include <cstdio>
#include <random>
#include <string>

using namespace txsm;
using namespace txsm::assist;

namespace
{
int failures = 0;
void check (bool ok, const std::string& name, const std::string& detail)
{
    std::printf ("%s  %-60s %s\n", ok ? "OK  " : "FALLO", name.c_str(), detail.c_str());
    if (! ok) ++failures;
}
std::string f1 (double v) { char b[32]; std::snprintf (b, sizeof b, "%.2f", v); return b; }

struct Reso
{
    double b0 = 0, b2 = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    Reso (double f, double q, double sr)
    {
        const double w = 2 * kPi * f / sr, al = std::sin (w) / (2 * q), a0 = 1 + al;
        b0 = al / a0; b2 = -al / a0; a1 = -2 * std::cos (w) / a0; a2 = (1 - al) / a0;
    }
    double operator() (double x)
    {
        const double y = b0 * x + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        return y;
    }
};

// Voz sintética: armónicos con envolvente de formantes, sílabas a 4 Hz, f0 de 105 a 150 Hz
std::vector<float> voice (double sr, double seconds, bool movingRes, bool fixedRes, bool sib, unsigned seed)
{
    const int n = (int) (sr * seconds);
    std::vector<float> y ((size_t) n);
    std::mt19937 g (seed);
    std::normal_distribution<double> nd (0, 1);
    Reso mov (3200, 25, sr), fix (1200, 12, sr), s1 (7000, 1.5, sr);
    std::vector<double> ph (60, 0.0);
    const double formants[3][2] = { { 600, 1.0 }, { 1100, 0.5 }, { 2500, 0.25 } };
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        const double f0 = 127.0 + 22.0 * std::sin (2 * kPi * 0.37 * t) + 6.0 * std::sin (2 * kPi * 3.1 * t);
        const double syl = std::fmod (t * 4.0, 1.0);
        const double env = syl < 0.7 ? std::sin (kPi * syl / 0.7) : 0.0;
        const int sylIdx = (int) (t * 4.0);
        double v = 0.0;
        for (int h = 1; h < 60; ++h)
        {
            const double fh = f0 * h;
            if (fh > sr * 0.45) break;
            ph[(size_t) h] += 2 * kPi * fh / sr;
            double a = 0.0;
            for (auto& fm : formants) a += fm[1] / (1.0 + std::pow ((fh - fm[0]) / (fm[0] * 0.25), 2.0));
            a += 0.02;
            v += a * std::sin (ph[(size_t) h]) / std::sqrt ((double) h);
        }
        v *= env * 0.12;
        double out = v;
        if (movingRes && (sylIdx % 3 == 1)) out += mov (v) * 4.0;   // una de cada tres sílabas
        else mov (v);
        if (fixedRes) out += fix (v) * 2.0;
        if (sib && (sylIdx % 5 == 4) && syl < 0.25) out += s1 (nd (g)) * 0.3;
        y[(size_t) i] = (float) out;
    }
    return y;
}

Profile locucion()
{
    Profile p;
    p.id = "locucion"; p.name = "Locución"; p.voice = true;
    p.zoneLo = 250; p.zoneHi = 12000; p.sharpness = 45; p.sharpMin = 25; p.sharpMax = 70;
    p.attackMs = 5; p.releaseMs = 60; p.depthMin = 3; p.depthMax = 9; p.selMin = 3; p.selMax = 8;
    return p;
}
}

int main()
{
    const double sr = 48000.0;
    Objective obj;   // equilibrado

    // 1. Voz con resonancia móvil a 3,2 kHz, fija a 1,2 kHz y sibilantes
    {
        Audio a { voice (sr, 20.0, true, true, true, 1) };
        Params current;   // valores por defecto del plugin
        auto rep = advise (a, sr, locucion(), obj, current, nullptr, [] (const std::string& s) { std::printf ("      %s\n", s.c_str()); });
        check (rep.valid, "Informe válido", rep.error);
        if (rep.valid)
        {
            const Resonance* mov = nullptr; const Resonance* fix = nullptr;
            for (auto& r : rep.input.resonances)
            {
                std::printf ("      resonancia %.0f Hz  pers %.2f  exceso %.1f  pico %.1f  ancho 1/%.0f  %s\n", r.freqHz, r.persistence,
                             r.meanExcessDb, r.peakExcessDb, 1.0 / r.widthOct, r.fixed ? "FIJA" : "móvil");
                if (std::abs (std::log2 (r.freqHz / 3200.0)) < 1.0 / 6.0 && mov == nullptr) mov = &r;
                if (std::abs (std::log2 (r.freqHz / 1200.0)) < 1.0 / 6.0 && fix == nullptr) fix = &r;
            }
            check (mov != nullptr && ! mov->fixed, "Detecta la resonancia móvil de 3,2 kHz", mov ? f1 (mov->freqHz) + " Hz" : "no");
            check (fix != nullptr && fix->fixed, "Detecta la resonancia fija de 1,2 kHz como fija", fix ? f1 (fix->freqHz) + " Hz, pers " + f1 (fix->persistence) : "no");
            check (rep.input.f0LowHz > 90 && rep.input.f0LowHz < 125, "Fundamental grave de la voz", f1 (rep.input.f0LowHz) + " Hz");
            check (rep.proposed.zoneLoHz >= 2.4f * rep.input.f0LowHz, "Zona por encima de 2,5 × f0 grave", f1 (rep.proposed.zoneLoHz) + " Hz");
            const float fw = fineWidthOct (rep.proposed.sharpness) * 0.6931f * rep.proposed.zoneLoHz;
            check (fw >= rep.input.f0MedHz - 1.0f || rep.proposed.sharpness <= 25.0f, "Ventana fina ≥ 1 armónico en el borde de la zona", f1 (fw) + " Hz frente a " + f1 (rep.input.f0MedHz));
            check (rep.proposed.depthDb >= 3 && rep.proposed.depthDb <= 9, "Profundidad dentro del perfil", f1 (rep.proposed.depthDb) + " dB");
            check (rep.prop.valid && rep.prop.harshnessDb < rep.input.measure.harshnessDb - 0.5f, "La propuesta baja la aspereza (simulación)",
                   f1 (rep.input.measure.harshnessDb) + " -> " + f1 (rep.prop.harshnessDb) + " dB");
            check (rep.prop.meanReductionDb <= obj.maxMeanReductionDb + 0.6f, "Reducción media dentro del objetivo", f1 (rep.prop.meanReductionDb) + " dB");
            bool hasFixed = false, hasSib = false;
            for (auto& s : rep.items)
            {
                hasFixed |= s.section == "fijas";
                hasSib |= s.section == "voz";
            }
            check (hasFixed, "Tarjeta de resonancia fija (EQ estática)", "");
            check (hasSib, "Tarjeta de sibilantes", f1 (rep.input.sibilanceDb) + " dB");
            float v = 0;
            check (rep.proposedValue ("depth", v) && std::abs (v - rep.proposed.depthDb) < 0.01f, "Valor propuesto para el punto naranja", f1 (v));
            check (! rep.proposedValue ("delta", v), "La escucha delta no entra en la propuesta", "");
            // Tu ajuste: los valores por defecto (6 dB) deberían quitar algo, no nada
            check (rep.now.valid, "Simulación del ajuste actual", f1 (rep.now.harshnessDb) + " dB");
        }
    }

    // 2. Ruido rosa sin resonancias: poca profundidad
    {
        std::mt19937 g (5);
        std::normal_distribution<float> nd (0, 0.05f);
        Audio a (1, std::vector<float> ((size_t) (sr * 10)));
        double b0 = 0, b1 = 0, b2 = 0;
        for (auto& v : a[0]) { const double w = nd (g); b0 = 0.99765 * b0 + w * 0.0990460; b1 = 0.96300 * b1 + w * 0.2965164; b2 = 0.57000 * b2 + w * 1.0526913; v = (float) (b0 + b1 + b2 + w * 0.1848); }
        Profile mix; mix.id = "mezcla"; mix.name = "Mezcla"; mix.voice = false; mix.zoneLo = 150; mix.zoneHi = 16000; mix.depthMin = 2; mix.depthMax = 6;
        auto rep = advise (a, sr, mix, obj, Params());
        check (rep.valid, "Ruido: informe válido", rep.error);
        if (rep.valid)
        {
            check (rep.prop.meanReductionDb < 1.0f, "Ruido: la propuesta casi no actúa", f1 (rep.prop.meanReductionDb) + " dB");
            for (auto& r : rep.input.resonances) std::printf ("      ruido: %.0f Hz pers %.2f exceso %.1f\n", r.freqHz, r.persistence, r.meanExcessDb);
            check (rep.input.resonances.size() <= 1, "Ruido: no inventa resonancias", std::to_string (rep.input.resonances.size()));
        }
    }

    // 3. Estéreo ancho: propone Mid/Side
    {
        auto l = voice (sr, 12.0, true, false, false, 7);
        auto r = voice (sr, 12.0, false, false, false, 8);
        std::mt19937 g (9);
        std::normal_distribution<float> nd (0, 0.02f);
        for (size_t i = 0; i < l.size(); ++i) { const float s = nd (g); l[i] = 0.5f * l[i] + s; r[i] = -0.3f * r[i] - s; }
        Profile gtr = locucion(); gtr.voice = false; gtr.name = "Guitarra"; gtr.id = "guitarra";
        auto rep = advise ({ l, r }, sr, gtr, obj, Params());
        check (rep.valid, "Estéreo: informe válido", rep.error);
        if (rep.valid)
            check (rep.proposed.stereo == Stereo::MS, "Estéreo ancho -> Mid/Side", "correlación " + f1 (rep.input.correlation));
    }

    // 4. Toma vacía
    {
        auto rep = advise ({ std::vector<float> ((size_t) sr * 5, 0.0f) }, sr, locucion(), obj, Params());
        check (! rep.valid && ! rep.error.empty(), "Toma en silencio: aviso claro", rep.error);
    }

    std::printf ("\n%s (%d fallos)\n", failures == 0 ? "TODAS LAS PRUEBAS SUPERADAS" : "HAY FALLOS", failures);
    return failures == 0 ? 0 : 1;
}
