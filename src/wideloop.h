#pragma once

// Marks a pixel loop to be built twice on x86 Linux, once for AVX2, with the
// faster one picked when the program loads. AVX2 only, without FMA: both
// builds give the same bits. Elsewhere the loop is built once, as usual.
// For plain functions at namespace scope (a lambda can't carry it).
#if defined(__GNUC__) && !defined(__clang__) && defined(__x86_64__) && defined(__linux__)
#define A1_WIDE_LOOP __attribute__((target_clones("avx2", "default")))
#else
#define A1_WIDE_LOOP
#endif
// The same for a loop that calls other functions for each pixel: they are
// built into it, so they too get AVX2 (rounding down is one instruction
// there and a library call without it).
#if defined(__GNUC__) && !defined(__clang__) && defined(__x86_64__) && defined(__linux__)
#define A1_WIDE_CALLS __attribute__((target_clones("avx2", "default"), flatten))
#else
#define A1_WIDE_CALLS
#endif
// Before a loop whose steps don't touch each other's data, though the
// compiler can't tell (one array read and written, a table beside it).
#if defined(__clang__)
#define A1_INDEPENDENT _Pragma("clang loop vectorize(assume_safety)")
#elif defined(__GNUC__)
#define A1_INDEPENDENT _Pragma("GCC ivdep")
#else
#define A1_INDEPENDENT
#endif

// Around such loops where they pick the larger or smaller of two values:
// GCC keeps a branch for each otherwise, in case one is NaN or -0, and does
// one pixel at a time. Pixel values are neither.
#if defined(__GNUC__) && !defined(__clang__)
#define A1_PIXEL_MATH_BEGIN _Pragma("GCC push_options") _Pragma("GCC optimize(\"finite-math-only\", \"no-signed-zeros\", \"no-math-errno\", \"no-trapping-math\")")
#define A1_PIXEL_MATH_END _Pragma("GCC pop_options")
#else
#define A1_PIXEL_MATH_BEGIN
#define A1_PIXEL_MATH_END
#endif

// Square root and rounding down for the loops above: std::sqrt() and
// std::floor() aren't built into them (their build options differ), and a
// call for each pixel keeps a loop at one pixel at a time.
#if defined(__GNUC__)
#define A1_SQRT(x) __builtin_sqrtf(x)
#define A1_FLOOR(x) __builtin_floorf(x)
#else
#include <cmath>
#define A1_SQRT(x) std::sqrt(float(x))
#define A1_FLOOR(x) std::floor(float(x))
#endif

// Around code whose results are compared bit for bit with the same sums done
// elsewhere. ARM compilers otherwise join a product and a sum into one
// rounding, in different places in each. x86 builds here never do.
#if defined(__clang__)
#define A1_SAME_BITS_BEGIN _Pragma("clang fp contract(off)")
#define A1_SAME_BITS_END _Pragma("clang fp contract(on)")
#elif defined(__GNUC__) && !defined(__x86_64__)
#define A1_SAME_BITS_BEGIN _Pragma("GCC push_options") _Pragma("GCC optimize(\"fp-contract=off\")")
#define A1_SAME_BITS_END _Pragma("GCC pop_options")
#else
#define A1_SAME_BITS_BEGIN
#define A1_SAME_BITS_END
#endif
