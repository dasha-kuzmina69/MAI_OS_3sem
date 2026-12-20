#include <fcntl.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static void print(int fd, const char *s) {
    write(fd, s, strlen(s));
}

static void die(const char *msg) {
    print(2, msg);
    print(2, "\n");
    _exit(1);
}

int main(void) {
    char filename[256];
    ssize_t n = read(0, filename, sizeof(filename) - 1);
    if (n <= 0) die("Ошибка чтения имени файла");
    filename[n] = '\0';
    filename[strcspn(filename, "\r\n")] = '\0';

    int file_fd = open(filename, O_RDONLY);
    if (file_fd < 0) die("Не удалось открыть файл");

    int p[2];
    if (pipe(p) < 0) die("Ошибка pipe");

    pid_t pid = fork();
    if (pid < 0) die("Ошибка fork");

    if (pid == 0) {
        close(p[0]);
        dup2(file_fd, 0); /* stdin <- файл */
        dup2(p[1], 1);   /* stdout <- pipe1 */
        close(file_fd);
        close(p[1]);

        char *argv[] = {"./child", NULL};
        execve("./child", argv, NULL);
        _exit(1);
    }

    close(file_fd);
    close(p[1]); /* закрываем запись, чтобы read дождался EOF */

    char buf[512];
    while ((n = read(p[0], buf, sizeof(buf))) > 0) {
        write(1, buf, (size_t)n);
    }

    close(p[0]);
    waitpid(pid, NULL, 0);
    return 0;
}
