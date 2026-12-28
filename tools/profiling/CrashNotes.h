#pragma once

#include <DbgHelp.h>

// The game can end without leaving any trace of why. This writes down every access violation as it happens, handled or not, and
// keeps a dump of the first few. For the private test plugin only.
namespace Bench::CrashNotes
{
    inline constexpr int kMostNotes = 24;
    inline constexpr int kMostDumps = 3;

    inline std::wstring       g_path;  // without an extension
    inline std::atomic<DWORD> g_writer{ 0 };
    inline void*              g_seen[kMostNotes]{};
    inline int                g_notes{ 0 };
    inline int                g_dumps{ 0 };

    inline void Write(HANDLE file, const char* format, auto... args) noexcept
    {
        char      line[512];
        const int length = std::snprintf(line, sizeof(line), format, args...);
        DWORD     written = 0;
        (void)WriteFile(file, line, static_cast<DWORD>(std::clamp(length, 0, static_cast<int>(sizeof(line)) - 1)), &written, nullptr);
    }

    inline void WriteAddress(HANDLE file, const char* what, const void* address) noexcept
    {
        HMODULE module = nullptr;
        char    name[MAX_PATH]{};
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                static_cast<LPCSTR>(address), &module)) {
            (void)GetModuleFileNameA(module, name, MAX_PATH);
        }
        const auto* const slash = std::strrchr(name, '\\');
        Write(file, "%s %s+0x%llX\r\n", what, slash ? slash + 1 : "?",
            static_cast<unsigned long long>(static_cast<const char*>(address) - reinterpret_cast<const char*>(module)));
    }

    inline void Note(EXCEPTION_POINTERS& info) noexcept
    {
        const auto& record = *info.ExceptionRecord;
        const auto seenEnd = std::begin(g_seen) + g_notes;
        if (g_notes == kMostNotes || std::find(std::begin(g_seen), seenEnd, record.ExceptionAddress) != seenEnd) {
            return;
        }
        g_seen[g_notes++] = record.ExceptionAddress;

        const HANDLE file = CreateFileW((g_path + L".txt").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            return;
        }
        SYSTEMTIME now;
        GetLocalTime(&now);
        const auto& c = *info.ContextRecord;
        Write(file, "\r\n[%02u:%02u:%02u.%03u] thread %lu code 0x%08lX access %llu at 0x%llX\r\n", now.wHour, now.wMinute, now.wSecond,
            now.wMilliseconds, GetCurrentThreadId(), record.ExceptionCode, record.ExceptionInformation[0], record.ExceptionInformation[1]);
        Write(file, "rax %016llX rbx %016llX rcx %016llX rdx %016llX rsi %016llX rdi %016llX\r\n", c.Rax, c.Rbx, c.Rcx, c.Rdx, c.Rsi, c.Rdi);
        Write(file, "r8  %016llX r9  %016llX r10 %016llX r11 %016llX r12 %016llX r13 %016llX\r\n", c.R8, c.R9, c.R10, c.R11, c.R12, c.R13);
        Write(file, "r14 %016llX r15 %016llX rbp %016llX rsp %016llX\r\n", c.R14, c.R15, c.Rbp, c.Rsp);
        WriteAddress(file, "at", record.ExceptionAddress);
        void*      frames[62]{};
        const auto count = RtlCaptureStackBackTrace(0, static_cast<DWORD>(std::size(frames)), frames, nullptr);
        for (int i = 0; i < count; ++i) {
            WriteAddress(file, "  ", frames[i]);
        }
        (void)FlushFileBuffers(file);

        // Only while the airlock is being watched, so that what the game does while it starts does not use them up.
        const auto request = g_capture ? InterlockedCompareExchange(&g_capture->request, 0, 0) : 0;
        if ((request == 13 || request == 14) && g_dumps < kMostDumps) {
            const auto   path = g_path + L"-" + std::to_wstring(++g_dumps) + L".dmp";
            const HANDLE dump = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
            if (dump != INVALID_HANDLE_VALUE) {
                MINIDUMP_EXCEPTION_INFORMATION exception{ GetCurrentThreadId(), &info, FALSE };
                const auto type = static_cast<MINIDUMP_TYPE>(MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo | MiniDumpWithDataSegs);
                const bool isWritten = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dump, type, &exception, nullptr, nullptr);
                Write(file, "dump %d: %s\r\n", g_dumps, isWritten ? "written" : "failed");
                CloseHandle(dump);
            }
        }
        CloseHandle(file);
    }

    inline LONG CALLBACK OnException(EXCEPTION_POINTERS* info) noexcept
    {
        const auto code = info->ExceptionRecord->ExceptionCode;
        if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_IN_PAGE_ERROR) {
            return EXCEPTION_CONTINUE_SEARCH;
        }
        const DWORD self = GetCurrentThreadId();
        if (g_writer.load() == self) {
            return EXCEPTION_CONTINUE_SEARCH;
        }
        // Another thread that fails too must not end the game before the first one is written down.
        for (DWORD nobody = 0; !g_writer.compare_exchange_strong(nobody, self); nobody = 0) {
            Sleep(5);
        }
        Note(*info);
        g_writer = 0;
        return EXCEPTION_CONTINUE_SEARCH;
    }

    // The first note is this one, which shows that the rest would be written too.
    inline void Check() noexcept
    {
        __try {
            RaiseException(EXCEPTION_ACCESS_VIOLATION, 0, 0, nullptr);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    inline void Start()
    {
        const auto folder = SFSE::log::log_directory();
        if (!folder) {
            return;
        }
        g_path = (*folder / L"ShipCrash").wstring();
        std::error_code ignored;
        std::filesystem::remove(g_path + L".txt", ignored);
        for (int i = 1; i <= kMostDumps; ++i) {
            std::filesystem::remove(g_path + L"-" + std::to_wstring(i) + L".dmp", ignored);
        }
        if (AddVectoredExceptionHandler(1, OnException)) {
            Check();
        }
    }
}
