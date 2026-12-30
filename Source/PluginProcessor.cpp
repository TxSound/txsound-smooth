#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "dsp/Sanear.h"
#include "ui/GainMatchBar.h"
#include "ui/Text.h"

using tx::T;

namespace
{
using APF = juce::AudioParameterFloat;
using APC = juce::AudioParameterChoice;
using APB = juce::AudioParameterBool;
using NR = juce::NormalisableRange<float>;

auto attrs (const char* unit, int decimals = 1)
{
    return juce::AudioParameterFloatAttributes()
        .withLabel (unit)
        .withStringFromValueFunction ([decimals] (float v, int) { return juce::String (v, decimals).replaceCharacter ('.', ','); });
}

auto hzAttrs()
{
    return juce::AudioParameterFloatAttributes()
        .withLabel ("Hz")
        .withStringFromValueFunction ([] (float v, int)
        {
            return v >= 1000.0f ? juce::String (v / 1000.0f, v >= 10000.0f ? 1 : 2).replaceCharacter ('.', ',') + " k"
                                : juce::String (juce::roundToInt (v));
        });
}

NR skewed (float lo, float hi, float step, float centre)
{
    NR r (lo, hi, step);
    r.setSkewForCentre (centre);
    return r;
}

const float nodeDefaultFreq[txsm::kNodes] = { 150.0f, 500.0f, 1500.0f, 4000.0f, 8000.0f, 12000.0f };
}

