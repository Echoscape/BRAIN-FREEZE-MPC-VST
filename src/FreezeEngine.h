// FreezeEngine.h - spectral freeze core for ECHOSCAPE Brain Freeze. No SDK dependency.
//
// STFT: 2048-point FFT, hop 512 (4x overlap), Hann windows.
// Capture: the magnitude spectrum of the input is stored into up to 4 buffers, spaced by
// the Gap (Auto: re-captured continuously, Hold: captured when Hold turns on, then one
// buffer per Gap until all are full).
// Playback: rotates through the filled buffers (Immediate / Morph / Linear crossfades),
// shapes the spectrum (crystal, robot comb, frequency shift, 10 filter types) and
// resynthesises it with slowly scattering phases, so the sound sustains forever.
// Both output channels come out of ONE inverse FFT (left = real, right = imaginary).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include "EchoDSP.h"

namespace bf
{
constexpr int kN = 2048, kHop = 512, kBins = kN / 2 + 1, kMaxBuffers = 4;

enum Trigger { TrigAuto = 0, TrigHold };
enum FilterType { FOff = 0, FLP4, FLP2, FBP4, FBP2, FHP4, FHP2, FN4, FN2, FN2X, FPeak };

inline const std::vector<std::string>& filterNames()
{
    static const std::vector<std::string> n { "Off", "LP4", "LP2", "BP4", "BP2", "HP4", "HP2", "N4", "N2", "N2X", "Peak" };
    return n;
}

struct Settings
{
    int trigger = TrigAuto;
    bool hold = false;
    int buffers = 2;
    double gapBeats = 4.0, rotateBeats = 4.0;
    int morphMode = echo::MorphSmooth;
    float scatter = 0.3f;     // 0..1 phase randomness per hop
    float crystal = 0.0f;     // 0..1
    float robot = 0.0f;       // 0..1
    float robotHz = 110.0f;
    float shiftHz = 0.0f;
    int filter = FOff;
    float cutoff = 2000.0f, reso = 0.3f;
    float width = 1.0f;       // 0 = mono freeze, 1 = independent L/R phases
};

class Engine
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        fft.prepare (kN);
        window.resize (kN);
        for (int i = 0; i < kN; ++i) window[(size_t) i] = 0.5f - 0.5f * (float) std::cos (echo::kTwoPi * i / kN);
        in.assign (kN, 0.0f);
        accL.assign (kN, 0.0f); accR.assign (kN, 0.0f);
        re.assign (kN, 0.0f); im.assign (kN, 0.0f);
        for (auto& b : bufs) b.assign (kBins, 0.0f);
        play.assign (kBins, 0.0f); tmp.assign (kBins, 0.0f); resp.assign (kBins, 1.0f);
        phL.assign (kBins, 0.0f); phR.assign (kBins, 0.0f);
        for (int k = 0; k < kBins; ++k) { phL[(size_t) k] = echo::hash01 (k); phR[(size_t) k] = echo::hash01 (k + 5000); }
        reset();
    }

    void reset()
    {
        std::fill (in.begin(), in.end(), 0.0f);
        std::fill (accL.begin(), accL.end(), 0.0f); std::fill (accR.begin(), accR.end(), 0.0f);
        w = 0; hopCount = 0; filled = 0; writeBuf = 0;
        lastGapIndex = -1; holdWas = false; holdCaptures = 0; holdStartPpq = 0;
    }

    bool hasFrozen() const { return filled > 0; }

    // Feed one block; frozen output (no dry) is ADDED into fl/fr. ppq advances per sample.
    void process (const float* inL, const float* inR, float* fl, float* fr, int n,
                  double ppq0, double beatsPerSample, const Settings& s, bool synthesise)
    {
        for (int i = 0; i < n; ++i)
        {
            in[(size_t) w] = 0.5f * (inL[i] + inR[i]);
            fl[i] += accL[(size_t) w];
            fr[i] += accR[(size_t) w];
            accL[(size_t) w] = 0.0f; accR[(size_t) w] = 0.0f;
            w = (w + 1) & (kN - 1);
            if (++hopCount >= kHop)
            {
                hopCount = 0;
                frame (ppq0 + i * beatsPerSample, s, synthesise);
            }
        }
    }

