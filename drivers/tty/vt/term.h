#pragma once

#include <crater/types.h>

void vt_tty_init(void);
void vt_term_write(const char* buf, size_t count);
