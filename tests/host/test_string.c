/* string.c host testi - gerçek kernel/lib/string.c
 * Özellikle yeni strlcpy/strlcat'ın sınır davranışını doğrular. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <string.h>

/* kernel string.c'nin bildirimleri include/string.h'de; ama host libc
 * ile çakışmamak için yalnız test edilenleri yeniden bildiriyoruz. */
size_t strlcpy(char* dst, const char* src, size_t size);
size_t strlcat(char* dst, const char* src, size_t size);

static int pass = 0, fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); pass++; } \
    else { printf("FAIL %s\n", msg); fail++; } \
} while (0)

int main(void) {
    char b[8];

    /* strlcpy */
    memset(b, 'X', sizeof(b));
    CHECK(strlcpy(b, "abc", sizeof(b)) == 3 && !strcmp(b, "abc"), "strlcpy kisa");
    memset(b, 'X', sizeof(b));
    CHECK(strlcpy(b, "0123456789", sizeof(b)) == 10 && !strcmp(b, "0123456"),
          "strlcpy kirpma + NUL");
    CHECK(b[7] == 0, "strlcpy son bayt NUL");
    memset(b, 'X', sizeof(b));
    CHECK(strlcpy(b, "abc", 0) == 3 && b[0] == 'X', "strlcpy size=0 dokunmaz");
    CHECK(strlcpy(b, "abc", 1) == 3 && b[0] == 0, "strlcpy size=1 sadece NUL");

    /* strlcat */
    strcpy(b, "ab");
    CHECK(strlcat(b, "cd", sizeof(b)) == 4 && !strcmp(b, "abcd"), "strlcat ekle");
    strcpy(b, "abcd");
    CHECK(strlcat(b, "efghij", sizeof(b)) == 10 && !strcmp(b, "abcdefg"),
          "strlcat kirpma");
    CHECK(b[7] == 0, "strlcat son bayt NUL");
    strcpy(b, "abc");
    /* size=0: mevcut uzunluk ölçülemez -> yalnız kaynak uzunluğu döner */
    CHECK(strlcat(b, "x", 0) == 1 && !strcmp(b, "abc"), "strlcat size=0");
    strcpy(b, "abc");
    CHECK(strlcat(b, "x", 3) == 4 && !strcmp(b, "abc"), "strlcat dolu tampon");

    /* temel fonksiyonlar */
    CHECK(strlen("hello") == 5, "strlen");
    CHECK(strcmp("a", "b") < 0 && strcmp("b", "a") > 0 && strcmp("x", "x") == 0, "strcmp");
    CHECK(strncmp("abcdef", "abcxyz", 3) == 0 && strncmp("abc", "abd", 3) != 0, "strncmp");
    char m[8] = "AAAA";
    memmove(m + 1, m, 4);
    CHECK(!memcmp(m, "AAAAA", 5), "memmove ortusen");

    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}
