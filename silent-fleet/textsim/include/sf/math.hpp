// Silent Fleet text simulator - basic math, units and deterministic RNG.
// Units inside the core: kilometres, seconds, degrees (compass: 0 = north/+y, 90 = east/+x).
// Display units ("spans" = 10 km) belong to the frontend.
#pragma once
#include <cmath>
#include <cstdint>

namespace sf {

constexpr double kPi = 3.14159265358979323846;
constexpr double SPAN_KM = 10.0;

struct Vec2 {
    double x = 0, y = 0;
    Vec2() = default;
    Vec2(double x_, double y_) : x(x_), y(y_) {}
    Vec2 operator+(Vec2 o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(Vec2 o) const { return {x - o.x, y - o.y}; }
    Vec2 operator*(double k) const { return {x * k, y * k}; }
    Vec2& operator+=(Vec2 o) { x += o.x; y += o.y; return *this; }
};

inline double len(Vec2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }
inline double dist(Vec2 a, Vec2 b) { return len(a - b); }
inline Vec2 headingVec(double deg) { double r = deg * kPi / 180.0; return {std::sin(r), std::cos(r)}; }
inline double bearingDeg(Vec2 from, Vec2 to) {
    double a = std::atan2(to.x - from.x, to.y - from.y) * 180.0 / kPi;
    return a < 0 ? a + 360.0 : a;
}
inline double normDeg(double a) { a = std::fmod(a, 360.0); return a < 0 ? a + 360.0 : a; }
// signed difference b - a in (-180, 180]
inline double angleDiff(double a, double b) {
    double d = std::fmod(b - a + 540.0, 360.0) - 180.0;
    return d == -180.0 ? 180.0 : d;
}
inline double kmhToKms(double kmh) { return kmh / 3600.0; }

// Deterministic RNG (splitmix64). Same seed, same battle, on every platform/compiler.
struct Rng {
    uint64_t s = 0x9E3779B97F4A7C15ull;
    explicit Rng(uint64_t seed = 1) : s(seed * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull) {}
    uint64_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    double uni() { return (next() >> 11) * (1.0 / 9007199254740992.0); }
    double range(double a, double b) { return a + (b - a) * uni(); }
    int below(int n) { return n <= 0 ? 0 : int(next() % uint64_t(n)); }
    bool chance(double p) { return uni() < p; }
    double normal() { // Box-Muller
        double u1 = uni(); if (u1 < 1e-12) u1 = 1e-12;
        double u2 = uni();
        return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * kPi * u2);
    }
};

} // namespace sf
