#pragma once

// 排障开关：默认关闭。把 NT_TRACE_ENABLED 改成 1 重新编译，关键步骤就会逐行写到
// logs/trace.log（WriteFile 直写，进程被 __fastfail 杀掉时最后一条就是崩溃位置）。
#ifndef NT_TRACE_ENABLED
#define NT_TRACE_ENABLED 0
#endif

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace nt {

inline void trace(const char *fmt, ...)
{
#if NT_TRACE_ENABLED
    static HANDLE h = nullptr;
    if (!h) {
        char path[MAX_PATH] = {};
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        char *slash = strrchr(path, '\\');
        if (slash) {
            *(slash + 1) = 0;
            strcat_s(path, "logs\\trace.log");
        }
        h = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            h = nullptr;
    }
    if (!h)
        return;

    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    const int n = _vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt, ap);
    va_end(ap);
    if (n > 0) {
        DWORD written = 0;
        WriteFile(h, buf, DWORD(n), &written, nullptr);
        WriteFile(h, "\r\n", 2, &written, nullptr);
    }
#else
    (void)fmt;
#endif
}

} // namespace nt
