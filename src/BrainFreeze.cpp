// Brain Freeze - an MPC insert effect by ECHOSCAPE
//
// Infinite-sustain texturizer: freezes a voice or instrument into an evolving pad.
//
// Signal flow:
//   input -> spectral freeze (2048-pt FFT, 4 buffers captured a Gap apart; Auto re-captures
//            continuously, Hold captures while the Hold switch is on)
//         -> rotation through the buffers (Immediate / Morph / Linear) with scattering phases
//         -> spectral colour: Crystal (sharpen peaks), Robot (harmonic comb at Robot Note),
//            Shift (frequency shift), Filter (LP4 LP2 BP4 BP2 HP4 HP2 N4 N2 N2X Peak)
//         -> level LFO -> chopper -> phaser -> space (reverb or synced delay)
//   "Freeze" is the one master knob: how much frozen sound replaces the dry signal.

#include "mpc_plugin.h"
#include "FreezeEngine.h"

#include <vector>

namespace {

enum P
{
    kOutput = 0, kFreeze, kTrigger, kHold, kBuffers, kGap, kRotate, kMorph, kScatter,
    kCrystal, kRobot, kRobotNote, kShift, kFilter, kCutoff, kReso,
    kPhaser, kChopRate, kChop, kSpaceType, kSpace,
    kLfoRate, kLfoShape, kLfoLevel, kLfoCutoff, kWidth,
    kNumParams
};

} // namespace

