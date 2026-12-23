/*
 * Surge XT - a free and open source hybrid synthesizer,
 * built by Surge Synth Team
 *
 * Learn more at https://surge-synthesizer.github.io/
 *
 * Copyright 2018-2024, various authors, as described in the GitHub
 * transaction log.
 *
 * Surge XT is released under the GNU General Public Licence v3
 * or later (GPL-3.0-or-later). The license is found in the "LICENSE"
 * file in the root of this repository, or at
 * https://www.gnu.org/licenses/gpl-3.0.en.html
 *
 * Surge was a commercial product from 2004-2018, copyright and ownership
 * held by Claes Johanson at Vember Audio during that period.
 * Claes made Surge open source in September 2018.
 *
 * All source for Surge XT is available at
 * https://github.com/surge-synthesizer/surge
 *
 * Changed for the browser (2026): see README.md.
 */

#ifndef BROWSER_SPRING_REFLECTIONNETWORK_H
#define BROWSER_SPRING_REFLECTIONNETWORK_H

#include <array>
#include <cstdint>

#include "sst/basic-blocks/simd/setup.h"
#include <vembertech/portable_intrinsics.h>

#include "chowdsp_DelayLine.h"
#include "Shelf.h"

namespace chowdsp
{
class ReflectionNetwork
{
  public:
    ReflectionNetwork() = default;

    void prepare(float sampleRate, int samplesPerBlock)
    {
        fs = sampleRate;

        for (int i = 0; i < 4; ++i)
        {
            delays[i] = ReflectionDelay{(int)(baseDelaysSec[i] * sampleRate) + 8};
            delays[i].prepare({sampleRate, (size_t)samplesPerBlock, 2});
        }

        shelfFilter.reset();
    }

    void reset()
    {
        for (auto &d : delays)
            d.reset();
        shelfFilter.reset();
    }

    void setParams(float reverbSize, float t60, float mix, float damping)
    {
        float feedbackArr alignas(16)[4];
        for (int i = 0; i < 4; ++i)
        {
            auto delaySamples = baseDelaysSec[i] * reverbSize * fs;
            delays[i].setDelay(delaySamples);
            feedbackArr[i] = std::pow(0.001f, delaySamples / (t60 * fs));
            feedbackArr[i] *= 0.23f * mix * (0.735f + 0.235f * reverbSize);
        }

        feedback = SIMD_MM(load_ps)(feedbackArr);

        float dampDB = -1.0f - 9.0f * damping;
        shelfFilter.calcCoefs(1.0f, (float)std::pow(10.0, 0.05 * (double)dampDB), 800.0f, fs);
    }

    inline float popSample(int ch) noexcept
    {
        float output alignas(16)[4];
        for (int i = 0; i < 4; ++i)
            output[i] = delays[i].popSample(ch);

        auto outVec = SIMD_MM(load_ps)(output);

        // householder matrix
        constexpr auto householderFactor = -2.0f / (float)4;
        const auto sumXhh = vSum(outVec) * householderFactor;
        outVec = SIMD_MM(add_ps)(outVec, SIMD_MM(load1_ps)(&sumXhh));

        outVec = SIMD_MM(mul_ps)(outVec, feedback);
        return shelfFilter.processSample(vSum(outVec) / (float)4);
    }

    inline void pushSample(int ch, float x) noexcept
    {
        for (auto &d : delays)
            d.pushSample(ch, x);
    }

  private:
    float fs = 48000.0f;

    using ReflectionDelay = DelayLine<float, chowdsp::DelayLineInterpolationTypes::Lagrange3rd>;
    std::array<ReflectionDelay, 4> delays;
    static constexpr float baseDelaysSec[4] = {0.07f, 0.17f, 0.23f, 0.29f};

    SIMD_M128 feedback;

    chowdsp::ShelfFilter<> shelfFilter;
};
} // namespace chowdsp

#endif // BROWSER_SPRING_REFLECTIONNETWORK_H
