// dsp_tests.cpp
// Unit tests for src/dsp/CompanderCore.h and src/dsp/IronStage.h. No test framework.
//
// Build and run:
//   g++ -std=c++17 -O2 -Wall -Wextra -Isrc tests/dsp_tests.cpp -o /tmp/dsp_tests && /tmp/dsp_tests

#include "dsp/CompanderCore.h"
#include "dsp/IronStage.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <vector>

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf ("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)

#define CHECK_NEAR(a, b, tol)                                                             \
    do {                                                                                  \
        ++g_checks;                                                                       \
        const double va_ = static_cast<double> (a);                                       \
        const double vb_ = static_cast<double> (b);                                       \
        const double vt_ = static_cast<double> (tol);                                     \
        if (!(std::fabs (va_ - vb_) <= vt_)) {                                            \
            ++g_failures;                                                                 \
            std::printf ("%s:%d: CHECK_NEAR failed: %s vs %s: got %.6f, expected %.6f, " \
                         "tolerance %.6f\n",                                              \
                         __FILE__, __LINE__, #a, #b, va_, vb_, vt_);                      \
        }                                                                                 \
    } while (0)

constexpr double kFs = 48000.0;
constexpr double kPi = 3.14159265358979323846;
constexpr std::size_t kSecond = 48000;
constexpr std::size_t kHalfSecond = 24000;

// Amplitude of a sine whose RMS is rmsDb dBFS.
float ampFromRmsDb (double rmsDb)
{
    return static_cast<float> (std::pow (10.0, rmsDb / 20.0) * std::sqrt (2.0));
}

std::vector<float> makeSine (std::size_t n, float amp, double freqHz = 1000.0)
{
    std::vector<float> v (n);
    for (std::size_t i = 0; i < n; ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * kPi * freqHz * static_cast<double> (i) / kFs));
    return v;
}

// RMS level in dBFS of v[start, end).
double rmsDb (const std::vector<float>& v, std::size_t start, std::size_t end)
{
    double acc = 0.0;
    for (std::size_t i = start; i < end; ++i)
        acc += static_cast<double> (v[i]) * static_cast<double> (v[i]);
    const double ms = acc / static_cast<double> (end - start);
    return 10.0 * std::log10 (std::max (ms, 1.0e-30));
}

double maxAbs (const std::vector<float>& v)
{
    double m = 0.0;
    for (float x : v)
        m = std::max (m, std::fabs (static_cast<double> (x)));
    return m;
}

// Process a stereo pair in place, in blocks of 256 samples.
void runStereo (rto119::CompanderCore& core, std::vector<float>& left, std::vector<float>& right)
{
    const std::size_t n = left.size();
    for (std::size_t start = 0; start < n; start += 256)
    {
        const int len = static_cast<int> (std::min<std::size_t> (256, n - start));
        float* chans[2] = { left.data() + start, right.data() + start };
        core.process (chans, 2, len);
    }
}

// ---------------------------------------------------------------------------

void testSlopeFromAmount()
{
    using rto119::slopeFromAmount;
    CHECK_NEAR (slopeFromAmount (-1.0f), 0.0, 1e-6);
    CHECK_NEAR (slopeFromAmount (0.0f), 1.0, 1e-6);
    CHECK_NEAR (slopeFromAmount (1.0f), 2.0, 1e-6);
    CHECK_NEAR (slopeFromAmount (-5.0f), 0.0, 1e-6);
    CHECK_NEAR (slopeFromAmount (5.0f), 2.0, 1e-6);
}

void testComputeGainLinear()
{
    using rto119::computeGainDb;
    using rto119::Mode;
    const float thr = -20.0f;

    // Slope 1 is unity at every level.
    CHECK_NEAR (computeGainDb (-60.0f, thr, 1.0f, Mode::Linear, 24.0f, 60.0f), 0.0, 1e-6);
    CHECK_NEAR (computeGainDb (-10.0f, thr, 1.0f, Mode::Linear, 24.0f, 60.0f), 0.0, 1e-6);
    CHECK_NEAR (computeGainDb (-30.0f, thr, 1.0f, Mode::Linear, 24.0f, 60.0f), 0.0, 1e-6);

    // Slope 0.5 (2:1 compression).
    CHECK_NEAR (computeGainDb (-10.0f, thr, 0.5f, Mode::Linear, 24.0f, 60.0f), -5.0, 1e-5);
    CHECK_NEAR (computeGainDb (-30.0f, thr, 0.5f, Mode::Linear, 24.0f, 60.0f), 5.0, 1e-5);

    // Slope 2 (1:2 expansion).
    CHECK_NEAR (computeGainDb (-10.0f, thr, 2.0f, Mode::Linear, 24.0f, 60.0f), 10.0, 1e-5);
    CHECK_NEAR (computeGainDb (-30.0f, thr, 2.0f, Mode::Linear, 24.0f, 60.0f), -10.0, 1e-5);
}

void testComputeGainAboveThreshold()
{
    using rto119::computeGainDb;
    using rto119::Mode;
    const float thr = -20.0f;

    // Below threshold: always 0 dB, whatever the slope.
    CHECK_NEAR (computeGainDb (-30.0f, thr, 0.5f, Mode::AboveThreshold, 24.0f, 60.0f), 0.0, 1e-6);
    CHECK_NEAR (computeGainDb (-30.0f, thr, 2.0f, Mode::AboveThreshold, 24.0f, 60.0f), 0.0, 1e-6);
    CHECK_NEAR (computeGainDb (-80.0f, thr, 0.0f, Mode::AboveThreshold, 24.0f, 60.0f), 0.0, 1e-6);

    // Above threshold: same as linear mode.
    CHECK_NEAR (computeGainDb (-10.0f, thr, 0.5f, Mode::AboveThreshold, 24.0f, 60.0f), -5.0, 1e-5);
    CHECK_NEAR (computeGainDb (-10.0f, thr, 2.0f, Mode::AboveThreshold, 24.0f, 60.0f), 10.0, 1e-5);
}

void testComputeGainClamping()
{
    using rto119::computeGainDb;
    using rto119::Mode;

    // Boost limited to +24 dB.
    const float boost = computeGainDb (-80.0f, 0.0f, 0.0f, Mode::Linear, 24.0f, 60.0f);
    CHECK_NEAR (boost, 24.0, 1e-6);

    // Cut limited to -60 dB.
    const float cut = computeGainDb (-100.0f, 0.0f, 2.0f, Mode::Linear, 24.0f, 60.0f);
    CHECK_NEAR (cut, -60.0, 1e-6);
}

void testUnity()
{
    // Input high-pass off: at 1 kHz it adds a phase lead of about 0.4 degrees, which
    // changes the output sample by sample (about 3.6e-3 at 0.5 amplitude), so this
    // exact-match test would fail. Its response is tested in testAudioHighPassResponse.
    rto119::CompanderCore::Tuning t;
    t.inputHighPassHz = 0.0f;
    rto119::CompanderCore core;
    core.prepare (kFs, t);
    rto119::Parameters p;
    p.amount = 0.0f;
    p.outputDb = 0.0f;
    core.setParameters (p);

    std::vector<float> left = makeSine (kSecond, 0.5f);
    std::vector<float> right = left;
    const std::vector<float> inLeft = left;
    const std::vector<float> inRight = right;

    runStereo (core, left, right);

    double maxErr = 0.0;
    for (std::size_t i = 0; i < left.size(); ++i)
    {
        maxErr = std::max (maxErr, std::fabs (static_cast<double> (left[i]) - inLeft[i]));
        maxErr = std::max (maxErr, std::fabs (static_cast<double> (right[i]) - inRight[i]));
    }
    CHECK_NEAR (maxErr, 0.0, 1e-5);
}

void testSteadyStateCompression()
{
    rto119::CompanderCore core;
    core.prepare (kFs);
    rto119::Parameters p;
    p.amount = -0.5f;          // slope 0.5
    p.thresholdDb = -20.0f;
    p.mode = rto119::Mode::Linear;
    p.stereoLink = true;
    core.setParameters (p);

    std::vector<float> left = makeSine (2 * kSecond, ampFromRmsDb (-10.0));
    std::vector<float> right = left;
    runStereo (core, left, right);

    // Input -10 dBFS, over threshold by 10 dB, 2:1 gives -5 dB gain, so -15 dBFS out.
    const double outDb = rmsDb (left, 2 * kSecond - kHalfSecond, 2 * kSecond);
    CHECK_NEAR (outDb, -15.0, 1.0);
}

void testAboveThresholdLeavesQuietSignal()
{
    rto119::CompanderCore core;
    core.prepare (kFs);
    rto119::Parameters p;
    p.amount = -1.0f;          // infinite compression
    p.thresholdDb = -20.0f;
    p.mode = rto119::Mode::AboveThreshold;
    p.stereoLink = true;
    core.setParameters (p);

    std::vector<float> left = makeSine (kSecond, ampFromRmsDb (-40.0));
    std::vector<float> right = left;
    const std::vector<float> inLeft = left;
    runStereo (core, left, right);

    CHECK_NEAR (rmsDb (left, kHalfSecond, kSecond), rmsDb (inLeft, kHalfSecond, kSecond), 0.1);
    CHECK (!core.isAboveThreshold ());
}

void testAboveThresholdLimitsLoudSignal()
{
    rto119::CompanderCore core;
    core.prepare (kFs);
    rto119::Parameters p;
    p.amount = -1.0f;          // infinite compression
    p.thresholdDb = -20.0f;
    p.mode = rto119::Mode::AboveThreshold;
    p.stereoLink = true;
    core.setParameters (p);

    std::vector<float> left = makeSine (2 * kSecond, ampFromRmsDb (-6.0));
    std::vector<float> right = left;
    runStereo (core, left, right);

    // Input -6 dBFS, 14 dB over threshold, infinite ratio: output pinned at -20 dBFS.
    CHECK_NEAR (rmsDb (left, 2 * kSecond - kHalfSecond, 2 * kSecond), -20.0, 1.5);
    CHECK (core.isAboveThreshold ());
}

void testReleaseRate()
{
    rto119::CompanderCore core;
    core.prepare (kFs);
    rto119::Parameters p;
    p.amount = -0.5f;
    p.thresholdDb = -40.0f;
    p.mode = rto119::Mode::Linear;
    p.stereoLink = true;
    core.setParameters (p);

    // One second of signal at -10 dBFS.
    std::vector<float> left = makeSine (kSecond, ampFromRmsDb (-10.0));
    std::vector<float> right = left;
    runStereo (core, left, right);
    const double sineLevelDb = core.getLevelDb ();

    // Then 0.1 s of silence in 64-sample blocks, reading the detected level after each block.
    const int blockSize = 64;
    const int numBlocks = static_cast<int> (kSecond / 10 / blockSize);
    std::vector<double> levels;
    levels.reserve (static_cast<std::size_t> (numBlocks));
    std::vector<float> silenceL (static_cast<std::size_t> (blockSize), 0.0f);
    std::vector<float> silenceR (static_cast<std::size_t> (blockSize), 0.0f);
    for (int b = 0; b < numBlocks; ++b)
    {
        float* chans[2] = { silenceL.data (), silenceR.data () };
        core.process (chans, 2, blockSize);
        levels.push_back (core.getLevelDb ());
    }

    // Information only: drop from the last sine block to the first silent block.
    std::printf ("info: level before silence %.4f dB, first silent block %.4f dB\n",
                 sineLevelDb, levels.front ());

    const double maxDrop = 180.0 * blockSize / kFs + 0.01;
    double worstDrop = 0.0;
    for (std::size_t k = 1; k < levels.size (); ++k)
    {
        const double drop = levels[k - 1] - levels[k];
        worstDrop = std::max (worstDrop, drop);
        CHECK (drop <= maxDrop);
    }
    std::printf ("info: worst block-to-block drop in silence %.5f dB (limit %.5f dB)\n",
                 worstDrop, maxDrop);

    // The level must actually fall during the release.
    CHECK (levels.back () < levels.front () - 1.0);
}

void testStereoLink()
{
    const std::size_t n = kSecond;

    // Link on: left sine at -6 dBFS, right silent.
    {
        rto119::CompanderCore core;
        core.prepare (kFs);
        rto119::Parameters p;
        p.amount = -0.5f;
        p.thresholdDb = -20.0f;
        p.mode = rto119::Mode::Linear;
        p.stereoLink = true;
        core.setParameters (p);

        std::vector<float> left = makeSine (n, ampFromRmsDb (-6.0));
        std::vector<float> right (n, 0.0f);
        const std::vector<float> inLeft = left;
        runStereo (core, left, right);

        CHECK_NEAR (maxAbs (right), 0.0, 0.0);

        const double measuredGainDb = rmsDb (left, kHalfSecond, n) - rmsDb (inLeft, kHalfSecond, n);
        CHECK_NEAR (measuredGainDb, core.getGainDb (), 0.5);

        // Sanity: the detector measures the sum of the signals, s = 0.5 (L + R). A signal
        // on one channel only reads 6.02 dB lower: -6 - 6.02 = -12.02 dBFS, 7.98 dB over
        // threshold, gain -0.5 * 7.98 = -3.99 dB. (Was -5.495 with the old power average.)
        CHECK_NEAR (measuredGainDb, -3.99, 0.1);
    }

    // Link off, same input: right channel is still silent (silence times any gain).
    {
        rto119::CompanderCore core;
        core.prepare (kFs);
        rto119::Parameters p;
        p.amount = -0.5f;
        p.thresholdDb = -20.0f;
        p.mode = rto119::Mode::Linear;
        p.stereoLink = false;
        core.setParameters (p);

        std::vector<float> left = makeSine (n, ampFromRmsDb (-6.0));
        std::vector<float> right (n, 0.0f);
        runStereo (core, left, right);

        CHECK_NEAR (maxAbs (right), 0.0, 0.0);
    }
}

// Linked, left sine at -6 dBFS RMS, right silent: the detector sees s = 0.5 L,
// which is 6.02 dB lower, so the level is -12.02 dBFS.
void testStereoLinkOneChannelLevel()
{
    rto119::CompanderCore core;
    core.prepare (kFs);
    rto119::Parameters p;
    p.amount = -0.5f;
    p.thresholdDb = -20.0f;
    p.mode = rto119::Mode::Linear;
    p.stereoLink = true;
    core.setParameters (p);

    std::vector<float> left = makeSine (kSecond, ampFromRmsDb (-6.0));
    std::vector<float> right (kSecond, 0.0f);
    runStereo (core, left, right);

    CHECK_NEAR (core.getLevelDb (), -12.02, 0.3);
}

// Linked, L = -R: the sum is zero, so the detector sees nothing and stays at the floor.
void testStereoLinkAntiPhase()
{
    rto119::CompanderCore core;
    core.prepare (kFs);
    rto119::Parameters p;
    p.amount = -0.5f;
    p.thresholdDb = -20.0f;
    p.mode = rto119::Mode::Linear;
    p.stereoLink = true;
    core.setParameters (p);

    std::vector<float> left = makeSine (kSecond, ampFromRmsDb (-6.0));
    std::vector<float> right = left;
    for (float& v : right)
        v = -v;
    runStereo (core, left, right);

    CHECK_NEAR (core.getLevelDb (), -80.0, 0.1);
    CHECK_NEAR (core.getGainDb (),
                rto119::computeGainDb (-80.0f, -20.0f, 0.5f, rto119::Mode::Linear, 24.0f, 60.0f),
                0.1);
}

// Mean of the detected level over the last 0.5 s of a 2 s run of a mono-identical
// sine (L = R), read after each 256-sample block.
double meanDetectedLevelDb (double freqHz, double sineRmsDb, const rto119::CompanderCore::Tuning& t)
{
    rto119::CompanderCore core;
    core.prepare (kFs, t);
    rto119::Parameters p;
    p.amount = -0.5f;
    p.thresholdDb = -40.0f;
    p.mode = rto119::Mode::Linear;
    p.stereoLink = true;
    core.setParameters (p);

    const std::size_t n = 2 * kSecond;
    std::vector<float> left = makeSine (n, ampFromRmsDb (sineRmsDb), freqHz);
    std::vector<float> right = left;
    double acc = 0.0;
    int count = 0;
    for (std::size_t start = 0; start < n; start += 256)
    {
        const int len = static_cast<int> (std::min<std::size_t> (256, n - start));
        float* chans[2] = { left.data () + start, right.data () + start };
        core.process (chans, 2, len);
        if (start >= n - kHalfSecond)
        {
            acc += core.getLevelDb ();
            ++count;
        }
    }
    return acc / count;
}

// Detector high-pass at 31.2 Hz: |H(20 Hz)| = 0.540 = -5.36 dB, |H(1 kHz)| about -0.004 dB.
void testDetectorHighPass()
{
    rto119::CompanderCore::Tuning withHp;           // default 31.2 Hz
    const double mid = meanDetectedLevelDb (1000.0, -10.0, withHp);
    const double low = meanDetectedLevelDb (20.0, -10.0, withHp);
    CHECK_NEAR (mid, -10.0, 0.1);
    CHECK_NEAR (mid - low, 5.4, 1.0);

    // With the high-pass off (0 Hz), 20 Hz reads about the same as 1 kHz.
    rto119::CompanderCore::Tuning noHp;
    noHp.detectorHighPassHz = 0.0f;
    const double midOff = meanDetectedLevelDb (1000.0, -10.0, noHp);
    const double lowOff = meanDetectedLevelDb (20.0, -10.0, noHp);
    CHECK_NEAR (midOff - lowOff, 0.0, 1.0);
}

// The threshold LED is lit only in ABOVE THRESHOLD mode.
bool ledAfterLoudSine (rto119::Mode mode)
{
    rto119::CompanderCore core;
    core.prepare (kFs);
    rto119::Parameters p;
    p.amount = -0.5f;
    p.thresholdDb = -20.0f;
    p.mode = mode;
    p.stereoLink = true;
    core.setParameters (p);

    std::vector<float> left = makeSine (kSecond, ampFromRmsDb (-6.0));
    std::vector<float> right = left;
    runStereo (core, left, right);
    return core.isAboveThreshold ();
}

void testThresholdLedMode()
{
    // Signal is 14 dB above threshold in both runs.
    CHECK (!ledAfterLoudSine (rto119::Mode::Linear));
    CHECK (ledAfterLoudSine (rto119::Mode::AboveThreshold));
}

void testOutputGain()
{
    rto119::CompanderCore core;
    core.prepare (kFs);
    rto119::Parameters p;
    p.amount = 0.0f;           // no compression
    p.outputDb = 6.0f;
    core.setParameters (p);

    std::vector<float> left = makeSine (kSecond, ampFromRmsDb (-20.0));
    std::vector<float> right = left;
    const std::vector<float> inLeft = left;
    runStereo (core, left, right);

    // Measure after the 20 ms parameter smoothing has settled (last 0.5 s).
    const double outDelta = rmsDb (left, kHalfSecond, kSecond) - rmsDb (inLeft, kHalfSecond, kSecond);
    CHECK_NEAR (outDelta, 6.0, 0.05);
}

// Length in samples of the last `seconds` of a tone at freqHz, cut to whole cycles.
std::size_t wholeCycleSamples (double freqHz, double seconds)
{
    const double cycles = std::floor (seconds * freqHz);
    return static_cast<std::size_t> (std::llround (cycles * kFs / freqHz));
}

double meanOf (const std::vector<float>& v, std::size_t start, std::size_t end)
{
    double acc = 0.0;
    for (std::size_t i = start; i < end; ++i)
        acc += static_cast<double> (v[i]);
    return acc / static_cast<double> (end - start);
}

enum class Routing { Linked, Unlinked, Mono };

// Steady-state gain of the audio path at unity (amount 0, default tuning), in dB:
// output RMS over input RMS, measured over the last 2 s of a 4 s sine.
double audioPathGainDb (double freqHz, Routing routing)
{
    rto119::CompanderCore core;
    core.prepare (kFs);
    rto119::Parameters p;
    p.amount = 0.0f;
    p.outputDb = 0.0f;
    p.stereoLink = routing == Routing::Linked;
    core.setParameters (p);

    const std::size_t n = 4 * kSecond;
    const std::vector<float> in = makeSine (n, 0.5f, freqHz);
    std::vector<float> left = in;
    std::vector<float> right = in;
    const int numChannels = routing == Routing::Mono ? 1 : 2;
    for (std::size_t start = 0; start < n; start += 256)
    {
        const int len = static_cast<int> (std::min<std::size_t> (256, n - start));
        float* chans[2] = { left.data () + start, right.data () + start };
        core.process (chans, numChannels, len);
    }

    const std::size_t from = n - wholeCycleSamples (freqHz, 2.0);
    return rmsDb (left, from, n) - rmsDb (in, from, n);
}

// Input high-pass at 7.23 Hz (C7/C17 with R6/R16): -3.01 dB at 7.23 Hz, less than
// 0.1 dB loss at 50 Hz, flat at 1 kHz. Checked for linked, unlinked and mono routing.
void testAudioHighPassResponse()
{
    const Routing routings[] = { Routing::Linked, Routing::Unlinked, Routing::Mono };
    const char* names[] = { "linked", "unlinked", "mono" };
    for (int k = 0; k < 3; ++k)
    {
        const double g7 = audioPathGainDb (7.23, routings[k]);
        const double g50 = audioPathGainDb (50.0, routings[k]);
        const double g1k = audioPathGainDb (1000.0, routings[k]);
        std::printf ("info: input high-pass %s: 7.23 Hz %.4f dB, 50 Hz %.4f dB, 1 kHz %.4f dB\n",
                     names[k], g7, g50, g1k);
        CHECK_NEAR (g7, -3.01, 0.3);
        CHECK (g50 >= -0.1 && g50 <= 0.001);
        CHECK_NEAR (g1k, 0.0, 0.01);
    }
}

// A constant input has no output in steady state: the input high-pass removes DC.
void testAudioHighPassRemovesDc()
{
    const bool links[] = { true, false };
    for (bool link : links)
    {
        rto119::CompanderCore core;
        core.prepare (kFs);
        rto119::Parameters p;
        p.amount = 0.0f;
        p.outputDb = 0.0f;
        p.stereoLink = link;
        core.setParameters (p);

        const std::size_t n = 2 * kSecond;
        std::vector<float> left (n, 0.5f);
        std::vector<float> right (n, 0.5f);
        runStereo (core, left, right);

        const std::size_t from = n - kSecond / 5;   // last 0.2 s
        CHECK (std::fabs (meanOf (left, from, n)) < 0.001);
        CHECK (std::fabs (meanOf (right, from, n)) < 0.001);
    }
}

// Detected level of a linked stereo sine after 2 s.
double linkedLevelAfterSine (double freqHz, double sineRmsDb, const rto119::CompanderCore::Tuning& t)
{
    rto119::CompanderCore core;
    core.prepare (kFs, t);
    rto119::Parameters p;
    p.amount = -0.5f;
    p.thresholdDb = -40.0f;
    p.mode = rto119::Mode::Linear;
    p.stereoLink = true;
    core.setParameters (p);

    std::vector<float> left = makeSine (2 * kSecond, ampFromRmsDb (sineRmsDb), freqHz);
    std::vector<float> right = left;
    runStereo (core, left, right);
    return core.getLevelDb ();
}

// The detector taps the raw input, before the input high-pass, so the detected level
// does not depend on inputHighPassHz.
void testDetectorIgnoresInputHighPass()
{
    rto119::CompanderCore::Tuning withIn;      // default 7.23 Hz input high-pass
    rto119::CompanderCore::Tuning noIn;
    noIn.inputHighPassHz = 0.0f;

    // 1 kHz at -10 dBFS RMS (the case in the story). The input high-pass changes this
    // signal by only about 0.0002 dB, so it cannot tell the wiring apart.
    CHECK_NEAR (linkedLevelAfterSine (1000.0, -10.0, withIn),
                linkedLevelAfterSine (1000.0, -10.0, noIn), 0.01);

    // 20 Hz at -10 dBFS RMS (added): the input high-pass alone changes this tone by
    // 0.54 dB, so a detector fed from the filtered signal would fail here.
    CHECK_NEAR (linkedLevelAfterSine (20.0, -10.0, withIn),
                linkedLevelAfterSine (20.0, -10.0, noIn), 0.01);
}


// ---------------------------------------------------------------------------
// IronStage (D1P-21). Run at 192 kHz, the rate the plugin uses (4x a 48 kHz host).
// The stage is an addition, not part of the original 119; its limits are ASSUMPTIONS
// tuned by ear. Each run is 1.5 s; the first 0.5 s is discarded (settling). Measurements
// use the last 1 s, which holds whole cycles of 50 Hz and 1 kHz and of their harmonics.

constexpr double kIronFs = 192000.0;
constexpr std::size_t kIronRun = 288000;        // 1.5 s
constexpr std::size_t kIronFrom = 96000;        // 0.5 s
constexpr std::size_t kIronSecond = 192000;     // 1 s

std::vector<float> makeSineAt (std::size_t n, float amp, double freqHz, double fs)
{
    std::vector<float> v (n);
    for (std::size_t i = 0; i < n; ++i)
        v[i] = static_cast<float> (amp * std::sin (2.0 * kPi * freqHz * static_cast<double> (i) / fs));
    return v;
}

// Runs one channel through a fresh IronStage at kIronFs.
std::vector<float> ironRun (const std::vector<float>& in)
{
    rto119::IronStage stage;
    stage.prepare (kIronFs);
    std::vector<float> out (in.size());
    for (std::size_t i = 0; i < in.size(); ++i)
        out[i] = stage.processSample (0, in[i]);
    return out;
}

// Power of harmonic k (1 = fundamental) of freqHz over v[start, end), by a DFT at the
// exact harmonic frequency. The window holds whole cycles of each harmonic, so no leakage.
double harmonicPower (const std::vector<float>& v, std::size_t start, std::size_t end,
                      double freqHz, int k)
{
    const double w = 2.0 * kPi * static_cast<double> (k) * freqHz / kIronFs;
    double re = 0.0;
    double im = 0.0;
    for (std::size_t n = start; n < end; ++n)
    {
        const double x = static_cast<double> (v[n]);
        re += x * std::cos (w * static_cast<double> (n));
        im += x * std::sin (w * static_cast<double> (n));
    }
    const double amp = 2.0 * std::sqrt (re * re + im * im) / static_cast<double> (end - start);
    return 0.5 * amp * amp;
}

// THD in dB: power of harmonics 2 to 5 over the fundamental power.
double ironThdDb (const std::vector<float>& v, double freqHz)
{
    double harm = 0.0;
    for (int k = 2; k <= 5; ++k)
        harm += harmonicPower (v, kIronFrom, kIronRun, freqHz, k);
    const double fund = harmonicPower (v, kIronFrom, kIronRun, freqHz, 1);
    return 10.0 * std::log10 (std::max (harm / fund, 1.0e-30));
}

void testIronSmallSignal()
{
    const std::vector<float> in = makeSineAt (kIronRun, ampFromRmsDb (-40.0), 1000.0, kIronFs);
    const std::vector<float> out = ironRun (in);

    const double inDb = rmsDb (in, kIronFrom, kIronRun);
    const double outDb = rmsDb (out, kIronFrom, kIronRun);
    const double thd = ironThdDb (out, 1000.0);
    std::printf ("info: iron small signal 1 kHz -40 dBFS: in %.4f dBFS, out %.4f dBFS, THD %.2f dB\n",
                 inDb, outDb, thd);

    CHECK_NEAR (outDb, inDb, 0.1);
    CHECK (thd < -80.0);
}

void testIronUnityAt1kHz()
{
    const std::vector<float> in = makeSineAt (kIronRun, ampFromRmsDb (-6.0), 1000.0, kIronFs);
    const std::vector<float> out = ironRun (in);

    const double gainDb = rmsDb (out, kIronFrom, kIronRun) - rmsDb (in, kIronFrom, kIronRun);
    std::printf ("info: iron gain at 1 kHz -6 dBFS: %.4f dB\n", gainDb);
    CHECK_NEAR (gainDb, 0.0, 0.5);
}

void testIronFrequencyDependence()
{
    const std::vector<float> in50 = makeSineAt (kIronRun, ampFromRmsDb (-6.0), 50.0, kIronFs);
    const std::vector<float> in1k = makeSineAt (kIronRun, ampFromRmsDb (-6.0), 1000.0, kIronFs);
    const double thd50 = ironThdDb (ironRun (in50), 50.0);
    const double thd1k = ironThdDb (ironRun (in1k), 1000.0);
    std::printf ("info: iron THD at -6 dBFS: 50 Hz %.2f dB, 1 kHz %.2f dB\n", thd50, thd1k);

    CHECK (thd50 >= thd1k + 20.0);
    CHECK (thd50 >= -50.0 && thd50 <= -15.0);
}

void testIronLevelDependence()
{
    const std::vector<float> loud = makeSineAt (kIronRun, ampFromRmsDb (-6.0), 50.0, kIronFs);
    const std::vector<float> quiet = makeSineAt (kIronRun, ampFromRmsDb (-30.0), 50.0, kIronFs);
    const double thdLoud = ironThdDb (ironRun (loud), 50.0);
    const double thdQuiet = ironThdDb (ironRun (quiet), 50.0);
    std::printf ("info: iron THD at 50 Hz: -6 dBFS %.2f dB, -30 dBFS %.2f dB\n", thdLoud, thdQuiet);

    CHECK (thdLoud >= thdQuiet + 20.0);
}

void testIronThirdHarmonicDominates()
{
    const std::vector<float> in = makeSineAt (kIronRun, ampFromRmsDb (-6.0), 50.0, kIronFs);
    const std::vector<float> out = ironRun (in);
    const double h2 = harmonicPower (out, kIronFrom, kIronRun, 50.0, 2);
    const double h3 = harmonicPower (out, kIronFrom, kIronRun, 50.0, 3);
    const double ratioDb = 10.0 * std::log10 (std::max (h3, 1.0e-30) / std::max (h2, 1.0e-30));
    std::printf ("info: iron 50 Hz -6 dBFS: 3rd over 2nd by %.2f dB\n", ratioDb);

    CHECK (ratioDb >= 20.0);
}

void testIronNoDc()
{
    const std::vector<float> in = makeSineAt (kIronRun, ampFromRmsDb (-6.0), 50.0, kIronFs);
    const std::vector<float> out = ironRun (in);
    const double mean = meanOf (out, kIronRun - kIronSecond, kIronRun);
    std::printf ("info: iron DC offset over last second: %.3e\n", mean);

    CHECK (std::fabs (mean) < 1.0e-4);
}

void testIronReset()
{
    rto119::IronStage stage;
    stage.prepare (kIronFs);
    const std::vector<float> loud = makeSineAt (kIronFrom, 1.0f, 1000.0, kIronFs);
    for (float x : loud)
    {
        stage.processSample (0, x);
        stage.processSample (1, x);
    }

    // The state is still ringing before reset (checked on a copy).
    rto119::IronStage probe = stage;
    CHECK (probe.processSample (0, 0.0f) != 0.0f);

    stage.reset();
    for (int i = 0; i < 1000; ++i)
    {
        CHECK (stage.processSample (0, 0.0f) == 0.0f);
        CHECK (stage.processSample (1, 0.0f) == 0.0f);
    }
}

// Channel 1 stays silent while channel 0 is driven: the two channels keep separate state.
void testIronChannelsIndependent()
{
    rto119::IronStage stage;
    stage.prepare (kIronFs);
    const std::vector<float> loud = makeSineAt (kIronFrom, 1.0f, 50.0, kIronFs);
    bool silentOutput = true;
    for (float x : loud)
    {
        stage.processSample (0, x);
        if (stage.processSample (1, 0.0f) != 0.0f)
            silentOutput = false;
    }
    CHECK (silentOutput);
}

// ---------------------------------------------------------------------------
// D1P-23: fast attack on steep edges, and sample-rate independence.

// Feeds `quietDb` for 0.5 s, then `loudDb` (1 kHz tones, RMS dBFS) one sample at a time,
// and records the detected level after each sample of the loud part.
std::vector<double> stepLevels (double fs, double quietDb, double loudDb, double loudSeconds,
                                rto119::CompanderCore::Tuning tuning, double& levelBefore)
{
    rto119::CompanderCore core;
    core.prepare (fs, tuning);
    rto119::Parameters p;
    p.amount = 0.4f;   // 1:1.4 expansion, the setting the attack spec is given for
    p.thresholdDb = -20.0f;
    core.setParameters (p);

    const std::size_t quietN = static_cast<std::size_t> (0.5 * fs);
    const std::size_t loudN = static_cast<std::size_t> (loudSeconds * fs);
    const float aq = ampFromRmsDb (quietDb);
    const float al = ampFromRmsDb (loudDb);
    std::vector<double> levels;
    levels.reserve (loudN);
    levelBefore = 0.0;
    for (std::size_t i = 0; i < quietN + loudN; ++i)
    {
        // The loud part starts at a sine peak (cosine from the edge), so the edge is steep.
        const double t = static_cast<double> (i < quietN ? i : i - quietN) / fs;
        float l = i < quietN ? static_cast<float> (aq * std::sin (2.0 * kPi * 1000.0 * t))
                             : static_cast<float> (al * std::cos (2.0 * kPi * 1000.0 * t));
        float r = l;
        float* chans[2] = { &l, &r };
        core.process (chans, 2, 1);
        if (i + 1 == quietN)
            levelBefore = core.getLevelDb ();
        if (i >= quietN)
            levels.push_back (core.getLevelDb ());
    }
    return levels;
}

// Steep edge, +60 dB: the detector rises fast, but never faster than the maximum attack
// rate (125 dB/ms on the detector, see Tuning::maxAttackDbPerMs). At every sample rate.
void testFastAttackSteepEdge()
{
    const double rates[] = { 44100.0, 48000.0, 96000.0 };
    for (double fs : rates)
    {
        rto119::CompanderCore::Tuning t;
        double before = 0.0;
        const std::vector<double> lv = stepLevels (fs, -60.0, 0.0, 0.03, t, before);

        const double perSampleLimit = t.maxAttackDbPerMs * 1000.0 / fs;
        double worstRise = 0.0;
        double prev = before;
        for (double v : lv)
        {
            worstRise = std::max (worstRise, v - prev);
            prev = v;
        }
        const std::size_t n100us = static_cast<std::size_t> (std::lround (1.0e-4 * fs));
        const double rise100us = lv[n100us - 1] - before;
        const double rise1ms = lv[static_cast<std::size_t> (std::lround (1.0e-3 * fs)) - 1] - before;

        std::printf ("info: fast attack %.1f kHz, +60 dB edge: rise in 100 us %.2f dB, in 1 ms %.2f dB, "
                     "worst per-sample rise %.4f dB (limit %.4f dB)\n",
                     fs / 1000.0, rise100us, rise1ms, worstRise, perSampleLimit);

        CHECK (worstRise <= perSampleLimit + 1.0e-3);
        // Fast on a steep edge: the full rate is used for the whole first 100 us (12.5 dB at
        // 125 dB/ms, rounded to whole samples: 4, 5 and 10 samples at 44.1, 48 and 96 kHz).
        CHECK_NEAR (rise100us, static_cast<double> (n100us) * perSampleLimit, 0.05);
        CHECK (rise100us >= 11.0);
        // Then the RMS integrator takes over: most of the 60 dB within 1 ms, and the
        // level settles within 1 dB of the input by 30 ms.
        CHECK (rise1ms >= 30.0);
        CHECK_NEAR (lv.back (), 0.0, 1.0);
    }
}

// The limit is active: with it disabled, the same +60 dB edge rises faster than the limit.
void testFastAttackLimitIsActive()
{
    rto119::CompanderCore::Tuning t;
    t.maxAttackDbPerMs = 0.0f;   // disabled
    double before = 0.0;
    const std::vector<double> lv = stepLevels (kFs, -60.0, 0.0, 0.002, t, before);
    double worstRise = 0.0;
    double prev = before;
    for (double v : lv)
    {
        worstRise = std::max (worstRise, v - prev);
        prev = v;
    }
    const double limit = 125.0 * 1000.0 / kFs;
    std::printf ("info: attack limit off: worst per-sample rise %.3f dB (limit when on %.3f dB)\n",
                 worstRise, limit);
    CHECK (worstRise > 2.0 * limit);
}

// Small steps are not slowed down by the limit: a +10 dB step follows the RMS integrator
// (12 ms time constant) exactly as before. The level reaches 65 % of the step (in dB)
// within 12 ms, at every sample rate, and the times agree across rates to 0.2 ms.
void testAttackTimeSampleRates()
{
    const double rates[] = { 44100.0, 48000.0, 96000.0 };
    double times[3] = { 0.0, 0.0, 0.0 };
    for (int k = 0; k < 3; ++k)
    {
        const double fs = rates[k];
        double before = 0.0;
        const std::vector<double> lv = stepLevels (fs, -30.0, -20.0, 0.05, {}, before);
        const double target = before + 0.65 * (-20.0 - before);
        std::size_t idx = lv.size ();
        for (std::size_t i = 0; i < lv.size (); ++i)
            if (lv[i] >= target) { idx = i; break; }
        times[k] = 1000.0 * static_cast<double> (idx + 1) / fs;
        std::printf ("info: attack %.1f kHz, +10 dB step: 65 %% reached at %.3f ms\n", fs / 1000.0, times[k]);
        CHECK (idx < lv.size ());
        CHECK (times[k] <= 12.0);
    }
    CHECK (std::fabs (times[0] - times[1]) <= 0.2);
    CHECK (std::fabs (times[1] - times[2]) <= 0.2);
}

// Steady-state gain, release rate, and both high-pass corners at 44.1, 48 and 96 kHz.
void testSampleRates()
{
    const double rates[] = { 44100.0, 48000.0, 96000.0 };
    for (double fs : rates)
    {
        const std::size_t sec = static_cast<std::size_t> (fs);

        // Steady state: -10 dBFS in, slope 0.5, threshold -20: -15 dBFS out.
        {
            rto119::CompanderCore core;
            core.prepare (fs);
            rto119::Parameters p;
            p.amount = -0.5f;
            p.thresholdDb = -20.0f;
            core.setParameters (p);
            std::vector<float> l = makeSineAt (2 * sec, ampFromRmsDb (-10.0), 1000.0, fs);
            std::vector<float> r = l;
            runStereo (core, l, r);
            const double out = rmsDb (l, 2 * sec - sec / 2, 2 * sec);
            std::printf ("info: %.1f kHz steady state out %.3f dBFS (expected -15)\n", fs / 1000.0, out);
            CHECK_NEAR (out, -15.0, 1.0);
        }

        // Release: after 1 s at -10 dBFS, silence. Average fall rate over 50 ms equals
        // the 180 dB/s limit within 2 %, and no step is larger than the limit.
        {
            rto119::CompanderCore core;
            core.prepare (fs);
            rto119::Parameters p;
            p.amount = -0.5f;
            p.thresholdDb = -40.0f;
            core.setParameters (p);
            std::vector<float> l = makeSineAt (sec, ampFromRmsDb (-10.0), 1000.0, fs);
            std::vector<float> r = l;
            runStereo (core, l, r);
            // Let the integrator itself empty first (a few ms), then measure 50 ms.
            const std::size_t settle = static_cast<std::size_t> (0.005 * fs);
            const std::size_t span = static_cast<std::size_t> (0.05 * fs);
            float zl = 0.0f, zr = 0.0f;
            float* chans[2] = { &zl, &zr };
            for (std::size_t i = 0; i < settle; ++i) { zl = zr = 0.0f; core.process (chans, 2, 1); }
            const double a = core.getLevelDb ();
            for (std::size_t i = 0; i < span; ++i) { zl = zr = 0.0f; core.process (chans, 2, 1); }
            const double b = core.getLevelDb ();
            const double rate = (a - b) / (static_cast<double> (span) / fs);
            std::printf ("info: %.1f kHz release rate %.2f dB/s (expected 180)\n", fs / 1000.0, rate);
            CHECK_NEAR (rate, 180.0, 180.0 * 0.02);
        }

        // Audio input high-pass: -3 dB at 7.23 Hz, flat at 1 kHz. Measured on a unity
        // setting (slope 1), last second of 3 s.
        {
            auto gainAt = [&] (double hz) {
                rto119::CompanderCore core;
                core.prepare (fs);
                rto119::Parameters p;
                p.amount = 0.0f;
                core.setParameters (p);
                std::vector<float> l = makeSineAt (3 * sec, 0.1f, hz, fs);
                std::vector<float> in = l;
                std::vector<float> r = l;
                runStereo (core, l, r);
                return rmsDb (l, 2 * sec, 3 * sec) - rmsDb (in, 2 * sec, 3 * sec);
            };
            const double g7 = gainAt (7.23);
            const double g1k = gainAt (1000.0);
            std::printf ("info: %.1f kHz input high-pass: 7.23 Hz %.3f dB, 1 kHz %.4f dB\n",
                         fs / 1000.0, g7, g1k);
            CHECK_NEAR (g7, -3.01, 0.3);
            CHECK_NEAR (g1k, 0.0, 0.01);
        }

        // Detector high-pass: a 31.2 Hz tone reads 3 dB lower than a 1 kHz tone of the same level.
        {
            auto levelAt = [&] (double hz) {
                rto119::CompanderCore core;
                core.prepare (fs);
                rto119::Parameters p;
                p.amount = 0.0f;
                core.setParameters (p);
                std::vector<float> l = makeSineAt (2 * sec, ampFromRmsDb (-20.0), hz, fs);
                std::vector<float> r = l;
                // Read the peak detected level over the last 0.5 s (the detector ripples at 2f).
                double peak = -1000.0;
                for (std::size_t s = 0; s < l.size (); s += 64)
                {
                    const int len = static_cast<int> (std::min<std::size_t> (64, l.size () - s));
                    float* chans[2] = { l.data () + s, r.data () + s };
                    core.process (chans, 2, len);
                    if (s >= l.size () - sec / 2)
                        peak = std::max (peak, static_cast<double> (core.getLevelDb ()));
                }
                return peak;
            };
            const double d = levelAt (31.2) - levelAt (1000.0);
            std::printf ("info: %.1f kHz detector at 31.2 Hz vs 1 kHz: %.3f dB\n", fs / 1000.0, d);
            // Peak of a 12 ms RMS at 31 Hz ripples above the mean, so allow a wider band.
            CHECK (d <= -1.5 && d >= -4.0);
        }
    }
}

} // namespace

