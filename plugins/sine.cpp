#include <cmath>
#if defined(_WIN32)
#define API extern "C" __declspec(dllexport)
#else
#define API extern "C" __attribute__((visibility("default")))
#endif

// C ABI: имя библиотеки, экспортируемое имя функции и сама функция.
API const char* function_name() { return "Синусоидальная волна"; }
API const char* function_symbol() { return "calc_sine"; }
API double calc_sine(double x, double t, double a) {
    return a * std::sin(x - 2.0 * t) + 0.25 * a * std::sin(3.0 * x + t);
}
