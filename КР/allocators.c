#define _POSIX_C_SOURCE 199309L
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <sys/mman.h>

// Выравнивание по 8 байт для корректной работы на 64-битных системах
#define ALIGNMENT 8
#define ALIGN(size) (((size) + (ALIGNMENT - 1)) & ~(ALIGNMENT - 1))

// ОБЩИЙ ИНТЕРФЕЙС 
typedef struct Allocator Allocator;

typedef struct {
    void* (*alloc_fn)(Allocator* allocator, size_t block_size);
    void* (*free_fn)(Allocator* allocator, void* block);
    size_t (*used_memory_fn)(Allocator* allocator);
} AllocatorVTable;

struct Allocator {
    AllocatorVTable vtable;
    void* memory_start;
    size_t memory_size;
    void* impl; // указатель на внутреннее состояние конкретного аллокатора
};

void* alloc(Allocator* allocator, size_t block_size) {
    return allocator->vtable.alloc_fn(allocator, block_size);
}

void* my_free(Allocator* allocator, void* block) {
    return allocator->vtable.free_fn(allocator, block);
}

// АЛЛОКАТОР 1: Списки свободных блоков (First-Fit / Первое подходящее)

typedef struct FFBlock {
    size_t size;          // размер полезной нагрузки (без заголовка)
    int is_free;          // 1 - свободен, 0 - занят
    struct FFBlock* next; // следующий блок в списке
} FFBlock;

typedef struct {
    FFBlock* head;
} FFState;

static void* ff_alloc(Allocator* allocator, size_t block_size) {
    if (block_size == 0) return NULL;
    size_t aligned_size = ALIGN(block_size);
    FFState* state = (FFState*)allocator->impl;
    FFBlock* curr = state->head;

    // Ищем ПЕРВЫЙ подходящий свободный блок
    while (curr != NULL) {
        if (curr->is_free && curr->size >= aligned_size) {
            // Если блок сильно больше нужного — разбиваем его на два
            if (curr->size >= aligned_size + sizeof(FFBlock) + ALIGNMENT) {
                FFBlock* new_block = (FFBlock*)((char*)(curr + 1) + aligned_size);
                new_block->size = curr->size - aligned_size - sizeof(FFBlock);
                new_block->is_free = 1;
                new_block->next = curr->next;

                curr->size = aligned_size;
                curr->next = new_block;
            }
            curr->is_free = 0;
            return (void*)(curr + 1);
        }
        curr = curr->next;
    }
    return NULL; // нет свободного места
}

static void* ff_free(Allocator* allocator, void* block) {
    if (!block) return NULL;
    FFBlock* header = ((FFBlock*)block) - 1;
    header->is_free = 1;

    // Слияние соседних свободных блоков (coalescing), чтобы бороться с фрагментацией
    FFState* state = (FFState*)allocator->impl;
    FFBlock* curr = state->head;
    while (curr != NULL && curr->next != NULL) {
        if (curr->is_free && curr->next->is_free) {
            curr->size += sizeof(FFBlock) + curr->next->size;
            curr->next = curr->next->next;
        } else {
            curr = curr->next;
        }
    }
    return NULL;
}

static size_t ff_used_memory(Allocator* allocator) {
    FFState* state = (FFState*)allocator->impl;
    size_t used = 0;
    for (FFBlock* curr = state->head; curr != NULL; curr = curr->next) {
        if (!curr->is_free) used += curr->size;
    }
    return used;
}

Allocator* createFirstFitAllocator(void* realMemory, size_t memory_size) {
    if (memory_size < sizeof(Allocator) + sizeof(FFState) + sizeof(FFBlock) + ALIGNMENT) {
        return NULL;
    }
    Allocator* a = (Allocator*)realMemory;
    FFState* state = (FFState*)((char*)realMemory + sizeof(Allocator));
    FFBlock* first = (FFBlock*)((char*)state + sizeof(FFState));

    first->size = memory_size - sizeof(Allocator) - sizeof(FFState) - sizeof(FFBlock);
    first->is_free = 1;
    first->next = NULL;

    state->head = first;
    a->memory_start = realMemory;
    a->memory_size = memory_size;
    a->impl = state;
    a->vtable.alloc_fn = ff_alloc;
    a->vtable.free_fn = ff_free;
    a->vtable.used_memory_fn = ff_used_memory;
    return a;
}

