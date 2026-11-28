#include <cmath>
#if defined(_WIN32)
#define API extern "C" __declspec(dllexport)
#else
#define API extern "C" __attribute__((visibility("default")))
#endif

API const char* function_name() { return "Волна Фурье"; }
API const char* function_symbol() { return "calc_fourier"; }

API double calc_fourier(double x, double t, double a) {
    // Синтез движущейся прямоугольной волны нечётными гармониками.
    constexpr int terms = 8192;
    const double phase = x - 2.0 * t;
    double sum = 0;
    for (int i = 0; i < terms; ++i) {
        const int harmonic = 2 * i + 1;
        sum += std::sin(harmonic * phase) / harmonic;
    }
    return 1.2732395447351627 * a * sum; // 4 / π
}
