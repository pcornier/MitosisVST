#pragma once

#include "DspCommon.h"
#include <juce_core/juce_core.h>
#include <memory>
#include <string>
#include <unordered_map>

namespace mitosis
{

struct Wavetable
{
    std::string name;
    int frameSize = 2048;
    int frameCount = 32;
    std::vector<float> data;   // frameCount * frameSize, normalised -1..1

    const float* frame (int index) const noexcept
    {
        index = std::max (0, std::min (frameCount - 1, index));
        return data.data() + (size_t) index * (size_t) frameSize;
    }

    float sample (const float* f, float phase) const noexcept
    {
        const float x = phase * (float) frameSize;
        int i0 = (int) x;
        i0 = ((i0 % frameSize) + frameSize) % frameSize;
        const int i1 = (i0 + 1) % frameSize;
        const float frac = x - std::floor (x);
        return f[i0] + (f[i1] - f[i0]) * frac;
    }
};

class WavetableBank
{
public:
    WavetableBank()
    {
        buildInit();
    }

    void loadFactory (const void* data, size_t size)
    {
        const auto* bytes = (const unsigned char*) data;
        if (size < 12 || std::memcmp (bytes, "MITOWT01", 8) != 0)
            return;

        auto readU32 = [&] (size_t& p) -> unsigned {
            if (p + 4 > size) return 0;
            unsigned v = (unsigned) bytes[p] | ((unsigned) bytes[p + 1] << 8)
                       | ((unsigned) bytes[p + 2] << 16) | ((unsigned) bytes[p + 3] << 24);
            p += 4;
            return v;
        };

        size_t p = 8;
        const unsigned count = readU32 (p);
        for (unsigned t = 0; t < count && p < size; ++t)
        {
            const unsigned nameLen = readU32 (p);
            if (p + nameLen > size) break;
            std::string name ((const char*) bytes + p, nameLen);
            p += nameLen;
            const unsigned frameSize = readU32 (p);
            const unsigned frameCount = readU32 (p);
            const size_t samples = (size_t) frameSize * (size_t) frameCount;
            if (frameSize < 2 || frameCount < 1 || p + samples * 4 > size) break;
            auto wt = std::make_shared<Wavetable>();
            wt->name = name;
            wt->frameSize = (int) frameSize;
            wt->frameCount = (int) frameCount;
            wt->data.resize (samples);
            std::memcpy (wt->data.data(), bytes + p, samples * 4);
            p += samples * 4;
            tableEntries[name] = wt;
        }
    }

    std::shared_ptr<const Wavetable> get (const std::string& name) const
    {
        const juce::ScopedReadLock lock (mutex);
        auto it = tableEntries.find (name);
        if (it != tableEntries.end()) return it->second;
        return initTable;
    }

    std::shared_ptr<const Wavetable> getDefault() const { return initTable; }

    void addOrReplace (std::shared_ptr<Wavetable> table)
    {
        if (! table || table->data.empty()) return;
        const juce::ScopedWriteLock lock (mutex);
        tableEntries[table->name] = std::move (table);
    }

private:
    void buildInit()
    {
        auto wt = std::make_shared<Wavetable>();
        wt->name = "INIT SINE/SAW/SQR";
        wt->frameSize = 2048;
        wt->frameCount = 32;
        wt->data.resize ((size_t) wt->frameSize * wt->frameCount);
        const int maxH = 24;
        for (int f = 0; f < wt->frameCount; ++f)
        {
            const float t = (float) f / (float) (wt->frameCount - 1);
            float* out = wt->data.data() + (size_t) f * wt->frameSize;
            float peak = 0.0f;
            for (int i = 0; i < wt->frameSize; ++i)
            {
                const float ph = (float) i / (float) wt->frameSize;
                float s = 0.0f;
                for (int h = 1; h <= maxH; ++h)
                {
                    float amp;
                    if (t <= 0.5f)
                    {
                        const float u = t * 2.0f;
                        const float saw = 1.0f / (float) h;
                        const float sine = h == 1 ? 1.0f : 0.0f;
                        amp = sine + (saw - sine) * u;
                    }
                    else
                    {
                        const float u = (t - 0.5f) * 2.0f;
                        const float saw = 1.0f / (float) h;
                        const float square = (h % 2 == 1) ? (1.0f / (float) h) : 0.0f;
                        amp = saw + (square - saw) * u;
                    }
                    s += amp * std::sin (2.0f * (float) kPi * (float) h * ph);
                }
                out[i] = s;
                peak = std::max (peak, std::abs (s));
            }
            if (peak > 1.0e-6f)
                for (int i = 0; i < wt->frameSize; ++i)
                    out[i] /= peak;
        }
        initTable = std::move (wt);
    }

    std::unordered_map<std::string, std::shared_ptr<Wavetable>> tableEntries;
    std::shared_ptr<const Wavetable> initTable;
    mutable juce::ReadWriteLock mutex;
};

} // namespace mitosis
