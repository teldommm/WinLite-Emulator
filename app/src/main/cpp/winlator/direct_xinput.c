#include <fcntl.h>
#include <jni.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

/* Paired with winlite-xinput/src/reader.rs. One Android writer, multiple Wine DLL readers. */
enum {
    FILE_BYTES = 4096, HEADER_BYTES = 256, COPY_BYTES = 128, COPY_COUNT = 4,
    RETIRED = 48 / 4, PUBLISHED = 68 / 4,
    COPY_PUBLISH = 0, COPY_FLAGS = 1, COPY_UNPLUGS = 2,
    COPY_BUTTONS = 4, COPY_AXES = 15, BUTTON_COUNT = 11, AXIS_COUNT = 8,
};

typedef _Atomic uint32_t Word;
_Static_assert(sizeof(Word) == 4, "The slot format uses 32-bit words");
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "Shared slot words must be lock-free");

static void put(Word *word, uint32_t value) {
    atomic_store_explicit(word, value, memory_order_relaxed);
}

static uint32_t get(Word *word) {
    return atomic_load_explicit(word, memory_order_relaxed);
}

static Word *copy_at(Word *map, uint32_t published) {
    return map + (HEADER_BYTES + (published % COPY_COUNT) * COPY_BYTES) / sizeof(Word);
}

JNIEXPORT jlong JNICALL
Java_com_winlator_cmod_inputcontrols_DirectXInputSlots_nativeOpen(JNIEnv *env, jclass type,
                                                                 jstring path, jint slot) {
    const char *name = (*env)->GetStringUTFChars(env, path, NULL);
    if (!name) return 0;
    int fd = open(name, O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW | O_RDWR, 0600);
    (*env)->ReleaseStringUTFChars(env, path, name);
    if (fd < 0) return 0;

    Word *map = MAP_FAILED;
    if (ftruncate(fd, FILE_BYTES) == 0) {
        map = mmap(NULL, FILE_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    }
    close(fd);
    if (map == MAP_FAILED) return 0;

    struct timespec now = {0};
    clock_gettime(CLOCK_MONOTONIC, &now);
    put(&map[2], 1);                 /* ABI major */
    put(&map[4], FILE_BYTES);
    put(&map[5], HEADER_BYTES);
    put(&map[6], COPY_BYTES);
    put(&map[7], COPY_COUNT);
    put(&map[8], 256);               /* unused journal capacity in the shared ABI */
    put(&map[9], (uint32_t)slot);
    put(&map[10], (uint32_t)now.tv_nsec + 1);
    put(&map[11], (uint32_t)now.tv_sec ^ (uint32_t)getpid());
    put(&map[13], (uint32_t)getpid());
    put(&map[1], 0x31455449);        /* ITE1 */
    atomic_store_explicit(&map[0], 0x4c4e4957, memory_order_release); /* WINL */
    return (jlong)(intptr_t)map;
}

JNIEXPORT void JNICALL
Java_com_winlator_cmod_inputcontrols_DirectXInputSlots_nativePublish(
        JNIEnv *env, jclass type, jlong handle, jboolean connected, jint buttons,
        jint lx, jint ly, jint rx, jint ry, jint lt, jint rt, jint hat_x, jint hat_y) {
    Word *map = (Word *)(intptr_t)handle;
    uint32_t published = get(&map[PUBLISHED]);
    Word *prev = copy_at(map, published) + 1;
    uint32_t flags = connected ? 1 : 0;
    uint32_t prev_flags = get(&prev[COPY_FLAGS]);
    uint32_t unplug = get(&prev[COPY_UNPLUGS]) + (prev_flags != 0 && flags == 0);
    /* WinLite has L3/R3 at 8/9. The shared format reserves 8 for Guide. */
    uint32_t pressed = ((uint32_t)buttons & 0xff) | (((uint32_t)buttons & 0x300) << 1);
    const jint axes[AXIS_COUNT] = {lx, ly, rx, ry, lt, rt, hat_x, hat_y};
    uint32_t counts[BUTTON_COUNT];
    bool changed = flags != prev_flags;
    for (unsigned i = 0; i < BUTTON_COUNT; ++i) {
        uint32_t count = get(&prev[COPY_BUTTONS + i]);
        counts[i] = count + ((count ^ (pressed >> i)) & 1);
        changed |= counts[i] != count;
    }
    for (unsigned i = 0; i < AXIS_COUNT; ++i) {
        changed |= get(&prev[COPY_AXES + i]) != (uint32_t)axes[i];
    }
    if (!changed) return;

    uint32_t next = published + 1;
    Word *copy = copy_at(map, next);
    uint32_t seq = get(copy);
    put(copy, seq + 1);
    atomic_thread_fence(memory_order_seq_cst);
    Word *data = copy + 1;
    put(&data[COPY_PUBLISH], next);
    put(&data[COPY_FLAGS], flags);
    put(&data[COPY_UNPLUGS], unplug);
    for (unsigned i = 0; i < BUTTON_COUNT; ++i) put(&data[COPY_BUTTONS + i], counts[i]);
    for (unsigned i = 0; i < AXIS_COUNT; ++i) put(&data[COPY_AXES + i], (uint32_t)axes[i]);
    atomic_store_explicit(copy, seq + 2, memory_order_release);
    atomic_store_explicit(&map[PUBLISHED], next, memory_order_release);
}

JNIEXPORT void JNICALL
Java_com_winlator_cmod_inputcontrols_DirectXInputSlots_nativeClose(JNIEnv *env, jclass type,
                                                                  jlong handle) {
    Word *map = (Word *)(intptr_t)handle;
    atomic_store_explicit(&map[RETIRED], 1, memory_order_release);
    munmap(map, FILE_BYTES);
}
