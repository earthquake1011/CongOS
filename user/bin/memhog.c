#include "../lib/u.h"
int main(void) { for (;;) { char *m = mmap(0, 32 << 20, 3, 0x22, -1, 0); if ((s64)m < 0) return 1; for (u64 i = 0; i < 32 << 20; i += 4096) m[i] = 1; sleep_ms(15); } }
