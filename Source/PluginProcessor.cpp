#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "UserPresets.h"
#include "Presets.h"

GoaSynthAudioProcessor::GoaSynthAudioProcessor()
    : AudioProcessor (busProps()),
      apvts (*this, nullptr, "STATE", createParameterLayout())
{
#define BIND(x) synth.p.x = apvts.getRawParameterValue (param::x)
    BIND (osc1Wave); BIND (osc1Oct); BIND (osc1Fine); BIND (osc1Level);
    BIND (osc2Wave); BIND (osc2Oct); BIND (osc2Fine); BIND (osc2Level);
    BIND (osc1WtPos); BIND (osc2WtPos);
    BIND (osc1Pan); BIND (osc1Phase); BIND (osc1PRand);
    BIND (osc2Pan); BIND (osc2Phase); BIND (osc2PRand);
    BIND (fmAmount);    BIND (subWave); BIND (subOct); BIND (subLevel);
    BIND (subPhase);    BIND (subPRand); BIND (noiseLevel);
    BIND (noiseType);
    BIND (pulseWidth); BIND (oscSync); BIND (ringMod);
    BIND (uniVoices); BIND (uniDetune); BIND (uniSpread); BIND (drift);
    BIND (filterType); BIND (cutoff); BIND (reso); BIND (envAmt);
    BIND (keytrack); BIND (drive); BIND (modDepth);
    BIND (filter2Type); BIND (cutoff2); BIND (reso2); BIND (filterRoute);
    BIND (filtA); BIND (filtD); BIND (filtS); BIND (filtR);
    BIND (ampA); BIND (ampD); BIND (ampS); BIND (ampR);
    BIND (lfo1Rate); BIND (lfo1Wave); BIND (lfo1Target); BIND (lfo1Depth);
    BIND (lfo1Unit); BIND (lfo1Div);
    BIND (lfo2Rate); BIND (lfo2Wave); BIND (lfo2Target); BIND (lfo2Depth);
    BIND (lfo2Unit); BIND (lfo2Div);
    BIND (chorusRate); BIND (chorusDepth); BIND (chorusMix);
    BIND (phRate); BIND (phDepth); BIND (phMix);
    BIND (delaySync); BIND (delayTime); BIND (delayFb); BIND (delayMix);
    BIND (revSize); BIND (revDamp); BIND (revMix);
    BIND (masterGain); BIND (glide); BIND (voicing); BIND (polyMax); BIND (bendRange);
    BIND (arpScale); BIND (arpRoot); BIND (scaleLock);
    BIND (vowelOn); BIND (vowelMorph); BIND (vowelRes); BIND (vowelMix);
    BIND (tuningFine);
    BIND (pumpSync); BIND (pumpDepth);
    BIND (analogAmt);
    BIND (fDrive); BIND (fFeedback);
    BIND (masterHQ);
    BIND (uniMode); BIND (chordMode);
    BIND (revShimmer); BIND (duckAmt);
    BIND (macroA); BIND (macroB);
    BIND (modBank);
    BIND (chorusEnabled); BIND (phaserEnabled); BIND (delayEnabled);
    BIND (reverbEnabled); BIND (ottEnabled); BIND (movementEnabled); BIND (macroEnabled);
#undef BIND

    auto raw = [this] (const juce::String& id) { return apvts.getRawParameterValue (id); };
    for (int i = 0; i < param::modSlots; ++i)
        modParams[(size_t) i] = { { raw (param::modSrc (i)), raw (param::modBSrc (i)) },
                                  { raw (param::modDst (i)), raw (param::modBDst (i)) },
                                  { raw (param::modAmt (i)), raw (param::modBAmt (i)) },
                                  raw (param::modCurve (i)), raw (param::modLag (i)) };
    for (int i = 0; i < 16; ++i)
    {
        gateParams[(size_t) i]    = raw (param::gateStep (i));
        arpStepParams[(size_t) i] = raw (param::arpStep (i));
        arpVelParams[(size_t) i]  = raw (param::arpVel (i));
        arpGateParams[(size_t) i] = raw (param::arpGate (i));
    }

    // Restore the microtuning (.scl) from the last session, if any.
    auto savedTuning = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                           .getChildFile ("GoaSynth").getChildFile ("tuning.scl");
    if (savedTuning.existsAsFile())
    {
        const auto text = savedTuning.loadFileAsString();
        if (synth.scala.loadFromText (text))
            scalaText = text;
    }
}

juce::AudioProcessor::BusesProperties GoaSynthAudioProcessor::busProps()
{
    return BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true);
}

bool GoaSynthAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainInputChannelSet().isDisabled()
        && layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void GoaSynthAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSR = sampleRate;
    synth.setCurrentPlaybackSampleRate (sampleRate);
    pendingArpEvents.clear();
    pendingArpEvents.reserve (4096);   // no growth on the audio thread
    totalSamplesRendered = 0;

    const juce::dsp::ProcessSpec spec { sampleRate, (juce::uint32) juce::jmax (1, samplesPerBlock), 2 };
    fxWasEnabled.fill (true);
    chorus.prepare (spec); chorus.reset();
    phaser.prepare (spec); phaser.reset();
    reverb.prepare (spec); reverb.reset();
    masterGain.prepare (spec); masterGain.reset();
    masterGain.setRampDurationSeconds (0.03);
    limiter.prepare (sampleRate);   // juce limiter's curve + a real peak stage; see goa::MasterLimiter

    ott.prepare (sampleRate, juce::jmax (1, samplesPerBlock));
    ott.reset();

    eq.prepare (sampleRate);
    eq.reset();

    maxDelaySamples = (int) (2.5 * sampleRate) + 8;
    const juce::dsp::ProcessSpec mono { sampleRate, (juce::uint32) juce::jmax (1, samplesPerBlock), 1 };
    delayL.setMaximumDelayInSamples (maxDelaySamples); delayL.prepare (mono); delayL.reset();
    delayR.setMaximumDelayInSamples (maxDelaySamples); delayR.prepare (mono); delayR.reset();
    delayTimeSmoothed.reset (sampleRate, 0.06);
    delayTimeSmoothed.setCurrentAndTargetValue (computeDelaySamples());
    shRing.setSize (2, (int) sampleRate / 8 + 8, false, false, true);  // 125 ms ring
    shRing.clear();
    shW = 0;
    shPhase = 0.0;
    duckEnv = 0.0f;
}

//==============================================================================
// Everything is derived from the absolute transport position (ppq is in
// quarter notes), so the pattern is phase-locked to the bar and never drifts.
void StepClock::advance (double ppq, double quartersPerBeat,
                         double stepBeats, double bpm,
                         int numSamples, double sampleRate,
                         std::atomic<float>* playhead01)
{
    const double stepQuarters = juce::jmax (1.0e-9, stepBeats * quartersPerBeat);
    const double posSteps = ppq / stepQuarters;
    const double floorSteps = std::floor (posSteps);

    if (playhead01 != nullptr)
        *playhead01 = (float) (posSteps - floorSteps);
    step = (int) floorSteps;
    stepStartSample = -1.0;

    // Sample offset of the next step boundary, if it lands inside this block.
    const double deltaPpq = (floorSteps + 1.0) * stepQuarters - ppq;
    const double spq = bpm > 0.5 ? 60.0 / bpm : 0.5;   // seconds per quarter note
    const double boundarySample = deltaPpq * spq * sampleRate;
    if (boundarySample >= 0.0 && boundarySample < (double) numSamples)
        stepStartSample = boundarySample;
}

