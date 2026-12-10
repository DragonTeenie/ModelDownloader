#pragma once
// Host test stub for the Paper logger: prints the raw format string.
#include <cstdio>
#define LOG_INFO(str, ...) std::printf("[info] %s\n", str)
#define LOG_DEBUG(str, ...) ((void)0)
#define LOG_ERROR(str, ...) std::printf("[error] %s\n", str)
#define LOG_CRITICAL(str, ...) std::printf("[critical] %s\n", str)
