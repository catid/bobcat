// Bobcat 1.0 freestanding memory primitives
#include <stddef.h>
#include <stdint.h>
#ifdef NDEBUG
#error Assertions required
#endif
extern "C" {
void *memset(void *p, int c, size_t n) {
    return __builtin_memset(p, c, n);
}
void *memcpy(void *p, const void *q, size_t n) {
    return __builtin_memcpy(p, q, n);
}
void *memmove(void *p, const void *q, size_t n) {
    return __builtin_memmove(p, q, n);
}
int memcmp(const void *p, const void *q, size_t n) {
    auto a = static_cast<const uint8_t *>(p), b = static_cast<const uint8_t *>(q);
    for (size_t i = 0; i < n; i++)
        if (a[i] != b[i])
            return int(a[i]) - b[i];
    return 0;
}
}