float GoaSynthAudioProcessor::computeDelaySamples()
{
    const float ms = goa::ld (synth.p.delayTime);
    const int sync = (int) goa::ld (synth.p.delaySync);

    double bpm = 120.0;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
            if (pos->getBpm().hasValue())
                bpm = *pos->getBpm();

    static constexpr float beatsPer[] = { 0.0f, 0.25f, 0.75f, 0.5f, 1.0f };
    const float beats = (sync >= 1 && sync <= 4) ? beatsPer[sync] : 0.0f;
    const float seconds = beats > 0.0f ? (float) (beats * 60.0 / bpm) : ms * 0.001f;
    return juce::jlimit (8.0f, (float) juce::jmax (16, maxDelaySamples - 2), seconds * (float) currentSR);
}

//==============================================================================
// Microtuning: load a Scala .scl scale and persist a copy so the tuning
// survives sessions. The audio thread only ever reads the published table.
bool GoaSynthAudioProcessor::loadScalaFile (const juce::File& sclFile)
{
    if (! sclFile.existsAsFile())
        return false;
    const auto text = sclFile.loadFileAsString();
    if (! synth.scala.loadFromText (text))
        return false;
    scalaText = text;

    auto pf = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                  .getChildFile ("GoaSynth").getChildFile ("tuning.scl");
    pf.getParentDirectory().createDirectory();
    sclFile.copyFileTo (pf);
    return true;
}

void GoaSynthAudioProcessor::clearScala()
{
    synth.scala.clear();
    scalaText.clear();
    auto pf = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                  .getChildFile ("GoaSynth").getChildFile ("tuning.scl");
    pf.deleteFile();
}

//==============================================================================
void GoaSynthAudioProcessor::Ott::prepare (double sampleRate, int maxBlock)
{
    sr = sampleRate;
    const juce::dsp::IIR::Coefficients<float>::Ptr lp220 =
        juce::dsp::IIR::Coefficients<float>::makeLowPass (sampleRate, 220.0f, 0.7071f);
    const juce::dsp::IIR::Coefficients<float>::Ptr lp2k =
        juce::dsp::IIR::Coefficients<float>::makeLowPass (sampleRate, 2000.0f, 0.7071f);
    const juce::dsp::IIR::Coefficients<float>::Ptr hp220 =
        juce::dsp::IIR::Coefficients<float>::makeHighPass (sampleRate, 220.0f, 0.7071f);
    const juce::dsp::IIR::Coefficients<float>::Ptr hp2k =
        juce::dsp::IIR::Coefficients<float>::makeHighPass (sampleRate, 2000.0f, 0.7071f);

    // Low band: LP220 x2. Mid: HP220 -> LP2k. High: HP2k x2.
    low.l1.coefficients = lp220;  low.l2.coefficients = lp220;
    low.r1.coefficients = lp220;  low.r2.coefficients = lp220;
    mid.l1.coefficients = hp220;  mid.l2.coefficients = lp2k;
    mid.r1.coefficients = hp220;  mid.r2.coefficients = lp2k;
    high.l1.coefficients = hp2k;  high.l2.coefficients = hp2k;
    high.r1.coefficients = hp2k;  high.r2.coefficients = hp2k;

    bLow.setSize (2, juce::jmax (1, maxBlock), false, false, true);
    bMid.setSize (2, juce::jmax (1, maxBlock), false, false, true);
    bHigh.setSize (2, juce::jmax (1, maxBlock), false, false, true);
    prepared = true;
}

void GoaSynthAudioProcessor::Ott::reset()
{
    low.l1.reset(); low.l2.reset(); low.r1.reset(); low.r2.reset();
    mid.l1.reset(); mid.l2.reset(); mid.r1.reset(); mid.r2.reset();
    high.l1.reset(); high.l2.reset(); high.r1.reset(); high.r2.reset();
    low.envL = low.envR = mid.envL = mid.envR = high.envL = high.envR = 0.0f;
}

//==============================================================================
// OTT-style multiband compressor. Crossovers: LR4 at 220 Hz and 2 kHz built
// from cascaded Butterworth IIR sections. Each band runs a fast envelope
// follower with a fixed -6 dB floor threshold; gain moves toward the threshold
// both for quiet (upward) and loud (downward) content, blended in by DEPTH
// (0 = transparent, 1 = full OTT squeeze). Output stage is a trim in dB.
void GoaSynthAudioProcessor::Ott::process (juce::AudioBuffer<float>& buffer,
                                           float depth01, float low01, float mid01,
                                           float high01, float outDb)
{
    const int n = buffer.getNumSamples();
    if (n <= 0 || buffer.getNumChannels() < 1)
        return;
    if (depth01 < 0.001f)                          // DSP bypass: dead cheap
        return;

    // Hosts may send blocks larger than the prepareToPlay hint. Reuse the
    // prepared scratch space in chunks rather than writing past its end or
    // allocating on the audio thread (both can cause crackles/dropouts).
    const int capacity = bLow.getNumSamples();
    if (n > capacity)
    {
        for (int start = 0; start < n; start += capacity)
        {
            float* channels[] = { buffer.getWritePointer (0, start),
                buffer.getNumChannels() > 1 ? buffer.getWritePointer (1, start) : nullptr };
            juce::AudioBuffer<float> chunk (channels, juce::jmin (2, buffer.getNumChannels()),
                                             juce::jmin (capacity, n - start));
            process (chunk, depth01, low01, mid01, high01, outDb);
        }
        return;
    }

    const float* inL = buffer.getReadPointer (0);
    const float* inR = buffer.getNumChannels() > 1 ? buffer.getReadPointer (1) : nullptr;
    float* loL = bLow.getWritePointer (0);  float* loR = bLow.getWritePointer (1);
    float* mdL = bMid.getWritePointer (0);  float* mdR = bMid.getWritePointer (1);
    float* hiL = bHigh.getWritePointer (0); float* hiR = bHigh.getWritePointer (1);

    // --- split: filter into three bands (in-place on the temp buffers) ------
    for (int i = 0; i < n; ++i)
    {
        const float l = inL[i];
        const float r = inR != nullptr ? inR[i] : l;
        loL[i] = low.l1.processSample (l);
        loR[i] = low.r1.processSample (r);
        mdL[i] = mid.l1.processSample (l);
        mdR[i] = mid.r1.processSample (r);
        hiL[i] = high.l1.processSample (l);
        hiR[i] = high.r1.processSample (r);
    }
    for (int i = 0; i < n; ++i)
    {
        loL[i] = low.l2.processSample (loL[i]);
        loR[i] = low.r2.processSample (loR[i]);
        mdL[i] = mid.l2.processSample (mdL[i]);
        mdR[i] = mid.r2.processSample (mdR[i]);
        hiL[i] = high.l2.processSample (hiL[i]);
        hiR[i] = high.r2.processSample (hiR[i]);
    }

    // --- compress each band: fast attack / slow release, fixed threshold ----
    // One shared stereo envelope per band keeps the image intact.
    const float srF = (float) sr;
    // This is y += coefficient * (x - y), NOT y = coefficient*y + ... .
    // exp(-1/tau) here followed every sample (~0.995), modulating the audio
    // waveform instead of its envelope and adding severe audible distortion.
    const float atk = -std::expm1 (-1.0f / (0.004f * srF));    // ~4 ms
    const float rel = -std::expm1 (-1.0f / (0.120f * srF));    // ~120 ms
    constexpr float threshold = 0.5f;                        // -6 dB
    constexpr float slope = 1.0f - 1.0f / 6.0f;              // 6:1 ratio

    const float bandDepth[3] = { low01, mid01, high01 };

    for (int i = 0; i < n; ++i)
    {
        const float* bandsL[3] = { loL, mdL, hiL };
        const float* bandsR[3] = { loR, mdR, hiR };
        float outL = 0.0f, outR = 0.0f;
        for (int b = 0; b < 3; ++b)
        {
            Band& band = b == 0 ? low : (b == 1 ? mid : high);
            const float depth = bandDepth[b] * depth01;
            const float peak = juce::jmax (std::abs (bandsL[b][i]),
                                           std::abs (bandsR[b][i]));
            const float target = peak > band.envL ? atk : rel;
            band.envL += (peak - band.envL) * target;

            float g = 1.0f;
            const float x = juce::jmax (band.envL, 1.0e-6f);
            if (band.envL > threshold)
                g = threshold / x;                       // downward: 6:1 above -6 dB
            else                                         // upward: lift toward the floor
                g = juce::jmin (4.0f, 1.0f + slope * (threshold - band.envL) / x);

            const float applied = 1.0f + juce::jlimit (0.0f, 1.0f, depth) * (g - 1.0f);
            outL += bandsL[b][i] * applied;
            outR += bandsR[b][i] * applied;
        }
        buffer.getWritePointer (0)[i] = outL;
        if (inR != nullptr)
            buffer.getWritePointer (1)[i] = outR;
    }

    // Output trim.
    if (std::abs (outDb) > 0.01f)
        buffer.applyGain (std::pow (10.0f, outDb / 20.0f));
}

