#include "contracts.h"
#include <stdio.h>

int main(void) {
    char line[256];
    printf("Program 1 (compile-time linking). Commands: '1 a dx', '2 a b'\n");

    while (fgets(line, sizeof(line), stdin)) {
        int cmd = -1;
        if (sscanf(line, "%d", &cmd) != 1) {
            continue;
        }

        if (cmd == 1) {
            float a = 0.0f, dx = 0.0f;
            if (sscanf(line, "%d %f %f", &cmd, &a, &dx) == 3) {
                printf("cos_derivative(%.6f, %.6f) = %.6f\n", a, dx, cos_derivative(a, dx));
            } else {
                printf("Usage: 1 a dx\n");
            }
        } else if (cmd == 2) {
            int a = 0, b = 0;
            if (sscanf(line, "%d %d %d", &cmd, &a, &b) == 3) {
                printf("prime_count(%d, %d) = %d\n", a, b, prime_count(a, b));
            } else {
                printf("Usage: 2 a b\n");
            }
        } else {
            printf("Unknown command\n");
        }
    }
    return 0;
}