SmoothProcessor::SmoothProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Entrada", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Salida", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Llave", juce::AudioChannelSet::stereo(), false)),
      state (*this, nullptr, "TXSmooth", createLayout())
{
    auto r = [this] (const juce::String& id) { return state.getRawParameterValue (id); };
    raw.depth = r ("depth"); raw.selectivity = r ("selectivity"); raw.sharpness = r ("sharpness");
    raw.attack = r ("attack"); raw.release = r ("release"); raw.zoneLo = r ("zone_lo"); raw.zoneHi = r ("zone_hi");
    raw.character = r ("character"); raw.stereo = r ("stereo"); raw.link = r ("link"); raw.detection = r ("detection");
    raw.delta = r ("delta"); raw.mix = r ("mix"); raw.output = r ("output");
    for (int i = 0; i < txsm::kNodes; ++i)
    {
        const juce::String n = "n" + juce::String (i + 1);
        raw.freq[i] = r (n + "_freq");
        raw.gain[i] = r (n + "_gain");
        raw.q[i] = (i > 0 && i < txsm::kNodes - 1) ? r (n + "_q") : nullptr;
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout SmoothProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    auto pid = [] (const juce::String& id) { return juce::ParameterID (id, 1); };

    l.add (std::make_unique<APF> (pid ("depth"), T ("Profundidad"), NR (0.0f, 24.0f, 0.1f), 6.0f, attrs ("dB")));
    l.add (std::make_unique<APF> (pid ("selectivity"), T ("Selectividad"), NR (0.0f, 15.0f, 0.1f), 4.0f, attrs ("dB")));
    l.add (std::make_unique<APF> (pid ("sharpness"), T ("Nitidez"), NR (0.0f, 100.0f, 1.0f), 50.0f, attrs ("", 0)));
    l.add (std::make_unique<APF> (pid ("attack"), T ("Ataque"), skewed (1.0f, 200.0f, 0.1f, 15.0f), 5.0f, attrs ("ms", 0)));
    l.add (std::make_unique<APF> (pid ("release"), T ("Release"), skewed (10.0f, 1000.0f, 1.0f, 120.0f), 80.0f, attrs ("ms", 0)));
    l.add (std::make_unique<APF> (pid ("zone_lo"), T ("Zona: desde"), skewed (20.0f, 4000.0f, 1.0f, 300.0f), 200.0f, hzAttrs()));
    l.add (std::make_unique<APF> (pid ("zone_hi"), T ("Zona: hasta"), skewed (1000.0f, 20000.0f, 10.0f, 8000.0f), 16000.0f, hzAttrs()));
    l.add (std::make_unique<APC> (pid ("character"), T ("Carácter"), juce::StringArray { T ("Suave"), T ("Duro") }, 0));
    l.add (std::make_unique<APC> (pid ("stereo"), T ("Estéreo"),
                                  juce::StringArray { "L/R", "Mid/Side", T ("Solo Mid"), T ("Solo Side") }, 0));
    l.add (std::make_unique<APF> (pid ("link"), T ("Enlace"), NR (0.0f, 100.0f, 1.0f), 100.0f, attrs ("%", 0)));
    l.add (std::make_unique<APC> (pid ("detection"), T ("Detección"), juce::StringArray { T ("Interna"), T ("Llave externa") }, 0));
    l.add (std::make_unique<APB> (pid ("delta"), T ("Delta"), false));
    l.add (std::make_unique<APF> (pid ("mix"), T ("Mezcla"), NR (0.0f, 100.0f, 1.0f), 100.0f, attrs ("%", 0)));
    l.add (std::make_unique<APF> (pid ("output"), T ("Salida"), NR (-12.0f, 12.0f, 0.1f), 0.0f, attrs ("dB")));

    for (int i = 0; i < txsm::kNodes; ++i)
    {
        const juce::String n = "n" + juce::String (i + 1);
        const juce::String name = T ("Énfasis ") + juce::String (i + 1);
        l.add (std::make_unique<APF> (pid (n + "_freq"), name + T (": frecuencia"), skewed (20.0f, 20000.0f, 1.0f, 1000.0f), nodeDefaultFreq[i], hzAttrs()));
        l.add (std::make_unique<APF> (pid (n + "_gain"), name + T (": sensibilidad"), NR (-12.0f, 12.0f, 0.1f), 0.0f, attrs ("dB")));
        if (i > 0 && i < txsm::kNodes - 1)
            l.add (std::make_unique<APF> (pid (n + "_q"), name + ": Q", skewed (0.3f, 8.0f, 0.01f, 1.0f), 1.0f, attrs ("", 2)));
    }
    tx::gainmatch::addParameters (l, true);
    return l;
}

txsm::Params SmoothProcessor::readParams() const
{
    txsm::Params p;
    p.depthDb = raw.depth->load();
    p.selectivityDb = raw.selectivity->load();
    p.sharpness = raw.sharpness->load();
    p.attackMs = raw.attack->load();
    p.releaseMs = raw.release->load();
    p.zoneLoHz = raw.zoneLo->load();
    p.zoneHiHz = juce::jmax (raw.zoneHi->load(), p.zoneLoHz * 1.25f);
    p.character = (txsm::Character) juce::jlimit (0, 1, juce::roundToInt (raw.character->load()));
    p.stereo = (txsm::Stereo) juce::jlimit (0, 3, juce::roundToInt (raw.stereo->load()));
    p.link = raw.link->load() / 100.0f;
    p.external = raw.detection->load() > 0.5f;
    p.delta = raw.delta->load() > 0.5f;
    p.mix = raw.mix->load() / 100.0f;
    p.outputDb = raw.output->load();
    for (int i = 0; i < txsm::kNodes; ++i)
    {
        p.emph[(size_t) i].freqHz = raw.freq[i]->load();
        p.emph[(size_t) i].gainDb = raw.gain[i]->load();
        p.emph[(size_t) i].q = raw.q[i] != nullptr ? raw.q[i]->load() : 0.71f;
    }
    return p;
}

txsm::Params SmoothProcessor::currentParams() const { return readParams(); }

void SmoothProcessor::setParam (const juce::String& id, float value)
{
    if (auto* prm = state.getParameter (id))
    {
        prm->beginChangeGesture();
        prm->setValueNotifyingHost (prm->convertTo0to1 (value));
        prm->endChangeGesture();
    }
}

const std::vector<SmoothProcessor::Preset>& SmoothProcessor::presets()
{
    static const std::vector<Preset> p = [] {
    std::vector<Preset> list = {
        { "Neutro (punto de partida)",
          "Valores por defecto: profundidad moderada, selectividad media y tiempos de voz. Sirve para escuchar qué hace el plugin "
          "en cualquier fuente antes de afinar. Prueba a subir y bajar la profundidad con la escucha delta activada.",
          {} },
        { "Locución: quitar aspereza",
          "Para voz en off y diálogo. La zona empieza por encima de la fundamental para no tocar el cuerpo de la voz, y el énfasis "
          "sube la sensibilidad en 3–4 kHz, donde suele estar la aspereza que cansa. Tiempos cortos para seguir cada vocal.",
          { { "depth", 5.0f }, { "selectivity", 4.0f }, { "sharpness", 40.0f }, { "attack", 5.0f }, { "release", 60.0f },
            { "zone_lo", 300.0f }, { "zone_hi", 10000.0f }, { "n4_freq", 3500.0f }, { "n4_gain", 2.0f }, { "n5_freq", 7500.0f }, { "n5_gain", -3.0f } } },
        { "Voz cantada: brillo sin pitidos",
          "Las resonancias de la voz cantada cambian con cada nota: aquí un proceso dinámico gana a la EQ. Tiempos algo más lentos "
          "que en locución para no «arrugar» las notas largas. Las sibilantes quedan para el de-esser (énfasis −3 dB en 7,5 kHz).",
          { { "depth", 6.0f }, { "selectivity", 4.5f }, { "sharpness", 45.0f }, { "attack", 8.0f }, { "release", 100.0f },
            { "zone_lo", 250.0f }, { "zone_hi", 14000.0f }, { "n5_freq", 7500.0f }, { "n5_gain", -3.0f } } },
        { "Guitarra acústica",
          "Controla el bombeo de la caja en graves (ciertas notas que retumban) y el ataque metálico de las cuerdas, sin tocar "
          "el resto. La zona empieza en 150 Hz para alcanzar las notas que retumban.",
          { { "depth", 5.0f }, { "selectivity", 4.0f }, { "sharpness", 55.0f }, { "attack", 10.0f }, { "release", 120.0f },
            { "zone_lo", 150.0f }, { "zone_hi", 12000.0f } } },
        { "Guitarra eléctrica con distorsión",
          "Carácter duro y más nitidez: la distorsión crea picos estrechos y «fizz» en 2–6 kHz que cambian con cada acorde. "
          "La zona se limita a donde están, para no quitar pegada a los graves.",
          { { "depth", 8.0f }, { "selectivity", 3.5f }, { "sharpness", 60.0f }, { "attack", 5.0f }, { "release", 80.0f },
            { "zone_lo", 800.0f }, { "zone_hi", 8000.0f }, { "character", 1.0f } } },
        { "Platos y overheads",
          "Ataque muy rápido para pillar el golpe y release corto para seguir la cola. La zona empieza en 2 kHz: los tambores "
          "de los overheads no se tocan.",
          { { "depth", 6.0f }, { "selectivity", 4.0f }, { "sharpness", 50.0f }, { "attack", 2.0f }, { "release", 50.0f },
            { "zone_lo", 2000.0f }, { "zone_hi", 16000.0f } } },
        { "Bus de mezcla: limar",
          "Poca profundidad, selectividad alta y tiempos lentos: solo lima los picos más evidentes de la mezcla, sin rehacerla. "
          "Si al activar la delta oyes la mezcla entera, es demasiado.",
          { { "depth", 3.0f }, { "selectivity", 6.0f }, { "sharpness", 35.0f }, { "attack", 20.0f }, { "release", 200.0f },
            { "zone_lo", 150.0f }, { "zone_hi", 16000.0f } } },
        { "Música bajo locución (con llave)",
          "Insértalo en la música y envía la voz a la entrada lateral. Detecta las resonancias y los formantes de la voz y los "
          "quita de la música en ese momento: le deja hueco sin bajar el volumen. Necesita la llave conectada.",
          { { "detection", 1.0f }, { "depth", 6.0f }, { "selectivity", 2.0f }, { "sharpness", 30.0f }, { "attack", 10.0f },
            { "release", 150.0f }, { "zone_lo", 300.0f }, { "zone_hi", 6000.0f } } },
        { "Escuchar lo que se quita",
          "Escucha delta: solo suena lo que Smooth está quitando. Si suena a pitidos y zumbidos estrechos, va bien; si se oye "
          "la fuente entera, la selectividad está baja o la profundidad alta. Desactívala antes de seguir.",
          { { "delta", 1.0f } } },
    };
    if (! tx::kPro)     // la llave externa es de la Pro
    {
        std::erase_if (list, [] (const Preset& x) { return std::any_of (x.values.begin(), x.values.end(),
            [] (const auto& v) { return juce::String (v.first) == "detection"; }); });
        return list;
    }
    // Presets profesionales (solo Pro)
    const std::vector<Preset> pro = {
        { "Pro · Doblaje: sala pequeña",
          "Resonancias de cabina en graves-medios (200–900 Hz). Nitidez alta y release medio: quita el tono de la sala y deja la voz igual de llena.",
          { { "depth", 7.0f }, { "selectivity", 3.5f }, { "sharpness", 70.0f }, { "attack", 12.0f }, { "release", 160.0f },
            { "zone_lo", 180.0f }, { "zone_hi", 2500.0f }, { "n2_freq", 300.0f }, { "n2_gain", 3.0f } } },
        { "Pro · Cuña: voz muy comprimida",
          "Para después de un compresor fuerte, que saca a la vez aspereza y eses. Carácter duro y más sensibilidad en 2,5–5 kHz.",
          { { "depth", 8.0f }, { "selectivity", 3.0f }, { "sharpness", 45.0f }, { "attack", 2.0f }, { "release", 45.0f },
            { "zone_lo", 900.0f }, { "zone_hi", 11000.0f }, { "character", 1.0f }, { "n4_freq", 3600.0f }, { "n4_gain", 3.0f } } },
        { "Pro · Mezcla: solo el centro",
          "Trabaja solo en Mid: lima la voz y la caja de una mezcla cerrada sin tocar los lados ni la anchura.",
          { { "stereo", 2.0f }, { "depth", 4.0f }, { "selectivity", 5.0f }, { "sharpness", 40.0f }, { "attack", 12.0f }, { "release", 140.0f },
            { "zone_lo", 1200.0f }, { "zone_hi", 9000.0f } } },
        { "Pro · Mezcla: lados ásperos",
          "Solo Side: platos, reverbs y sintes abiertos que cansan. El centro queda intacto.",
          { { "stereo", 3.0f }, { "depth", 6.0f }, { "selectivity", 4.0f }, { "sharpness", 50.0f }, { "attack", 5.0f }, { "release", 90.0f },
            { "zone_lo", 2500.0f }, { "zone_hi", 16000.0f } } },
        { "Pro · Máster M/S transparente",
          "Mid y Side por separado, muy poca profundidad y tiempos lentos. La delta tiene que sonar casi a nada.",
          { { "stereo", 1.0f }, { "depth", 2.0f }, { "selectivity", 7.0f }, { "sharpness", 30.0f }, { "attack", 25.0f }, { "release", 250.0f },
            { "zone_lo", 120.0f }, { "zone_hi", 18000.0f } } },
        { "Pro · Música bajo voz: solo lados libres",
          "Con la voz en la llave: abre hueco en el centro de la música y deja los lados enteros. Necesita la llave conectada.",
          { { "stereo", 2.0f }, { "detection", 1.0f }, { "depth", 8.0f }, { "selectivity", 1.5f }, { "sharpness", 25.0f }, { "attack", 8.0f },
            { "release", 180.0f }, { "zone_lo", 250.0f }, { "zone_hi", 7000.0f } } },
    };
    list.insert (list.end(), pro.begin(), pro.end());
    return list;
    }();
    return p;
}

void SmoothProcessor::applyPreset (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) presets().size())) return;
    const auto& pr = presets()[(size_t) index];
    for (auto* prm : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (prm); rp != nullptr && ! tx::gainmatch::isParameter (rp->getParameterID()))
        {
            float value = rp->convertFrom0to1 (rp->getDefaultValue());
            for (auto& kv : pr.values)
                if (rp->getParameterID() == kv.first) value = kv.second;
            rp->beginChangeGesture();
            rp->setValueNotifyingHost (rp->convertTo0to1 (value));
            rp->endChangeGesture();
        }
}

