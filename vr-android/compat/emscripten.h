// Android compatibility shim so the shared OldPE web engine patches compile natively unchanged.
// EM_ASM blocks are not executed as JS; their source text is handed to a native hook that
// implements the few behaviours that matter on Android (switch account, settings getters).
#pragma once
#include <time.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
int oldpe_android_em_asm_hook(const char* code);
#ifdef __cplusplus
}
#endif

static inline double emscripten_get_now(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

#define EMSCRIPTEN_KEEPALIVE __attribute__((used))
#define EM_ASM(...) ((void)oldpe_android_em_asm_hook(#__VA_ARGS__))
#define EM_ASM_INT(...) (oldpe_android_em_asm_hook(#__VA_ARGS__))
#define EM_ASM_DOUBLE(...) ((double)oldpe_android_em_asm_hook(#__VA_ARGS__))
#define EM_BOOL int
#define EM_TRUE 1
#define EM_FALSE 0
