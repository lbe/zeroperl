/* zeroperl: <TargetConditionals.h> for the Apple sources. The system's header is used
   where there is one; tz_darwin.c defines what the sources need from it
   elsewhere. */
#if __has_include_next(<TargetConditionals.h>)
#include_next <TargetConditionals.h>
#endif
