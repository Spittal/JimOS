#include "test.h"

int test_failures;
int test_run_place;

void test_print_int(int64_t value)
{
    char digits[21];
    int count = 0;
    uint64_t magnitude = value < 0 ? (uint64_t)0 - (uint64_t)value : (uint64_t)value;
    do {
        digits[count++] = (char)('0' + magnitude % 10u);
        magnitude /= 10u;
    } while (magnitude);
    char text[23];
    int at = 0;
    if (value < 0) {
        text[at++] = '-';
    }
    while (count) {
        text[at++] = digits[--count];
    }
    text[at] = '\0';
    test_print(text);
}

void test_print_hex(uint32_t value)
{
    char text[11] = "0x";
    for (int i = 0; i < 8; i++) {
        text[2 + i] = "0123456789abcdef"[(value >> (28 - 4 * i)) & 0xFu];
    }
    text[10] = '\0';
    test_print(text);
}

void test_fail_at(const char *file, int line, const char *expression)
{
    test_failures++;
    test_print("FAIL ");
    test_print(file);
    test_print(":");
    test_print_int(line);
    test_print(": ");
    test_print(expression);
    test_print("\n");
}

void test_fail_int(const char *file, int line, const char *expression, int64_t got, int64_t want)
{
    test_fail_at(file, line, expression);
    test_print("     got ");
    test_print_int(got);
    test_print(", want ");
    test_print_int(want);
    test_print("\n");
}

int test_summary(void)
{
    test_print(test_failures ? "FAILED\n" : "ok\n");
    return test_failures ? 1 : 0;
}

uint32_t test_hash_stereo(uint32_t hash, const int32_t *left, const int32_t *right, uint32_t frames)
{
    for (uint32_t n = 0; n < frames; n++) {
        uint32_t samples[2] = { (uint32_t)left[n], (uint32_t)right[n] };
        for (int c = 0; c < 2; c++) {
            for (int byte = 0; byte < 4; byte++) {
                hash ^= (samples[c] >> (8 * byte)) & 0xFFu;
                hash *= 16777619u;
            }
        }
    }
    return hash;
}