//==============================================================================
// Master EQ: three cascaded biquads per channel (low shelf 200 Hz, peaking
// mid, high shelf 4 kHz). Coefficients are cached against the last knob value,
// so a static EQ does no maths per block, and an all-flat setting returns
// before touching the buffer — a genuine bypass, not a unity-gain filter.
void GoaSynthAudioProcessor::MasterEq::prepare (double sampleRate)
{
    sr = sampleRate;
    const juce::dsp::ProcessSpec spec { sampleRate, 512, 1 };
    // Each pair shares one biquad object that process() overwrites in place,
    // so a moving EQ knob never allocates on the audio thread.
    using C = juce::dsp::IIR::Coefficients<float>;
    low.l.coefficients  = C::makeLowShelf (sampleRate, 200.0f, 0.707f, 1.0f);
    mid.l.coefficients  = C::makePeakFilter (sampleRate, 1000.0f, 0.707f, 1.0f);
    high.l.coefficients = C::makeHighShelf (sampleRate, 4000.0f, 0.707f, 1.0f);
    low.r.coefficients  = low.l.coefficients;
    mid.r.coefficients  = mid.l.coefficients;
    high.r.coefficients = high.l.coefficients;
    low.l.prepare (spec);  low.r.prepare (spec);
    mid.l.prepare (spec);  mid.r.prepare (spec);
    high.l.prepare (spec); high.r.prepare (spec);
    low.lastDb = mid.lastDb = high.lastDb = -999.0f;
    mid.lastHz = -1.0f;
    reset();
}

void GoaSynthAudioProcessor::MasterEq::reset()
{
    low.l.reset();  low.r.reset();
    mid.l.reset();  mid.r.reset();
    high.l.reset(); high.r.reset();
}

void GoaSynthAudioProcessor::MasterEq::process (juce::AudioBuffer<float>& buffer,
                                                float lowDb, float midDb,
                                                float midHz, float highDb)
{
    if (std::abs (lowDb) < 0.01f && std::abs (midDb) < 0.01f && std::abs (highDb) < 0.01f)
        return;

    constexpr float q = 0.707f;

    if (std::abs (lowDb - low.lastDb) > 0.005f)
    {
        low.lastDb = lowDb;
        *low.l.coefficients = juce::dsp::IIR::ArrayCoefficients<float>::makeLowShelf (
            sr, 200.0f, q, juce::Decibels::decibelsToGain (lowDb));
    }
    if (std::abs (midDb - mid.lastDb) > 0.005f || std::abs (midHz - mid.lastHz) > 1.0f)
    {
        mid.lastDb = midDb;
        mid.lastHz = midHz;
        *mid.l.coefficients = juce::dsp::IIR::ArrayCoefficients<float>::makePeakFilter (
            sr, juce::jlimit (60.0f, (float) (sr * 0.45), midHz), q,
            juce::Decibels::decibelsToGain (midDb));
    }
    if (std::abs (highDb - high.lastDb) > 0.005f)
    {
        high.lastDb = highDb;
        *high.l.coefficients = juce::dsp::IIR::ArrayCoefficients<float>::makeHighShelf (
            sr, 4000.0f, q, juce::Decibels::decibelsToGain (highDb));
    }

    const int n = buffer.getNumSamples();
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
    {
        float* x = buffer.getWritePointer (ch);
        auto& lf = (ch == 0) ? low.l : low.r;
        auto& mf = (ch == 0) ? mid.l : mid.r;
        auto& hf = (ch == 0) ? high.l : high.r;
        for (int i = 0; i < n; ++i)
        {
            float v = lf.processSample (x[i]);
            v = mf.processSample (v);
            v = hf.processSample (v);
            x[i] = v;
        }
    }
}