private:
    void analyse (std::vector<float>& dest)
    {
        for (int i = 0; i < kN; ++i)
        {
            re[(size_t) i] = in[(size_t) ((w + i) & (kN - 1))] * window[(size_t) i];
            im[(size_t) i] = 0.0f;
        }
        fft.run (re.data(), im.data(), false);
        for (int k = 0; k < kBins; ++k)
            dest[(size_t) k] = std::sqrt (re[(size_t) k] * re[(size_t) k] + im[(size_t) k] * im[(size_t) k]);
    }

    void capture()
    {
        analyse (bufs[(size_t) writeBuf]);
        filled = std::min (filled + 1, kMaxBuffers);
        writeBuf = (writeBuf + 1) % kMaxBuffers;
    }

    void frame (double ppq, const Settings& s, bool synthesise)
    {
        const int nb = std::clamp (s.buffers, 1, kMaxBuffers);

        // ---- capture ----
        if (s.trigger == TrigAuto)
        {
            const long long gi = (long long) std::floor (ppq / std::max (1e-6, s.gapBeats));
            if (gi != lastGapIndex || filled == 0)
            {
                lastGapIndex = gi;
                if (writeBuf >= nb) writeBuf = 0;
                capture();
                filled = std::min (filled, nb);
            }
        }
        else
        {
            if (s.hold && ! holdWas)
            {
                filled = 0; writeBuf = 0; holdCaptures = 0; holdStartPpq = ppq;
                capture();
                holdCaptures = 1;
            }
            else if (s.hold && holdCaptures < nb && ppq - holdStartPpq >= holdCaptures * s.gapBeats)
            {
                capture();
                ++holdCaptures;
            }
            if (! s.hold) filled = 0;
            holdWas = s.hold;
        }

        if (! synthesise || filled == 0) return;

        // ---- rotate / morph between buffers ----
        const int count = std::min (filled, nb);
        const double pos = ppq / std::max (1e-6, s.rotateBeats);
        const long long ip = (long long) std::floor (pos);
        const int a = (int) (ip % count), b = (int) ((ip + 1) % count);
        const float m = count > 1 ? echo::morphWeight ((float) (pos - (double) ip), s.morphMode) : 0.0f;
        const auto& A = bufs[(size_t) a];
        const auto& B = bufs[(size_t) b];
        for (int k = 0; k < kBins; ++k) play[(size_t) k] = A[(size_t) k] + (B[(size_t) k] - A[(size_t) k]) * m;

        shapeSpectrum (s);

        // ---- resynthesis with scattering phases ----
        const float jitter = s.scatter * 0.25f;
        for (int k = 0; k < kBins; ++k)
        {
            const float adv = (float) k * ((float) kHop / (float) kN);
            float& pl = phL[(size_t) k];
            float& pr = phR[(size_t) k];
            noise = noise * 1664525u + 1013904223u;
            pl += adv + ((float) (noise >> 9) * (1.0f / 8388608.0f) - 0.5f) * jitter;
            noise = noise * 1664525u + 1013904223u;
            const float rn = ((float) (noise >> 9) * (1.0f / 8388608.0f) - 0.5f) * jitter;
            pr = s.width >= 0.999f ? pr + adv + rn : pl + (pr + adv + rn - pl) * s.width;
            pl -= std::floor (pl); pr -= std::floor (pr);

            const float mag = play[(size_t) k];
            const float lr = mag * echo::fastSin01 (pl + 0.25), li = mag * echo::fastSin01 (pl);
            const float rr = mag * echo::fastSin01 (pr + 0.25), ri = mag * echo::fastSin01 (pr);
            // Z = XL + j*XR  (for k and its mirror N-k)
            re[(size_t) k] = lr - ri; im[(size_t) k] = li + rr;
            if (k > 0 && k < kN / 2)
            {
                re[(size_t) (kN - k)] = lr + ri;   // conj(XL) + j*conj(XR)
                im[(size_t) (kN - k)] = -li + rr;
            }
        }
        re[0] = im[0] = 0.0f;                       // no DC
        re[(size_t) (kN / 2)] = im[(size_t) (kN / 2)] = 0.0f;
        fft.run (re.data(), im.data(), true);

        const float scale = 1.0f / ((float) kN * 1.5f); // IFFT 1/N, Hann^2 at 4x overlap sums to 1.5
        for (int i = 0; i < kN; ++i)
        {
            const size_t idx = (size_t) ((w + i) & (kN - 1));
            const float wv = window[(size_t) i] * scale;
            accL[idx] += re[(size_t) i] * wv;
            accR[idx] += im[(size_t) i] * wv;
        }
    }

    void shapeSpectrum (const Settings& s)
    {
        const float binHz = (float) (sr / kN);

        if (s.crystal > 0.001f)
        {
            // sharpen: emphasise peaks, keep the overall energy
            const float p = 1.0f + 2.5f * s.crystal;
            double eIn = 0, eOut = 0;
            float peak = 1e-9f;
            for (float v : play) peak = std::max (peak, v);
            for (int k = 0; k < kBins; ++k)
            {
                const float v = play[(size_t) k];
                const float y = peak * std::pow (v / peak, p);
                eIn += (double) v * v; eOut += (double) y * y;
                play[(size_t) k] = y;
            }
            const float g = eOut > 1e-20 ? (float) std::sqrt (eIn / eOut) : 1.0f;
            for (auto& v : play) v *= g;
        }

        if (s.robot > 0.001f)
        {
            const float f0 = std::max (20.0f, s.robotHz);
            for (int k = 1; k < kBins; ++k)
            {
                const float c = 0.5f + 0.5f * echo::fastSin01 ((double) (k * binHz / f0) + 0.25);
                const float mask = c * c * c * c * 2.0f;
                play[(size_t) k] *= (1.0f - s.robot) + s.robot * mask;
            }
        }

        if (std::fabs (s.shiftHz) > 0.5f)
        {
            const float sh = s.shiftHz / binHz;
            for (int k = 0; k < kBins; ++k)
            {
                const float src = (float) k - sh;
                const int i0 = (int) std::floor (src);
                const float t = src - (float) i0;
                const float v0 = (i0 >= 0 && i0 < kBins) ? play[(size_t) i0] : 0.0f;
                const float v1 = (i0 + 1 >= 0 && i0 + 1 < kBins) ? play[(size_t) (i0 + 1)] : 0.0f;
                tmp[(size_t) k] = v0 + (v1 - v0) * t;
            }
            std::swap (play, tmp);
        }

        if (s.filter != FOff)
        {
            const float q = 0.5f + s.reso * 9.5f, fc = std::max (20.0f, s.cutoff);
            for (int k = 0; k < kBins; ++k)
            {
                const float r = (k * binHz) / fc, r2 = r * r;
                const float den = (1.0f - r2) * (1.0f - r2) + (r / q) * (r / q);
                float h2;
                switch (s.filter)
                {
                    case FLP4: case FLP2: h2 = 1.0f / den; break;
                    case FHP4: case FHP2: h2 = r2 * r2 / den; break;
                    case FBP4: case FBP2: h2 = (r / q) * (r / q) / den; break;
                    case FN4: case FN2:   h2 = (1.0f - r2) * (1.0f - r2) / den; break;
                    case FN2X:
                    {
                        const float r_ = r * 0.5f, r_2 = r_ * r_;
                        const float den2 = (1.0f - r_2) * (1.0f - r_2) + (r_ / q) * (r_ / q);
                        h2 = (1.0f - r2) * (1.0f - r2) / den * (1.0f - r_2) * (1.0f - r_2) / den2;
                        break;
                    }
                    default: h2 = 1.0f + 3.0f * (r / q) * (r / q) / den; break; // Peak (+12 dB)
                }
                float h = std::sqrt (std::max (0.0f, h2));
                if (s.filter == FLP4 || s.filter == FHP4 || s.filter == FBP4 || s.filter == FN4) h *= h; // 4-pole = squared
                play[(size_t) k] *= std::min (h, 8.0f);
            }
        }
    }

    double sr = 44100;
    echo::FFT fft;
    std::vector<float> window, in, accL, accR, re, im, play, tmp, resp, phL, phR;
    std::array<std::vector<float>, kMaxBuffers> bufs;
    int w = 0, hopCount = 0, filled = 0, writeBuf = 0, holdCaptures = 0;
    long long lastGapIndex = -1;
    bool holdWas = false;
    double holdStartPpq = 0;
    uint32_t noise = 0x9E3779B9u;
};
} // namespace bf
