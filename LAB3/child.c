#define _POSIX_C_SOURCE 200809L

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define SHM_SIZE 65536

typedef struct {
    size_t len;
    int error;
    char data[];
} SharedBuf;

static void print_str(int fd, const char *s) {
    (void)write(fd, s, strlen(s));
}

static int shm_append(SharedBuf *shm, const char *s) {
    size_t slen = strlen(s);
    size_t max_data = SHM_SIZE - sizeof(SharedBuf);
    if (shm->len + slen > max_data) {
        return -1;
    }
    memcpy(shm->data + shm->len, s, slen);
    shm->len += slen;
    return 0;
}

static int handle_line(const char *line, SharedBuf *shm) {
    const char *p = line;
    char *end = NULL;
    int first = 1;
    float res = 0.0f;

    while (1) {
        float val = strtof(p, &end);
        if (end == p) {
            break; /* больше чисел в строке нет */
        }

        if (first) {
            res = val;
            first = 0;
        } else {
            if (val == 0.0f) {
                print_str(2, "Деление на 0\n");
                shm->error = 1;
                return -1;
            }
            res /= val;
        }
        p = end;
    }

    if (!first) {
        char out[64];
        snprintf(out, sizeof(out), "%.2f\n", res);
        if (shm_append(shm, out) != 0) {
            print_str(2, "Переполнение буфера общей памяти\n");
            shm->error = 1;
            return -1;
        }
    }

    return 0;
}

int main(int argc, char *argv[]) {
    if (argc < 2) {
        print_str(2, "Не передано имя объекта общей памяти\n");
        _exit(1);
    }

    const char *shm_name = argv[1];
    int shm_fd = shm_open(shm_name, O_RDWR, 0600);
    if (shm_fd < 0) {
        print_str(2, "child: ошибка shm_open\n");
        _exit(1);
    }

    SharedBuf *shm = mmap(NULL, SHM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
    if (shm == MAP_FAILED) {
        close(shm_fd);
        print_str(2, "child: ошибка mmap\n");
        _exit(1);
    }
    close(shm_fd);

    char buf[4096];
    ssize_t n = read(0, buf, sizeof(buf) - 1);
    if (n < 0) {
        shm->error = 1;
        munmap(shm, SHM_SIZE);
        _exit(1);
    }
    buf[n] = '\0';

    char *line = buf;
    while (*line != '\0') {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';

        if (handle_line(line, shm) != 0) {
            munmap(shm, SHM_SIZE);
            _exit(1);
        }

        if (!nl) break;
        line = nl + 1;
    }

    munmap(shm, SHM_SIZE);
    _exit(0);
}
