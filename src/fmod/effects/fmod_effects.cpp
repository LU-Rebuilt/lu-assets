#include "fmod_effects.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <complex>
#include <numbers>
#include <utility>
#include <vector>

namespace lu::assets {

namespace {

constexpr double kPi = std::numbers::pi;

// Several effects keep the sound as whole numbers of 16 bits.
float to16(double x) { return float(std::trunc(std::clamp(x, -1.0, 1.0) * 32767) / 32767); }

// The flange does so without a limit: what is too loud comes out with the wrong sign.
float wrap16(double x) { return float(int16_t(uint16_t(int64_t(std::clamp(x, -1e9, 1e9) * 32768))) / 32768.0); }

// How much of the way a value goes in one frame to be there in about `ms`.
double share(double ms, double rate) { return ms > 0 ? 1 - std::exp(-1000 / (ms * rate)) : 1; }

// Settings in the order FMOD numbers them, with its limits.
struct Setting { double value, least, most; };

template <size_t N>
class Effect : public FmodEffect {
public:
    Effect(uint32_t rate, const std::array<Setting, N>& settings) : rate_(rate), settings_(settings) {}
    void set(int parameter, double value) override {
        if (parameter < 0 || size_t(parameter) >= N) return;
        auto& s = settings_[size_t(parameter)];
        value = std::clamp(value, s.least, s.most);
        if (value == s.value) return;
        s.value = value;
        changed_ = true;
    }

protected:
    double at(size_t parameter) const { return settings_[parameter].value; }
    bool changed() { return std::exchange(changed_, false); }
    double rate_;

private:
    std::array<Setting, N> settings_;
    bool changed_ = true;
};

// Two poles and two zeros, for both sides.
struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double state[2][2] = {};
    void normalize(double a0) { for (double* v : {&b0, &b1, &b2, &a1, &a2}) *v /= a0; }
    double run(double x, size_t side) {
        auto& s = state[side];
        const double y = b0 * x + s[0];
        s[0] = b1 * x - a1 * y + s[1];
        s[1] = b2 * x - a2 * y;
        return y;
    }
};

template <size_t N, size_t Sections>
class FilterEffect : public Effect<N> {
public:
    using Effect<N>::Effect;
    void process(float* s, size_t frames) override {
        if (this->changed()) design();
        for (size_t i = 0; i < frames * 2; ++i) {
            double x = s[i];
            for (auto& b : sections_) x = b.run(x, i % 2);
            s[i] = float(x);
        }
    }

protected:
    virtual void design() = 0;
    double angle(double hz, double room = 1) const { return 2 * kPi * std::min(hz, this->rate_ / 2 - room) / this->rate_; }
    std::array<Biquad, Sections> sections_;
};

// Butterworth with four poles; the resonance goes into both halves.
class Lowpass : public FilterEffect<2, 2> {
public:
    explicit Lowpass(uint32_t rate) : FilterEffect(rate, {{{5000, 10, 22000}, {1, 1, 10}}}) {}
    void design() override {
        const double k = std::tan(angle(at(0)) / 2);
        const double damping[] = {0.765367, 1.847759};
        for (size_t i = 0; i < 2; ++i) {
            auto& b = sections_[i];
            const double d = damping[i] / at(1);
            b.b0 = b.b2 = k * k;
            b.b1 = 2 * k * k;
            b.a1 = 2 * (k * k - 1);
            b.a2 = 1 - d * k + k * k;
            b.normalize(1 + d * k + k * k);
        }
    }
};

class Highpass : public FilterEffect<2, 1> {
public:
    explicit Highpass(uint32_t rate) : FilterEffect(rate, {{{5000, 10, 22000}, {1, 1, 10}}}) {}
    void design() override {
        const double w = angle(at(0)), alpha = std::sin(w) / (2 * at(1));
        auto& b = sections_[0];
        b.b0 = b.b2 = (1 + std::cos(w)) / 2;
        b.b1 = -2 * b.b0;
        b.a1 = -2 * std::cos(w);
        b.a2 = 1 - alpha;
        b.normalize(1 + alpha);
    }
};

// The filter of Impulse Tracker.
class ItLowpass : public FilterEffect<2, 1> {
public:
    explicit ItLowpass(uint32_t rate) : FilterEffect(rate, {{{5000, 1, 22000}, {1, 1, 127}}}) {}
    void design() override {
        const double w = 2 * kPi * at(0) / rate_;
        const double damping = 2 * std::pow(10, -at(1) * (24.0 / 128) / 20);
        const double d = (damping - std::min((1 - damping) * w, 2.0)) / w, e = 1 / (w * w);
        auto& b = sections_[0];
        b.b0 = 1;
        b.b1 = b.b2 = 0;
        b.a1 = -(d + 2 * e);
        b.a2 = e;
        b.normalize(1 + d + e);
    }
};

// Two of the simplest filters one after the other. At the top it is off.
class LowpassSimple : public Effect<1> {
public:
    explicit LowpassSimple(uint32_t rate) : Effect(rate, {{{5000, 10, 22000}}}) {}
    void process(float* s, size_t frames) override {
        const double w = 2 * kPi * at(0) / rate_, share = at(0) >= 22000 ? 1 : w / (1 + w);
        for (size_t i = 0; i < frames * 2; ++i) {
            auto& state = state_[i % 2];
            state[0] += share * (s[i] - state[0]);
            state[1] += share * (state[0] - state[1]);
            s[i] = float(state[1]);
        }
    }

private:
    double state_[2][2] = {};
};

// Its gain counts twice: 2 makes the center four times as loud.
class ParamEq : public FilterEffect<3, 1> {
public:
    explicit ParamEq(uint32_t rate) : FilterEffect(rate, {{{8000, 20, 22000}, {1, 0.2, 5}, {1, 0.05, 3}}}) {}
    void design() override {
        const double w = angle(at(0), 100), alpha = std::sin(w) * at(1) / 2, gain = at(2);
        auto& b = sections_[0];
        b.b0 = 1 + alpha * gain;
        b.b1 = b.a1 = -2 * std::cos(w);
        b.b2 = 1 - alpha * gain;
        b.a2 = 1 - alpha / gain;
        b.normalize(1 + alpha / gain);
    }
};

class Distortion : public Effect<1> {
public:
    explicit Distortion(uint32_t rate) : Effect(rate, {{{0.5, 0, 1}}}) {}
    void process(float* s, size_t frames) override {
        const double level = std::min(at(0), 0.9999), k = 2 * level / (1 - level);
        for (size_t i = 0; i < frames * 2; ++i) s[i] = float((1 + k) * s[i] / (1 + k * std::abs(double(s[i]))));
    }
};

// The last frames of both sides, to read again later.
class Line {
public:
    void resize(size_t frames) {
        if (size_ == frames) return;
        size_ = frames;
        data_.assign(frames * 2, 0.0f);
        at_ = 0;
    }
    float back(size_t frames, size_t side) const { return data_[(at_ + size_ - frames % size_) % size_ * 2 + side]; }
    double back(double frames, size_t side) const {
        const size_t whole = size_t(frames);
        const double part = frames - double(whole);
        return back(whole, side) * (1 - part) + back(whole + 1, side) * part;
    }
    void put(size_t side, float x) { data_[at_ * 2 + side] = x; }
    void step() { at_ = (at_ + 1) % size_; }
    size_t size() const { return size_; }

private:
    std::vector<float> data_;
    size_t size_ = 0, at_ = 0;
};

// Turns that a sweep has made. FMOD counts them up in small numbers without starting over, which
// makes a sweep a little slow or fast; so does this.
struct Turns {
    float done = 0;
    double sine(double shift = 0) const { return std::sin(2 * kPi * (std::fmod(double(done), 1.0) + shift)); }
    void step(double hz, double rate) { done += float(hz / rate); }
};

class Echo : public Effect<5> {
public:
    explicit Echo(uint32_t rate) : Effect(rate, {{{500, 1, 5000}, {0.5, 0, 1}, {0, 0, 16}, {1, 0, 1}, {1, 0, 1}}}) {}
    void process(float* s, size_t frames) override {
        const size_t delay = std::max<size_t>(size_t(at(0) * rate_ / 1000), 1);
        line_.resize(delay);
        for (size_t i = 0; i < frames; ++i, line_.step())
            for (size_t c = 0; c < 2; ++c) {
                float& x = s[i * 2 + c];
                const float old = line_.back(size_t(0), c);
                line_.put(c, to16(x + old * at(1)));
                x = float(x * at(3) + old * at(4));
            }
    }

private:
    Line line_;
};

class ItEcho : public Effect<5> {
public:
    // The fifth, swapping the sides with each echo, is there and does nothing.
    explicit ItEcho(uint32_t rate) : Effect(rate, {{{50, 0, 100}, {50, 0, 100}, {500, 1, 2000}, {500, 1, 2000}, {0, 0, 1}}}) {}
    void process(float* s, size_t frames) override {
        const double wet = at(0) / 100, feedback = at(1) / 100;
        for (size_t c = 0; c < 2; ++c) {
            line_[c].resize(std::max<size_t>(size_t(at(2 + c) * rate_ / 1000), 1));
            for (size_t i = 0; i < frames; ++i, line_[c].step()) {
                float& x = s[i * 2 + c];
                const float old = line_[c].back(size_t(0), 0);
                line_[c].put(0, float(x + old * feedback));
                x = float(x * (1 - wet) + old * wet);
            }
        }
    }

private:
    Line line_[2];
};

class Delay : public Effect<17> {
public:
    explicit Delay(uint32_t rate) : Effect(rate, settings()) {}
    void process(float* s, size_t frames) override {
        const auto most = size_t(at(16) * rate_ / 1000);
        line_.resize(most + 1);
        const size_t delay[2] = {std::min(size_t(at(0) * rate_ / 1000), most), std::min(size_t(at(1) * rate_ / 1000), most)};
        for (size_t i = 0; i < frames; ++i, line_.step())
            for (size_t c = 0; c < 2; ++c) {
                line_.put(c, s[i * 2 + c]);
                s[i * 2 + c] = line_.back(delay[c], c);
            }
    }

private:
    static std::array<Setting, 17> settings() {
        std::array<Setting, 17> s;
        s.fill({0, 0, 10000});
        s[16] = {10, 1, 10000};
        return s;
    }
    Line line_;
};

class Flange : public Effect<4> {
public:
    explicit Flange(uint32_t rate) : Effect(rate, {{{0.45, 0, 1}, {0.55, 0, 1}, {1, 0.01, 1}, {0.1, 0, 20}}}) {}
    void process(float* s, size_t frames) override {
        const double depth = at(2), longest = std::floor(rate_ / 100 * depth);
        line_.resize(size_t(rate_ / 100) + 2);
        for (size_t i = 0; i < frames; ++i, line_.step()) {
            const double delay = 1 + (longest - 1) * (1 - depth * (1 + turns_.sine()) / 2);
            for (size_t c = 0; c < 2; ++c) {
                float& x = s[i * 2 + c];
                line_.put(c, wrap16(x));
                x = float(x * at(0) + line_.back(delay, c) * at(1));
            }
            turns_.step(at(3), rate_);
        }
    }

private:
    Line line_;
    Turns turns_;
};

class Chorus : public Effect<8> {
public:
    explicit Chorus(uint32_t rate)
        : Effect(rate, {{{0.5, 0, 1}, {0.5, 0, 1}, {0.5, 0, 1}, {0.5, 0, 1}, {40, 0.1, 100}, {0.8, 0, 20}, {0.03, 0, 1}, {0, 0, 1}}}) {}
    void process(float* s, size_t frames) override {
        const double middle = std::max(at(4) * rate_ / 1000, 1.0), depth = at(6);
        line_.resize(std::max<size_t>(size_t(2 * middle), 2));
        const double shift[3] = {0.5, -0.25, 0};
        for (size_t i = 0; i < frames; ++i, line_.step()) {
            double delay[3];
            for (size_t t = 0; t < 3; ++t) {  // below nothing it is read from the other end
                delay[t] = middle * (1 - depth + depth * turns_.sine(shift[t]));
                if (delay[t] < 0) delay[t] += double(line_.size());
            }
            for (size_t c = 0; c < 2; ++c) {
                float& x = s[i * 2 + c];
                line_.put(c, to16(x));
                double wet = 0;
                for (size_t t = 0; t < 3; ++t) wet += line_.back(delay[t], c) * at(1 + t);
                const float in = x;
                x = float(x * at(0) + wet);
                line_.put(c, to16(in + x * at(7)));
            }
            turns_.step(at(5), rate_);
        }
    }

private:
    Line line_;
    Turns turns_;
};

// Makes the loudest moment as loud as can be, and forgets it over the time to fade in.
class Normalize : public Effect<3> {
public:
    explicit Normalize(uint32_t rate) : Effect(rate, {{{5000, 0, 20000}, {0.1, 0, 1}, {20, 0, 100000}}}) {}
    void process(float* s, size_t frames) override {
        const double least = std::max(at(1), 1 / std::max(at(2), 1e-9)), step = at(0) > 0 ? 1000 / (at(0) * rate_) : 1;
        for (size_t i = 0; i < frames; ++i, s += 2) {
            peak_ = std::max({peak_ - step, double(std::abs(s[0])), double(std::abs(s[1])), least});
            for (size_t c = 0; c < 2; ++c) s[c] = float(s[c] / peak_);
        }
    }

private:
    double peak_ = 1;
};

class Compressor : public Effect<4> {
public:
    explicit Compressor(uint32_t rate) : Effect(rate, {{{0, -60, 0}, {50, 10, 200}, {50, 20, 1000}, {0, 0, 30}}}) {}
    void process(float* s, size_t frames) override {
        const double threshold = std::pow(10, at(0) / 20), makeUp = std::pow(10, at(3) / 20);
        const double attack = share(at(1), rate_), release = share(at(2), rate_);
        for (size_t i = 0; i < frames; ++i, s += 2) {
            const double now = std::max(std::abs(s[0]), std::abs(s[1]));
            // The loudest moment is gone after 50 ms, in even steps.
            level_ = std::max(level_ - fall_, 0.0);
            if (now >= level_) {
                level_ = now;
                fall_ = now / (0.05 * rate_);
            }
            follow_ += (level_ - follow_) * (level_ > threshold ? attack : release);
            const double gain = makeUp * (follow_ > threshold ? threshold / follow_ : 1);
            for (size_t c = 0; c < 2; ++c) s[c] = float(s[c] * gain);
        }
    }

private:
    double level_ = 0, fall_ = 0, follow_ = 0;
};

class Tremolo : public Effect<8> {
public:
    explicit Tremolo(uint32_t rate)
        : Effect(rate, {{{5, 0.01, 20}, {1, 0, 1}, {0, 0, 1}, {0, -1, 1}, {0.5, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, -1, 1}}}) {}
    void process(float* s, size_t frames) override {
        for (size_t i = 0; i < frames; ++i, s += 2) {
            for (size_t c = 0; c < 2; ++c) s[c] = float(s[c] * (1 - at(1) + at(1) * wave(phase_ + (c ? -0.25 : 0.25) * at(7))));
            phase_ = std::fmod(phase_ + at(0) / rate_, 1.0);
        }
    }

private:
    double wave(double phase) const {
        phase -= std::floor(phase);
        const double top = (1 + at(3)) / 2;
        double y = phase < top ? phase / top : (1 - phase) / std::max(1 - top, 1e-9);
        const double duty = at(4);
        if (duty < 0.5) y = duty > 0 ? 1 - (1 - y) / (2 * duty) : 0;
        else if (duty > 0.5) y = duty < 1 ? y / (2 * (1 - duty)) : 1;
        y = std::clamp(y, 0.0, 1.0);
        y = at(5) >= 1 ? (y >= 0.5 ? 1 : 0) : std::clamp((y - 0.5) / (1 - at(5)) + 0.5, 0.0, 1.0);
        if (at(2) > 0) {  // a sine out of 16 straight pieces
            const double piece = std::min(std::floor(y * 16), 15.0), between = y * 16 - piece;
            const auto sine = [](double u) { return (1 - std::cos(kPi * u)) / 2; };
            const double round = sine(piece / 16) + (sine((piece + 1) / 16) - sine(piece / 16)) * between;
            y += (round - y) * at(2);
        }
        return y;
    }
    double phase_ = 0;
};

// Freeverb, with its own numbers.
class Reverb : public Effect<6> {
public:
    explicit Reverb(uint32_t rate) : Effect(rate, {{{0.5, 0, 1}, {0.5, 0, 1}, {0.33, 0, 1}, {0.66, 0, 1}, {1, 0, 1}, {0, 0, 1}}}) {
        for (size_t c = 0; c < 2; ++c) {
            for (size_t i = 0; i < 8; ++i) combs_[c][i].line.assign(kCombs[i] + c * 23, 0.0f);
            for (size_t i = 0; i < 4; ++i) passes_[c][i].line.assign(kPasses[i] + c * 23, 0.0f);
        }
    }
    void process(float* s, size_t frames) override {
        const bool frozen = at(5) >= 0.5;
        const double in = frozen ? 0 : 0.015, room = frozen ? 1 : at(0) * 0.28 + 0.7, damp = frozen ? 0 : at(1) * 0.4;
        const double wet = at(2) * 3, same = wet * (at(4) / 2 + 0.5), other = wet * (1 - at(4)) / 2, dry = at(3) * 2;
        for (size_t i = 0; i < frames; ++i, s += 2) {
            const double x = (double(s[0]) + s[1]) * in;
            double y[2] = {};
            for (size_t c = 0; c < 2; ++c) {
                for (auto& k : combs_[c]) {
                    const double old = k.line[k.at];
                    y[c] += old;
                    k.held = old * (1 - damp) + k.held * damp;
                    k.put(x + k.held * room);
                }
                for (auto& k : passes_[c]) {
                    const double old = k.line[k.at];
                    k.put(y[c] + old * 0.5);
                    y[c] = old - y[c];
                }
            }
            const double left = s[0], right = s[1];
            s[0] = float(y[0] * same + y[1] * other + left * dry);
            s[1] = float(y[1] * same + y[0] * other + right * dry);
        }
    }

private:
    static constexpr size_t kCombs[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617}, kPasses[4] = {556, 441, 341, 225};
    struct Loop {
        std::vector<float> line;
        size_t at = 0;
        double held = 0;
        void put(double x) {
            line[at] = std::abs(x) < 1e-20 ? 0.0f : float(x);
            at = (at + 1) % line.size();
        }
    };
    std::array<Loop, 8> combs_[2];
    std::array<Loop, 4> passes_[2];
};

using Complex = std::complex<double>;

void transform(std::vector<Complex>& v, bool back) {
    const size_t n = v.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(v[i], v[j]);
    }
    for (size_t length = 2; length <= n; length *= 2) {
        const Complex turn = std::polar(1.0, (back ? 2 : -2) * kPi / double(length));
        for (size_t i = 0; i < n; i += length) {
            Complex w = 1;
            for (size_t k = 0; k < length / 2; ++k, w *= turn) {
                const Complex a = v[i + k], b = v[i + k + length / 2] * w;
                v[i + k] = a + b;
                v[i + k + length / 2] = a - b;
            }
        }
    }
}

