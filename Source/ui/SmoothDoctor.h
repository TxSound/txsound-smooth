#pragma once

#include "PluginProcessor.h"
#include "doctor/PluginDoctor.h"
#include "ui/Text.h"
#include <cstring>

/** Analizador de TxSound Smooth: mide una copia del motor con los ajustes actuales. */
class SmoothDoctorHost : public tx::doctor::Host
{
public:
    explicit SmoothDoctorHost (SmoothProcessor& p) : proc (p) {}

    juce::StringArray targets() const override
    {
        return { tx::T ("Smooth (ajustes actuales)"), tx::T ("Smooth sin delta, mezcla al 100 %") };
    }

    std::unique_ptr<tx::doctor::Device> createDevice (int target) override
    {
        auto d = std::make_unique<Device>();
        d->params = proc.currentParams();
        d->params.external = false;   // el analizador no tiene llave
        if (target == 1) { d->params.delta = false; d->params.mix = 1.0f; d->params.outputDb = 0.0f; }
        return d;
    }

    double sampleRate() const override { return proc.getSampleRate() > 0.0 ? proc.getSampleRate() : 48000.0; }
    int numChannels() const override { return juce::jlimit (1, 2, proc.getTotalNumOutputChannels()); }

    juce::uint64 stateVersion() const override
    {
        juce::uint64 h = 1469598103934665603ull;
        for (auto* p : proc.getParameters())
        {
            const float v = p->getValue();
            juce::uint32 bits;
            std::memcpy (&bits, &v, sizeof bits);
            h ^= bits;
            h *= 1099511628211ull;
        }
        return h | 1u;
    }

private:
    struct Device : tx::doctor::Device
    {
        txsm::Params params;
        txsm::Engine engine;
        int channels = 2;
        void prepare (double sr, int ch) override { channels = juce::jlimit (1, 2, ch); engine.setParams (params); engine.prepare (sr, channels); }
        void reset() override { engine.reset(); }
        void process (juce::AudioBuffer<float>& b) override
        {
            engine.process (b.getArrayOfWritePointers(), juce::jmin (channels, b.getNumChannels()), nullptr, 0, b.getNumSamples());
        }
        int latencySamples() const override { return engine.getLatency(); }
    };
    SmoothProcessor& proc;
};
