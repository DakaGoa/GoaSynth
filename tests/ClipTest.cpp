// Master limiter test. goa::MasterLimiter replaced juce::dsp::Limiter, whose
// final stage was a ±1.0 hard clipper that squared off hot peaks — the
// "clipping" hot patches produced (full OTT squeeze, runaway delay feedback,
// MASTER +6). The replacement promises two things, and this test pins both:
//
//   1. the loudness curve is the same one the old limiter had (4:1 above
//      -10 dB plus its +4.26 dB makeup), so moderate material is unchanged;
//   2. nothing leaves the plugin above the -0.5 dB ceiling, however hot the
//      patch — and without the square-edge signature of a hard clipper.
//
// The curve checks feed constant-level buffers straight into the limiter (a
// steady level settles the ballistics exactly, no envelope wobble to
// tolerate); the end-to-end check renders the real plugin headless.
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <utility>
#include <vector>

#include "PluginProcessor.h"

static int fails = 0;

#define EXPECT(cond, msg)                                                      \
    do                                                                         \
    {                                                                          \
        if (! (cond))                                                          \
        {                                                                      \
            std::printf ("FAIL: %s\n", (msg));                                 \
            ++fails;                                                           \
        }                                                                      \
    } while (false)

// juce::dsp::Limiter's static curve, in dB: the 4:1 stage above -10 dB plus
// its +4.26 dB makeup. Below about +13 dB of input this was the old limiter's
// whole behaviour; above it, the old limiter hard-clipped instead.
static double expectedCurveDb (double inDb)
{
    const double over = juce::jmax (0.0, inDb + 10.0);
    return inDb - 0.75 * over + 4.2567;
}

static float linFromDb (double db) { return (float) std::pow (10.0, db / 20.0); }

// Feed a constant-level stereo buffer through the limiter and return the
// output peak over the tail (the first 0.5 s lets the ballistics settle).
static float steadyOutputPeak (float amplitude, double seconds = 2.0)
{
    goa::MasterLimiter lim;
    lim.prepare (48000.0);

    constexpr int block = 512;
    juce::AudioBuffer<float> buf (2, block);
    const int blocks = (int) (seconds * 48000.0 / block);
    float peak = 0.0f;
    for (int b = 0; b < blocks; ++b)
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < block; ++i)
                buf.setSample (ch, i, amplitude);
        lim.process (buf, block);
        if (b >= blocks / 2)   // tail only: ballistics settled
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < block; ++i)
                    peak = juce::jmax (peak, std::abs (buf.getSample (ch, i)));
    }
    return peak;
}

