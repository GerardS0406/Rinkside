// Compile the shared league patches against the newer Metal SDK. Keep the
// spelling changes local to the generated code, after all its headers.
#include "generated/default/nhllegacy_init.h"
#include "online/client/gm-connected/gmc32.h"
#include "offline/mods/mods.h"
#include <simde/x86/sse2.h>

#define compare Compare
#define disableFlushMode DisableFlushMode
#include "online/client/gm-connected/gmc32_patched.gen.cpp"
#undef disableFlushMode
#undef compare
