#define _POSIX_C_SOURCE 200809L

#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* Минимальный размер матрицы, для которого имеет смысл отдавать ветку в отдельный поток.
   Для маленьких матриц (n < 8) создание потока дороже самого подсчёта. */
#define PAR_CUTOFF 8

/* Семафор ограничивает число ДОПОЛНИТЕЛЬНЫХ потоков (кроме main).
   Если потоков не хватает, ветка считается в текущем потоке. */
static sem_t slots;

/* Мьютекс и счётчики для проверки пикового числа потоков в рамках замера */
static pthread_mutex_t live_mu = PTHREAD_MUTEX_INITIALIZER;
static int live_threads = 1;
static int peak_threads = 1;

static void die(const char *msg)
{
    perror(msg);
    exit(1);
}

/* Монотонное время в миллисекундах (не сбивается при синхронизации часов ОС) */
static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

/* Безопасно обновляем счётчик активных потоков и запоминаем максимум */
static void note_live(int delta)
{
    pthread_mutex_lock(&live_mu);
    live_threads += delta;
    if (live_threads > peak_threads) {
        peak_threads = live_threads;
    }
    pthread_mutex_unlock(&live_mu);
}

/* Последовательное вычисление определителя по определению (разложение по 0-й строке).
   Матрица хранится одномерным массивом размера n * n: элемент (r, c) -> m[r * n + c]. */
static double det_seq(const double *m, int n)
{
    if (n == 1) {
        return m[0];
    }
    if (n == 2) {
        return m[0] * m[3] - m[1] * m[2];
    }

    double sum = 0.0;
    /* Буфер под минор (n - 1) x (n - 1) переиспользуем на каждой итерации,
       чтобы не дёргать malloc/free миллионы раз */
    double *minor = malloc((size_t)(n - 1) * (size_t)(n - 1) * sizeof(double));
    if (!minor) {
        die("malloc");
    }

    for (int col = 0; col < n; col++) {
        /* Строим минор без 0-й строки и col-го столбца */
        int idx = 0;
        for (int r = 1; r < n; r++) {
            const double *row = m + (size_t)r * (size_t)n;
            for (int c = 0; c < n; c++) {
                if (c == col) {
                    continue;
                }
                minor[idx++] = row[c];
            }
        }

        double sign = (col % 2 == 0) ? 1.0 : -1.0;
        double cofactor = sign * m[col] * det_seq(minor, n - 1);
        sum += cofactor;
    }

    free(minor);
    return sum;
}

/* Аргументы для воркера, который считает одно слагаемое разложения по 0-й строке */
typedef struct {
    const double *matrix;
    int n;
    int col;
    double result;
} DetTask;

static double det_par_internal(const double *m, int n, int allow_spawn);

static void *det_worker(void *arg)
{
    DetTask *task = (DetTask *)arg;

    /* Формируем минор (n - 1) x (n - 1) для своего столбца col */
    int sub_n = task->n - 1;
    double *minor = malloc((size_t)sub_n * (size_t)sub_n * sizeof(double));
    if (!minor) {
        die("malloc");
    }

    int idx = 0;
    for (int r = 1; r < task->n; r++) {
        const double *row = task->matrix + (size_t)r * (size_t)task->n;
        for (int c = 0; c < task->n; c++) {
            if (c == task->col) {
                continue;
            }
            minor[idx++] = row[c];
        }
    }

    double sign = (task->col % 2 == 0) ? 1.0 : -1.0;
    /* Внутри воркера тоже разрешаем распараллеливание, если хватит слотов */
    double sub_det = det_par_internal(minor, sub_n, 1);
    task->result = sign * task->matrix[task->col] * sub_det;

    free(minor);
    return NULL;
}

