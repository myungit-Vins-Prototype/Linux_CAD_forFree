#include "fk_cancel.h"

#if defined(__MINGW32__)
namespace ForgeCad::Kernel {
thread_local CancellationToken currentCancellation;
}
#endif