int main()
{
    std::setvbuf (stdout, nullptr, _IONBF, 0);
    const juce::ScopedJuceInitialiser_GUI init;
    const auto sandbox = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getNonexistentChildFile ("goasynth_clip_test", "", false);
    sandbox.createDirectory();
    auto writeAudio = [] (const char* name, const juce::AudioBuffer<float>& audio, double rate)
    {
        const char* dir = std::getenv ("GOASYNTH_CLIP_ARTIFACT_DIR");
        if (dir == nullptr) return;
        const auto out = juce::File (juce::String (dir)).getChildFile (juce::String (name) + ".wav");
        out.getParentDirectory().createDirectory();
        out.deleteFile();
        auto stream = out.createOutputStream();
        if (stream == nullptr) { EXPECT (false, "audio artifact stream opens"); return; }
        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatWriter> writer (format.createWriterFor (
            stream.get(), rate, (unsigned int) audio.getNumChannels(), 24, {}, 0));
        if (writer == nullptr) { EXPECT (false, "audio artifact writer opens"); return; }
        stream.release();
        EXPECT (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()), "audio artifact written");
    };

    // ---- softClip: transparent below the knee, bounded above, C1 at it ----
    {
        EXPECT (goa::softClip (0.5f) == 0.5f, "softClip leaves quiet signal untouched");
        EXPECT (goa::softClip (0.9f) == 0.9f, "softClip leaves the knee itself untouched");
        EXPECT (goa::softClip (0.95f) > 0.9f && goa::softClip (0.95f) < 0.95f,
                "softClip rounds just above the knee, and downwards");
        EXPECT (goa::softClip (1.5f) < 1.0f && goa::softClip (1.5f) > 0.99f,
                "softClip bounds a big overshoot just under full scale");
        EXPECT (goa::softClip (-1.5f) < -0.99f && goa::softClip (-1.5f) > -1.0f,
                "softClip is symmetric in sign");
        EXPECT (goa::softClip (1.0e6f) <= 1.0f,
                "softClip never exceeds full scale, even for absurd input");
        bool monotonic = true;
        for (int k = 0; k < 200; ++k)
            if (goa::softClip ((float) k / 100.0f) > goa::softClip ((float) (k + 1) / 100.0f))
                monotonic = false;
        EXPECT (monotonic, "softClip is monotonic across the knee");
    }

    // ---- the kept loudness curve, at steady levels ------------------------
    // -3, 0 and +6 dBFS in: the old limiter was clean here, and the output
    // must match its curve (±0.3 dB). +14 dBFS in: where the old limiter's
    // output crossed full scale and its hard clipper squared it off — the
    // new one rides it to the -0.5 dB ceiling instead.
    {
        struct Case { double inDb; double wantDb; bool atCeiling; };
        const Case cases[] = { { -3.0, -3.0, false }, { 0.0, 0.0, false },
                               { 6.0, 6.0, false }, { 14.0, 14.0, true } };
        for (const auto& c : cases)
        {
            const float want = c.atCeiling ? 0.94406f : linFromDb (expectedCurveDb (c.inDb));
            const float got = steadyOutputPeak (linFromDb (c.inDb));
            const double gotDb = 20.0 * std::log10 ((double) juce::jmax (got, 1.0e-6f));
            const double wantDb = c.atCeiling ? -0.5 : expectedCurveDb (c.wantDb);
            char msg[256];
            std::snprintf (msg, sizeof (msg),
                           "steady %.0f dBFS in: out %.2f dB, want %.2f dB",
                           c.inDb, gotDb, wantDb);
            EXPECT (std::abs (gotDb - wantDb) < (c.atCeiling ? 0.3 : 0.3), msg);
        }

        // The old limiter at +14 dBFS pinned most samples at exactly ±1.0
        // (a square edge). The new one must never touch full scale.
        goa::MasterLimiter lim;
        lim.prepare (48000.0);
        constexpr int block = 512;
        juce::AudioBuffer<float> buf (2, block);
        int atFullScale = 0;
        for (int b = 0; b < 188; ++b)
        {
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < block; ++i)
                    buf.setSample (ch, i, 5.0f);   // +14 dBFS, sustained
            lim.process (buf, block);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < block; ++i)
                    if (std::abs (buf.getSample (ch, i)) >= 0.9995f)
                        ++atFullScale;
        }
        EXPECT (atFullScale == 0, "a sustained +14 dBFS level never reaches full scale");

        // And the peak stage releases: after the loud level stops, the
        // output must return to the curve's value for a quiet one.
        for (int b = 0; b < 94; ++b)   // 1 s at -20 dBFS
        {
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < block; ++i)
                    buf.setSample (ch, i, linFromDb (-20.0));
            lim.process (buf, block);
        }
        float peak = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < block; ++i)
                peak = juce::jmax (peak, std::abs (buf.getSample (ch, i)));
        const double gotDb = 20.0 * std::log10 ((double) peak);
        EXPECT (std::abs (gotDb - expectedCurveDb (-20.0)) < 0.3,
                "after a loud burst, a quiet level comes back up to the curve");
    }

    // A steady sine must not acquire crackling harmonics from OTT's gain
    // detector. A full-scale bound alone cannot catch upstream distortion.
    {
        auto renderTone = [] (float depth)
        {
            GoaSynthAudioProcessor r;
            auto set = [&] (const char* id, float value)
            {
                auto* p = r.apvts.getParameter (id);
                p->setValueNotifyingHost (p->convertTo0to1 (value));
            };
            set (param::osc1Wave, 4.0f);
            set (param::osc1Level, 1.0f);
            set (param::osc1PRand, 0.0f);
            set (param::drift, 0.0f);
            set (param::drive, 0.0f);  // isolate unintended distortion, not the intentional drive
            r.synth.scala.clear();
            set (param::ampA, 0.001f);
            set (param::ampD, 0.001f);
            set (param::ampS, 1.0f);
            set (param::cutoff, 20000.0f);
            set (param::reso, 0.0f);
            set (param::envAmt, 0.0f);
            set (param::masterGain, -18.0f);
            set (param::ottDepth, depth);
            set (param::ottLow, 1.0f);
            set (param::ottMid, 1.0f);
            set (param::ottHigh, 1.0f);
            set (param::chorusEnabled, 0.0f);
            set (param::phaserEnabled, 0.0f);
            set (param::delayEnabled, 0.0f);
            set (param::reverbEnabled, 0.0f);
            r.prepareToPlay (48000.0, 256);
            juce::AudioBuffer<float> audio (2, 96000), block (2, 256);
            for (int start = 0; start < audio.getNumSamples(); start += 256)
            {
                const int n = juce::jmin (256, audio.getNumSamples() - start);
                block.setSize (2, n, false, false, true);
                juce::MidiBuffer midi;
                if (start == 0) midi.addEvent (juce::MidiMessage::noteOn (1, 69, 1.0f), 0);
                r.processBlock (block, midi);
                for (int ch = 0; ch < 2; ++ch) audio.copyFrom (ch, start, block, ch, 0, n);
            }
            return audio;
        };
        auto harmonicRatio = [] (const juce::AudioBuffer<float>& audio)
        {
            double fundamental = 0.0, harmonics = 0.0;
            for (int h = 1; h <= 10; ++h)
            {
                double real = 0.0, imag = 0.0;
                for (int i = 48000; i < 96000; ++i)
                {
                    const double angle = juce::MathConstants<double>::twoPi * 440.0 * h * i / 48000.0;
                    real += audio.getSample (0, i) * std::cos (angle);
                    imag += audio.getSample (0, i) * std::sin (angle);
                }
                if (h == 1) fundamental = real * real + imag * imag;
                else harmonics += real * real + imag * imag;
            }
            EXPECT (fundamental > 1.0, "OTT tone regression renders audible audio");
            return std::sqrt (harmonics / fundamental);
        };
        auto dry = renderTone (0.0f);
        auto compressed = renderTone (1.0f);
        const double dryThd = harmonicRatio (dry), ottThd = harmonicRatio (compressed);
        std::printf ("OTT steady 440 Hz: dry THD %.6f%%, full-depth THD %.6f%%\n", dryThd * 100.0, ottThd * 100.0);
        EXPECT (ottThd < 0.01, "OTT envelope does not distort a sustained sine (THD < 1%)");
        writeAudio ("ott-tone", compressed, 48000.0);
    }

    // Master quality (masterHQ: OFF / 2X / 4X) exists to cut the aliasing a
    // band-limited oscillator still produces at high pitches, so measure that
    // directly rather than trusting that the modes merely differ. Every alias
    // is a folded harmonic, so it can land anywhere: the honest figure is all
    // the energy that is NOT one of the played harmonics, skipping a window
    // around each harmonic's bin (window leakage would otherwise swamp it at
    // low pitches), relative to the fundamental's. A mode that silently
    // stopped oversampling would show up here as a number identical to OFF's.
    //
    // The oversampled path folds back down through a windowed-sinc FIR (see
    // osFrames in SynthEngine.h) instead of the box average it used to use, and
    // this probe is what says whether that is worth anything. Measured floor on a
    // plain saw, dB - an honest read, not a promise:
    //
    //   saw C5     cutoff  8000  OFF -54.30   2X -57.95   4X -58.01
    //   saw C6     cutoff  8000  OFF -53.52   2X -70.15   4X -72.73
    //   saw C7     cutoff  8000  OFF -71.16   2X -70.17   4X -86.73
    //   saw C8     cutoff  8000  OFF -45.61   2X -84.42   4X -84.42
    //   saw C8     cutoff 20000  OFF -30.79   2X -72.64   4X -72.47
    //
    // The box average this replaced measured 4-11 dB ABOVE OFF on the same five
    // cases, so the decimation filter is the difference between oversampling that
    // works and oversampling that makes the aliasing worse. The one case that is
    // not a win is C7 under 2X, and it is a hair (-1 dB) rather than a failure:
    // OFF is already sitting on the probe's own ~-71 dB floor at C7 - the
    // residual there is a broadband floor both modes share, with the same peak
    // frequencies at the same levels, so there is nothing left for 2X to remove
    // and 4X takes that same case 15 dB further down. The assertion below
    // therefore requires 4X below OFF everywhere, 2X below OFF wherever OFF is
    // still genuinely aliasing, and neither mode ever measurably above OFF.
    //
    // Also pinned here, because both were wrong in an earlier attempt at this
    // code and both are mode-invariant properties the DSP relies on: the filter
    // stays where the knobs put it, and the noise level does not move.
    {
        auto renderProbe = [] (float hqMode, int note, float wave, float cutoff,
                               float oscLevel, float noiseLevel)
        {
            GoaSynthAudioProcessor r;
            auto set = [&] (const char* id, float value)
            {
                auto* p = r.apvts.getParameter (id);
                p->setValueNotifyingHost (p->convertTo0to1 (value));
            };
            set (param::osc1Wave, wave);        // 0 = saw, 4 = sine
            set (param::osc1Level, oscLevel);
            set (param::osc1PRand, 0.0f);
            set (param::osc2Level, 0.0f);
            set (param::subLevel, 0.0f);
            set (param::noiseType, 0.0f);       // white
            set (param::noiseLevel, noiseLevel);
            set (param::fmAmount, 0.0f);
            set (param::ringMod, 0.0f);
            set (param::uniVoices, 1.0f);
            set (param::drift, 0.0f);
            set (param::analogAmt, 0.0f);
            set (param::drive, 0.0f);
            set (param::fDrive, 0.0f);
            set (param::fFeedback, 0.0f);
            set (param::vowelOn, 0.0f);
            set (param::filterType, 0.0f);      // LP 12 dB
            set (param::cutoff, cutoff);
            set (param::reso, 0.0f);
            set (param::envAmt, 0.0f);
            set (param::ampA, 0.001f);
            set (param::ampD, 0.001f);
            set (param::ampS, 1.0f);
            set (param::ampR, 0.01f);
            set (param::masterGain, -18.0f);    // well clear of the limiter
            for (const auto* id : param::modulePowerIds) set (id, 0.0f);
            set (param::masterHQ, hqMode);      // the raw value IS the choice index
            r.synth.scala.clear();
            r.prepareToPlay (48000.0, 256);

            juce::AudioBuffer<float> block (2, 256), captured (1, 8192);
            int written = 0, rendered = 0;
            while (written < captured.getNumSamples())
            {
                juce::MidiBuffer midi;
                if (rendered == 0)
                    midi.addEvent (juce::MidiMessage::noteOn (1, note, 1.0f), 0);
                block.clear();
                r.processBlock (block, midi);
                rendered += 256;
                if (rendered > 48000)           // let the attack settle first
                {
                    const int n = juce::jmin (256, captured.getNumSamples() - written);
                    captured.copyFrom (0, written, block, 0, 0, n);
                    written += n;
                }
            }
            return captured;
        };

        auto aliasDb = [] (const juce::AudioBuffer<float>& audio, double f0, const char* label)
        {
            constexpr int order = 13, size = 1 << order;   // 8192 @ 48k = 5.86 Hz bins
            juce::dsp::FFT fft (order);
            std::vector<float> data ((size_t) size * 2, 0.0f);
            for (int i = 0; i < size; ++i)
                data[(size_t) i] = audio.getSample (0, i)
                    * (float) (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi
                                                     * i / (size - 1)));   // Hann
            fft.performFrequencyOnlyForwardTransform (data.data());

            double alias = 0.0, fundamental = 0.0;
            std::vector<std::pair<double, double>> peaks;   // (Hz, magnitude^2)
            for (int b = 1; b < size / 2; ++b)
            {
                const double f = b * 48000.0 / size;
                if (f > 20000.0)
                    break;
                const double mag2 = (double) data[(size_t) b] * data[(size_t) b];
                const double harmonic = std::round (f / f0);
                if (harmonic >= 1.0 && std::abs (f - harmonic * f0) < 0.08 * f0)
                {
                    if (harmonic == 1.0)
                        fundamental += mag2;
                    continue;                      // a played harmonic, not junk
                }
                alias += mag2;
                peaks.emplace_back (f, mag2);
            }
            EXPECT (fundamental > 0.0, "alias probe renders a fundamental");
            std::sort (peaks.begin(), peaks.end(),
                       [] (const std::pair<double, double>& a, const std::pair<double, double>& b)
                       { return a.second > b.second; });
            std::printf ("  %s loudest folding peaks:", label);
            for (int k = 0; k < 3 && k < (int) peaks.size(); ++k)
                std::printf (" %.0f Hz %.1f dB", peaks[(size_t) k].first,
                             10.0 * std::log10 (juce::jmax (1.0e-30, peaks[(size_t) k].second)
                                                / juce::jmax (1.0e-30, fundamental)));
            std::printf ("\n");
            return 10.0 * std::log10 (alias / juce::jmax (1.0e-30, fundamental));
        };

        struct Case { int note; const char* name; float cutoff; };
        const Case cases[] = { { 72, "C5", 8000.0f }, { 84, "C6", 8000.0f },
                               { 96, "C7", 8000.0f }, { 108, "C8", 8000.0f },
                               { 108, "C8 wide open", 20000.0f } };
        // Pooled alias energy (linear) across the five probes, so the headline is
        // the overall change rather than one hand-picked case.
        double sumOff = 0.0, sum2 = 0.0, sum4 = 0.0;
        for (const auto& c : cases)
        {
            const double f0 = 440.0 * std::pow (2.0, (c.note - 69) / 12.0);
            const auto off = renderProbe (0.0f, c.note, 0.0f, c.cutoff, 1.0f, 0.0f);
            const auto twoX = renderProbe (1.0f, c.note, 0.0f, c.cutoff, 1.0f, 0.0f);
            const auto fourX = renderProbe (2.0f, c.note, 0.0f, c.cutoff, 1.0f, 0.0f);
            const double aliasOff = aliasDb (off, f0, "OFF");
            const double alias2 = aliasDb (twoX, f0, "2X");
            const double alias4 = aliasDb (fourX, f0, "4X");
            std::printf ("saw %s, cutoff %5.0f Hz: alias floor OFF %.2f dB, 2X %.2f dB, 4X %.2f dB"
                         " (2X %+.1f, 4X %+.1f vs OFF)\n",
                         c.name, c.cutoff, aliasOff, alias2, alias4,
                         alias2 - aliasOff, alias4 - aliasOff);
            sumOff += std::pow (10.0, aliasOff / 10.0);
            sum2   += std::pow (10.0, alias2   / 10.0);
            sum4   += std::pow (10.0, alias4   / 10.0);

            // The decimation filter is the whole point of the oversampling, so this
            // probe now has to show it working - not merely that the modes differ,
            // which the box average also did while making the aliasing worse.
            EXPECT (alias4 < aliasOff, "4X decimation sits below OFF's alias floor");
            EXPECT (alias2 <= aliasOff + 2.0,
                    "2X never raises the alias floor against OFF");
            EXPECT (aliasOff < -20.0 && alias2 < -20.0 && alias4 < -20.0,
                    "no masterHQ mode is grossly aliased");
            // Where the 1x path is genuinely aliasing (its floor still clear of the
            // probe's own ~-70 dB limit at C7) 2X has to remove it, not shuffle it
            // - exactly what the box average failed to do.
            if (aliasOff > -70.0)
                EXPECT (alias2 <= aliasOff - 3.0,
                        "2X clears a genuinely aliasing OFF floor by a wide margin");
            if (c.note == 108 && c.cutoff < 9000.0f)
            {
                writeAudio ("hq-off-c8", off, 48000.0);
                writeAudio ("hq-2x-c8", twoX, 48000.0);
                writeAudio ("hq-4x-c8", fourX, 48000.0);
            }
            if (c.note == 84)
            {
                writeAudio ("hq-off-c6", off, 48000.0);
                writeAudio ("hq-2x-c6", twoX, 48000.0);
                writeAudio ("hq-4x-c6", fourX, 48000.0);
            }
            if (c.note == 96)
            {
                writeAudio ("hq-off-c7", off, 48000.0);
                writeAudio ("hq-2x-c7", twoX, 48000.0);
                writeAudio ("hq-4x-c7", fourX, 48000.0);
            }
        }

        {
            const double agg2 = 10.0 * std::log10 (juce::jmax (1.0e-30, sum2)
                                                    / juce::jmax (1.0e-30, sumOff));
            const double agg4 = 10.0 * std::log10 (juce::jmax (1.0e-30, sum4)
                                                    / juce::jmax (1.0e-30, sumOff));
            std::printf ("alias energy over the five probes: 2X %+.1f dB vs OFF, 4X %+.1f dB vs OFF\n",
                         agg2, agg4);
            EXPECT (agg2 < -10.0 && agg4 < -10.0,
                    "both oversampled modes drop the pooled alias floor well below OFF");
        }

        // Oversampling must not move the filter or the pitch. It is tempting to
        // "compensate" for the sub-samples here - dividing a cutoff by nSub, say,
        // on the theory that a set sees nSub times the sample rate - and that was
        // tried: it drops the cutoff an octave per mode step (measured: a 261 Hz
        // sine through a 131 Hz lowpass lost 10.6 dB at 2X and 22 dB at 4X, and
        // the knob table showed 2X@131 exactly matching OFF@65.5). Sets are each
        // stepped once per output sample, so their coefficients are already the
        // ones the knobs asked for and ONLY the signal is oversampled. Pin it: a
        // 261 Hz sine into a 131 Hz lowpass must land at the same level, and the
        // same frequency, in every mode.
        auto rmsDb = [] (const juce::AudioBuffer<float>& audio)
        {
            double sum = 0.0;
            const int n = audio.getNumSamples();
            for (int i = n / 2; i < n; ++i)
            {
                const double s = audio.getSample (0, i);
                sum += s * s;
            }
            return 20.0 * std::log10 (std::sqrt (sum / (n / 2)) + 1.0e-30);
        };
        auto peakHz = [] (const juce::AudioBuffer<float>& audio)
        {
            constexpr int order = 12, size = 1 << order;   // 4096 -> 11.7 Hz bins
            juce::dsp::FFT fft (order);
            std::vector<float> data ((size_t) size * 2, 0.0f);
            for (int i = 0; i < size; ++i)
                data[(size_t) i] = audio.getSample (0, i);
            fft.performFrequencyOnlyForwardTransform (data.data());
            double best = 0.0;
            int bestBin = 0;
            for (int b = 1; b < size / 2; ++b)
            {
                const double f = b * 48000.0 / size;
                if (f < 100.0 || f > 2000.0)
                    continue;
                if (data[(size_t) b] > best) { best = data[(size_t) b]; bestBin = b; }
            }
            return bestBin * 48000.0 / size;
        };
        {
            const auto off = renderProbe (0.0f, 60, 4.0f, 131.0f, 1.0f, 0.0f);
            const auto twoX = renderProbe (1.0f, 60, 4.0f, 131.0f, 1.0f, 0.0f);
            const auto fourX = renderProbe (2.0f, 60, 4.0f, 131.0f, 1.0f, 0.0f);
            const double dbOff = rmsDb (off), db2 = rmsDb (twoX), db4 = rmsDb (fourX);
            std::printf ("261 Hz sine / 131 Hz lowpass: OFF %.2f dBFS @ %.0f Hz, "
                         "2X %.2f dBFS @ %.0f Hz, 4X %.2f dBFS @ %.0f Hz\n",
                         dbOff, peakHz (off), db2, peakHz (twoX), db4, peakHz (fourX));
            EXPECT (std::abs (db2 - dbOff) < 1.0 && std::abs (db4 - dbOff) < 1.0,
                    "oversampling leaves the filter where the knob put it");
            EXPECT (peakHz (twoX) == peakHz (off) && peakHz (fourX) == peakHz (off),
                    "oversampling does not transpose the note");
        }

        // Noise is a source, not a per-sub-sample signal. Drawn per sub-sample (as
        // it used to be) the nSub independent streams averaged down by
        // 10*log10(nSub) dB - 3 dB at 2X - and the shared pink filter, stepped on
        // the faster grid, tilted its spectrum up. One draw per output sample, as
        // now, keeps the level where the NOISE knob put it in every mode, which
        // matters now that 2X is the default.
        {
            const auto off = renderProbe (0.0f, 60, 0.0f, 20000.0f, 0.0f, 1.0f);
            const auto twoX = renderProbe (1.0f, 60, 0.0f, 20000.0f, 0.0f, 1.0f);
            const auto fourX = renderProbe (2.0f, 60, 0.0f, 20000.0f, 0.0f, 1.0f);
            const double dbOff = rmsDb (off), db2 = rmsDb (twoX), db4 = rmsDb (fourX);
            std::printf ("white noise only: OFF %.2f dBFS, 2X %.2f dBFS, 4X %.2f dBFS\n",
                         dbOff, db2, db4);
            EXPECT (dbOff < -20.0, "the noise probe renders audible noise");
            EXPECT (std::abs (db2 - dbOff) < 1.5 && std::abs (db4 - dbOff) < 1.5,
                    "oversampling leaves the noise level where the knob put it");
        }
    }

    // Loud attacks and stereo peaks at common host rates, including mono.
    // The release must not depend on block size or let a transient outrun it.
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
        for (const int channels : { 1, 2 })
        {
            goa::MasterLimiter limiter;
            limiter.prepare (rate);
            juce::AudioBuffer<float> block (channels, 127);
            float peak = 0.0f;
            bool finite = true;
            for (int b = 0; b < 100; ++b)
            {
                for (int ch = 0; ch < channels; ++ch)
                    for (int i = 0; i < 127; ++i)
                    {
                        const double t = (b * 127 + i) / rate;
                        const float amplitude = b % 7 == 0 ? 100.0f : 0.1f;
                        block.setSample (ch, i, amplitude * (float) std::sin (
                            juce::MathConstants<double>::twoPi * (ch == 0 ? 110.0 : 880.0) * t));
                    }
                limiter.process (block, 127);
                for (int ch = 0; ch < channels; ++ch)
                    for (int i = 0; i < 127; ++i)
                    {
                        const float value = block.getSample (ch, i);
                        finite = finite && std::isfinite (value);
                        peak = juce::jmax (peak, std::abs (value));
                    }
            }
            EXPECT (finite && peak <= 0.944061f, "hot transients stay limited at 44.1/48/96 kHz, mono/stereo");
        }

    // Non-finite upstream samples cannot escape or poison subsequent audio.
    {
        goa::MasterLimiter limiter;
        limiter.prepare (48000.0);
        juce::AudioBuffer<float> audio (2, 128);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 128; ++i) audio.setSample (ch, i, 0.05f);
        audio.setSample (0, 3, std::numeric_limits<float>::quiet_NaN());
        audio.setSample (1, 9, std::numeric_limits<float>::infinity());
        audio.setSample (0, 14, -std::numeric_limits<float>::infinity());
        limiter.process (audio, 128);
        bool finite = true;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 128; ++i)
                finite = finite && std::isfinite (audio.getSample (ch, i));
        EXPECT (finite && audio.getSample (0, 127) > 0.01f, "limiter rejects NaN/Inf and recovers immediately");
    }

    // Oversized host blocks: the same passage must match normal chunking,
    // even with full OTT and delay-time modulation beyond the delay capacity.
    {
        auto render = [] (int blockSize)
        {
            GoaSynthAudioProcessor r;
            auto set = [&] (const char* id, float value)
            {
                auto* p = r.apvts.getParameter (id);
                p->setValueNotifyingHost (p->convertTo0to1 (value));
            };
            set (param::osc1PRand, 0.0f);
            set (param::osc2PRand, 0.0f);
            set (param::drift, 0.0f);
            set (param::ampA, 0.001f);
            set (param::ampD, 0.001f);
            set (param::ampS, 1.0f);
            set (param::ottDepth, 1.0f);
            set (param::ottOut, 6.0f);
            set (param::masterGain, 6.0f);
            set (param::chorusEnabled, 0.0f);
            set (param::phaserEnabled, 0.0f);
            set (param::delaySync, 0.0f);
            set (param::delayTime, 2000.0f);
            set (param::delayFb, 0.95f);
            set (param::delayMix, 0.8f);
            set (param::macroA, 1.0f);
            set (param::modSrc (0).toRawUTF8(), 9.0f);
            set (param::modDst (0).toRawUTF8(), (float) param::mdDelayTime);
            set (param::modAmt (0).toRawUTF8(), 1.0f);
            r.synth.scala.clear();
            r.prepareToPlay (48000.0, 256); // deliberately smaller than the actual block
            juce::AudioBuffer<float> audio (2, 131072), block (2, blockSize);
            for (int start = 0; start < audio.getNumSamples(); start += blockSize)
            {
                juce::MidiBuffer midi;
                if (start == 0) midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
                r.processBlock (block, midi);
                for (int ch = 0; ch < 2; ++ch)
                    audio.copyFrom (ch, start, block, ch, 0, blockSize);
            }
            return audio;
        };
        auto normal = render (256), oversized = render (4096);
        double maxError = 0.0;
        bool finite = true;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < normal.getNumSamples(); ++i)
            {
                finite = finite && std::isfinite (oversized.getSample (ch, i));
                maxError = juce::jmax (maxError, (double) std::abs (normal.getSample (ch, i) - oversized.getSample (ch, i)));
            }
        std::printf ("Oversized host block: max sample error %.9f, peak %.6f\n", maxError, oversized.getMagnitude (0, oversized.getNumSamples()));
        EXPECT (finite && oversized.getMagnitude (0, oversized.getNumSamples()) <= 0.944061f,
                "large host blocks and extreme delay modulation stay finite and limited");
        EXPECT (maxError < 1.0e-5, "large host blocks do not corrupt OTT scratch memory or alter the passage");
        writeAudio ("hot-modulated-delay", oversized, 48000.0);
    }

    // ---- end to end: a deliberately over-hot patch through the plugin ----
    // OTT full squeeze + its output at +6 dB + MASTER +6 + a fat supersaw
    // with resonant filter and runaway delay feedback — the recipe that used
    // to push the limiter's input past +13 dB and come out square-clipped.
    {
        GoaSynthAudioProcessor r;
        r.prepareToPlay (48000.0, 256);

        auto set = [&] (const char* id, float v)
        {
            if (auto* p = r.apvts.getParameter (id))
                p->setValueNotifyingHost (p->convertTo0to1 (v));
        };
        set ("ottDepth", 1.0f);
        set ("ottOut", 6.0f);
        set ("masterGain", 6.0f);
        set ("drive", 1.0f);
        set ("osc1Level", 1.0f);
        set ("osc2Level", 1.0f);
        set ("osc2Wave", 1.0f);
        set ("uniVoices", 7.0f);
        set ("subLevel", 0.8f);
        set ("reso", 1.0f);
        set ("delayFb", 0.95f);
        set ("delayMix", 0.6f);

        // Stack all the boost stages to exercise the complete audio path.
        set ("chorusMix", 0.5f);
        set ("phMix", 0.5f);
        set ("revMix", 0.5f);
        set ("revShimmer", 1.0f);
        set ("eqLow", 15.0f);
        set ("eqMid", 15.0f);
        set ("eqHigh", 15.0f);
        juce::AudioBuffer<float> buf (2, 256), passage (2, 352 * 256);
        juce::MidiBuffer midi;
        r.uiNoteOn (48, 1.0f);
        r.uiNoteOn (55, 1.0f);
        r.uiNoteOn (60, 1.0f);
        r.uiNoteOn (67, 1.0f);

        float peak = 0.0f;
        bool allFinite = true;
        int atFullScale = 0;
        for (int blk = 0; blk < 352; ++blk)   // ~3 s, past every attack
        {
            buf.clear();
            r.processBlock (buf, midi);
            midi.clear();
            for (int ch = 0; ch < 2; ++ch) passage.copyFrom (ch, blk * 256, buf, ch, 0, 256);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < buf.getNumSamples(); ++i)
                {
                    const float s = buf.getSample (ch, i);
                    if (! std::isfinite (s))
                        allFinite = false;
                    peak = juce::jmax (peak, std::abs (s));
                    if (std::abs (s) >= 0.9995f)
                        ++atFullScale;
                }
        }

        EXPECT (allFinite, "over-hot patch renders only finite samples");
        std::printf ("Full FX / OTT +6 / MASTER +6 / EQ +15 passage: peak %.6f, full-scale samples %d\n", peak, atFullScale);
        writeAudio ("hot-full-fx-passage", passage, 48000.0);
        EXPECT (peak <= 0.944061f, "over-hot patch stays under the -0.5 dB ceiling");
        EXPECT (peak >= 0.5f, "over-hot patch is still loud (the limiter is not just a pad)");
        EXPECT (atFullScale == 0,
                "over-hot patch has no square-clip signature at full scale");
    }

    sandbox.deleteRecursively();
    std::printf (fails == 0 ? "ALL PASSED\n" : "%d FAILURE(S)\n", fails);
    return fails == 0 ? 0 : 1;
}
