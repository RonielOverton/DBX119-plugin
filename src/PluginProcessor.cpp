#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{
    // Display text for the single compression/expansion control.
    juce::String amountToText (float amount, int)
    {
        const float slope = rto119::slopeFromAmount (amount);
        if (std::abs (slope - 1.0f) < 0.005f)
            return "1.0:1";
        if (slope < 1.0f)
        {
            if (slope < 0.01f)
                return "inf:1";
            return juce::String (1.0f / slope, 1) + ":1";   // compression, e.g. 1.4:1
        }
        return "1:" + juce::String (slope, 1);               // expansion, e.g. 1:1.5
    }
}

RTO119Processor::RTO119Processor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "RTO119", createLayout())
{
    amountParam    = apvts.getRawParameterValue (ParamIDs::amount);
    thresholdParam = apvts.getRawParameterValue (ParamIDs::threshold);
    modeParam      = apvts.getRawParameterValue (ParamIDs::mode);
    outputParam    = apvts.getRawParameterValue (ParamIDs::output);
    linkParam      = apvts.getRawParameterValue (ParamIDs::link);
    bypassParam    = apvts.getRawParameterValue (ParamIDs::bypass);
    ironParam      = apvts.getRawParameterValue (ParamIDs::iron);
}

juce::AudioProcessorValueTreeState::ParameterLayout RTO119Processor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::amount, 1 }, "Compress / Expand",
        NormalisableRange<float> (-1.0f, 1.0f, 0.001f), 0.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction (amountToText)));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::threshold, 1 }, "Threshold",
        NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -20.0f,
        AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<AudioParameterChoice> (
        ParameterID { ParamIDs::mode, 1 }, "Mode",
        StringArray { "Linear", "Above Threshold" }, 0));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::output, 1 }, "Output",
        NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
        AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<AudioParameterBool> (
        ParameterID { ParamIDs::link, 1 }, "Stereo Link", true));

    layout.add (std::make_unique<AudioParameterBool> (
        ParameterID { ParamIDs::bypass, 1 }, "Bypass", false));

    // D1P-21. The dbx 119 has no output transformer; this is an addition, off by default.
    layout.add (std::make_unique<AudioParameterBool> (
        ParameterID { ParamIDs::iron, 1 }, "Iron (transformer color)", false));

    return layout;
}

void RTO119Processor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    core.prepare (sampleRate);

    // All buffers are allocated here, never in processBlock.
    const int maxBlock = juce::jmax (1, samplesPerBlock);
    ironMaxBlock = maxBlock;

    // The oversampler is built with factor 2, so it runs at 4x the host rate.
    // initProcessing() sizes its buffers and calls reset().
    oversampler.initProcessing (static_cast<size_t> (maxBlock));

    // Latency (D1P-22). L is the oversampler's IIR delay in host samples (fractional).
    // g is the delay the Iron stage's own 40 kHz softening pole adds to the wet path
    // (DC group delay of a one-pole at 4x, in host samples). It is in the wet path, so
    // it counts toward the wet total. The host gets D, always, whether Iron is on or off,
    // so the reported latency never changes at runtime. The wet path gets a Thiran
    // fractional delay frac = D - (L + g) in [0, 1). The dry path gets D integer samples.
    // Both paths end up at D.
    // D = ceil(L + g), as in D1P-22. Here D = 4 (L = 3.42, g = 0.09); the g term keeps
    // frac in [0, 1) if the values move.
    constexpr double kPi = 3.14159265358979323846;
    const double fourX = sampleRate * 4.0;
    const double poleCoeff = 1.0 - std::exp (-2.0 * kPi * rto119::IronStage::kHighCornerHz / fourX);
    const double poleDelayHost = (1.0 - poleCoeff) / poleCoeff / 4.0;

    const double latency = static_cast<double> (oversampler.getLatencyInSamples()) + poleDelayHost;
    ironLatencySamples = static_cast<int> (std::ceil (latency - 1e-6));
    ironFracSamples = static_cast<float> (juce::jmax (0.0, static_cast<double> (ironLatencySamples) - latency));
    ironFracActive = ironFracSamples >= 1e-4f;
    setLatencySamples (ironLatencySamples);

    iron.prepare (fourX);

    dryBuffer.setSize (2, maxBlock, false, false, true);
    inputBuffer.setSize (2, maxBlock, false, false, true);
    bypassRamp.assign (static_cast<size_t> (maxBlock), 0.0f);

    // 20 ms linear bypass crossfade (D1P-23). Starts at the saved state, so a session that
    // loads bypassed does not fade out on the first block.
    bypassMix.reset (sampleRate, 0.02);
    bypassMix.setCurrentAndTargetValue (bypassParam->load() > 0.5f ? 1.0f : 0.0f);
    dryRing.assign (static_cast<size_t> (2 * ironLatencySamples), 0.0f);
    dryPos[0] = 0;
    dryPos[1] = 0;

    ironFrac.setMaximumDelayInSamples (2);
    ironFrac.prepare (juce::dsp::ProcessSpec { sampleRate, static_cast<juce::uint32> (maxBlock), 2 });
    ironFrac.setDelay (ironFracSamples);
    wetRunning = false;

    // 20 ms linear crossfade between the dry and Iron paths. Starts at the saved state.
    ironMix.reset (sampleRate, 0.02);
    ironMix.setCurrentAndTargetValue (ironParam->load() > 0.5f ? 1.0f : 0.0f);
}

