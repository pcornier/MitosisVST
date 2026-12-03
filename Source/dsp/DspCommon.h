#pragma once

#include <juce_core/juce_core.h>
#include <cmath>
#include <vector>
#include <array>
#include <algorithm>

namespace mitosis
{

constexpr double kPi = 3.14159265358979323846;
constexpr int kMaxModSlots = 16;
constexpr int kEnvSamples = 96;

inline float clampf (float v, float lo, float hi) noexcept { return v < lo ? lo : (v > hi ? hi : v); }
inline double clampd (double v, double lo, double hi) noexcept { return v < lo ? lo : (v > hi ? hi : v); }
inline float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }
inline double midiToHz (double midi) noexcept { return 440.0 * std::pow (2.0, (midi - 69.0) / 12.0); }

enum Curve { CurveLin = 0, CurveExp = 1, CurveLog = 2, CurveS = 3 };

inline float curveTransform (int kind, float u) noexcept
{
    u = clampf (u, 0.0f, 1.0f);
    switch (kind)
    {
        case CurveExp: return (1.0f - std::exp (-4.2f * u)) / (1.0f - std::exp (-4.2f));
        case CurveLog: return std::log1p (9.0f * u) / std::log (10.0f);
        case CurveS:   return u * u * (3.0f - 2.0f * u);
        default:       return u;
    }
}

//==============================================================================
// Biquad with the exact Web Audio coefficient conventions. In particular the
// lowpass/highpass Q parameter is a resonance in dB (not a linear Q), and the
// alpha term uses the Web Audio formula so the peak gain matches the dB value.
//==============================================================================
struct Biquad
{
    enum Type
    {
        Lowpass = 0, Highpass, Bandpass, Notch, Peaking, Allpass, LowShelf, HighShelf
    };

    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    double z1 = 0.0, z2 = 0.0;

    void reset() noexcept { z1 = z2 = 0.0; }

    void setCoefficients (Type type, double frequency, double q, double gainDb, double sampleRate) noexcept
    {
        const double nyquist = sampleRate * 0.5;
        const double f = clampd (frequency, 10.0, std::max (11.0, nyquist * 0.999));
        const double w0 = 2.0 * kPi * f / sampleRate;
        const double cosw = std::cos (w0);
        const double sinw = std::sin (w0);

        double nb0 = 1.0, nb1 = 0.0, nb2 = 0.0, na0 = 1.0, na1 = 0.0, na2 = 0.0;

        switch (type)
        {
            case Lowpass:
            case Highpass:
            {
                const double ql = std::max (1.0, std::pow (10.0, q / 20.0));
                const double inner = std::sqrt (std::max (0.0, 16.0 - 16.0 / (ql * ql)));
                const double alpha = sinw * 0.5 * std::sqrt (std::max (0.0, (4.0 - inner) * 0.5));
                if (type == Lowpass)
                {
                    nb0 = (1.0 - cosw) * 0.5; nb1 = 1.0 - cosw; nb2 = nb0;
                }
                else
                {
                    nb0 = (1.0 + cosw) * 0.5; nb1 = -(1.0 + cosw); nb2 = nb0;
                }
                na0 = 1.0 + alpha; na1 = -2.0 * cosw; na2 = 1.0 - alpha;
                break;
            }
            case Bandpass:
            case Notch:
            case Allpass:
            case Peaking:
            {
                const double qq = clampd (q, 0.0001, 1000.0);
                const double alpha = sinw / (2.0 * qq);
                if (type == Bandpass)
                {
                    nb0 = alpha; nb1 = 0.0; nb2 = -alpha;
                    na0 = 1.0 + alpha; na1 = -2.0 * cosw; na2 = 1.0 - alpha;
                }
                else if (type == Notch)
                {
                    nb0 = 1.0; nb1 = -2.0 * cosw; nb2 = 1.0;
                    na0 = 1.0 + alpha; na1 = -2.0 * cosw; na2 = 1.0 - alpha;
                }
                else if (type == Allpass)
                {
                    nb0 = 1.0 - alpha; nb1 = -2.0 * cosw; nb2 = 1.0 + alpha;
                    na0 = 1.0 + alpha; na1 = -2.0 * cosw; na2 = 1.0 - alpha;
                }
                else
                {
                    const double A = std::pow (10.0, gainDb / 40.0);
                    nb0 = 1.0 + alpha * A; nb1 = -2.0 * cosw; nb2 = 1.0 - alpha * A;
                    na0 = 1.0 + alpha / A; na1 = -2.0 * cosw; na2 = 1.0 - alpha / A;
                }
                break;
            }
            case LowShelf:
            case HighShelf:
            {
                const double A = std::pow (10.0, gainDb / 40.0);
                const double alpha = sinw * 0.5 * std::sqrt (2.0);
                const double twoSqrtAAlpha = 2.0 * std::sqrt (A) * alpha;
                if (type == LowShelf)
                {
                    nb0 = A * ((A + 1.0) - (A - 1.0) * cosw + twoSqrtAAlpha);
                    nb1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosw);
                    nb2 = A * ((A + 1.0) - (A - 1.0) * cosw - twoSqrtAAlpha);
                    na0 = (A + 1.0) + (A - 1.0) * cosw + twoSqrtAAlpha;
                    na1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosw);
                    na2 = (A + 1.0) + (A - 1.0) * cosw - twoSqrtAAlpha;
                }
                else
                {
                    nb0 = A * ((A + 1.0) + (A - 1.0) * cosw + twoSqrtAAlpha);
                    nb1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosw);
                    nb2 = A * ((A + 1.0) + (A - 1.0) * cosw - twoSqrtAAlpha);
                    na0 = (A + 1.0) - (A - 1.0) * cosw + twoSqrtAAlpha;
                    na1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosw);
                    na2 = (A + 1.0) - (A - 1.0) * cosw - twoSqrtAAlpha;
                }
                break;
            }
        }

        const double inv = 1.0 / na0;
        b0 = nb0 * inv; b1 = nb1 * inv; b2 = nb2 * inv;
        a1 = na1 * inv; a2 = na2 * inv;
    }

    float process (float x) noexcept
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return (float) y;
    }

    float magnitude (double frequency, double sampleRate) const noexcept
    {
        const double w = 2.0 * kPi * clampd (frequency, 0.0, sampleRate * 0.5) / sampleRate;
        const double c1 = std::cos (w), s1 = std::sin (w);
        const double c2 = std::cos (2.0 * w), s2 = std::sin (2.0 * w);
        const double nr = b0 + b1 * c1 + b2 * c2;
        const double ni = -(b1 * s1 + b2 * s2);
        const double dr = 1.0 + a1 * c1 + a2 * c2;
        const double di = -(a1 * s1 + a2 * s2);
        return (float) std::sqrt ((nr * nr + ni * ni) / std::max (1.0e-20, dr * dr + di * di));
    }
};

