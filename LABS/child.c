#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void print(int fd, const char *s) {
    write(fd, s, strlen(s));
}

/* Печатает float с 2 знаками после точки */
static void print_float2(float x) {
    char out[64];
    int pos = 0;

    if (x < 0.0f) {
        out[pos++] = '-';
        x = -x;
    }

    long long scaled = (long long)(x * 100.0f + (x >= 0 ? 0.5f : -0.5f));
    long long whole = scaled / 100;
    long long frac = scaled % 100;

    char tmp[32];
    int t = 0;
    if (whole == 0) tmp[t++] = '0';
    while (whole > 0) {
        tmp[t++] = (char)('0' + (whole % 10));
        whole /= 10;
    }
    while (t > 0) out[pos++] = tmp[--t];

    out[pos++] = '.';
    out[pos++] = (char)('0' + (frac / 10));
    out[pos++] = (char)('0' + (frac % 10));
    out[pos++] = '\n';
    out[pos] = '\0';

    print(1, out);
}

static int handle_line(char *line) {
    char *p = line;
    char *end = NULL;
    int first = 1;
    float res = 0.0f;

    while (*p != '\0') {
        float val = strtof(p, &end);
        if (p == end) {
            p++;
            continue;
        }
        if (first) {
            res = val;
            first = 0;
        } else {
            if (val == 0.0f) {
                print(2, "Деление на 0\n");
                return -1;
            }
            res /= val;
        }
        p = end;
    }

    if (!first) print_float2(res);
    return 0;
}

int main(void) {
    char buf[1024];
    ssize_t n = read(0, buf, sizeof(buf) - 1);
    if (n < 0) _exit(1);
    buf[n] = '\0';

    char *line = buf;
    while (*line != '\0') {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';

        if (handle_line(line) != 0) {
            _exit(1); /* завершаем child -> родитель увидит EOF/выход и завершится */
        }

        if (!nl) break;
        line = nl + 1;
    }

    _exit(0);
}
