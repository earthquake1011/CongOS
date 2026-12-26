// notify TITLE [TEXT [ICON]]: a message in the corner of the screen, for scripts.
#include "../lib/gui.h"
int main(int c, char **v) { if (c < 2) { dprintf(2, "usage: notify TITLE [TEXT [ICON]]\n"); return 1; } notify(v[1], c > 2 ? v[2] : "", c > 3 ? v[3] : "term"); return 0; }