static double det_par_internal(const double *m, int n, int allow_spawn)
{
    if (!allow_spawn || n < PAR_CUTOFF) {
        return det_seq(m, n);
    }

    DetTask *tasks = calloc((size_t)n, sizeof(DetTask));
    pthread_t *threads = calloc((size_t)n, sizeof(pthread_t));
    int *spawned = calloc((size_t)n, sizeof(int));
    if (!tasks || !threads || !spawned) {
        die("calloc");
    }

    double total = 0.0;

    /* Запускаем задачи по столбцам 0..n-1.
       sem_trywait не блокирует текущий поток: если свободных слотов нет,
       посчитаем этот столбец синхронно в текущем потоке. */
    for (int col = 0; col < n; col++) {
        tasks[col].matrix = m;
        tasks[col].n = n;
        tasks[col].col = col;

        if (sem_trywait(&slots) == 0) {
            if (pthread_create(&threads[col], NULL, det_worker, &tasks[col]) == 0) {
                spawned[col] = 1;
                note_live(1);
            } else {
                /* Не удалось создать поток — возвращаем слот и считаем сами */
                sem_post(&slots);
                det_worker(&tasks[col]);
                total += tasks[col].result;
            }
        } else {
            det_worker(&tasks[col]);
            total += tasks[col].result;
        }
    }

    /* Ждём завершения всех порождённых потоков и возвращаем слоты в семафор */
    for (int col = 0; col < n; col++) {
        if (spawned[col]) {
            pthread_join(threads[col], NULL);
            note_live(-1);
            sem_post(&slots);
            total += tasks[col].result;
        }
    }

    free(tasks);
    free(threads);
    free(spawned);
    return total;
}

static void usage(const char *argv0)
{
    fprintf(stderr,
            "Использование: %s -t <потоки> [-n <размер_матрицы>] [-s <seed>]\n"
            "Без -n матрица читается из stdin: сначала n, затем n*n чисел\n",
            argv0);
}

int main(int argc, char **argv)
{
    int max_threads = 0;
    int n = 0;
    int have_n = 0;
    unsigned seed = (unsigned)time(NULL);

    /* Разбор аргументов командной строки */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) {
            max_threads = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-n") == 0 && i + 1 < argc) {
            n = atoi(argv[++i]);
            have_n = 1;
        } else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc) {
            seed = (unsigned)atoi(argv[++i]);
        } else {
            usage(argv[0]);
            return 1;
        }
    }

    if (max_threads < 1) {
        usage(argv[0]);
        return 1;
    }

    double *matrix = NULL;
    if (have_n) {
        if (n < 1) {
            fprintf(stderr, "n должно быть >= 1\n");
            return 1;
        }
        matrix = malloc((size_t)n * (size_t)n * sizeof(double));
        if (!matrix) {
            die("malloc");
        }
        srand(seed);
        /* Небольшие значения в [-2, 2], чтобы числа не раздувались слишком сильно */
        for (int i = 0; i < n * n; i++) {
            matrix[i] = (double)((rand() % 5) - 2);
        }
    } else {
        if (scanf("%d", &n) != 1 || n < 1) {
            fprintf(stderr, "ожидался размер матрицы n\n");
            return 1;
        }
        matrix = malloc((size_t)n * (size_t)n * sizeof(double));
        if (!matrix) {
            die("malloc");
        }
        for (int i = 0; i < n * n; i++) {
            if (scanf("%lf", &matrix[i]) != 1) {
                fprintf(stderr, "не хватает элементов матрицы\n");
                free(matrix);
                return 1;
            }
        }
    }

    /* Главный поток уже есть, поэтому дополнительных слотов max_threads - 1 */
    if (sem_init(&slots, 0, (unsigned)(max_threads - 1)) != 0) {
        die("sem_init");
    }

    /* Прогрев кэша (результат отбрасываем, как в примере одногруппника) */
    volatile double warm = det_seq(matrix, n);
    (void)warm;

    /* Замер последовательной версии */
    double t_seq = now_ms();
    double det_s = det_seq(matrix, n);
    t_seq = now_ms() - t_seq;

    /* Сброс счётчиков и печать PID для проверки потоков средствами ОС */
    live_threads = 1;
    peak_threads = 1;
    fprintf(stderr, "pid=%d\n", (int)getpid());
    fflush(stderr);

    /* Замер параллельной версии */
    double t_par = now_ms();
    double det_p = det_par_internal(matrix, n, 1);
    t_par = now_ms() - t_par;

    double speedup = (t_par > 0.0) ? (t_seq / t_par) : 0.0;
    double efficiency = speedup / (double)max_threads;

    printf("n=%d max_threads=%d\n", n, max_threads);
    printf("det_seq=%.6f det_par=%.6f\n", det_s, det_p);
    printf("seq_ms=%.3f par_ms=%.3f\n", t_seq, t_par);
    printf("speedup=%.3f efficiency=%.3f peak_threads=%d\n",
           speedup, efficiency, peak_threads);

    sem_destroy(&slots);
    free(matrix);
    return 0;
}