//==============================================================================
void GoaSynthAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0)
        return;

    // Fresh MIDI output for this block: only the arp writes into it.
    midiOut.clear();

    double bpm = 120.0;
    double ppq = 0.0;
    bool playing = false;
    {
#ifdef GOA_TEST_BUILD
        // Test hook: the suite injects a fake transport (tests/FakePlayHead.h)
        // without shipping any test code in release builds.
        if (testPlayHead != nullptr)
        {
            if (auto pos = testPlayHead->getPosition())
            {
                if (pos->getBpm().hasValue())
                    bpm = *pos->getBpm();
                if (pos->getPpqPosition().hasValue())
                    ppq = *pos->getPpqPosition();
                playing = pos->getIsPlaying();
            }
        }
        else
#endif
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
            {
                if (pos->getBpm().hasValue())
                    bpm = *pos->getBpm();
                if (pos->getPpqPosition().hasValue())
                    ppq = *pos->getPpqPosition();
                playing = pos->getIsPlaying();
            }
        synth.currentBpm.store (bpm, std::memory_order_relaxed);
    }

    {
        const juce::ScopedLock sl (uiMidiLock);
        if (! uiMidi.isEmpty())
        {
            midi.addEvents (uiMidi, 0, uiMidi.getLastEventTime() + 1, 0);
            uiMidi.clear();
        }
    }

    auto& p = synth.p;
    const bool chorusOn = goa::ld (p.chorusEnabled) > 0.5f;
    const bool phaserOn = goa::ld (p.phaserEnabled) > 0.5f;
    const bool delayOn = goa::ld (p.delayEnabled) > 0.5f;
    const bool reverbOn = goa::ld (p.reverbEnabled) > 0.5f;
    const bool ottOn = goa::ld (p.ottEnabled) > 0.5f;
    const bool movementOn = goa::ld (p.movementEnabled) > 0.5f;
    const bool macrosOn = goa::ld (p.macroEnabled) > 0.5f;

    // Reset on the audio thread only. Bypassing must also discard old tails,
    // not freeze them until the next time the effect is enabled.
    if (! chorusOn && fxWasEnabled[0]) chorus.reset();
    if (! phaserOn && fxWasEnabled[1]) phaser.reset();
    if (! delayOn && fxWasEnabled[2])
    {
        delayL.reset();
        delayR.reset();
        fbL = fbR = 0.0f;
        delayTimeSmoothed.setCurrentAndTargetValue (computeDelaySamples());
    }
    if (! reverbOn && fxWasEnabled[3])
    {
        reverb.reset();
        shRing.clear();
        shW = 0;
        shPhase = 0.0;
    }
    if (! ottOn && fxWasEnabled[4]) ott.reset();
    fxWasEnabled = { chorusOn, phaserOn, delayOn, reverbOn, ottOn };

    // ---- modulation matrix: rebuild the engine-side slot snapshot ----------
    // Choice/int params -> ModMatrix slots; done once per block before voices
    // render. Slot 0 amount means "slot muted" and skips work in the voice.
    {
        // Bank selection: modBank false = A, true = B. B mirrors A's layout.
        const bool bankB = goa::ld (apvts.getRawParameterValue (param::modBank)) > 0.5f;
        for (int i = 0; i < param::modSlots; ++i)
        {
            auto& s = synth.mod.slots[(size_t) i];
            const auto& mp = modParams[(size_t) i];
            s.src = (int) goa::ld (mp.src[bankB]);
            s.dst = (int) goa::ld (mp.dst[bankB]);
            s.amt = goa::ld (mp.amt[bankB]);
            // Mute macro routes, not the saved knob values. This also blocks
            // CC 14/15 and existing curve/lag state from reviving a disabled macro.
            if (! macrosOn && (s.src == 9 || s.src == 10))
                s.amt = 0.0f;
            s.curve = (int) goa::ld (mp.curve);
            s.lag = goa::ld (mp.lag);
        }
        // Macros ride their own atomics so CC 14/15 and the knobs agree.
        synth.macroA.store (goa::ld (apvts.getRawParameterValue (param::macroA)),
                            std::memory_order_relaxed);
        synth.macroB.store (goa::ld (apvts.getRawParameterValue (param::macroB)),
                            std::memory_order_relaxed);
        // Voices normally publish the global FX mix. Without a playing voice
        // an old macro value can linger over a delay/reverb tail, so republish
        // the muted routing snapshot even when no voice will render this block.
        if (! macrosOn)
            synth.mod.publishGlobal (
                synth.uiLfo1.load (std::memory_order_relaxed), synth.uiLfo2.load (std::memory_order_relaxed),
                synth.uiEnvF.load (std::memory_order_relaxed), synth.uiEnvA.load (std::memory_order_relaxed),
                synth.uiVelocity.load (std::memory_order_relaxed), synth.modWheel.load (std::memory_order_relaxed),
                synth.uiAt.load (std::memory_order_relaxed), synth.shValue.load (std::memory_order_relaxed),
                0.0f, 0.0f);
    }

    // ---- 16-step arp sequencer: injects transposed notes from the held key ----
    // Track physically held notes from the incoming MIDI stream (UI keyboard
    // events arrive here too, so one list covers both sources).
    // Stuck-note rescue: note-offs queued from the UI thread are delivered
    // here, where the synth lives. Plain note-offs (not panic) so voices
    // release through their natural envelope and the arp's own bookkeeping in
    // the same stream stays consistent.
    if (uiRescuePending.load (std::memory_order_acquire))
    {
        juce::Array<int> rescue;
        {
            const juce::ScopedLock sl (uiMidiLock);
            rescue.swapWith (uiRescueNotes);
        }
        uiRescuePending.store (false, std::memory_order_release);
        for (const int n : rescue)
            midi.addEvent (juce::MidiMessage::noteOff (1, n), 0);
        midi.addEvent (juce::MidiMessage::controllerEvent (1, 123, 0), 0); // CC123: clear pedal/sustain bookkeeping
    }

    // Panic defers the FX buffer clear to here (audio thread): a UI-thread
    // reset() would race with this function's delay/reverb processing.
    if (fxResetPending.exchange (false, std::memory_order_acq_rel))
    {
        delayL.reset();
        delayR.reset();
        reverb.reset();
    }

    for (const auto metadata : midi)
    {
        const auto m = metadata.getMessage();
        if (m.isNoteOn())
        {
            arpNotesHeld.removeFirstMatchingValue (m.getNoteNumber());
            arpNotesHeld.insert (0, m.getNoteNumber());
        }
        else if (m.isNoteOff())
        {
            arpNotesHeld.removeFirstMatchingValue (m.getNoteNumber());
        }
    }

    if (playing && ! arpNotesHeld.isEmpty())
    {
        const int sync = (int) goa::ld (apvts.getRawParameterValue (param::arpSync));
        const int octs = (int) goa::ld (apvts.getRawParameterValue (param::arpOct));
        if (octs > 0)
        {
            static constexpr double beatsPer[] =
                { 0.125, 0.25, 0.25 * 1.5, 0.5, 0.5 * (2.0 / 3.0), 1.0 };
            const double stepBeats = beatsPer[juce::jlimit (0, 5, sync)];

            // Step k sounds on boundary k (the grid the trancegate uses), and
            // every boundary inside the block fires, however long the block is.
            const double stepSamples = juce::jmax (2.0,
                stepBeats * (60.0 / (bpm > 0.5 ? bpm : 120.0)) * currentSR);
            const double pos = ppq / stepBeats;
            // Half a sample of slack: a boundary on a block edge fires once.
            for (auto k = (juce::int64) std::ceil (pos - 0.5 / stepSamples); ; ++k)
            {
            const auto at = (juce::int64) std::llround (((double) k - pos) * stepSamples);
            if (at >= numSamples)
                break;
            const int at0 = (int) juce::jmax ((juce::int64) 0, at);
            const int s16 = (int) (((k % 16) + 16) % 16);

            // Direction: remap the physical step to the played step index.
            // UP = as programmed; DOWN = reversed; UP-DOWN = ping-pong without
            // repeating the ends; RANDOM = per-boundary dice; CONVERGE = outer
            // pair inward (0,15,1,14,...); STRUM = every enabled step fires at
            // once as a staggered chord of all held notes (guitar-strum feel).
            const int dir = (int) goa::ld (apvts.getRawParameterValue (param::arpDir));
            const bool strum = dir == 5;
            int played = s16;
            switch (dir)
            {
                case 1: played = 15 - s16; break;
                case 2:
                {
                    // Over the raw step: 16 up, then 14 down (ends not repeated).
                    const int t = (int) (((k % 30) + 30) % 30);
                    played = t < 16 ? t : 30 - t;
                    break;
                }
                case 3: played = juce::Random::getSystemRandom().nextInt (16); break;
                case 4: played = (s16 % 2) == 0 ? (s16 / 2) : (15 - s16 / 2); break;
                default: break;
            }

            // STRUM plays the whole pattern as one chord per step (upper voices
            // first, bottom note last — classic down-strum), so build the note
            // list from every enabled step instead of a single one.
            const int strumCount = strum ? arpNotesHeld.size() : 1;
            for (int strumIdx = 0; strumIdx < strumCount; ++strumIdx)
            {
            const int semi = (int) goa::ld (arpStepParams[(size_t) played]) - 1; // choice 0 = Rest
            if (semi >= 0)
            {
                const int held = strum ? arpNotesHeld[strumIdx] : arpNotesHeld[0];
                int note = juce::jlimit (0, 127,
                    held + semi + 12 * (octs - 1));

                // Scale quantizer: snap the arp note into the chosen scale
                // relative to the chosen root (CHROMATIC leaves it alone).
                note = tuning::nearestScaleNote (note,
                    (int) goa::ld (apvts.getRawParameterValue (param::arpScale)),
                    (int) goa::ld (apvts.getRawParameterValue (param::arpRoot)));
                const float velRaw = juce::jlimit (0.05f, 1.0f,
                    goa::ld (arpVelParams[(size_t) s16]));
                // Accent: a step whose velocity is pulled to 100% plays at full
                // level and holds ~22% longer (TB-303-style "accent = more"),
                // instead of just being another step at 0.95.
                const bool accented = velRaw > 0.949f;
                const float vel = accented ? 1.0f : velRaw;
                // Per-step gate length (5%..100% of the step; the UI drag and
                // the parameter default give the classic 75% gated feel), with
                // the accent multiplier on top.
                const float gateFrac = juce::jlimit (0.05f, 1.0f,
                    goa::ld (arpGateParams[(size_t) s16])) * (accented ? 1.22f : 1.0f);
                // Strum stagger: 18 ms between string starts, bottom note last.
                const int stagger = (strum ? (strumCount - 1 - strumIdx)
                                           * (int) (0.018 * currentSR) : 0);
                const int len = juce::jmax (2,
                    (int) std::lround (stepBeats * (60.0 / bpm) * currentSR * gateFrac));

                // Both events are parked with ABSOLUTE sample times and the
                // owning block delivers them (see PendingArpEvent in the
                // header): gate lengths and staggers routinely outlive or
                // overflow one block, and clamping used to truncate both.
                pendingArpEvents.push_back ({ note, vel,
                    totalSamplesRendered + at0 + stagger, false });
                pendingArpEvents.push_back ({ note, vel,
                    totalSamplesRendered + at0 + stagger + len, true });
            }
            }
            }
        }
    }

    // Deliver arp events whose scheduled absolute sample falls in this block.
    // Runs every block (also while stopped, so parked events always arrive);
    // offs on an already-released voice are harmless (release is idempotent).
    if (! pendingArpEvents.empty())
    {
        const juce::int64 blockEnd = totalSamplesRendered + numSamples;
        size_t kept = 0;
        for (size_t i = 0; i < pendingArpEvents.size(); ++i)
        {
            const auto ev = pendingArpEvents[i];
            if (ev.when < blockEnd)
            {
                const int at = (int) juce::jlimit ((juce::int64) 0,
                    (juce::int64) numSamples - 1, ev.when - totalSamplesRendered);
                const auto msg = ev.isOff
                    ? juce::MidiMessage::noteOff (1, ev.note)
                    : juce::MidiMessage::noteOn  (1, ev.note, ev.vel);
                midi.addEvent (msg, at);
                midiOut.addEvent (msg, at);   // keep producesMidi() mirroring
            }
            else
                pendingArpEvents[kept++] = ev;
        }
        pendingArpEvents.erase (pendingArpEvents.begin() + (std::ptrdiff_t) kept,
                                pendingArpEvents.end());
    }
    totalSamplesRendered += numSamples;

    buffer.clear();
    synth.renderNextBlock (buffer, midi, 0, numSamples);

    // ---- MIDI output: the arp's generated notes, and nothing else ---------
    // `midi` also carries the notes the host just sent us. Echoing those back
    // would duplicate every note downstream (and, in a chain, re-trigger the
    // next instrument), so once the synth has consumed the block the buffer is
    // replaced with the arp's own events. This is what makes producesMidi()
    // true mean "I generate notes" rather than "I pass them through".
    midi.clear();
    midi.swapWith (midiOut);

    // Block-rate sample & hold for matrix source 7: one dice per block.
    synth.shValue.store (juce::Random::getSystemRandom().nextFloat() * 2.0f - 1.0f,
                         std::memory_order_relaxed);

    // ---- FX duck (envelope only; the dip is applied to delay + reverb below)
    // Tracks the DRY synth peak (the buffer at this point is pre-FX), so the
    // wet tail ducks while a lead plays and swells in the gaps. Block-rate
    // one-pole: fast enough to follow phrases, slow enough to breathe.
    float duckDip = 1.0f;
    if (movementOn)
    {
        float peak = 0.0f;
        const float* dl = buffer.getReadPointer (0);
        const float* dr = buffer.getNumChannels() > 1 ? buffer.getReadPointer (1) : dl;
        for (int i = 0; i < numSamples; ++i)
            peak = juce::jmax (peak, std::abs (dl[i]), std::abs (dr[i]));
        duckEnv += (peak - duckEnv) * (peak > duckEnv ? 0.55f : 0.06f);
        const float duck = goa::ld (apvts.getRawParameterValue (param::duckAmt));
        if (duck > 0.001f)
            duckDip = 1.0f - juce::jlimit (0.0f, 0.9f,
                duck * juce::jlimit (0.0f, 1.0f, duckEnv * 1.4f));
    }

    // ---- trancegate: 16-step volume pattern, sample-accurate, phase-locked ---
    // Active whenever at least one step is switched off (all-on = bypass).
    {
        const int sync = (int) goa::ld (apvts.getRawParameterValue (param::gateSync));
        static constexpr double beatsPer[] =
            { 0.125, 0.25, 0.25 * 1.5, 0.5, 0.5 * (2.0 / 3.0), 1.0 };
        const double stepBeats = beatsPer[juce::jlimit (0, 5, sync)];
        const float depth = goa::ld (apvts.getRawParameterValue (param::gateDepth));
        int on[16];
        for (int i = 0; i < 16; ++i)
            on[i] = (int) goa::ld (gateParams[(size_t) i]);
        bool any = false, all = true;
        for (int i = 0; i < 16; ++i)
        {
            any |= on[i] != 0;
            all &= on[i] != 0;
        }
        if (playing && any && ! all)
        {
            gateClock.advance (ppq, 1.0, stepBeats, bpm, numSamples, currentSR,
                               &gatePlayhead);
            int s16 = ((gateClock.step % 16) + 16) % 16;
            double boundary = gateClock.stepStartSample;

            // Edge shape: SQUARE keeps the (click-free 1 ms) hard gate; the
            // others generate the classic trance envelopes per step. Samples
            // are measured from the CURRENT step's start, so a shape's rise
            // and fall always complete within its own step on the grid.
            const int shape = juce::jlimit (0, 3,
                (int) goa::ld (apvts.getRawParameterValue (param::gateShape)));
            // Anti-click floor for SQUARE: ~1 ms edge slew. Shape steps are
            // already smooth by construction.
            const float antiClick = (float) juce::jmax (8.0, currentSR * 0.001);
            // Fractional progress through the current step, updated per sample
            // (sample-accurate grid lock, phase carried across blocks).
            const double spq = bpm > 0.5 ? 60.0 / bpm : 0.5;
            const double stepSamples = juce::jmax (2.0, stepBeats * spq * currentSR);
            float stepPhase = gatePlayhead.load (std::memory_order_relaxed);
            const float phaseInc = (float) (1.0 / stepSamples);
            // Shape envelope spans ~70% of the step (rise+fall), so the step
            // still holds its level for a musical plateau instead of sawing
            // the whole step.
            const float envSpan = 0.70f;

            for (int i = 0; i < numSamples; ++i)
            {
                if (boundary >= 0.0 && (double) i >= boundary)
                {
                    boundary += stepSamples;   // long blocks cross several steps
                    s16 = (s16 + 1) % 16;
                    stepPhase = 0.0f;
                }
                stepPhase = juce::jmin (1.0f, stepPhase + phaseInc);

                // Step level (hard gate value for this step).
                const float level = on[s16] != 0 ? 1.0f : 1.0f - depth;
                float g = level;

                if (shape == 1)          // SMOOTH: half-cosine rise/fall
                {
                    const float span = envSpan * 0.5f;
                    float t;
                    if (stepPhase < span)              t = 0.5f - 0.5f * std::cos (stepPhase / span * juce::MathConstants<float>::pi);
                    else if (stepPhase > 1.0f - span)  t = 0.5f + 0.5f * std::cos ((stepPhase - (1.0f - span)) / span * juce::MathConstants<float>::pi);
                    else                               t = 1.0f;
                    g = level * t;
                }
                else if (shape == 2)     // SAW: instant in, linear fall to the
                {                        // next boundary (classic sidechain-feel gate)
                    g = level * (1.0f - stepPhase * 0.85f);
                }
                else if (shape == 3)     // TRIANGLE: sine rise, sine fall
                {
                    const float span = envSpan * 0.5f;
                    float t;
                    if (stepPhase < span)              t = std::sin (stepPhase / span * juce::MathConstants<float>::halfPi);
                    else if (stepPhase > 1.0f - span)  t = std::sin ((1.0f - stepPhase) / span * juce::MathConstants<float>::halfPi);
                    else                               t = 1.0f;
                    g = level * t;
                }
                else                     // SQUARE: hard gate with 1 ms anti-click slew
                {
                    const float target = level;
                    const float rt = juce::jmin (1.0f, 1.0f / antiClick);
                    gateSmooth += (target - gateSmooth) * rt;
                    g = gateSmooth;
                }
                gateSmooth = g;          // shapes carry state for the next block too

                gateStep.store (s16, std::memory_order_relaxed);
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    buffer.getWritePointer (ch)[i] *= g;
            }
        }
        else
        {
            gatePlayhead.store (-1.0f, std::memory_order_relaxed);
            gateStep.store (-1, std::memory_order_relaxed);
        }
    }

    // ---- sidechain pump: host-synced volume dip (kick-follow feel) --------
    // Deepest duck right on each beat boundary, exponential recovery until the
    // next one; OFF unless sync > 0 and depth > 0.
    {
        const int pSync = (int) goa::ld (apvts.getRawParameterValue (param::pumpSync));
        // Depth is a matrix destination too (mdPumpDepth): an envelope or LFO
        // can duck the whole mix, which is how the PUMPED factory patches move.
        const float pDepth = juce::jlimit (0.0f, 1.0f,
            goa::ld (apvts.getRawParameterValue (param::pumpDepth))
            + synth.mod.globalFx.pumpDepth.load (std::memory_order_relaxed));
        if (playing && pSync > 0 && pDepth > 0.001f)
        {
            static constexpr double beatsPer[] =
                { 1.0, 0.5, 0.5 * (2.0 / 3.0), 0.25, 0.25 * (2.0 / 3.0) };  // 1/4..1/16T
            const double stepBeats = beatsPer[juce::jlimit (0, 4, pSync - 1)];
            pumpClock.advance (ppq, 1.0, stepBeats, bpm, numSamples, currentSR,
                               &pumpPlayhead);
            // frac through the current step at block start (advance publishes it).
            double phase = juce::jlimit (0.0, 0.999,
                (double) pumpPlayhead.load (std::memory_order_relaxed));
            const double spq = bpm > 0.5 ? 60.0 / bpm : 0.5;
            const double inc = 1.0 / juce::jmax (2.0, stepBeats * spq * currentSR);
            for (int i = 0; i < numSamples; ++i)
            {
                phase += inc;
                if (phase >= 1.0)
                    phase -= 1.0;
                const float g = goa::pumpGain (phase, pDepth);
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    buffer.getWritePointer (ch)[i] *= g;
            }
        }
        else
        {
            pumpPlayhead.store (-1.0f, std::memory_order_relaxed);
        }
    }

    juce::dsp::AudioBlock<float> block (buffer);
    juce::dsp::ProcessContextReplacing<float> ctx (block);

    if (chorusOn)
    {
        chorus.setRate (goa::ld (p.chorusRate));
        chorus.setDepth (goa::ld (p.chorusDepth));
        chorus.setCentreDelay (18.0f);
        chorus.setFeedback (0.15f);
        chorus.setMix (goa::ld (p.chorusMix));
        chorus.process (ctx);
    }

    // Mod matrix global-FX destinations: voices published their summed
    // amounts into mod.globalFx (largest magnitude wins across voices), so
    // one LFO can sweep the shared delay/reverb/phaser from the matrix.
    if (phaserOn)
    {
        const float modPhMix = juce::jlimit (-0.5f, 0.5f,
            synth.mod.globalFx.phMix.load (std::memory_order_relaxed));
        phaser.setRate (goa::ld (p.phRate));
        phaser.setDepth (goa::ld (p.phDepth));
        phaser.setMix (juce::jlimit (0.0f, 1.0f, goa::ld (p.phMix) + modPhMix));
        phaser.process (ctx);
    }

    // OTT multiband squeeze sits after the phaser, before the delay/reverb.
    // Its depth is also a matrix destination (mdOttDepth), so an LFO or macro
    // can drive the squeeze amount.
    if (ottOn)
        ott.process (buffer,
                 juce::jlimit (0.0f, 1.0f,
                     goa::ld (apvts.getRawParameterValue (param::ottDepth))
                     + synth.mod.globalFx.ottDepth.load (std::memory_order_relaxed)),
                 goa::ld (apvts.getRawParameterValue (param::ottLow)),
                 goa::ld (apvts.getRawParameterValue (param::ottMid)),
                 goa::ld (apvts.getRawParameterValue (param::ottHigh)),
                 goa::ld (apvts.getRawParameterValue (param::ottOut)));

    if (delayOn)
    {
        // Matrix destinations scale delay length (a * 2^oct), feedback and
        // mix around the knob values; everything clamped to legal ranges.
        const float modDt = synth.mod.globalFx.delayTime.load (std::memory_order_relaxed);
        const float modDm = synth.mod.globalFx.delayMix.load (std::memory_order_relaxed);
        const float modDf = synth.mod.globalFx.delayFb.load (std::memory_order_relaxed);
        const float mix = juce::jlimit (0.0f, 1.0f, goa::ld (p.delayMix) + modDm);
        const float fb = juce::jlimit (0.0f, 0.95f, goa::ld (p.delayFb) + modDf);
        // Feedback lowpass (one-pole at ~5 kHz): each repeat loses the
        // top octave, like analog BBD delays — stops harsh fizz buildup
        // at high feedback.
        const float g = 1.0f - (float) std::exp (-2.0 * juce::MathConstants<double>::pi * 5000.0 / currentSR);
        // The base delay is bounded, but modulation can multiply it by four.
        // Bound AFTER modulation too: out-of-range reads wrap/corrupt the tap.
        const float delaySamples = juce::jlimit (8.0f, (float) juce::jmax (16, maxDelaySamples - 2),
            computeDelaySamples() * std::exp2 (modDt * 2.0f));
        delayTimeSmoothed.setTargetValue (delaySamples);
        float* left = buffer.getWritePointer (0);
        float* right = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : left;
        for (int i = 0; i < numSamples; ++i)
        {
            const float t = delayTimeSmoothed.getNextValue();
            delayL.setDelay (t);
            delayR.setDelay (t);
            const float dl = delayL.popSample (0);
            const float dr = delayR.popSample (0);
            fbL += (dr - fbL) * g;   // damp the feedback path, not the wet tap
            fbR += (dl - fbR) * g;
            delayL.pushSample (0, left[i] + fbL * fb);
            delayR.pushSample (0, right[i] + fbR * fb);
            left[i] += dr * mix * duckDip;
            right[i] += dl * mix * duckDip;
        }
    }

    if (reverbOn)
    {
        juce::dsp::Reverb::Parameters rp;
        const float modRs = synth.mod.globalFx.revSize.load (std::memory_order_relaxed);
        const float modRm = synth.mod.globalFx.revMix.load (std::memory_order_relaxed);
        rp.roomSize = juce::jlimit (0.0f, 1.0f, goa::ld (p.revSize) + modRs);
        rp.damping = goa::ld (p.revDamp);
        rp.wetLevel = juce::jlimit (0.0f, 1.0f, goa::ld (p.revMix) + modRm);
        rp.dryLevel = juce::jlimit (0.0f, 1.0f, 1.0f - (goa::ld (p.revMix) + modRm));
        rp.width = 0.9f;
        rp.freezeMode = 0.0f;
        rp.wetLevel *= duckDip;     // FX duck: reverb tail ducks with the delay

        reverb.setParameters (rp);
        reverb.process (ctx);
    }

    // ---- shimmer ------------------------------------------------------------
    // An octave-up copy of the reverb tail, blended back in by SHIM. A dual-
    // tap crossfade pitch shifter over a 125 ms ring of the post-reverb mix:
    // two read taps chase the write head at 2x speed, half a window apart,
    // each enveloped by a complementary raised cosine so the sum is unity and
    // neither tap's wrap-around click is ever audible. Silent unless
    // revMix > 0 and SHIM > 0.
    if (reverbOn)
    {
        const float shim = goa::ld (apvts.getRawParameterValue (param::revShimmer));
        const float revWet = goa::ld (apvts.getRawParameterValue (param::revMix));
        if (shim > 0.001f && revWet > 0.001f)
        {
            const int ring = shRing.getNumSamples();
            const int win = ring / 2;                 // crossfade window length
            const int baseAge = juce::jmin (512, ring / 4);
            const float w = 0.35f * shim;             // sparkle behind the tail

            float* outL = buffer.getWritePointer (0);
            float* outR = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : outL;
            for (int i = 0; i < numSamples; ++i)
            {
                for (int ch = 0; ch < 2; ++ch)
                    shRing.setSample (ch, shW, (ch == 0 ? outL : outR)[i]);

                // Tap phases drift forward (rate 2 vs write 1) and wrap every
                // `win` samples; the cos envelopes hit zero at each wrap.
                const double p1 = shPhase;
                const double p2 = std::fmod (shPhase + win / 2, (double) win);
                const float g1 = 0.5f - 0.5f * (float) std::cos (juce::MathConstants<double>::twoPi * p1 / (double) win);
                const float g2 = 0.5f - 0.5f * (float) std::cos (juce::MathConstants<double>::twoPi * p2 / (double) win);

                const int writePos = shW;
                auto tap = [ring, win, baseAge, writePos, &shRing = shRing] (int ch, double phase)
                {
                    const double age = baseAge + ((double) win - phase);
                    const double pos = std::fmod ((double) writePos - age + (double) ring * 2.0,
                                                  (double) ring);
                    const int i0 = (int) pos;
                    const float fr = (float) (pos - i0);
                    const int i1 = (i0 + 1) % ring;
                    return shRing.getSample (ch, i0) * (1.0f - fr)
                         + shRing.getSample (ch, i1) * fr;
                };

                const float shimmer = tap (0, p1) * g1 + tap (0, p2) * g2;
                const float shimmerR = tap (1, p1) * g1 + tap (1, p2) * g2;
                outL[i] += shimmer * w;
                if (outR != outL)
                    outR[i] += shimmerR * w;

                shPhase += 1.0;
                if (shPhase >= (double) win)
                    shPhase -= (double) win;
                shW = (shW + 1) % ring;
            }
        }
    }

    masterGain.setGainDecibels (goa::ld (p.masterGain));
    masterGain.process (ctx);

    // Master EQ sits after the gain stage and before the limiter, so the EQ
    // shapes the signal the limiter then catches (rather than the limiter
    // squashing a curve the EQ would otherwise re-shape afterwards).
    eq.process (buffer,
                goa::ld (apvts.getRawParameterValue (param::eqLow)),
                goa::ld (apvts.getRawParameterValue (param::eqMid)),
                goa::ld (apvts.getRawParameterValue (param::eqMidFreq)),
                goa::ld (apvts.getRawParameterValue (param::eqHigh)));

    // Master limiter (goa::MasterLimiter): the replaced juce limiter ended
    // in a ±1.0 hard clipper that squared off hot peaks — the audible
    // "clipping". The new stage rides those down to its -0.5 dB ceiling
    // and soft-clips whatever a single sample slips past the envelope.
    limiter.process (buffer, numSamples);

    // Per-channel true peaks for the header meter's L/R bars, plus the
    // smoothed mono follower for the UI backdrop pulse.
    {
        float peakL = 0.0f, peakR = 0.0f, peak = 0.0f;
        const int chans = buffer.getNumChannels();
        const float* xl = buffer.getReadPointer (0);
        const float* xr = chans > 1 ? buffer.getReadPointer (1) : nullptr;
        for (int i = 0; i < numSamples; ++i)
        {
            const float al = std::abs (xl[i]);
            peakL = juce::jmax (peakL, al);
            float ar = al;
            if (xr != nullptr)
                ar = std::abs (xr[i]);
            peakR = juce::jmax (peakR, ar);
            peak = juce::jmax (peak, juce::jmax (al, ar));
        }
        uiPeakL.store (juce::jlimit (0.0f, 1.0f, peakL), std::memory_order_relaxed);
        uiPeakR.store (juce::jlimit (0.0f, 1.0f, peakR), std::memory_order_relaxed);

        const float cur = uiLevel.load (std::memory_order_relaxed);
        const float target = juce::jlimit (0.0f, 1.0f, peak);
        const float a = target > cur ? 0.35f : 0.045f;   // fast attack, slow release
        uiLevel.store (cur + a * (target - cur), std::memory_order_relaxed);
    }
}