bool RTO119Processor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

void RTO119Processor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    for (auto ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    const bool bypassed = bypassParam->load() > 0.5f;
    processAll (buffer, bypassed);
}

// Host-side bypass (hosts that do not use getBypassParameter). The host switches the
// audio itself here, so the bypass is applied at once, with no fade: the output is the
// input delayed by D. When the host calls processBlock again, the bypass fades out over
// 20 ms from the parameter's value.
void RTO119Processor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    for (auto ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    bypassMix.setCurrentAndTargetValue (1.0f);
    processAll (buffer, true);
}

// Signal path for one block. Real-time safe: no allocation, no locks, no I/O.
//
//   1. Compander (always runs, also while bypassed, so the detector stays current).
//   2. Bypass crossfade (D1P-23): c = x + (compander(x) - x) * (1 - b), b ramps 0 to 1
//      over 20 ms. The compander has no latency, so x and compander(x) line up.
//   3. Output stage (D1P-21 Iron, D1P-22 latency): the dry path delays c by exactly D
//      samples; the Iron (wet) path is aligned to D. Iron mix = ironMix * (1 - b), so
//      bypass also fades the Iron color out. Fully bypassed, the output is the input
//      delayed by D, bit for bit.
//   - The Iron path runs only while its effective mix is moving or above 0. When it is
//     off and fully faded out (or the plugin is fully bypassed), the oversampler is
//     skipped (cheap).
void RTO119Processor::processAll (juce::AudioBuffer<float>& buffer, bool bypassed)
{
    rto119::Parameters p;
    p.amount      = amountParam->load();
    p.thresholdDb = thresholdParam->load();
    p.mode        = modeParam->load() > 0.5f ? rto119::Mode::AboveThreshold : rto119::Mode::Linear;
    p.outputDb    = outputParam->load();
    p.stereoLink  = linkParam->load() > 0.5f;
    core.setParameters (p);

    bypassMix.setTargetValue (bypassed ? 1.0f : 0.0f);
    ironMix.setTargetValue (ironParam->load() > 0.5f ? 1.0f : 0.0f);

    const bool fullyBypassed = ! bypassMix.isSmoothing() && bypassMix.getCurrentValue() >= 1.0f;
    const bool wetNeeded = (ironMix.isSmoothing() || ironMix.getCurrentValue() > 0.0f) && ! fullyBypassed;

    // Iron is starting from zero (mix moving up from 0 after being idle). Clear the
    // oversampler, the fractional delay and the IIR filter, so no stale state is used.
    // JUCE's Oversampling::reset() and DelayLine::reset() only clear existing storage;
    // neither allocates.
    if (wetNeeded && ! wetRunning)
    {
        oversampler.reset();
        ironFrac.reset();
        iron.reset();
    }
    wetRunning = wetNeeded;

    // While fully bypassed the Iron path is idle; keep its fade moving so a change made
    // during bypass is complete when the bypass is released.
    if (! wetNeeded && ironMix.isSmoothing())
        ironMix.skip (buffer.getNumSamples());

    if (ironMaxBlock > 0)
    {
        // A host may send a block larger than prepared. Process it in chunks of the
        // prepared size. Every stateful part (compander, oversampler, fractional delay,
        // dry ring, both fades) carries its state across chunks, so the chunks join
        // without a gap.
        const int total = buffer.getNumSamples();
        for (int start = 0; start < total; start += ironMaxBlock)
            processChunk (buffer, start, juce::jmin (ironMaxBlock, total - start), wetNeeded);
    }

    if (bypassed)
    {
        meterGainDb = 0.0f;
        meterAboveThreshold = false;
    }
    else
    {
        meterGainDb = core.getGainDb();
        meterLevelDb = core.getLevelDb();
        meterAboveThreshold = core.isAboveThreshold();
    }
}

void RTO119Processor::processChunk (juce::AudioBuffer<float>& buffer, int start, int len, bool wetNeeded)
{
    const int numCh = juce::jmin (2, buffer.getNumChannels());

    // Keep the unprocessed input for the bypass crossfade.
    for (int ch = 0; ch < numCh; ++ch)
        inputBuffer.copyFrom (ch, 0, buffer, ch, start, len);

    float* chans[2] = { nullptr, nullptr };
    for (int ch = 0; ch < numCh; ++ch)
        chans[ch] = buffer.getWritePointer (ch, start);
    core.process (chans, numCh, len);

    if (bypassMix.isSmoothing())
    {
        for (int i = 0; i < len; ++i)
        {
            const float b = bypassMix.getNextValue();
            bypassRamp[static_cast<size_t> (i)] = b;
            for (int ch = 0; ch < numCh; ++ch)
            {
                const float x = inputBuffer.getSample (ch, i);
                chans[ch][i] = x + (chans[ch][i] - x) * (1.0f - b);
            }
        }
    }
    else
    {
        // Settled: exact copies, so active and bypassed outputs are bit exact.
        const float b = bypassMix.getCurrentValue();
        std::fill (bypassRamp.begin(), bypassRamp.begin() + len, b);
        if (b >= 1.0f)
            for (int ch = 0; ch < numCh; ++ch)
                buffer.copyFrom (ch, start, inputBuffer, ch, 0, len);
    }

    processOutputChunk (buffer, start, len, wetNeeded);
}

