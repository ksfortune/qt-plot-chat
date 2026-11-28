#include <cmath>
#if defined(_WIN32)
#define API extern "C" __declspec(dllexport)
#else
#define API extern "C" __attribute__((visibility("default")))
#endif

API const char* function_name() { return "Бегущий импульс"; }
API const char* function_symbol() { return "calc_pulse"; }
API double calc_pulse(double x, double t, double a) {
    const double distance = x - 2.0 * std::sin(t);
    return a * std::exp(-1.4 * distance * distance) * std::cos(5.0 * distance - t);
}