//==============================================================================
struct OnePole
{
    double z = 0.0;
    double a = 0.0;

    void setLowpass (double cutoff, double sampleRate) noexcept
    {
        a = std::exp (-2.0 * kPi * clampd (cutoff, 1.0, sampleRate * 0.49) / sampleRate);
    }
    void reset() noexcept { z = 0.0; }
    float processLowpass (float x) noexcept
    {
        z = x + a * (z - x);
        return (float) z;
    }
    float processHighpass (float x) noexcept
    {
        return x - processLowpass (x);
    }
};

//==============================================================================
struct DelayLine
{
    std::vector<float> buffer;
    int writeIndex = 0;

    void prepare (int maxSamples)
    {
        buffer.assign ((size_t) std::max (4, maxSamples), 0.0f);
        writeIndex = 0;
    }
    void clear() noexcept
    {
        std::fill (buffer.begin(), buffer.end(), 0.0f);
        writeIndex = 0;
    }
    void write (float x) noexcept
    {
        if (buffer.empty()) return;
        buffer[(size_t) writeIndex] = x;
        if (++writeIndex >= (int) buffer.size()) writeIndex = 0;
    }
    float read (float delaySamples) const noexcept
    {
        if (buffer.empty()) return 0.0f;
        const float size = (float) buffer.size();
        float d = clampf (delaySamples, 1.0f, size - 2.0f);
        float pos = (float) writeIndex - d;
        while (pos < 0.0f) pos += size;
        const int i0 = (int) pos;
        const int i1 = (i0 + 1) % (int) buffer.size();
        const float frac = pos - (float) i0;
        return buffer[(size_t) i0] + (buffer[(size_t) i1] - buffer[(size_t) i0]) * frac;
    }
};

//==============================================================================
// ADSR envelope driven by a 96-point hold curve, mirroring
// AudioParam.setValueCurveAtTime() then a release ramp.
//==============================================================================
struct Envelope
{
    std::array<float, kEnvSamples> hold {};
    float holdDuration = 0.3f;
    float sustain = 0.0f;
    float releaseTime = 0.3f;
    int releaseCurve = CurveExp;

    bool active = false;
    bool released = false;
    double holdPos = 0.0;       // seconds into hold curve
    double releasePos = 0.0;    // seconds into release
    float releaseStart = 0.0f;
    float current = 0.0f;