void RTO119Processor::processOutputChunk (juce::AudioBuffer<float>& buffer, int start, int len,
                                          bool wetNeeded)
{
    const int numCh = juce::jmin (2, buffer.getNumChannels());

    // Signal for the dry path (and the input to the Iron path).
    for (int ch = 0; ch < numCh; ++ch)
        dryBuffer.copyFrom (ch, 0, buffer, ch, start, len);

    // Wet path: buffer chunk becomes the Iron signal, aligned to D samples.
    if (wetNeeded)
        processIronWet (buffer, start, len, numCh);

    // Dry path: delay by exactly D samples, in place in dryBuffer. Per channel,
    // a ring of D samples. Output sample i is input sample i - D.
    const int D = ironLatencySamples;
    if (D > 0)
    {
        for (int ch = 0; ch < numCh; ++ch)
        {
            float* d = dryBuffer.getWritePointer (ch);
            float* ring = dryRing.data() + static_cast<size_t> (ch) * static_cast<size_t> (D);
            int pos = dryPos[ch];
            for (int i = 0; i < len; ++i)
            {
                const float in = d[i];
                d[i] = ring[pos];
                ring[pos] = in;
                if (++pos == D)
                    pos = 0;
            }
            dryPos[ch] = pos;
        }
    }

    // Output: crossfade from dry (delayed) to wet (aligned). The Iron mix is scaled by
    // (1 - bypass), so a full bypass gives the dry path only. The bypass value of sample i
    // is used for output sample i (D samples later than the input it was computed for);
    // across a 20 ms fade the 4-sample offset is inaudible.
    if (wetNeeded)
    {
        for (int i = 0; i < len; ++i)
        {
            const float mix = ironMix.getNextValue() * (1.0f - bypassRamp[static_cast<size_t> (i)]);
            for (int ch = 0; ch < numCh; ++ch)
            {
                const float dry = dryBuffer.getSample (ch, i);
                const float wet = buffer.getSample (ch, start + i);
                buffer.setSample (ch, start + i, dry + (wet - dry) * mix);
            }
        }
    }
    else
    {
        // Mix is 0 and not moving: the output is the dry path alone, bit for bit.
        for (int ch = 0; ch < numCh; ++ch)
            buffer.copyFrom (ch, start, dryBuffer, ch, 0, len);
    }
}

// Iron wet path for one chunk: oversample up, Iron stage at 4x, oversample down (latency L),
// then the Thiran fractional delay (frac). Output is aligned to D samples.
void RTO119Processor::processIronWet (juce::AudioBuffer<float>& buffer, int start, int len, int numCh)
{
    const float* inPtrs[2] = { nullptr, nullptr };
    float* outPtrs[2] = { nullptr, nullptr };
    for (int ch = 0; ch < numCh; ++ch)
    {
        inPtrs[ch]  = buffer.getReadPointer (ch, start);
        outPtrs[ch] = buffer.getWritePointer (ch, start);
    }

    // Up: 4x. Input pointers live on the stack.
    juce::dsp::AudioBlock<const float> inBlock (inPtrs, static_cast<size_t> (numCh), static_cast<size_t> (len));
    juce::dsp::AudioBlock<float> up = oversampler.processSamplesUp (inBlock);

    for (int ch = 0; ch < numCh; ++ch)
    {
        float* x = up.getChannelPointer (static_cast<size_t> (ch));
        for (size_t i = 0; i < up.getNumSamples(); ++i)
            x[i] = iron.processSample (ch, x[i]);
    }

    // Down: back to the host rate, into the main buffer chunk.
    juce::dsp::AudioBlock<float> outBlock (outPtrs, static_cast<size_t> (numCh), static_cast<size_t> (len));
    oversampler.processSamplesDown (outBlock);

    // Fractional delay so the wet total is L + frac = D.
    if (ironFracActive)
    {
        for (int ch = 0; ch < numCh; ++ch)
            for (int i = 0; i < len; ++i)
            {
                ironFrac.pushSample (ch, outPtrs[ch][i]);
                outPtrs[ch][i] = ironFrac.popSample (ch);
            }
    }
}

juce::AudioProcessorParameter* RTO119Processor::getBypassParameter() const
{
    return apvts.getParameter (ParamIDs::bypass);
}

juce::AudioProcessorEditor* RTO119Processor::createEditor()
{
    return new RTO119Editor (*this);
}

void RTO119Processor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void RTO119Processor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new RTO119Processor();
}