juce::AudioProcessorEditor* GoaSynthAudioProcessor::createEditor()
{
    return new GoaSynthAudioProcessorEditor (*this);
}

//==============================================================================
// Host program list.
//
// Before this existed, getNumPrograms() returned a hardcoded 1 and every name
// was "Default": a DAW could not see a single one of the factory patches, so
// the entire bank was reachable only from the plugin's own browser. Program 0
// is the Init Patch (all parameter defaults), 1..N map onto getPresets().
int GoaSynthAudioProcessor::getNumPrograms()
{
    return (int) getPresets().size() + 1;   // +1 for the Init Patch at index 0
}

int GoaSynthAudioProcessor::getCurrentProgram()
{
    return currentProgram.load (std::memory_order_relaxed);
}

const juce::String GoaSynthAudioProcessor::getProgramName (int index)
{
    if (index <= 0)
        return "Init Patch";

    const auto& ps = getPresets();
    const int i = index - 1;
    return juce::isPositiveAndBelow (i, (int) ps.size())
               ? juce::String (ps[(size_t) i].name)
               : juce::String();
}

void GoaSynthAudioProcessor::changeProgramName (int, const juce::String&)
{
    // The factory bank is compiled in, so program names are read-only.
}

void GoaSynthAudioProcessor::setCurrentProgram (int index)
{
    const int idx = juce::jlimit (0, juce::jmax (0, getNumPrograms() - 1), index);
    currentProgram.store (idx, std::memory_order_relaxed);
    pendingProgram.store (idx, std::memory_order_release);
    programLoader.triggerAsyncUpdate();
}