    void trigger() noexcept
    {
        active = true;
        released = false;
        holdPos = 0.0;
        releasePos = 0.0;
        releaseStart = 0.0f;
        current = hold[0];
    }

    void release() noexcept
    {
        if (! active || released) return;
        released = true;
        releaseStart = current;
        releasePos = 0.0;
    }

    void kill() noexcept { active = false; current = 0.0f; released = false; }

    float advance (double dt) noexcept
    {
        if (! active) return 0.0f;
        if (! released)
        {
            holdPos += dt;
            if (holdPos < (double) holdDuration)
            {
                const float u = (float) (holdPos / std::max (1.0e-6, (double) holdDuration));
                const float x = u * (kEnvSamples - 1);
                const int i0 = (int) x;
                const int i1 = std::min (kEnvSamples - 1, i0 + 1);
                const float frac = x - (float) i0;
                current = hold[(size_t) i0] + (hold[(size_t) i1] - hold[(size_t) i0]) * frac;
            }
            else
            {
                current = sustain;
            }
        }
        else
        {
            releasePos += dt;
            const float u = (float) (releasePos / std::max (1.0e-5, (double) releaseTime));
            if (u >= 1.0f)
            {
                active = false;
                current = 0.0f;
            }
            else
            {
                switch (releaseCurve)
                {
                    case CurveExp:
                        current = releaseStart * std::pow (0.0001f / std::max (1.0e-5f, releaseStart), u);
                        break;
                    case CurveLin:
                        current = releaseStart * (1.0f - u);
                        break;
                    default:
                        current = releaseStart * (1.0f - curveTransform (releaseCurve, u));
                        break;
                }
            }
        }
        return current;
    }
};

//==============================================================================
enum LfoWave { LfoSine = 0, LfoTriangle, LfoSaw, LfoSquare, LfoRandom, LfoStep };

inline float lfoShape (int wave, double phase) noexcept
{
    const double p = phase - std::floor (phase);
    switch (wave)
    {
        case LfoTriangle: return (float) ((2.0 / kPi) * std::asin (std::sin (2.0 * kPi * p)));
        case LfoSaw:      return (float) (2.0 * p - 1.0);
        case LfoSquare:   return p < 0.5 ? 1.0f : -1.0f;
        default:          return (float) std::sin (2.0 * kPi * p);
    }
}

inline float softClip (float x) noexcept
{
    const float a = std::abs (x);
    const float knee = 0.7f;
    if (a <= knee) return x;
    const float over = (a - knee) / (1.0f - knee);
    return (x < 0.0f ? -1.0f : 1.0f) * (knee + (1.0f - knee) * std::tanh (over));
}

//==============================================================================
struct SimpleCompressor
{
    double env = 0.0;
    double attackCoeff = 0.0, releaseCoeff = 0.0;
    float thresholdDb = -18.0f, ratio = 2.5f, kneeDb = 6.0f;
    float makeupGain = 1.0f;

    void prepare (double sampleRate, float attackSec, float releaseSec) noexcept
    {
        attackCoeff = std::exp (-1.0 / (std::max (0.0001, (double) attackSec) * sampleRate));
        releaseCoeff = std::exp (-1.0 / (std::max (0.001, (double) releaseSec) * sampleRate));
    }
    void reset() noexcept { env = 0.0; }

    float gainFor (float x) noexcept
    {
        const double absx = std::abs ((double) x);
        const double coeff = absx > env ? attackCoeff : releaseCoeff;
        env = absx + coeff * (env - absx);
        const double levelDb = 20.0 * std::log10 (std::max (1.0e-9, env));
        const double over = levelDb - thresholdDb;
        double gainDb = 0.0;
        if (over > 0.0)
        {
            const double knee = std::max (0.01, (double) kneeDb);
            // Soft-knee gain computer. The reduction is (1/ratio - 1) * over^2 /
            // (2 * knee) in the knee and (1/ratio - 1) * (over - knee/2) above
            // it. Written with (1 - 1/ratio) and a leading minus so the two
            // branches meet continuously: a sign flip here used to boost inside
            // the knee and jump ~(1 - 1/ratio) * knee dB at the knee boundary,
            // which clicked on every level crossing (audible as reverb crackle).
            if (over < knee)
                gainDb = -(1.0 - 1.0 / ratio) * over * over / (2.0 * knee);
            else
                gainDb = -(1.0 - 1.0 / ratio) * (over - knee * 0.5);
        }
        return (float) (std::pow (10.0, gainDb / 20.0) * makeupGain);
    }
    float process (float x) noexcept { return x * gainFor (x); }
};

} // namespace mitosis
