// MSVC's <sys/utime.h>. Newlib has a file of that name too, Linux does not.
#pragma once
#if __has_include_next(<sys/utime.h>)
#include_next <sys/utime.h>
#endif
#include <windows.h>
