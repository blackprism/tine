/* The loops of ArrayBench.tenor in C. CHECKED=1 adds the checks a safe language needs
   (non-null array, index below the length), to separate their cost from the rest. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#define N 65536
#define ROUNDS 2000
typedef struct { uint64_t length; uint16_t *data; } U16;
typedef struct { uint64_t length; int32_t *data; } I32;
typedef struct { U16 *a, *b; I32 *idx; } Bench;
#if CHECKED
static void fail(void) { fprintf(stderr, "out of bounds\n"); exit(1); }
#define AT(arr, i) (*((arr) == NULL || (uint64_t) (int64_t) (i) >= (arr)->length ? (fail(), (arr)->data) : &(arr)->data[(i)]))
#else
#define AT(arr, i) ((arr)->data[(i)])
#endif
static int64_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
__attribute__((noinline)) static int64_t seqField(Bench *m) {
    int64_t sum = 0;
    for (int r = 0; r < ROUNDS; r++) for (int32_t i = 0; i < N; i++) sum += AT(m->a, i);
    return sum;
}
__attribute__((noinline)) static int64_t seqLocal(Bench *m) {
    int64_t sum = 0; U16 *la = m->a;
    for (int r = 0; r < ROUNDS; r++) for (int32_t i = 0; i < N; i++) sum += AT(la, i);
    return sum;
}
__attribute__((noinline)) static int64_t gatherField(Bench *m) {
    int64_t sum = 0;
    for (int r = 0; r < ROUNDS; r++) for (int32_t i = 0; i < N; i++) { int32_t k = AT(m->idx, i); sum += AT(m->a, k) + AT(m->b, k); }
    return sum;
}
__attribute__((noinline)) static int64_t gatherLocal(Bench *m) {
    int64_t sum = 0; U16 *la = m->a, *lb = m->b; I32 *li = m->idx;
    for (int r = 0; r < ROUNDS; r++) for (int32_t i = 0; i < N; i++) { int32_t k = AT(li, i); sum += AT(la, k) + AT(lb, k); }
    return sum;
}
__attribute__((noinline)) static int64_t updateField(Bench *m) {
    for (int r = 0; r < ROUNDS; r++) for (int32_t i = 0; i < N; i++) { int32_t k = AT(m->idx, i); AT(m->a, k) = (uint16_t) (AT(m->a, k) + 1); }
    return AT(m->a, 7);
}
static int32_t get(Bench *m, int32_t k) { return AT(m->a, k) + AT(m->b, k); }
__attribute__((noinline)) static int64_t gatherAccessor(Bench *m) {
    int64_t sum = 0;
    for (int r = 0; r < ROUNDS; r++) for (int32_t i = 0; i < N; i++) sum += get(m, AT(m->idx, i));
    return sum;
}
static int32_t getLocal(Bench *m, int32_t k) { U16 *la = m->a, *lb = m->b; return AT(la, k) + AT(lb, k); }
__attribute__((noinline)) static int64_t gatherAccessorLocal(Bench *m) {
    int64_t sum = 0;
    for (int r = 0; r < ROUNDS; r++) for (int32_t i = 0; i < N; i++) sum += getLocal(m, AT(m->idx, i));
    return sum;
}
static void report(const char *name, int64_t nanos, int per, int64_t result) {
    int64_t accesses = (int64_t) N * ROUNDS * per;
    printf("%s %lld ps/access (%lld ms) %lld\n", name, (long long) (nanos * 1000 / accesses), (long long) (nanos / 1000000), (long long) result);
}
int main(void) {
    static U16 a, b; static I32 idx; Bench m = {&a, &b, &idx};
    a.length = b.length = idx.length = N;
    a.data = malloc(N * 2); b.data = malloc(N * 2); idx.data = malloc(N * 4);
    for (int32_t i = 0; i < N; i++) { a.data[i] = i & 1023; b.data[i] = i & 511; idx.data[i] = (int32_t) (((int64_t) i * 40503) & 65535); }
    for (int pass = 0; pass < 2; pass++) {
        int64_t t = now(), v = seqField(&m); report("seqField", now() - t, 1, v);
        t = now(); v = seqLocal(&m); report("seqLocal", now() - t, 1, v);
        t = now(); v = gatherField(&m); report("gatherField", now() - t, 3, v);
        t = now(); v = gatherLocal(&m); report("gatherLocal", now() - t, 3, v);
        t = now(); v = updateField(&m); report("updateField", now() - t, 2, v);
        t = now(); v = gatherAccessor(&m); report("gatherAccessor", now() - t, 3, v);
        t = now(); v = gatherAccessorLocal(&m); report("gatherAccessorLocal", now() - t, 3, v);
    }
    return 0;
}
