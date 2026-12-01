#pragma once
// TTZ_* environment switches are dev / debug tools: public builds (TTZ_PUBLIC_BUILD) never read them.
#include <cstdlib>

#if TTZ_PUBLIC_BUILD
#define TTZ_DEV_ENV(name) (static_cast<const char*>(nullptr))
#else
#define TTZ_DEV_ENV(name) std::getenv(name)
#endif