// АЛЛОКАТОР 2: Алгоритм Мак-Кьюзи–Кэрелса (McKusick-Karels)
// Память делится на страницы (4096 байт). Каждая страница хранит блоки одного
// класса размера (степени двойки: 16, 32, 64, ..., 2048).
#define MK_PAGE_SIZE 4096
#define MK_MIN_POWER 4   // 2^4 = 16 байт
#define MK_MAX_POWER 11  // 2^11 = 2048 байт
#define MK_NUM_CLASSES (MK_MAX_POWER - MK_MIN_POWER + 1)

typedef struct MKFreeNode {
    struct MKFreeNode* next;
} MKFreeNode;

typedef struct {
    MKFreeNode* free_lists[MK_NUM_CLASSES];
    uint8_t* page_classes; // массив: какой класс размера у каждой страницы (0xFF = свободна)
    size_t num_pages;
    void* pages_start;
    size_t used_bytes;
} MKState;

static int mk_get_class(size_t size) {
    size_t min_size = 1 << MK_MIN_POWER;
    if (size < min_size) size = min_size;
    int cls = 0;
    size_t block = min_size;
    while (block < size && cls < MK_NUM_CLASSES - 1) {
        block <<= 1;
        cls++;
    }
    if (block < size) return -1; // больше половины страницы — не поддерживаем в базовой версии
    return cls;
}

static void* mk_alloc(Allocator* allocator, size_t block_size) {
    if (block_size == 0) return NULL;
    MKState* state = (MKState*)allocator->impl;
    int cls = mk_get_class(block_size);
    if (cls == -1) return NULL;

    size_t bsize = (size_t)1 << (MK_MIN_POWER + cls);

    // Если в списке этого класса нет свободных блоков — берём новую страницу
    if (state->free_lists[cls] == NULL) {
        size_t page_idx = 0;
        while (page_idx < state->num_pages && state->page_classes[page_idx] != 0xFF) {
            page_idx++;
        }
        if (page_idx >= state->num_pages) return NULL; // кончились страницы

        state->page_classes[page_idx] = (uint8_t)cls;
        char* page_ptr = (char*)state->pages_start + page_idx * MK_PAGE_SIZE;

        // Нарезаем страницу на блоки размера bsize и добавляем в список
        size_t count = MK_PAGE_SIZE / bsize;
        for (size_t i = 0; i < count; i++) {
            MKFreeNode* node = (MKFreeNode*)(page_ptr + i * bsize);
            node->next = state->free_lists[cls];
            state->free_lists[cls] = node;
        }
    }

    MKFreeNode* res = state->free_lists[cls];
    state->free_lists[cls] = res->next;
    state->used_bytes += bsize;
    return (void*)res;
}

static void* mk_free(Allocator* allocator, void* block) {
    if (!block) return NULL;
    MKState* state = (MKState*)allocator->impl;
    size_t offset = (char*)block - (char*)state->pages_start;
    size_t page_idx = offset / MK_PAGE_SIZE;
    if (page_idx >= state->num_pages) return NULL;

    int cls = state->page_classes[page_idx];
    size_t bsize = (size_t)1 << (MK_MIN_POWER + cls);

    MKFreeNode* node = (MKFreeNode*)block;
    node->next = state->free_lists[cls];
    state->free_lists[cls] = node;
    state->used_bytes -= bsize;
    return NULL;
}

static size_t mk_used_memory(Allocator* allocator) {
    return ((MKState*)allocator->impl)->used_bytes;
}