void GoaSynthAudioProcessor::applyPendingProgram()
{
    const int idx = pendingProgram.exchange (-1, std::memory_order_acq_rel);
    if (idx < 0)
        return;

    // Reset to defaults first, then apply the patch: identical to the editor's
    // applyPreset(), so a host program change and a browser click land on the
    // same sound (a patch only lists the parameters it cares about, so without
    // the reset the leftovers of the previous patch would survive).
    for (auto* par : getParameters())
        par->setValueNotifyingHost (par->getDefaultValue());

    const auto& ps = getPresets();
    const int i = idx - 1;
    if (juce::isPositiveAndBelow (i, (int) ps.size()))
        for (const auto& [id, v] : ps[(size_t) i].values)
            if (auto* par = apvts.getParameter (id))
                par->setValueNotifyingHost (par->convertTo0to1 (v));

    updateHostDisplay();   // tell the host the program (and its name) changed
}

void GoaSynthAudioProcessor::uiNoteOn (int note, float velocity)
{
    const juce::ScopedLock sl (uiMidiLock);
    uiMidi.addEvent (juce::MidiMessage::noteOn (1, note, velocity), 0);
    uiHeldNotes.removeFirstMatchingValue (note);   // re-press without release
    uiHeldNotes.add (note);
}

void GoaSynthAudioProcessor::uiNoteOff (int note)
{
    const juce::ScopedLock sl (uiMidiLock);
    uiMidi.addEvent (juce::MidiMessage::noteOff (1, note), 0);
    uiHeldNotes.removeFirstMatchingValue (note);
}

