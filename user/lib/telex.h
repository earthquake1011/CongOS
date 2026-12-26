// Vietnamese Telex as people know it from UniKey. See telex.c.
#pragma once
#include "u.h"
int telex_word(const char *raw, int n, u32 *out);                    // what the keys of one word stand for
int telex_key(int c, int *del, u32 *out);                            // a letter was pressed: take back *del characters and write the ones in out (room for 64); returns how many
void telex_back(void);                                               // Backspace was pressed
void telex_break(bool visible);                                      // any other key: a character that ends the word, or something that may move the cursor
