#include "../internal.h"

constexpr size_t strlen(const char *s)
{
        size_t l = 0;

        while (*s++)
                ++l;

        return l;
}
