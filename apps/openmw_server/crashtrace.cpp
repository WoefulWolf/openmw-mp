#include "crashtrace.hpp"

#ifdef _WIN32

#include <components/misc/windows.hpp>

namespace OMWServer
{
    namespace
    {
        bool isFault(DWORD code)
        {
            switch (code)
            {
                case EXCEPTION_ACCESS_VIOLATION:
                case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
                case EXCEPTION_ILLEGAL_INSTRUCTION:
                case EXCEPTION_INT_DIVIDE_BY_ZERO:
                case EXCEPTION_PRIV_INSTRUCTION:
                case EXCEPTION_STACK_OVERFLOW:
                    return true;
                default:
                    return false;
            }
        }

        // The faulting thread may hold the heap or loader lock, so no allocation here.
        // Prints module and offset per frame; the linker map gives names.
        void writeLine(const char* text, int length)
        {
            DWORD written = 0;
            WriteFile(GetStdHandle(STD_ERROR_HANDLE), text, static_cast<DWORD>(length), &written, nullptr);
        }

        void writeFrame(int depth, DWORD64 address)
        {
            char line[400];
            HMODULE module = nullptr;
            char path[MAX_PATH] = "?";
            if (GetModuleHandleExA(
                    GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCSTR>(address), &module))
                GetModuleFileNameA(module, path, MAX_PATH);
            const char* name = path;
            for (const char* c = path; *c != '\0'; ++c)
                if (*c == '\\' || *c == '/')
                    name = c + 1;
            const DWORD64 offset = address - reinterpret_cast<DWORD64>(module);
            const int length = wsprintfA(line, "  #%02d %s+0x%I64x\r\n", depth, name, offset);
            writeLine(line, length);
        }

        LONG CALLBACK onException(EXCEPTION_POINTERS* info)
        {
            static volatile LONG reported = 0;
            if (!isFault(info->ExceptionRecord->ExceptionCode) || InterlockedExchange(&reported, 1) != 0)
                return EXCEPTION_CONTINUE_SEARCH;

            char line[200];
            const int length = wsprintfA(line, "FATAL: exception 0x%08lx on thread %lu\r\n",
                info->ExceptionRecord->ExceptionCode, GetCurrentThreadId());
            writeLine(line, length);

            CONTEXT context = *info->ContextRecord;
            // Print each distinct run of frames once so a stack overflow doesn't bury the caller
            DWORD64 previous = 0;
            int printed = 0;
            for (int depth = 0; depth < 200000 && printed < 64 && context.Rip != 0; ++depth)
            {
                if (context.Rip != previous)
                {
                    writeFrame(depth, context.Rip);
                    ++printed;
                }
                previous = context.Rip;
                DWORD64 imageBase = 0;
                PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr);
                if (function == nullptr)
                {
                    // Leaf function: the return address is on top of the stack.
                    context.Rip = *reinterpret_cast<DWORD64*>(context.Rsp);
                    context.Rsp += 8;
                    continue;
                }
                PVOID handlerData = nullptr;
                DWORD64 establisherFrame = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, context.Rip, function, &context, &handlerData,
                    &establisherFrame, nullptr);
            }
            return EXCEPTION_CONTINUE_SEARCH;
        }
    }

    void installCrashTrace()
    {
        AddVectoredExceptionHandler(1, onException);
    }
}

#else

namespace OMWServer
{
    void installCrashTrace() {}
}

#endif
