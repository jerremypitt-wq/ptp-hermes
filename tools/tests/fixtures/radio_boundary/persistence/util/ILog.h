#pragma once
inline void gmHostLog(const char *, ...) {}
#define ILOG_INFO(...) gmHostLog(__VA_ARGS__)
#define ILOG_WARN(...) gmHostLog(__VA_ARGS__)
#define ILOG_ERROR(...) gmHostLog(__VA_ARGS__)
