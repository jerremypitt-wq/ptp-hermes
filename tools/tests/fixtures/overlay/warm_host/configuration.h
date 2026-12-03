#pragma once
// Host-only configuration for the pinned SafeFile and WarmStore fragments.
template <typename... Args> inline void logSink(const char *, Args &&...) {}
#define LOG_DEBUG(...) logSink(__VA_ARGS__)
#define LOG_INFO(...) logSink(__VA_ARGS__)
#define LOG_WARN(...) logSink(__VA_ARGS__)
#define LOG_ERROR(...) logSink(__VA_ARGS__)