// Moves the parts of the spectrum, following how their phases go on (Bernsee's method).
class PitchShifter : public Effect<4> {
public:
    explicit PitchShifter(uint32_t rate) : Effect(rate, {{{1, 0.5, 2}, {1024, 256, 4096}, {4, 1, 32}, {0, 0, 16}}}) {}
    void process(float* s, size_t frames) override {
        if (changed()) {
            const auto size = std::bit_floor(size_t(at(1)));
            if (size != size_) {
                size_ = size;
                for (auto& side : sides_) side = Side(size);
                filled_ = size - size / kOverlap;
            }
        }
        const size_t step = size_ / kOverlap, late = size_ - step;
        for (size_t i = 0; i < frames; ++i, s += 2) {
            for (size_t c = 0; c < 2; ++c) {
                sides_[c].in[filled_] = s[c];
                s[c] = float(sides_[c].out[filled_ - late]);
            }
            if (++filled_ < size_) continue;
            filled_ = late;
            for (auto& side : sides_) shift(side, step);
        }
    }

private:
    struct Side {
        Side() = default;
        explicit Side(size_t n) : in(n), out(n), sum(n * 2), last(n / 2 + 1), going(n / 2 + 1) {}
        std::vector<double> in, out, sum, last, going;
    };
    void shift(Side& side, size_t step) {
        const size_t half = size_ / 2;
        const double each = 2 * kPi / double(kOverlap);
        const auto window = [&](size_t i) { return 0.5 - 0.5 * std::cos(2 * kPi * double(i) / double(size_)); };
        spectrum_.resize(size_);
        for (size_t i = 0; i < size_; ++i) spectrum_[i] = side.in[i] * window(i);
        transform(spectrum_, false);
        std::vector<double> loud(half + 1), high(half + 1);
        for (size_t k = 0; k <= half; ++k) {
            const double phase = std::arg(spectrum_[k]);
            double by = phase - side.last[k] - double(k) * each;
            side.last[k] = phase;
            by -= 2 * kPi * std::round(by / (2 * kPi));
            const auto to = size_t(double(k) * at(0) + 0.5);
            if (to > half) continue;
            loud[to] += 2 * std::abs(spectrum_[k]);
            high[to] = (double(k) + by / each) * at(0);
        }
        for (size_t k = 0; k < size_; ++k) {
            if (k > half) { spectrum_[k] = 0; continue; }
            side.going[k] = std::remainder(side.going[k] + high[k] * each, 2 * kPi);
            spectrum_[k] = std::polar(loud[k], side.going[k]);
        }
        transform(spectrum_, true);
        for (size_t i = 0; i < size_; ++i) side.sum[i] += 2 * window(i) * spectrum_[i].real() / double(half * kOverlap);
        for (size_t i = 0; i < step; ++i) side.out[i] = side.sum[i];
        std::copy(side.sum.begin() + long(step), side.sum.end(), side.sum.begin());
        std::fill(side.sum.end() - long(step), side.sum.end(), 0.0);
        std::copy(side.in.begin() + long(step), side.in.end(), side.in.begin());
    }