bool SmoothProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    if (layouts.getMainInputChannelSet() != out)
        return false;
    if (layouts.inputBuses.size() > 1)
    {
        const auto key = layouts.getChannelSet (true, 1);
        if (! key.isDisabled() && key != juce::AudioChannelSet::mono() && key != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

void SmoothProcessor::prepareToPlay (double sampleRate, int)
{
    currentRate = sampleRate;
    const int nc = juce::jlimit (1, 2, getMainBusNumOutputChannels());
    engine.setParams (readParams());
    engine.prepare (sampleRate, nc);
    assistant.prepare (sampleRate, nc);
    latencySamples = engine.getLatency();
    setLatencySamples (engine.getLatency());
    gainMatch.setBypass (state.getRawParameterValue (tx::gainmatch::bypassId));
    gainMatch.prepare (sampleRate, nc, engine.getLatency());
    vuCoef = std::exp (-1.0 / (0.3 * sampleRate));
    vuIn = vuOut = 0.0;
    rmsIn[0] = rmsIn[1] = rmsOut[0] = rmsOut[1] = 0.0;
    meterChannels = nc;
}

void SmoothProcessor::measure (const juce::AudioBuffer<float>& b, int nc, int n, double* rmsState,
                               std::atomic<float>* peakDb, std::atomic<float>* rmsDb)
{
    for (int c = 0; c < nc && c < 2; ++c)
    {
        const float* x = b.getReadPointer (c);
        float pk = 0.0f;
        double st = rmsState[c];
        for (int i = 0; i < n; ++i)
        {
            pk = juce::jmax (pk, std::abs (x[i]));
            st = (double) x[i] * x[i] + vuCoef * (st - (double) x[i] * x[i]);
        }
        rmsState[c] = st;
        rmsDb[c] = (float) (10.0 * std::log10 (st + 1e-12));
        const float pdb = juce::Decibels::gainToDecibels (pk, -120.0f);
        float cur = peakDb[c].load();
        while (pdb > cur && ! peakDb[c].compare_exchange_weak (cur, pdb)) {}
    }
}

void SmoothProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    tx::sanear (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), buffer.getNumSamples());
    transport.update (getPlayHead());
    engine.setParams (readParams());

    auto main = getBusBuffer (buffer, true, 0);
    const int n = buffer.getNumSamples();
    const int nc = juce::jmin (2, main.getNumChannels());
    if (n == 0 || nc == 0) return;

    const float* keyPtrs[2] {};
    int nk = 0;
    if (getBusCount (true) > 1)
        if (auto* bus = getBus (true, 1); bus != nullptr && bus->isEnabled())
        {
            auto key = getBusBuffer (buffer, true, 1);
            nk = juce::jmin (2, key.getNumChannels());
            for (int c = 0; c < nk; ++c) keyPtrs[c] = key.getReadPointer (c);
        }
    keyConnected = nk > 0;

    assistant.pushAudio (main.getArrayOfReadPointers(), nc, n);

    // VU de entrada (0 VU = −18 dBFS RMS, integración de 300 ms)
    auto vu = [this, nc, n] (const juce::AudioBuffer<float>& b, double& st)
    {
        for (int i = 0; i < n; ++i)
        {
            double s = 0.0;
            for (int c = 0; c < nc; ++c) s += (double) b.getSample (c, i) * b.getSample (c, i);
            st = s / nc + vuCoef * (st - s / nc);
        }
        return (float) (10.0 * std::log10 (st + 1e-12) + 18.0);
    };
    inVu = vu (main, vuIn);
    measure (main, nc, n, rmsIn, inPeakDb, inRmsDb);

    gainMatch.measureInput (main.getArrayOfReadPointers(), nc, n);
    engine.process (main.getArrayOfWritePointers(), nc, nk > 0 ? keyPtrs : nullptr, nk, n);

    gainMatch.process (main.getArrayOfWritePointers(), nc, n, state.getRawParameterValue (tx::gainmatch::onId)->load() > 0.5f,
                       juce::roundToInt (state.getRawParameterValue (tx::gainmatch::modeId)->load()),
                       raw.delta->load() > 0.5f);
    outVu = vu (main, vuOut);
    measure (main, nc, n, rmsOut, outPeakDb, outRmsDb);

    for (int c = main.getNumChannels(); c < getTotalNumOutputChannels(); ++c)
        buffer.clear (c, 0, n);
}

juce::AudioProcessorEditor* SmoothProcessor::createEditor()
{
    return new SmoothEditor (*this);
}

void SmoothProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto s = state.copyState();
    s.setProperty ("uiScale", uiScale, nullptr);
    s.setProperty ("uiTab", uiTab, nullptr);
    s.setProperty ("asSource", assistant.sourceId, nullptr);
    s.setProperty ("asObjective", assistant.objectiveId, nullptr);
    ab.save (s);
    if (auto xml = s.createXml())
        copyXmlToBinary (*xml, destData);
}

void SmoothProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (state.state.getType()))
        {
            auto s = juce::ValueTree::fromXml (*xml);
            ab.load (s);
            uiScale = (float) s.getProperty ("uiScale", 1.0f);
            uiTab = juce::jlimit (0, 2, (int) s.getProperty ("uiTab", 0));
            assistant.sourceId = s.getProperty ("asSource", assistant.sourceId).toString();
            assistant.objectiveId = s.getProperty ("asObjective", assistant.objectiveId).toString();
            tx::gainmatch::migrate (s);
            state.replaceState (s);
        }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SmoothProcessor();
}
