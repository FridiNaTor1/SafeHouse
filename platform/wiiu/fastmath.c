// sqrtf for the Wii U. The Espresso (PowerPC 750) has no fsqrt, so GCC calls sqrtf, and newlib's computes the root a
// bit at a time in integer code (__ieee754_sqrtf): 5-6 % of the game thread's time in a level on the console. This one
// takes the CPU's reciprocal square-root estimate (frsqrte, about 5 bits) through three Newton steps in double precision
// (40+ bits), then rounds once to float: within an ulp of the exact root. Defined here, it replaces libm's sqrtf at link
// time (libm's other functions call __ieee754_sqrtf directly).
#include <math.h>

float sqrtf(float xf)
{
    const double x = xf;
    if (!(x > 0.0))
        return x == 0.0 ? xf : (xf - xf) / (xf - xf);   // (+-0 as is; negative or NaN: NaN)
    if (x == (double)INFINITY) return xf;
    double y;
    __asm__("frsqrte %0,%1" : "=f"(y) : "f"(x));
    y = y * (1.5 - 0.5 * x * y * y);
    y = y * (1.5 - 0.5 * x * y * y);
    y = y * (1.5 - 0.5 * x * y * y);
    return (float)(x * y);
}