    static constexpr size_t kOverlap = 4;  // the setting for it changes nothing
    size_t size_ = 0, filled_ = 0;
    Side sides_[2];
    std::vector<Complex> spectrum_;
};

} // namespace

std::unique_ptr<FmodEffect> fmod_effect(std::string_view name, uint32_t rate) {
    if (name == "FMOD Lowpass") return std::make_unique<Lowpass>(rate);
    if (name == "FMOD Highpass") return std::make_unique<Highpass>(rate);
    if (name == "FMOD IT Lowpass") return std::make_unique<ItLowpass>(rate);
    if (name == "FMOD Lowpass Simple") return std::make_unique<LowpassSimple>(rate);
    if (name == "FMOD ParamEQ") return std::make_unique<ParamEq>(rate);
    if (name == "FMOD Distortion") return std::make_unique<Distortion>(rate);
    if (name == "FMOD Echo") return std::make_unique<Echo>(rate);
    if (name == "FMOD IT Echo") return std::make_unique<ItEcho>(rate);
    if (name == "FMOD Delay") return std::make_unique<Delay>(rate);
    if (name == "FMOD Flange") return std::make_unique<Flange>(rate);
    if (name == "FMOD Chorus") return std::make_unique<Chorus>(rate);
    if (name == "FMOD Normalize") return std::make_unique<Normalize>(rate);
    if (name == "FMOD Compressor") return std::make_unique<Compressor>(rate);
    if (name == "FMOD Tremolo") return std::make_unique<Tremolo>(rate);
    if (name == "FMOD Reverb") return std::make_unique<Reverb>(rate);
    if (name == "FMOD Pitch Shifter") return std::make_unique<PitchShifter>(rate);
    return {};
}

float FmodOscillator::next(double hz) {
    const double p = phase_;
    phase_ = std::fmod(phase_ + (shape_ == 1 ? hz / 2 : hz) / rate_, 1.0);
    switch (shape_) {
    case 0: return float(std::sin(2 * kPi * p));
    case 1: return p < 0.5 ? 1.0f : -1.0f;
    case 2: return float(2 * p - 1);
    case 3: return float(1 - 2 * p);
    case 4: {  // goes up and down in even steps and turns before it would leave the range
        const double now = height_, step = 2 * hz / rate_;
        if (std::abs(height_ + step * way_) > 1) way_ = -way_;
        else height_ += step * way_;
        return float(now);
    }
    default:
        noise_ = noise_ * 1664525u + 1013904223u;
        return float(double(int32_t(noise_)) / 2147483648.0);
    }
}

} // namespace lu::assets
