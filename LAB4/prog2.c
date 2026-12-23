#include "contracts.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

static const char *LIB_PATHS[2] = {
    "./libimpl1.so",
    "./libimpl2.so"
};

typedef struct {
    void *handle;
    int current;
    cos_derivative_func *cos_deriv;
    prime_count_func *primes;
} LibState;

static int load_impl(LibState *st, int idx) {
    void *handle = dlopen(LIB_PATHS[idx], RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        fprintf(stderr, "dlopen error (%s): %s\n", LIB_PATHS[idx], dlerror());
        return -1;
    }

    dlerror();
    cos_derivative_func *cd = (cos_derivative_func *)dlsym(handle, "cos_derivative");
    const char *err1 = dlerror();

    dlerror();
    prime_count_func *pc = (prime_count_func *)dlsym(handle, "prime_count");
    const char *err2 = dlerror();

    if (err1 || err2 || !cd || !pc) {
        fprintf(stderr, "dlsym error: %s %s\n", err1 ? err1 : "", err2 ? err2 : "");
        dlclose(handle);
        return -1;
    }

    if (st->handle) {
        dlclose(st->handle);
    }

    st->handle = handle;
    st->current = idx;
    st->cos_deriv = cd;
    st->primes = pc;
    return 0;
}

int main(void) {
    LibState st = {NULL, 0, NULL, NULL};

    if (load_impl(&st, 0) != 0) {
        return EXIT_FAILURE;
    }

    char line[256];
    printf("Program 2 (runtime dlopen). Loaded %s. Commands: '0' (switch), '1 a dx', '2 a b'\n",
           LIB_PATHS[st.current]);

    while (fgets(line, sizeof(line), stdin)) {
        int cmd = -1;
        if (sscanf(line, "%d", &cmd) != 1) {
            continue;
        }

        if (cmd == 0) {
            int next = 1 - st.current;
            if (load_impl(&st, next) == 0) {
                printf("Switched to %s\n", LIB_PATHS[st.current]);
            }
        } else if (cmd == 1) {
            float a = 0.0f, dx = 0.0f;
            if (sscanf(line, "%d %f %f", &cmd, &a, &dx) == 3) {
                printf("[%s] cos_derivative(%.6f, %.6f) = %.6f\n",
                       LIB_PATHS[st.current], a, dx, st.cos_deriv(a, dx));
            } else {
                printf("Usage: 1 a dx\n");
            }
        } else if (cmd == 2) {
            int a = 0, b = 0;
            if (sscanf(line, "%d %d %d", &cmd, &a, &b) == 3) {
                printf("[%s] prime_count(%d, %d) = %d\n",
                       LIB_PATHS[st.current], a, b, st.primes(a, b));
            } else {
                printf("Usage: 2 a b\n");
            }
        } else {
            printf("Unknown command\n");
        }
    }

    if (st.handle) {
        dlclose(st.handle);
    }
    return 0;
}
