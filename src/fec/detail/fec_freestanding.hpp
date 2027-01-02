#pragma once
#include <stdint.h>
#include <stddef.h>
#include <limits.h>
extern "C" {
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
}
namespace std {
template<bool, class T, class F> struct conditional { using type = T; };
template<class T, class F> struct conditional<false,T,F> { using type = F; };
template<bool B, class T, class F> using conditional_t = typename conditional<B,T,F>::type;
inline int popcount(uint64_t x) {return __builtin_popcountll(x);}
using ::memcmp;
using ::memcpy;
using ::memmove;
using ::memset;
enum class endian { little = 0, big = 1, native = little };
template <class T> constexpr T clamp(T x, T a, T b) {
    return x < a ? a : x > b ? b : x;
}
inline unsigned countr_zero(uint64_t x) {
    return __builtin_ctzll(x);
}
inline uint64_t rotr(uint64_t x, int n) {
    return __builtin_rotateright64(x, n);
}

template <class A> struct initializer_list {
    const A *p;
    size_t n;
    const A *begin() const { return p; }
    const A *end() const { return p + n; }
};
template <class A> constexpr A min(A a, A b) {
    return a < b ? a : b;
}
template <class A> constexpr A max(A a, A b) {
    return a > b ? a : b;
}
template <class A> constexpr A min(initializer_list<A> xs) {
    A a = *xs.begin();
    for (A x : xs)
        a = min(a, x);
    return a;
}
template <class A> void swap(A &a, A &b) {
    A c = a;
    a = b;
    b = c;
}
template <class A, class B> static void fill_n(A *p, int n, B x) {
    while (n--)
        *p++ = x;
}
template <class A> void copy_n(A *p, int n, A *q) {
    while (n--)
        *q++ = *p++;
}
template <class A> static A *min_element(A *p, A *end) {
    A *q = p;
    while (++p < end)
        if (*p < *q)
            q = p;
    return q;
}
template <class A, class B> struct pair {
    A first;
    B second;
    pair(A a, B b) : first(a), second(b) {}
};
inline int abs(int x) {
    return x < 0 ? -x : x;
}
} // namespace std
