#pragma once

#include <crater/compiler.h>
#include <crater/types.h>

/**
 * @brief Check if in a kernel panic
 *
 * This only returns true after all other CPU's have been stopped.
 *
 * @retval true In a kernel panic
 * @retval false Not in a kernel panic
 */
bool in_panic(void);

__attribute__((format(printf, 1, 2)))
_Noreturn void panic(const char* fmt, ...);

#define bug(c) \
	do { \
		if (unlikely(!!(c))) \
			panic("%s:%d: %s bug!", __FILE__, __LINE__, #c); \
	} while (0)
