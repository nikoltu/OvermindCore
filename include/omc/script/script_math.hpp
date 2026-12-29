#pragma once

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>

namespace omc::script {

inline bool script_math_old() {
    static const bool kOld = [] {
        const char* e = std::getenv("OMC_SCRIPT_MATH_OLD");
        return e && *e && *e != '0';
    }();
    return kOld;
}

inline std::int64_t whole_number(double v) {
    if (!(v > -9223372036854775808.0 && v < 9223372036854775808.0)) return std::numeric_limits<std::int64_t>::min();
    return std::llround(v);
}

namespace script_math_detail {

constexpr double kPi = 3.14159265358979323846;
constexpr std::int64_t kQuarter = 90 * 4096;

inline double sine(double x) {
    const double z = x * x;
    double sum = 1.0;
    for (int n = 18; n >= 2; n -= 2) sum = 1.0 - sum * z / double(n * (n + 1));
    return x * sum;
}

inline double cosine(double x) {
    const double z = x * x;
    double sum = 1.0;
    for (int n = 18; n >= 2; n -= 2) sum = 1.0 - sum * z / double(n * (n - 1));
    return sum;
}

inline double arc_tangent(double t) {
    for (int k = 0; k < 2; ++k) t = t / (1.0 + std::sqrt(1.0 + t * t));
    const double z = t * t;
    double sum = 0.0;
    for (int n = 27; n >= 1; n -= 2) sum = 1.0 / double(n) - sum * z;
    return 4.0 * t * sum;
}

}

inline double sine_degrees(std::int64_t raw, bool library = script_math_old()) {
    using namespace script_math_detail;
    if (library) return std::sin(double(raw) / 4096.0 * kPi / 180.0);
    std::int64_t r = raw % (4 * kQuarter);
    if (r < 0) r += 4 * kQuarter;
    const bool negative = r >= 2 * kQuarter;
    r %= 2 * kQuarter;
    if (r > kQuarter) r = 2 * kQuarter - r;
    const bool steep = 2 * r > kQuarter;
    const double x = double(steep ? kQuarter - r : r) * kPi / double(2 * kQuarter);
    const double v = steep ? cosine(x) : sine(x);
    return negative ? -v : v;
}

inline double cosine_degrees(std::int64_t raw, bool library = script_math_old()) {
    using namespace script_math_detail;
    if (library) return std::cos(double(raw) / 4096.0 * kPi / 180.0);
    return sine_degrees(raw % (4 * kQuarter) + kQuarter, false);
}

inline double angle_degrees(double y, double x, bool library = script_math_old()) {
    using namespace script_math_detail;
    if (library) return std::atan2(y, x) * 180.0 / kPi;
    const double ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (ax == 0 && ay == 0) return 0.0;
    double a = ay > ax ? 90.0 - arc_tangent(ax / ay) * 180.0 / kPi : arc_tangent(ay / ax) * 180.0 / kPi;
    if (x < 0) a = 180.0 - a;
    return y < 0 ? -a : a;
}

inline double plane_length(double x, double y, bool library = script_math_old()) {
    return library ? std::hypot(x, y) : std::sqrt(x * x + y * y);
}

inline double power(std::int64_t base_raw, std::int64_t exponent_raw, bool library = script_math_old()) {
    const double base = double(base_raw) / 4096.0;
    if (library) return std::pow(base, double(exponent_raw) / 4096.0);
    const bool inverse = exponent_raw < 0;
    const std::int64_t e = inverse ? -exponent_raw : exponent_raw;
    if (base < 0 && e % 4096 != 0) return std::numeric_limits<double>::quiet_NaN();
    double out = 1.0, square = base;
    for (std::int64_t n = e / 4096; n > 0; n >>= 1) {
        if (n & 1) out *= square;
        square *= square;
    }
    double root = base;
    for (std::int64_t bit = 2048; bit > 0 && e % 4096 != 0; bit >>= 1) {
        root = std::sqrt(root);
        if (e & bit) out *= root;
    }
    return inverse ? 1.0 / out : out;
}

}
