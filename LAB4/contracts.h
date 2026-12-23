#ifndef CONTRACTS_H
#define CONTRACTS_H

#include <stddef.h>

typedef float cos_derivative_func(float a, float dx);
typedef int prime_count_func(int a, int b);

float cos_derivative(float a, float dx);
int prime_count(int a, int b);

#endif