int GoaSynthAudioProcessor::uiHeldCount() const
{
    const juce::ScopedLock sl (uiMidiLock);
    return uiHeldNotes.size();
}

void GoaSynthAudioProcessor::releaseAllUiNotes()
{
    juce::Array<int> toRelease;
    {
        const juce::ScopedLock sl (uiMidiLock);
        toRelease.swapWith (uiHeldNotes);
    }

    // Deliver the note-offs from the audio thread (next processed block): the
    // synth lives there, and note-offs injected into the stream release the
    // voices through their natural amp envelope — unlike panic(), a hard cut.
    if (! toRelease.isEmpty())
    {
        const juce::ScopedLock sl (uiMidiLock);
        uiRescueNotes.addArray (toRelease);
        uiRescuePending.store (true, std::memory_order_release);
    }
}

void GoaSynthAudioProcessor::panic()
{
    {
        const juce::ScopedLock sl (uiMidiLock);
        uiMidi.clear();
        uiHeldNotes.clearQuick();       // nothing left awaiting a note-off
        uiRescueNotes.clearQuick();
        uiRescuePending.store (false, std::memory_order_release);
    }
    synth.allNotesOff (1, false);       // hard cut — no release tail
    // FX tails (delay feedback loop, reverb) keep ringing for seconds after
    // every voice is gone, which reads as "it never stops". Reset them on the
    // audio thread — resetting here would race with processBlock.
    fxResetPending.store (true, std::memory_order_release);
}

