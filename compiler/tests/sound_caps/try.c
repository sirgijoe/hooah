/* What the audit must refuse. Each part is compiled alone (-DPLAY, -DRECORD, -DMIDI, -DPLAY_BY_NAME, -DRECORD_BY_NAME); it is never run. */
#include <stdint.h>
#include "hua_plugin.h"
#ifdef _WIN32
#define CALL(f) __declspec(dllimport) int __stdcall f(void)
#else
#define CALL(f) int f(void)
#endif
CALL(waveOutGetNumDevs);
CALL(waveInGetNumDevs);
CALL(midiInGetNumDevs);
#if defined(PLAY)
int32_t hp_try_go(HpCall* c) { (void)c; return waveOutGetNumDevs(); }
#elif defined(RECORD)
int32_t hp_try_go(HpCall* c) { (void)c; return waveInGetNumDevs(); }
#else
int32_t hp_try_go(HpCall* c) { (void)c; return midiInGetNumDevs(); }
#endif
