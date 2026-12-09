#include "AssistantEngine.h"
#include "BinaryData.h"

namespace txsm
{
namespace
{
juce::String T (const char* s) { return juce::String::fromUTF8 (s); }

std::string str (const juce::var& v, const char* key, const char* def = "")
{
    const auto s = v.getProperty (key, def).toString();
    return s.toStdString();
}
float num (const juce::var& v, const char* key, float def)
{
    const auto x = v.getProperty (key, def);
    return x.isVoid() ? def : (float) (double) x;
}
void range (const juce::var& v, const char* key, float& a, float& b)
{
    const auto r = v.getProperty (key, {});
    if (r.isArray() && r.size() >= 2) { a = (float) (double) r[0]; b = (float) (double) r[1]; }
}
}

juce::File Rules::userFile()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
        .getChildFile ("TxSound").getChildFile ("Smooth").getChildFile ("Asistente").getChildFile ("perfiles.json");
}

juce::var Rules::load (juce::String* origin)
{
    const auto f = userFile();
    if (f.existsAsFile())
    {
        auto v = juce::JSON::parse (f.loadFileAsString());
        if (v.isObject() && v.getProperty ("fuentes", {}).isArray())
        {
            if (origin) *origin = T ("Tus reglas: ") + f.getFullPathName();
            return v;
        }
        if (origin) *origin = T ("Tu perfiles.json tiene un error de formato: uso las reglas de fábrica.");
    }
    else if (origin)
        *origin = T ("Reglas de fábrica");
    return juce::JSON::parse (juce::String::fromUTF8 (BinaryData::perfiles_json, BinaryData::perfiles_jsonSize));
}

std::vector<assist::Profile> Rules::profiles (const juce::var& rules)
{
    std::vector<assist::Profile> out;
    if (auto* arr = rules.getProperty ("fuentes", {}).getArray())
        for (auto& v : *arr)
        {
            assist::Profile p;
            p.id = str (v, "id", "fuente");
            p.name = str (v, "nombre", p.id.c_str());
            p.voice = (bool) v.getProperty ("voz", false);
            range (v, "zona", p.zoneLo, p.zoneHi);
            p.sharpness = num (v, "nitidez", p.sharpness);
            range (v, "nitidez_rango", p.sharpMin, p.sharpMax);
            p.attackMs = num (v, "ataque", p.attackMs);
            p.releaseMs = num (v, "release", p.releaseMs);
            p.character = v.getProperty ("caracter", "suave").toString() == "duro" ? 1 : 0;
            range (v, "profundidad", p.depthMin, p.depthMax);
            range (v, "selectividad", p.selMin, p.selMax);
            range (v, "aspereza", p.harshLo, p.harshHi);
            p.sibilanceApart = (bool) v.getProperty ("sibilantes_aparte", p.voice);
            p.note = str (v, "nota");
            out.push_back (p);
        }
    if (out.empty()) out.push_back ({});
    return out;
}

std::vector<assist::Objective> Rules::objectives (const juce::var& rules)
{
    std::vector<assist::Objective> out;
    if (auto* arr = rules.getProperty ("objetivos", {}).getArray())
        for (auto& v : *arr)
        {
            assist::Objective o;
            o.id = str (v, "id", "objetivo");
            o.name = str (v, "nombre", o.id.c_str());
            o.treatPercent = num (v, "tratar", o.treatPercent);
            o.residualDb = num (v, "aspereza", o.residualDb);
            o.maxMeanReductionDb = num (v, "reduccion_media_max", o.maxMeanReductionDb);
            o.depthScale = num (v, "escala", o.depthScale);
            out.push_back (o);
        }
    if (out.empty()) out.push_back ({});
    return out;
}

//==============================================================================
AssistantEngine::AssistantEngine() : juce::Thread ("TxSound Smooth Asistente")
{
    reloadRules();
}

AssistantEngine::~AssistantEngine()
{
    stopCapture();
    stopThread (15000);
    cancelPendingUpdate();
}

void AssistantEngine::reloadRules()
{
    rules = Rules::load (&rulesOrigin);
    profiles = Rules::profiles (rules);
    objectives = Rules::objectives (rules);
    auto hasP = [this] (const juce::String& id) { for (auto& p : profiles) if (u8 (p.id) == id) return true; return false; };
    auto hasO = [this] (const juce::String& id) { for (auto& o : objectives) if (u8 (o.id) == id) return true; return false; };
    if (! hasP (sourceId)) sourceId = u8 (profiles.front().id);
    if (! hasO (objectiveId)) objectiveId = u8 (objectives[std::min<size_t> (1, objectives.size() - 1)].id);
}

void AssistantEngine::prepare (double sampleRate, int numChannels)
{
    if (std::abs (sampleRate - hostRate) > 1.0 || numChannels != hostChannels)
        armed.store (false);
    hostRate = sampleRate;
    hostChannels = juce::jlimit (1, 2, numChannels);
}

void AssistantEngine::pushAudio (const float* const* ch, int nc, int n)
{
    writing.store (true);
    if (armed.load() && nc > 0 && n > 0)
    {
        bool silent = true;
        for (int c = 0; c < nc && silent; ++c)
            for (int i = 0; i < n; ++i)
                if (ch[c][i] != 0.0f) { silent = false; break; }
        const int pos = capPos.load();
        const int len = juce::jmin (n, capture.getNumSamples() - pos);
        if (! silent && len > 0)
        {
            for (int c = 0; c < capture.getNumChannels(); ++c)
                capture.copyFrom (c, pos, ch[juce::jmin (c, nc - 1)], len);
            capPos.store (pos + len);
        }
    }
    writing.store (false);
}

