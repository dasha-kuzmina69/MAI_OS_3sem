#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define SHM_SIZE 65536

typedef struct {
    size_t len;
    int error;          /* 0 — ок, 1 — деление на 0 или ошибка в child */
    char data[];        /* гибкий массив для вывода результатов */
} SharedBuf;

static void print_str(int fd, const char *s) {
    (void)write(fd, s, strlen(s));
}

static void die(const char *msg) {
    print_str(2, msg);
    print_str(2, "\n");
    _exit(1);
}

int main(void) {
    char filename[256];
    ssize_t n = read(0, filename, sizeof(filename) - 1);
    if (n <= 0) die("Ошибка чтения имени файла");
    filename[n] = '\0';
    filename[strcspn(filename, "\r\n")] = '\0';

    int file_fd = open(filename, O_RDONLY);
    if (file_fd < 0) die("Не удалось открыть входной файл");

    /* Уникальное имя POSIX shared memory объекта */
    char shm_name[64];
    snprintf(shm_name, sizeof(shm_name), "/os_lab3_shm_%ld", (long)getpid());

    int shm_fd = shm_open(shm_name, O_CREAT | O_EXCL | O_RDWR, 0600);
    if (shm_fd < 0) {
        close(file_fd);
        die("Ошибка shm_open");
    }

    if (ftruncate(shm_fd, SHM_SIZE) < 0) {
        close(shm_fd);
        shm_unlink(shm_name);
        close(file_fd);
        die("Ошибка ftruncate");
    }

    SharedBuf *shm = mmap(NULL, SHM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
    if (shm == MAP_FAILED) {
        close(shm_fd);
        shm_unlink(shm_name);
        close(file_fd);
        die("Ошибка mmap");
    }

    shm->len = 0;
    shm->error = 0;

    pid_t pid = fork();
    if (pid < 0) {
        munmap(shm, SHM_SIZE);
        close(shm_fd);
        shm_unlink(shm_name);
        close(file_fd);
        die("Ошибка fork");
    }

    if (pid == 0) {
        /* Дочерний процесс: stdin <- файл, имя shm передаём в argv[1] */
        if (dup2(file_fd, 0) < 0) _exit(1);
        close(file_fd);
        close(shm_fd); /* child откроет shm сам по имени через shm_open */
        munmap(shm, SHM_SIZE);

        char *argv[] = {"./child", shm_name, NULL};
        execve("./child", argv, NULL);
        print_str(2, "Ошибка execve\n");
        _exit(1);
    }

    close(file_fd);

    int status = 0;
    if (waitpid(pid, &status, 0) < 0) {
        munmap(shm, SHM_SIZE);
        close(shm_fd);
        shm_unlink(shm_name);
        die("Ошибка waitpid");
    }

    /* Выводим всё, что child успел записать в общую память */
    if (shm->len > 0) {
        size_t max_data = SHM_SIZE - sizeof(SharedBuf);
        size_t to_write = shm->len < max_data ? shm->len : max_data;
        (void)write(1, shm->data, to_write);
    }

    int child_err = shm->error;

    /* Освобождаем ресурсы */
    munmap(shm, SHM_SIZE);
    close(shm_fd);
    shm_unlink(shm_name);

    if (child_err || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return 1;
    }

    return 0;
}
