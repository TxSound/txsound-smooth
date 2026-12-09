// Capturas de la interfaz para la documentación (no forma parte del plugin).
// Uso: TXSmoothSnapshot <carpeta>
// Señal: voz sintética (armónicos con formantes, sílabas) con una resonancia móvil en 3,2 kHz,
// una fija en 1,2 kHz y alguna sibilante.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
struct Reso
{
    double b0 = 0, b2 = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    Reso (double f, double q, double sr)
    {
        const double w = 2 * juce::MathConstants<double>::pi * f / sr, al = std::sin (w) / (2 * q), a0 = 1 + al;
        b0 = al / a0; b2 = -al / a0; a1 = -2 * std::cos (w) / a0; a2 = (1 - al) / a0;
    }
    double operator() (double x) { const double y = b0 * x + b2 * x2 - a1 * y1 - a2 * y2; x2 = x1; x1 = x; y2 = y1; y1 = y; return y; }
};

struct Voice
{
    double sr;
    int64_t pos = 0;
    double ph[60] {};
    Reso mov, fix, sib;
    juce::Random rnd { 3 };
    explicit Voice (double rate) : sr (rate), mov (3200, 25, rate), fix (1200, 12, rate), sib (7000, 1.5, rate) {}
    float next()
    {
        const double t = (double) pos++ / sr, twoPi = juce::MathConstants<double>::twoPi;
        const double f0 = 127.0 + 22.0 * std::sin (twoPi * 0.37 * t) + 6.0 * std::sin (twoPi * 3.1 * t);
        const double syl = std::fmod (t * 4.0, 1.0);
        const double env = syl < 0.7 ? std::sin (juce::MathConstants<double>::pi * syl / 0.7) : 0.0;
        const int idx = (int) (t * 4.0);
        double v = 0.0;
        for (int h = 1; h < 60 && f0 * h < sr * 0.45; ++h)
        {
            ph[h] += twoPi * f0 * h / sr;
            const double fh = f0 * h;
            double a = 0.02;
            for (auto fm : { std::pair<double, double> { 600, 1.0 }, { 1100, 0.5 }, { 2500, 0.25 } })
                a += fm.second / (1.0 + std::pow ((fh - fm.first) / (fm.first * 0.25), 2.0));
            v += a * std::sin (ph[h]) / std::sqrt ((double) h);
        }
        v *= env * 0.12;
        double out = v + fix (v) * 2.0;
        const double m = mov (v);
        if (idx % 3 == 1) out += m * 4.0;
        if (idx % 5 == 4 && syl < 0.25) out += sib (rnd.nextFloat() * 2.0 - 1.0) * 0.3;
        return (float) out;
    }
};

void save (juce::Component& c, const juce::File& f)
{
    auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
    f.deleteFile();
    juce::FileOutputStream os (f);
    juce::PNGImageFormat().writeImageToStream (img, os);
}
}

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File dir (argc > 1 ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]) : juce::File::getCurrentWorkingDirectory());
    dir.createDirectory();

    std::unique_ptr<juce::AudioProcessor> p (createPluginFilter());
    auto& sp = dynamic_cast<SmoothProcessor&> (*p);
    const double sr = 48000.0;
    const int block = 512;
    sp.prepareToPlay (sr, block);
    sp.applyPreset (1);   // Locución
    sp.setParam ("depth", 9.0f);

    juce::AudioBuffer<float> buf (sp.getTotalNumInputChannels(), block);
    juce::MidiBuffer midi;
    Voice voice (sr);
    auto mm = juce::MessageManager::getInstance();
    auto feed = [&] (double seconds)
    {
        const int blocks = (int) (seconds * sr / block);
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < block; ++i)
            {
                const float v = voice.next();
                for (int c = 0; c < buf.getNumChannels(); ++c) buf.setSample (c, i, c < 2 ? v : 0.0f);
            }
            sp.processBlock (buf, midi);
            if (b % 4 == 0) mm->runDispatchLoopUntil (20);
        }
    };

    // Asistente: captura de 15 s y análisis
    sp.assistant.startCapture();
    feed (15.0);
    sp.assistant.analyseCapture (sp.currentParams());
    while (sp.assistant.isBusy()) mm->runDispatchLoopUntil (50);
    mm->runDispatchLoopUntil (200);
    std::printf ("Estado: %s\n", sp.assistant.getStatus().toRawUTF8());

    for (int tab : { 0, 1, 2 })
    {
        sp.uiTab = tab;
        std::unique_ptr<juce::AudioProcessorEditor> editor (sp.createEditor());
        editor->setSize (SmoothPanel::designWidth, SmoothPanel::designHeight);
        editor->setVisible (true);
        feed (tab == 2 ? 0.3 : 1.6);
        if (tab == 2)
            for (int i = 0; i < 200; ++i) mm->runDispatchLoopUntil (50);   // el analizador mide en otro hilo
        mm->runDispatchLoopUntil (150);
        save (*editor, dir.getChildFile (tab == 0 ? "captura-proceso.png" : tab == 1 ? "captura-asistente.png" : "captura-analizador.png"));
    }

    // Modo alumno: marcas, ajuste propio y comparación
    sp.assistant.studentMode = true;
    sp.assistant.markMode = true;
    sp.assistant.markers = { 3000.0f, 1250.0f, 5200.0f };
    sp.uiTab = 1;
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor (sp.createEditor());
        editor->setSize (SmoothPanel::designWidth, SmoothPanel::designHeight);
        editor->setVisible (true);
        feed (1.0);
        save (*editor, dir.getChildFile ("captura-alumno-antes.png"));
        sp.assistant.compareCurrent (sp.currentParams());
        sp.assistant.compared = true;
        while (sp.assistant.isBusy()) mm->runDispatchLoopUntil (50);
        mm->runDispatchLoopUntil (300);
        feed (1.0);
        save (*editor, dir.getChildFile ("captura-alumno-despues.png"));
    }
    return 0;
}
