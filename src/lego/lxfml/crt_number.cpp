#include "crt_number.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>

namespace lu::assets {

namespace {

// value = mantissa * 2^(exponent - 80), so with its highest bit set it is in [1/2, 1) * 2^exponent.
// The words of the mantissa, the lowest first
struct Long80 {
    std::array<uint16_t, 5> word{};
    int exponent = 0;
};

Long80 multiply(const Long80& a, const Long80& b) {
    // Words 4 and up of the full product. What lower partial products would carry into them is lost
    std::array<uint32_t, 8> sum{};
    for (int i = 0; i < 5; ++i)
        for (int j = 4 - i; j < 5; ++j) {
            const uint32_t p = uint32_t(a.word[i]) * b.word[j];
            const int at = i + j - 4;
            sum[at] += p & 0xFFFF;
            sum[at + 1] += p >> 16;
        }
    for (int i = 0; i < 6; ++i) {
        sum[i + 1] += sum[i] >> 16;
        sum[i] &= 0xFFFF;
    }
    // 96 bits: the mantissa, and 16 more to round with
    Long80 out;
    out.exponent = a.exponent + b.exponent;
    while (!(sum[5] & 0x8000)) {
        for (int i = 5; i > 0; --i) sum[i] = ((sum[i] << 1) | (sum[i - 1] >> 15)) & 0xFFFF;
        sum[0] = (sum[0] << 1) & 0xFFFF;
        --out.exponent;
    }
    bool up = sum[0] > 0x8000 || (sum[0] == 0x8000 && (sum[1] & 1));
    for (int i = 1; i < 6 && up; ++i) {
        sum[i] = (sum[i] + 1) & 0xFFFF;
        up = sum[i] == 0;
    }
    if (up) {
        sum[5] = 0x8000;
        ++out.exponent;
    }
    for (int i = 0; i < 5; ++i) out.word[i] = static_cast<uint16_t>(sum[i + 1]);
    return out;
}

// 10^n, rounded to 80 bits
Long80 power_of_ten(int n) {
    // Enough bits to be exact for 10^27, and good for the rest of a double's range: 192, lowest word first
    std::array<uint32_t, 6> w{};
    w[5] = 0x80000000u;
    int exponent = 1;
    auto top = [&] { return (w[5] & 0x80000000u) != 0; };
    for (int i = 0; i < std::abs(n); ++i) {
        if (n > 0) {
            uint64_t carry = 0;
            for (auto& x : w) {
                carry += uint64_t(x) * 5;
                x = static_cast<uint32_t>(carry);
                carry >>= 32;
            }
            ++exponent;  // times 2
            while (carry) {
                for (size_t k = 0; k < 6; ++k) w[k] = (w[k] >> 1) | ((k < 5 ? w[k + 1] : static_cast<uint32_t>(carry)) << 31);
                carry >>= 1;
                ++exponent;
            }
        } else {
            uint64_t rest = 0;
            for (size_t k = 6; k-- > 0;) {
                rest = (rest << 32) | w[k];
                w[k] = static_cast<uint32_t>(rest / 5);
                rest %= 5;
            }
            --exponent;
            while (!top()) {
                for (size_t k = 5; k > 0; --k) w[k] = (w[k] << 1) | (w[k - 1] >> 31);
                // The next digits of the division
                rest *= 2;
                w[0] = (w[0] << 1) | static_cast<uint32_t>(rest / 5);
                rest %= 5;
                --exponent;
            }
        }
    }
    Long80 out;
    out.exponent = exponent;
    // 192 bits to 80
    std::array<uint16_t, 12> h{};
    for (size_t k = 0; k < 6; ++k) {
        h[2 * k] = static_cast<uint16_t>(w[k]);
        h[2 * k + 1] = static_cast<uint16_t>(w[k] >> 16);
    }
    bool up = (h[6] & 0x8000) != 0;
    for (int i = 0; i < 5; ++i) {
        out.word[i] = h[7 + i];
        if (up) up = ++out.word[i] == 0;
    }
    if (up) {
        out.word[4] = 0x8000;
        ++out.exponent;
    }
    return out;
}

} // namespace

std::string crt_number_g17(double value) {
    if (value == 0 || !std::isfinite(value)) return "0";
    const bool negative = value < 0;
    int e2 = 0;
    const uint64_t bits = static_cast<uint64_t>(std::ldexp(std::frexp(std::abs(value), &e2), 64));
    Long80 x{{0, static_cast<uint16_t>(bits), static_cast<uint16_t>(bits >> 16), static_cast<uint16_t>(bits >> 32), static_cast<uint16_t>(bits >> 48)}, e2};

    // The power of ten, estimated from the exponent and the first byte. It can be one too low
    const int64_t biased = e2 - 1 + 16383, high = static_cast<int64_t>(bits >> 56);
    int point = static_cast<int>((0x4d10 * biased + ((0x4d * biased) >> 8) + 0x9a * high - 0x134312f4) >> 16);
    // The runtime's tables have 10^1 to 10^7, 10^8 to 10^56 and so on
    int left = std::abs(point);
    for (int step = 1; left; left >>= 3, step *= 8)
        if (left & 7) x = multiply(x, power_of_ten((point > 0 ? -1 : 1) * (left & 7) * step));
    if (x.exponent > 0) {
        ++point;
        // This one is cut off in the runtime, not rounded
        static constexpr Long80 tenth{{0xCCCC, 0xCCCC, 0xCCCC, 0xCCCC, 0xCCCC}, -3};
        x = multiply(x, tenth);
    }

    // The digits: with 8 bits in front of the point
    std::array<uint32_t, 3> f{(uint32_t(x.word[0]) << 8), (uint32_t(x.word[2]) << 8) | (x.word[1] >> 8), (uint32_t(x.word[4]) << 8) | (x.word[3] >> 8)};
    f[0] = (uint32_t(x.word[1] & 0xFF) << 24) | (uint32_t(x.word[0]) << 8);
    f[1] = (uint32_t(x.word[3] & 0xFF) << 24) | (uint32_t(x.word[2]) << 8) | (x.word[1] >> 8);
    f[2] = (uint32_t(x.word[4]) << 8) | (x.word[3] >> 8);
    for (int i = x.exponent; i < 0; ++i) {
        f[0] = (f[0] >> 1) | (f[1] << 31);
        f[1] = (f[1] >> 1) | (f[2] << 31);
        f[2] >>= 1;
    }
    std::string digits;
    for (int i = 0; i < 18; ++i) {
        uint64_t carry = 0;
        for (auto& w : f) {
            carry += uint64_t(w) * 10;
            w = static_cast<uint32_t>(carry);
            carry >>= 32;
        }
        digits += static_cast<char>('0' + (f[2] >> 24));
        f[2] &= 0xFFFFFF;
    }
    const bool up = digits[17] >= '5';
    digits.pop_back();
    if (up) {
        size_t i = digits.size();
        while (i > 0 && digits[i - 1] == '9') digits[--i] = '0';
        if (i > 0) {
            ++digits[i - 1];
        } else {
            digits.insert(digits.begin(), '1');
            digits.pop_back();
            ++point;
        }
    }
    while (digits.size() > 1 && digits.back() == '0') digits.pop_back();

    // %G
    const int exponent = point - 1;
    std::string out = negative ? "-" : "";
    if (exponent < -4 || exponent >= 17) {
        out += digits[0];
        if (digits.size() > 1) out += '.' + digits.substr(1);
        const std::string n = std::to_string(std::abs(exponent));
        return out + 'E' + (exponent < 0 ? '-' : '+') + std::string(n.size() < 3 ? 3 - n.size() : 0, '0') + n;
    }
    if (exponent < 0) return out + "0." + std::string(static_cast<size_t>(-exponent - 1), '0') + digits;
    if (digits.size() <= static_cast<size_t>(exponent) + 1) return out + digits + std::string(static_cast<size_t>(exponent) + 1 - digits.size(), '0');
    return out + digits.substr(0, static_cast<size_t>(exponent) + 1) + '.' + digits.substr(static_cast<size_t>(exponent) + 1);
}

} // namespace lu::assets
