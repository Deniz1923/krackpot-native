#include "Backup.h"
#include <stdio.h>

void Backup(const char* src, const char* dst) {
    FILE* s = fopen(src, "rb");
    FILE* d = fopen(dst, "wb");
    if (s && d) {
        char buf[1024];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), s)) > 0) fwrite(buf, 1, n, d);
    }
    if (s) fclose(s);
    if (d) fclose(d);
}