void AssistantEngine::startCapture()
{
    stopCapture();
    captureRate = hostRate;
    capture.setSize (hostChannels, (int) (captureRate * maxSeconds), false, true, false);
    capPos.store (0);
    armed.store (true);
    sendChangeMessage();
}

void AssistantEngine::stopCapture()
{
    armed.store (false);
    while (writing.load())
        juce::Thread::yield();
    sendChangeMessage();
}

double AssistantEngine::capturedSeconds() const { return capPos.load() / juce::jmax (1.0, captureRate); }
bool AssistantEngine::captureFull() const { return capture.getNumSamples() > 0 && capPos.load() >= capture.getNumSamples(); }

juce::String AssistantEngine::getStatus() const
{
    const juce::ScopedLock sl (resultLock);
    return status;
}

bool AssistantEngine::launch (Job j, const Params& current)
{
    if (isThreadRunning()) return false;
    job = j;
    workParams = current;
    workProfile = profiles.front();
    for (auto& p : profiles) if (u8 (p.id) == sourceId) workProfile = p;
    workObjective = objectives.front();
    for (auto& o : objectives) if (u8 (o.id) == objectiveId) workObjective = o;
    {
        const juce::ScopedLock sl (resultLock);
        status = j == Job::Compare ? T ("Simulando tu ajuste…") : T ("Analizando…");
    }
    startThread (juce::Thread::Priority::low);
    sendChangeMessage();
    return true;
}

bool AssistantEngine::analyseCapture (const Params& current)
{
    if (isThreadRunning()) return false;
    stopCapture();
    const int n = capPos.load();
    if (n < (int) (captureRate * minSeconds))
    {
        const juce::ScopedLock sl (resultLock);
        status = T ("Captura demasiado corta: reproduce al menos 3 segundos con señal.");
        sendChangeMessage();
        return false;
    }
    workAudio.assign ((size_t) capture.getNumChannels(), {});
    for (int c = 0; c < capture.getNumChannels(); ++c)
        workAudio[(size_t) c].assign (capture.getReadPointer (c), capture.getReadPointer (c) + n);
    workRate = captureRate;
    workOrigin = T ("Toma capturada (") + juce::String (n / captureRate, 1).replace (".", ",") + " s)";
    studentValid = false;
    compared = false;
    return launch (Job::Advise, current);
}

bool AssistantEngine::analyseFile (const juce::File& file, const Params& current)
{
    if (isThreadRunning()) return false;
    workFile = file;
    workOrigin = file.getFileName();
    studentValid = false;
    compared = false;
    return launch (Job::AdviseFile, current);
}

bool AssistantEngine::compareCurrent (const Params& current)
{
    if (isThreadRunning() || report == nullptr || ! report->valid || workAudio.empty()) return false;
    return launch (Job::Compare, current);
}

void AssistantEngine::run()
{
    auto exit = [this] { return threadShouldExit(); };
    if (job == Job::AdviseFile)
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (workFile));
        if (reader == nullptr)
        {
            const juce::ScopedLock sl (resultLock);
            status = T ("No puedo leer ese archivo (usa WAV, AIFF, FLAC u Ogg).");
            triggerAsyncUpdate();
            return;
        }
        const int ch = (int) juce::jlimit (1u, 2u, reader->numChannels);
        const auto len = (int) juce::jmin (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 120.0));
        juce::AudioBuffer<float> b (ch, len);
        reader->read (&b, 0, len, 0, true, ch > 1);
        workAudio.assign ((size_t) ch, {});
        for (int c = 0; c < ch; ++c) workAudio[(size_t) c].assign (b.getReadPointer (c), b.getReadPointer (c) + len);
        workRate = reader->sampleRate;
        workOrigin << "  (" << juce::String (len / workRate, 1).replace (".", ",") << " s"
                   << (reader->lengthInSamples > len ? T (", primeros 2 minutos") : juce::String()) << ")";
    }

    if (job == Job::Advise || job == Job::AdviseFile)
    {
        auto rep = std::make_unique<assist::Report> (assist::advise (workAudio, workRate, workProfile, workObjective, workParams, exit,
                                                                    [this] (const std::string& s) { const juce::ScopedLock sl (resultLock); status = u8 (s); }));
        rep->origin = workOrigin.toStdString();
        const juce::ScopedLock sl (resultLock);
        status = rep->valid ? juce::String() : u8 (rep->error);
        pendingReport = std::move (rep);
    }
    else if (job == Job::Compare && report != nullptr)
    {
        const auto ex = assist::excerpt (workAudio, workRate, 30.0);
        const auto& P = report->proposed;
        const auto o = assist::simulate (ex, workRate, workParams, P.zoneLoHz, P.zoneHiHz, P.sharpness, report->input.resonances, exit);
        const juce::ScopedLock sl (resultLock);
        pendingStudent = o;
        pendingStudentValid = true;
        status = {};
    }
    triggerAsyncUpdate();
}

void AssistantEngine::handleAsyncUpdate()
{
    {
        const juce::ScopedLock sl (resultLock);
        if (pendingReport != nullptr)
        {
            if (pendingReport->valid || report == nullptr)
                report = std::move (pendingReport);
            pendingReport.reset();
        }
        if (pendingStudentValid)
        {
            studentOutcome = pendingStudent;
            studentValid = true;
            pendingStudentValid = false;
        }
    }
    sendChangeMessage();
}

} // namespace txsm
