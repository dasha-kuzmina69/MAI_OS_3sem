#include "contracts.h"
#include <math.h>

float cos_derivative(float a, float dx) {
    if (dx == 0.0f) {
        return NAN;
    }
    return (cosf(a + dx) - cosf(a)) / dx;
}

int prime_count(int a, int b) {
    if (b < 2 || a > b) {
        return 0;
    }
    int start = a < 2 ? 2 : a;
    int count = 0;

    for (int x = start; x <= b; ++x) {
        int is_prime = 1;
        for (int d = 2; d < x; ++d) {
            if (x % d == 0) {
                is_prime = 0;
                break;
            }
        }
        if (is_prime) {
            ++count;
        }
    }
    return count;
}