Allocator* createMcKusickKarelsAllocator(void* realMemory, size_t memory_size) {
    Allocator* a = (Allocator*)realMemory;
    MKState* state = (MKState*)((char*)realMemory + sizeof(Allocator));
    memset(state, 0, sizeof(MKState));

    char* after_state = (char*)state + sizeof(MKState);
    size_t remaining = memory_size - (after_state - (char*)realMemory);

    // Оцениваем количество страниц по MK_PAGE_SIZE
    size_t approx_pages = remaining / (MK_PAGE_SIZE + 1);
    state->page_classes = (uint8_t*)after_state;
    memset(state->page_classes, 0xFF, approx_pages);

    // Выравниваем начало страниц по границе 4096 байт
    uintptr_t raw_start = (uintptr_t)(after_state + approx_pages);
    uintptr_t aligned_start = (raw_start + MK_PAGE_SIZE - 1) & ~(uintptr_t)(MK_PAGE_SIZE - 1);
    state->pages_start = (void*)aligned_start;

    size_t usable = ((char*)realMemory + memory_size) - (char*)state->pages_start;
    state->num_pages = usable / MK_PAGE_SIZE;

    a->memory_start = realMemory;
    a->memory_size = memory_size;
    a->impl = state;
    a->vtable.alloc_fn = mk_alloc;
    a->vtable.free_fn = mk_free;
    a->vtable.used_memory_fn = mk_used_memory;
    return a;
}

// ТЕСТИРОВАНИЕ И ЗАМЕРЫ

static double get_time_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

void run_benchmark(const char* name, Allocator* a, size_t pool_size, int count) {
    void** ptrs = malloc(sizeof(void*) * count);
    size_t* sizes = malloc(sizeof(size_t) * count);
    size_t requested_total = 0;

    // Фиксированный seed для честного сравнения обоих аллокаторов
    srand(42);
    for (int i = 0; i < count; i++) {
        // Случайные размеры от 16 до 512 байт
        sizes[i] = 16 + (rand() % 497);
    }

    // 1. Замер скорости выделения
    double t0 = get_time_ms();
    int allocated = 0;
    for (int i = 0; i < count; i++) {
        ptrs[i] = alloc(a, sizes[i]);
        if (ptrs[i]) {
            requested_total += sizes[i];
            allocated++;
        }
    }
    double t1 = get_time_ms();

    size_t actual_used = a->vtable.used_memory_fn(a);
    double utilization = actual_used > 0 ? (double)requested_total / (double)actual_used * 100.0 : 0.0;

    // 2. Замер скорости освобождения
    double t2 = get_time_ms();
    for (int i = 0; i < count; i++) {
        if (ptrs[i]) my_free(a, ptrs[i]);
    }
    double t3 = get_time_ms();

    printf("=== %s ===\n", name);
    printf("  Успешно выделено блоков: %d / %d\n", allocated, count);
    printf("  Запрошено байт:          %zu\n", requested_total);
    printf("  Фактически занято байт:  %zu\n", actual_used);
    printf("  Фактор использования:    %.2f%%\n", utilization);
    printf("  Время выделения:         %.3f мс\n", t1 - t0);
    printf("  Время освобождения:      %.3f мс\n\n", t3 - t2);

    free(ptrs);
    free(sizes);
}

int main(void) {
    // 16 МБ выделяем напрямую у ядра через mmap (как требует условие)
    size_t pool_size = 16 * 1024 * 1024;
    int num_blocks = 20000;

    void* mem1 = mmap(NULL, pool_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    void* mem2 = mmap(NULL, pool_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem1 == MAP_FAILED || mem2 == MAP_FAILED) {
        perror("mmap");
        return 1;
    }

    Allocator* ff = createFirstFitAllocator(mem1, pool_size);
    Allocator* mk = createMcKusickKarelsAllocator(mem2, pool_size);

    run_benchmark("First-Fit (списки свободных блоков)", ff, pool_size, num_blocks);
    run_benchmark("McKusick-Karels (Мак-Кьюзи-Кэрелс)", mk, pool_size, num_blocks);

    munmap(mem1, pool_size);
    munmap(mem2, pool_size);
    return 0;
}