std::unique_ptr<juce::XmlElement> GoaSynthAudioProcessor::stateToXml()
{
    auto xml = apvts.copyState().createXml();
    if (xml == nullptr)
        return nullptr;

    // Persist the drawn user waves (all frames) alongside the parameter state.
    for (int idx = 0; idx < 2; ++idx)
    {
        if (auto* w = wavetable (idx))
        {
            for (int f = 0; f < goa::UserWave::numFrames; ++f)
            {
                float shape[goa::UserWave::size];
                w->getFrame (f, shape, goa::UserWave::size);

                bool allZero = true;
                for (int i = 0; i < goa::UserWave::size; ++i)
                    if (std::abs (shape[i]) > 1.0e-6f) { allZero = false; break; }
                if (allZero)
                    continue;                          // don't bloat state with empty frames

                auto waveXml = std::make_unique<juce::XmlElement> ("userWave");
                waveXml->setAttribute ("osc", idx);
                waveXml->setAttribute ("frame", f);
                juce::String values;
                for (int i = 0; i < goa::UserWave::size; ++i)
                    values << shape[i] << ',';
                waveXml->setAttribute ("values", values);
                xml->addChildElement (waveXml.release());
            }
        }
    }
    return xml;
}

void GoaSynthAudioProcessor::applyStateXml (const juce::XmlElement& xml)
{
    if (! xml.hasTagName (apvts.state.getType()))
        return;

    // Restore user waves before the parameter state (wave-mode "User"
    // relies on the shape being present once the state lands).
    // beginEdit() first so frames absent from the XML keep their content.
    synth.userA.beginEdit();
    synth.userB.beginEdit();

    // An oscillator the XML carries waves for starts flat: empty frames are not
    // saved, and must not keep the previous preset's shapes.
    for (auto* waveXml : xml.getChildWithTagNameIterator ("userWave"))
        if (auto* w = wavetable (juce::jlimit (0, 1, waveXml->getIntAttribute ("osc", 0))))
            for (int f = 0; f < goa::UserWave::numFrames; ++f)
                w->clearEditFrame (f);

    for (auto* waveXml : xml.getChildWithTagNameIterator ("userWave"))
    {
        const int osc = waveXml->getIntAttribute ("osc", 0);
        const int frame = waveXml->getIntAttribute ("frame", 0);
        const juce::StringArray toks = juce::StringArray::fromTokens (
            waveXml->getStringAttribute ("values"), ",", "");
        if (auto* w = wavetable (juce::jlimit (0, 1, osc)))
        {
            float shape[goa::UserWave::size] {};
            const int n = juce::jmin (goa::UserWave::size, toks.size());
            for (int i = 0; i < n; ++i)
                shape[i] = toks[i].getFloatValue();
            w->setFrame (frame, shape, goa::UserWave::size);
        }
    }
    commitWaves();
    auto state = juce::ValueTree::fromXml (xml);
    // Older presets/projects have no power parameters. Explicit ON defaults
    // prevent a previously bypassed module from leaking into that old patch.
    for (const auto* id : param::modulePowerIds)
        if (! state.getChildWithProperty ("id", id).isValid())
        {
            juce::ValueTree power ("PARAM");
            power.setProperty ("id", id, nullptr);
            power.setProperty ("value", 1.0f, nullptr);
            state.addChild (power, -1, nullptr);
        }

    // Master quality became a 3-way choice (OFF / 2X / 4X) in 1.7 and needs no
    // migration here: the tree stores each parameter's RAW value, so a file
    // written when masterHQ was an on/off switch (raw 0.0 / 1.0) still lands on
    // OFF / 2X. Anything that read that value as a normalised proportion would
    // turn every old "on" into 4X - twice the voice CPU the patch was saved
    // with - so this is worth knowing before "fixing" it.
    apvts.replaceState (state);
}

void GoaSynthAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = stateToXml())
    {
        // Skin choice rides along with the session state (not in presets).
        xml->setAttribute ("uiTheme", (int) goaui::activeTheme);
        // The tuning too (empty = 12-TET), so the song reopens in tune.
        xml->setAttribute ("scl", scalaText);
        copyXmlToBinary (*xml, destData);
    }
}

void GoaSynthAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        goaui::themeForNextEditor = goaui::themeFromIndex (
            xml->getIntAttribute ("uiTheme", (int) goaui::themeUv));

        applyStateXml (*xml);

        // Projects saved before this attribute keep the machine-wide tuning.
        if (xml->hasAttribute ("scl"))
        {
            const auto text = xml->getStringAttribute ("scl");
            if (text.isNotEmpty() && synth.scala.loadFromText (text))
                scalaText = text;
            else
            {
                synth.scala.clear();
                scalaText.clear();
            }
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new GoaSynthAudioProcessor();
}
