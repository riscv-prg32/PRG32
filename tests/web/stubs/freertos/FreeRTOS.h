#pragma once
/* The critical section behind prg32_port_lock(); web_test.c checks that the
 * calls are paired and never nested. */
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
void test_lock(portMUX_TYPE *mux);
void test_unlock(portMUX_TYPE *mux);
#define portENTER_CRITICAL(mux) test_lock(mux)
#define portEXIT_CRITICAL(mux) test_unlock(mux)
