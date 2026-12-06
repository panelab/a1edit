#pragma once

#include <algorithm>
#include <cmath>

// Enough of GLSL in C++ to compile a shader file as the CPU twin of a GPU
// pass (fx_modern.cpp includes shaders/modernfx.glsl with it): float
// vectors with the operators and built-ins GLSL has, the same names and the
// same results. Swizzles aren't here: the shared files read only .x .y .z .w.
namespace glslmath {

struct vec2 {
    float x = 0, y = 0;
    vec2() = default;
    vec2(float a, float b) : x(a), y(b) {}
    explicit vec2(float a) : x(a), y(a) {}
};
struct vec3 {
    float x = 0, y = 0, z = 0;
    vec3() = default;
    vec3(float a, float b, float c) : x(a), y(b), z(c) {}
    explicit vec3(float a) : x(a), y(a), z(a) {}
};
struct vec4 {
    float x = 0, y = 0, z = 0, w = 0;
    vec4() = default;
    vec4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
    vec4(vec3 c, float d) : x(c.x), y(c.y), z(c.z), w(d) {}
    explicit vec4(float a) : x(a), y(a), z(a), w(a) {}
};

#define GLSLMATH_OPS(V, APPLY)                                                                                  \
    inline V operator+(V a, V b) { return APPLY(a, b, +); }                                                     \
    inline V operator-(V a, V b) { return APPLY(a, b, -); }                                                     \
    inline V operator*(V a, V b) { return APPLY(a, b, *); }                                                     \
    inline V operator/(V a, V b) { return APPLY(a, b, /); }                                                     \
    inline V operator+(V a, float s) { return a + V(s); }                                                       \
    inline V operator-(V a, float s) { return a - V(s); }                                                       \
    inline V operator*(V a, float s) { return a * V(s); }                                                       \
    inline V operator/(V a, float s) { return a / V(s); }                                                       \
    inline V operator+(float s, V a) { return V(s) + a; }                                                       \
    inline V operator-(float s, V a) { return V(s) - a; }                                                       \
    inline V operator*(float s, V a) { return V(s) * a; }                                                       \
    inline V operator/(float s, V a) { return V(s) / a; }                                                       \
    inline V operator-(V a) { return V(0.0f) - a; }                                                             \
    inline V &operator+=(V &a, V b) { return a = a + b; }                                                       \
    inline V &operator-=(V &a, V b) { return a = a - b; }                                                       \
    inline V &operator*=(V &a, V b) { return a = a * b; }                                                       \
    inline V &operator*=(V &a, float s) { return a = a * s; }                                                   \
    inline V &operator+=(V &a, float s) { return a = a + s; }                                                   \
    inline V &operator-=(V &a, float s) { return a = a - s; }                                                   \
    inline V &operator/=(V &a, float s) { return a = a / s; }

#define GLSLMATH_APPLY2(a, b, op) vec2(a.x op b.x, a.y op b.y)
#define GLSLMATH_APPLY3(a, b, op) vec3(a.x op b.x, a.y op b.y, a.z op b.z)
#define GLSLMATH_APPLY4(a, b, op) vec4(a.x op b.x, a.y op b.y, a.z op b.z, a.w op b.w)
GLSLMATH_OPS(vec2, GLSLMATH_APPLY2)
GLSLMATH_OPS(vec3, GLSLMATH_APPLY3)
GLSLMATH_OPS(vec4, GLSLMATH_APPLY4)
#undef GLSLMATH_OPS
#undef GLSLMATH_APPLY2
#undef GLSLMATH_APPLY3
#undef GLSLMATH_APPLY4

// Component-wise built-ins, for floats and each vector.
#define GLSLMATH_UNARY(name, expr)                                                                              \
    inline float name(float v) { return expr; }                                                                 \
    inline vec2 name(vec2 v) { return vec2(name(v.x), name(v.y)); }                                             \
    inline vec3 name(vec3 v) { return vec3(name(v.x), name(v.y), name(v.z)); }                                  \
    inline vec4 name(vec4 v) { return vec4(name(v.x), name(v.y), name(v.z), name(v.w)); }
GLSLMATH_UNARY(abs, std::fabs(v))
GLSLMATH_UNARY(floor, std::floor(v))
GLSLMATH_UNARY(ceil, std::ceil(v))
GLSLMATH_UNARY(fract, v - std::floor(v))
GLSLMATH_UNARY(sqrt, std::sqrt(v))
GLSLMATH_UNARY(sin, std::sin(v))
GLSLMATH_UNARY(cos, std::cos(v))
GLSLMATH_UNARY(tan, std::tan(v))
GLSLMATH_UNARY(asin, std::asin(v))
GLSLMATH_UNARY(acos, std::acos(v))
GLSLMATH_UNARY(exp, std::exp(v))
GLSLMATH_UNARY(log, std::log(v))
GLSLMATH_UNARY(sign, v > 0 ? 1.0f : (v < 0 ? -1.0f : 0.0f))
#undef GLSLMATH_UNARY

#define GLSLMATH_BINARY(name, expr)                                                                             \
    inline float name(float a, float b) { return expr; }                                                        \
    inline vec2 name(vec2 a, vec2 b) { return vec2(name(a.x, b.x), name(a.y, b.y)); }                           \
    inline vec3 name(vec3 a, vec3 b) { return vec3(name(a.x, b.x), name(a.y, b.y), name(a.z, b.z)); }           \
    inline vec4 name(vec4 a, vec4 b) { return vec4(name(a.x, b.x), name(a.y, b.y), name(a.z, b.z), name(a.w, b.w)); } \
    inline vec2 name(vec2 a, float b) { return name(a, vec2(b)); }                                              \
    inline vec3 name(vec3 a, float b) { return name(a, vec3(b)); }                                              \
    inline vec4 name(vec4 a, float b) { return name(a, vec4(b)); }
GLSLMATH_BINARY(min, std::min(a, b))
GLSLMATH_BINARY(max, std::max(a, b))
GLSLMATH_BINARY(mod, a - b * std::floor(a / b))
GLSLMATH_BINARY(pow, std::pow(a, b))
GLSLMATH_BINARY(step, b < a ? 0.0f : 1.0f)
#undef GLSLMATH_BINARY

inline float atan(float y, float x) { return std::atan2(y, x); }
inline float atan(float v) { return std::atan(v); }

inline float clamp(float v, float lo, float hi) { return std::min(std::max(v, lo), hi); }
inline vec2 clamp(vec2 v, vec2 lo, vec2 hi) { return min(max(v, lo), hi); }
inline vec3 clamp(vec3 v, vec3 lo, vec3 hi) { return min(max(v, lo), hi); }
inline vec4 clamp(vec4 v, vec4 lo, vec4 hi) { return min(max(v, lo), hi); }
inline vec2 clamp(vec2 v, float lo, float hi) { return clamp(v, vec2(lo), vec2(hi)); }
inline vec3 clamp(vec3 v, float lo, float hi) { return clamp(v, vec3(lo), vec3(hi)); }
inline vec4 clamp(vec4 v, float lo, float hi) { return clamp(v, vec4(lo), vec4(hi)); }

inline float mix(float a, float b, float t) { return a + (b - a) * t; }
inline vec2 mix(vec2 a, vec2 b, float t) { return a + (b - a) * t; }
inline vec3 mix(vec3 a, vec3 b, float t) { return a + (b - a) * t; }
inline vec4 mix(vec4 a, vec4 b, float t) { return a + (b - a) * t; }
inline vec3 mix(vec3 a, vec3 b, vec3 t) { return a + (b - a) * t; }

inline float smoothstep(float e0, float e1, float x)
{
    const float t = clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

inline float dot(vec2 a, vec2 b) { return a.x * b.x + a.y * b.y; }
inline float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float dot(vec4 a, vec4 b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
inline float length(vec2 a) { return std::sqrt(dot(a, a)); }
inline float length(vec3 a) { return std::sqrt(dot(a, a)); }
inline float distance(vec2 a, vec2 b) { return length(a - b); }
inline vec2 normalize(vec2 a) { return a / length(a); }
inline vec3 normalize(vec3 a) { return a / length(a); }
inline vec3 cross(vec3 a, vec3 b) { return vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }

// A picture of premultiplied RGBA floats read as a texture with a linear,
// clamp-to-edge sampler does.
struct Sampler {
    const float *px = nullptr; // w * h * 4
    int w = 0, h = 0;
    vec4 texel(int x, int y) const
    {
        const float *c = px + (size_t(y) * w + x) * 4;
        return vec4(c[0], c[1], c[2], c[3]);
    }
    vec4 sample(vec2 q) const
    {
        if (!px || w <= 0 || h <= 0)
            return vec4(0.0f);
        const float tx = q.x * w - 0.5f, ty = q.y * h - 0.5f;
        const float fx0 = std::floor(tx), fy0 = std::floor(ty);
        const float fx = tx - fx0, fy = ty - fy0;
        const int x0 = std::clamp(int(fx0), 0, w - 1), x1 = std::clamp(int(fx0) + 1, 0, w - 1);
        const int y0 = std::clamp(int(fy0), 0, h - 1), y1 = std::clamp(int(fy0) + 1, 0, h - 1);
        return mix(mix(texel(x0, y0), texel(x1, y0), fx), mix(texel(x0, y1), texel(x1, y1), fx), fy);
    }
};

}
