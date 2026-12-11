// cpu_bench.cpp
// CPU measurement for the RTO 119 Compander (D1P-23). Not a pass/fail test: timings
// depend on the machine. Prints, for 44.1, 48 and 96 kHz, the time to process 10 s of
// stereo audio in 512-sample blocks, as nanoseconds per stereo sample and as a
// percentage of one CPU core in real time.
//
// Cases:
//   core      - rto119::CompanderCore alone (the DSP model, no JUCE)
//   iron off  - RTO119Processor::processBlock, Iron off (compander, bypass fade, delay)
//   iron on   - RTO119Processor::processBlock, Iron on (adds the 4x oversampled stage)
//   bypassed  - RTO119Processor::processBlock, bypass on (the compander keeps running)
//
// Built by CMake as rto119_cpu_bench. Run a Release build: ./rto119_cpu_bench

#include "PluginProcessor.h"
#include "dsp/CompanderCore.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kBlock = 512;
constexpr double kSeconds = 10.0;
constexpr int kRepeats = 5;   // best of 5, to keep other load on the machine out

void setParam (RTO119Processor& p, const char* id, float value)
{
    if (auto* param = p.apvts.getParameter (id))
        param->setValueNotifyingHost (param->convertTo0to1 (value));
}

// Program material stand-in: 1 kHz and 97 Hz tones with a slow level swing, so the
// detector and the gain keep moving.
void fillInput (std::vector<float>& l, std::vector<float>& r, double fs)
{
    for (size_t i = 0; i < l.size(); ++i)
    {
        const double t = static_cast<double> (i) / fs;
        const double env = 0.05 + 0.45 * (0.5 + 0.5 * std::sin (2.0 * kPi * 0.7 * t));
        l[i] = static_cast<float> (env * (0.6 * std::sin (2.0 * kPi * 1000.0 * t) + 0.4 * std::sin (2.0 * kPi * 97.0 * t)));
        r[i] = static_cast<float> (env * (0.6 * std::sin (2.0 * kPi * 1000.0 * t + 0.3) + 0.4 * std::sin (2.0 * kPi * 97.0 * t)));
    }
}

void report (const char* name, double fs, size_t n, double seconds)
{
    const double nsPerSample = seconds * 1.0e9 / static_cast<double> (n);
    const double realTimePct = 100.0 * seconds / (static_cast<double> (n) / fs);
    std::printf ("%-6.1f kHz  %-9s  %8.2f ns/sample  %7.3f %% of one core\n",
                 fs / 1000.0, name, nsPerSample, realTimePct);
}

double timeCore (double fs, const std::vector<float>& inL, const std::vector<float>& inR)
{
    double best = 1.0e9;
    std::vector<float> l (inL.size()), r (inR.size());
    for (int rep = 0; rep < kRepeats; ++rep)
    {
        rto119::CompanderCore core;
        core.prepare (fs);
        rto119::Parameters p;
        p.amount = -0.5f;
        p.thresholdDb = -20.0f;
        core.setParameters (p);
        l = inL;
        r = inR;
        const auto t0 = std::chrono::steady_clock::now();
        for (size_t s = 0; s < l.size(); s += kBlock)
        {
            const int len = static_cast<int> (std::min<size_t> (kBlock, l.size() - s));
            float* chans[2] = { l.data() + s, r.data() + s };
            core.process (chans, 2, len);
        }
        const auto t1 = std::chrono::steady_clock::now();
        best = std::min (best, std::chrono::duration<double> (t1 - t0).count());
    }
    return best;
}

double timeProcessor (double fs, const std::vector<float>& inL, const std::vector<float>& inR,
                      bool ironOn, bool bypassed)
{
    double best = 1.0e9;
    juce::AudioBuffer<float> buf (2, kBlock);
    juce::MidiBuffer midi;
    for (int rep = 0; rep < kRepeats; ++rep)
    {
        RTO119Processor p;
        setParam (p, ParamIDs::amount, -0.5f);
        setParam (p, ParamIDs::threshold, -20.0f);
        setParam (p, ParamIDs::iron, ironOn ? 1.0f : 0.0f);
        setParam (p, ParamIDs::bypass, bypassed ? 1.0f : 0.0f);
        p.prepareToPlay (fs, kBlock);

        double total = 0.0;
        for (size_t s = 0; s < inL.size(); s += kBlock)
        {
            const int len = static_cast<int> (std::min<size_t> (kBlock, inL.size() - s));
            buf.setSize (2, len, false, false, true);
            buf.copyFrom (0, 0, inL.data() + s, len);
            buf.copyFrom (1, 0, inR.data() + s, len);
            // Time only processBlock, not the copies.
            const auto t0 = std::chrono::steady_clock::now();
            p.processBlock (buf, midi);
            const auto t1 = std::chrono::steady_clock::now();
            total += std::chrono::duration<double> (t1 - t0).count();
        }
        best = std::min (best, total);
    }
    return best;
}

} // namespace

int main()
{
    std::printf ("RTO 119 Compander CPU measurement: %g s of stereo audio, %d-sample blocks, best of %d\n",
                 kSeconds, kBlock, kRepeats);
    for (double fs : { 44100.0, 48000.0, 96000.0 })
    {
        const size_t n = static_cast<size_t> (kSeconds * fs);
        std::vector<float> l (n), r (n);
        fillInput (l, r, fs);
        report ("core", fs, n, timeCore (fs, l, r));
        report ("iron off", fs, n, timeProcessor (fs, l, r, false, false));
        report ("iron on", fs, n, timeProcessor (fs, l, r, true, false));
        report ("bypassed", fs, n, timeProcessor (fs, l, r, false, true));
    }
    return 0;
}