class BrainFreeze : public mpc::Plugin
{
public:
    BrainFreeze() : mpc::Plugin (makeInfo())
    {
        addParam (mpc::floatParam ("output", "Output", -24.0f, 12.0f, 0.0f, "dB", 1));
        addParam (mpc::floatParam ("freeze", "Freeze", 0.0f, 100.0f, 70.0f, "%", 0));
        addParam (mpc::choiceParam ("trigger", "Trigger", { "Auto", "Hold" }, 0));
        addParam (mpc::boolParam ("hold", "Hold", false));
        addParam (mpc::intParam ("buffers", "Buffers", 1, 4, 2));
        addParam (mpc::choiceParam ("gap", "Gap", echo::rateNames(), 2));
        addParam (mpc::choiceParam ("rotate", "Rotate", echo::rateNames(), 1));
        addParam (mpc::choiceParam ("morph", "Morph", { "Immediate", "Morph", "Linear" }, 1));
        addParam (mpc::floatParam ("scatter", "Scatter", 0.0f, 100.0f, 30.0f, "%", 0));
        addParam (mpc::floatParam ("crystal", "Crystal", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam (mpc::floatParam ("robot", "Robot", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam (mpc::intParam ("robot_note", "Robot Note", 24, 84, 45));
        addParam (mpc::floatParam ("shift", "Shift", -1000.0f, 1000.0f, 0.0f, "Hz", 0));
        addParam (mpc::choiceParam ("filter", "Filter", bf::filterNames(), 0));
        addParam (mpc::logParam ("cutoff", "Cutoff", 40.0f, 18000.0f, 3000.0f, "Hz", 0));
        addParam (mpc::floatParam ("reso", "Reso", 0.0f, 100.0f, 20.0f, "%", 0));
        addParam (mpc::floatParam ("phaser", "Phaser", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam (mpc::choiceParam ("chop_rate", "Chop Rate", echo::rateNames(), 6));
        addParam (mpc::floatParam ("chop", "Chop", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam (mpc::choiceParam ("space_type", "Space Type", { "Reverb", "Delay" }, 0));
        addParam (mpc::floatParam ("space", "Space", 0.0f, 100.0f, 20.0f, "%", 0));
        addParam (mpc::choiceParam ("lfo_rate", "LFO Rate", echo::rateNames(), 3));
        addParam (mpc::choiceParam ("lfo_shape", "LFO Shape", echo::lfoShapeNames(), 0));
        addParam (mpc::floatParam ("lfo_level", "LFO>Level", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam (mpc::floatParam ("lfo_cutoff", "LFO>Cutoff", -100.0f, 100.0f, 0.0f, "%", 0));
        addParam (mpc::floatParam ("width", "Width", 0.0f, 100.0f, 80.0f, "%", 0));

        //                       out frz trg hold buf gap rot mrp sct cry rob note shift flt cutoff reso pha chR chop spT spc lR lS lLv lCut width
        addProgram ("Endless Pad",  { 0, 70, 0, 0, 2, 2, 1, 1, 30,  0,  0, 45,    0, 0, 3000, 20,  0, 6,  0, 0, 30, 3, 0,  0,   0, 80 });
        addProgram ("Hold & Spread",{ 0, 85, 1, 0, 4, 4, 2, 1, 40,  0,  0, 45,    0, 0, 3000, 20, 20, 6,  0, 0, 35, 3, 0,  0,   0,100 });
        addProgram ("Crystal Choir",{ 0, 80, 0, 0, 3, 2, 1, 2, 20, 70,  0, 45,    0,10, 2500, 40,  0, 6,  0, 0, 40, 2, 0, 20,  30, 90 });
        addProgram ("Robot Choir",  { 0, 80, 0, 0, 2, 3, 2, 1, 15, 20, 85, 45,    0, 2, 6000, 10,  0, 6,  0, 0, 25, 3, 1,  0,   0, 70 });
        addProgram ("Shifted Ghost",{ 0, 75, 0, 0, 2, 2, 1, 1, 50,  0,  0, 45,  300, 2, 2200, 30, 30, 6,  0, 1, 35, 2, 6, 30,  40, 90 });
        addProgram ("Chopped Ice",  { 0, 90, 0, 0, 1, 4, 2, 0, 20, 30,  0, 45,    0, 6,  400, 20,  0, 6, 80, 1, 25, 5, 4,  0,   0, 60 });
        addProgram ("Glacier",      { 0, 75, 0, 0, 4, 3, 0, 2, 60, 10,  0, 45,    0, 1, 5000, 10, 40, 6,  0, 0, 60, 1, 6, 40, -30,100 });
    }

    void prepare (double sampleRate, int maxBlockSize) override
    {
        sr = sampleRate;
        engine.prepare (sr);
        frozenL.assign ((size_t) std::max (512, maxBlockSize), 0.0f);
        frozenR.assign ((size_t) std::max (512, maxBlockSize), 0.0f);
        phaser.prepare (sr);
        reverb.prepare (sr);
        delay.prepare (sr);
        presence.init (sr, 30.0, 0.0f);
        amount.init (sr, 30.0, get (kFreeze) * 0.01f);
        outGain.init (sr, 20.0, echo::dbToGain (get (kOutput)));
        chopSm.init (sr, 3.0, 1.0f);
        levelSm.init (sr, 10.0, 1.0f);
    }

    void reset() override
    {
        engine.reset();
        phaser.reset(); reverb.clear(); delay.reset();
    }

    void process (mpc::ProcessContext& ctx) override
    {
        if (ctx.numInputs < 2 || ctx.numOutputs < 2) return;
        const int n = ctx.numFrames;
        const float* inL = ctx.inputs[0];
        const float* inR = ctx.inputs[1];
        float* outL = ctx.outputs[0];
        float* outR = ctx.outputs[1];

        const auto& t = ctx.transport;
        const double bpm = (t.valid && t.tempoValid) ? mpc::clamp (t.bpm, 20.0, 400.0) : 120.0;
        const double ppq = (t.valid && t.playing && t.ppqValid) ? t.ppqPos : freePpq;
        const double bps = bpm / 60.0 / sr;
        freePpq = ppq + n * bps;

        const float lfo = echo::lfoAt (ppq, echo::rateBeats (getInt (kLfoRate)), getInt (kLfoShape));

        bf::Settings s;
        s.trigger = getInt (kTrigger);
        s.hold = getBool (kHold);
        s.buffers = getInt (kBuffers);
        s.gapBeats = echo::rateBeats (getInt (kGap));
        s.rotateBeats = echo::rateBeats (getInt (kRotate));
        s.morphMode = getInt (kMorph);
        s.scatter = get (kScatter) * 0.01f;
        s.crystal = get (kCrystal) * 0.01f;
        s.robot = get (kRobot) * 0.01f;
        s.robotHz = (float) echo::midiToHz (getInt (kRobotNote));
        s.shiftHz = get (kShift);
        s.filter = getInt (kFilter);
        s.cutoff = (float) std::clamp (get (kCutoff) * std::pow (2.0, lfo * get (kLfoCutoff) * 0.03), 30.0, 18000.0);
        s.reso = get (kReso) * 0.01f;
        s.width = get (kWidth) * 0.01f;

        const float amt = get (kFreeze) * 0.01f;
        const bool synth = amt > 0.001f || amount.v > 0.001f;

        // frozen signal for this block
        std::fill (frozenL.begin(), frozenL.begin() + n, 0.0f);
        std::fill (frozenR.begin(), frozenR.begin() + n, 0.0f);
        engine.process (inL, inR, frozenL.data(), frozenR.data(), n, ppq, bps, s, synth);

        // post effects settings
        const float phaserAmt = get (kPhaser) * 0.01f;
        if (phaserAmt > 0.001f) phaser.set (700.0, 0.7, 0.45, 0.25, phaserAmt, 6);
        const float space = get (kSpace) * 0.01f;
        const bool useDelay = getInt (kSpaceType) == 1;
        if (space > 0.001f)
        {
            if (useDelay) delay.set (0.75 * 60.0 / bpm, 1.0 * 60.0 / bpm, 45.0, 45.0, space * 100.0, space * 100.0);
            else reverb.set (9.0, space, 0.4, 0.55, 1.0, 0.02);
        }
        const float chop = get (kChop) * 0.01f;
        const double chopBeats = echo::rateBeats (getInt (kChopRate));
        const float levelTarget = 1.0f - get (kLfoLevel) * 0.01f * (0.5f - 0.5f * lfo);
        const float presenceTarget = engine.hasFrozen() ? 1.0f : 0.0f;
        const float outTarget = echo::dbToGain (get (kOutput));

        for (int i = 0; i < n; ++i)
        {
            const float xl = inL[i], xr = inR[i];
            float fl = frozenL[(size_t) i], fr = frozenR[(size_t) i];

            // chopper: rhythmic gate on the frozen sound
            float gate = 1.0f;
            if (chop > 0.001f)
            {
                const double c = (ppq + i * bps) / chopBeats;
                gate = (c - std::floor (c)) < 0.5 ? 1.0f : 1.0f - chop;
            }
            const float g = chopSm.next (gate) * levelSm.next (levelTarget) * 1.6f; // +4 dB makeup
            fl *= g; fr *= g;
            if (phaserAmt > 0.001f) phaser.process (fl, fr);
            if (space > 0.001f) { if (useDelay) delay.process (fl, fr); else reverb.process (fl, fr); }

            const float a = amount.next (amt) * presence.next (presenceTarget);
            const float og = outGain.next (outTarget);
            outL[i] = (xl * (1.0f - a) + fl * a) * og;
            outR[i] = (xr * (1.0f - a) + fr * a) * og;
        }
    }

    bool formatValue (int index, float plain, std::string& out) override
    {
        if (index != kRobotNote) return false;
        const int m = (int) std::lround (plain);
        out = echo::noteNames()[(size_t) (m % 12)] + std::to_string (m / 12 - 1);
        return true;
    }

private:
    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo info;
        info.name = "Brain Freeze";
        info.vendor = "ECHOSCAPE";
        info.uniqueId = MPC_FOURCC ('E', 'o', 'Y', 'V');
        info.version = 1200;
        info.isInstrument = false;
        info.numInputs = 2;
        info.numOutputs = 2;
        info.tailSamples = 44100 * 4;
        return info;
    }

    double sr = 44100.0, freePpq = 0.0;
    bf::Engine engine;
    std::vector<float> frozenL, frozenR;
    echo::Phaser phaser;
    echo::Reverb reverb;
    echo::StereoDelay delay;
    echo::Smooth presence, amount, outGain, chopSm, levelSm;
};

MPC_PLUGIN_ENTRY (BrainFreeze)
