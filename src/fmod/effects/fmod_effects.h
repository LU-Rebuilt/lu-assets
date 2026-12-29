#pragma once
// The effects and tones that come with FMOD Ex 4.32, as the client's own library makes them.
//
// Each was written from what FMOD does to known sounds (impulses, steps, ramps, noise), and
// gives the same output up to rounding. FMOD hears a changed setting at its next block of 256
// frames and may glide to it; here it counts from the next call on.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

namespace lu::assets {

class FmodEffect {
public:
    virtual ~FmodEffect() = default;
    // By FMOD's number of the setting and in its unit, as in fev_effect_types(). Others are ignored.
    virtual void set(int parameter, double value) = 0;
    // Works in place on frames of a left and a right sample.
    virtual void process(float* stereo, size_t frames) = 0;
};

// By FMOD's name, such as "FMOD Echo", with FMOD's default settings. Nothing for a name FMOD
// 4.32 does not have, and for "SFX Reverb", whose rules are not known.
std::unique_ptr<FmodEffect> fmod_effect(std::string_view name, uint32_t rate);

// The tone of an oscillator, by the number of its shape in the project: sine, square, saw up,
// saw down, triangle and noise. FMOD plays square and triangle an octave below their frequency.
class FmodOscillator {
public:
    FmodOscillator(uint32_t shape, uint32_t rate) : shape_(shape), rate_(rate) {}
    float next(double hz);  // one sample, from -1 to 1

private:
    uint32_t shape_;
    double rate_;
    double phase_ = 0;
    double height_ = 0, way_ = 1;  // of the triangle
    uint32_t noise_ = 1;
};

} // namespace lu::assets
