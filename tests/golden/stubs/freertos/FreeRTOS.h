#pragma once
#include <stdio.h>
#include <stdint.h>

/* Critical sections: every golden harness is single-threaded. */
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(mux) ((void)(mux))
#define portEXIT_CRITICAL(mux) ((void)(mux))
