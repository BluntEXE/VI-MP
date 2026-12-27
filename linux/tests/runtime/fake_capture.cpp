// SPDX-License-Identifier: GPL-3.0-or-later
// No audio hardware: a connected mic that never supplies a single sample. These two
// fixture DSOs are visible only inside the test child's private LD_LIBRARY_PATH.
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
extern "C" {
int token;
void* pa_mainloop_new() { return &token; }
void pa_mainloop_free(void*) {}
void* pa_mainloop_get_api(void*) { return &token; }
int pa_mainloop_iterate(void*, int block, int*) { if (block) std::abort(); return 0; }
void* pa_context_new(void*, const char*) { return &token; }
int pa_context_connect(void*, const char*, int, const void*) { return 0; }
int pa_context_get_state(const void*) { return 4; }
void pa_context_disconnect(void*) {}
void pa_context_unref(void*) {}
void* pa_stream_new(void*, const char*, const void*, const void*) { return &token; }
int pa_stream_connect_record(void*, const char*, const void*, int) { return 0; }
int pa_stream_get_state(const void*) { return 2; }
int pa_stream_peek(void*, const void** data, size_t* size) { *data=nullptr; *size=0; return 0; }
int pa_stream_drop(void*) { std::abort(); }
void pa_stream_unref(void*) {}
int snd_pcm_open(void** p, const char*, int, int flags) { if (!(flags & 1)) std::abort(); *p = &token; return 0; }
int snd_pcm_set_params(void*, int, int, unsigned, unsigned, int, unsigned) { return 0; }
long snd_pcm_readi(void*, void*, unsigned long) { return -EAGAIN; }
int snd_pcm_recover(void*, int, int) { std::abort(); }
int snd_pcm_close(void*) { return 0; }
}
