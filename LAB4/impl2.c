#include "contracts.h"
#include <math.h>
#include <stdlib.h>

float cos_derivative(float a, float dx) {
    if (dx == 0.0f) {
        return NAN;
    }
    return (cosf(a + dx) - cosf(a - dx)) / (2.0f * dx);
}

int prime_count(int a, int b) {
    if (b < 2 || a > b) {
        return 0;
    }

    unsigned char *is_prime = calloc((size_t)b + 1, sizeof(unsigned char));
    if (!is_prime) {
        return -1;
    }

    for (int i = 2; i <= b; ++i) {
        is_prime[i] = 1;
    }

    for (int p = 2; (long long)p * p <= b; ++p) {
        if (is_prime[p]) {
            for (int m = p * p; m <= b; m += p) {
                is_prime[m] = 0;
            }
        }
    }

    int start = a < 2 ? 2 : a;
    int count = 0;
    for (int i = start; i <= b; ++i) {
        if (is_prime[i]) {
            ++count;
        }
    }

    free(is_prime);
    return count;
}