int main()
{
    testSlopeFromAmount ();
    testComputeGainLinear ();
    testComputeGainAboveThreshold ();
    testComputeGainClamping ();
    testUnity ();
    testSteadyStateCompression ();
    testAboveThresholdLeavesQuietSignal ();
    testAboveThresholdLimitsLoudSignal ();
    testReleaseRate ();
    testStereoLink ();
    testStereoLinkOneChannelLevel ();
    testStereoLinkAntiPhase ();
    testDetectorHighPass ();
    testThresholdLedMode ();
    testOutputGain ();
    testAudioHighPassResponse ();
    testAudioHighPassRemovesDc ();
    testDetectorIgnoresInputHighPass ();
    testIronSmallSignal ();
    testIronUnityAt1kHz ();
    testIronFrequencyDependence ();
    testIronLevelDependence ();
    testIronThirdHarmonicDominates ();
    testIronNoDc ();
    testIronReset ();
    testIronChannelsIndependent ();
    testFastAttackSteepEdge ();
    testFastAttackLimitIsActive ();
    testAttackTimeSampleRates ();
    testSampleRates ();

    if (g_failures == 0)
    {
        std::printf ("All %d checks passed\n", g_checks);
        return 0;
    }
    std::printf ("%d of %d checks FAILED\n", g_failures, g_checks);
    return 1;
}
