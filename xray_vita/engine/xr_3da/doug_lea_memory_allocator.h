// XR_PORT: the original bundles its own copy of Doug Lea's allocator. newlib's malloc is
// the same design, so the names lead there.
#pragma once
#include <malloc.h>
#include <stdlib.h>
#define dlmalloc malloc
#define dlfree free
#define dlrealloc realloc
#define dlmallinfo mallinfo
