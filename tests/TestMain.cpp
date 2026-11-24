#include "Check.h"

#include <cstring>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>

namespace {
// Prints the call stack of a crash, so that a failing run says where it failed.
LONG WINAPI printCrash(EXCEPTION_POINTERS *info) {
    std::fprintf(stderr, "crash: exception 0x%08lx at %p\n", info->ExceptionRecord->ExceptionCode,
                 info->ExceptionRecord->ExceptionAddress);
    HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
    SymInitialize(process, nullptr, TRUE);
    CONTEXT context = *info->ContextRecord;
    STACKFRAME64 frame{};
    frame.AddrPC.Offset = context.Rip;
    frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrFrame.Offset = context.Rbp;
    frame.AddrFrame.Mode = AddrModeFlat;
    frame.AddrStack.Offset = context.Rsp;
    frame.AddrStack.Mode = AddrModeFlat;
    for (int i = 0; i < 40; ++i) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context, nullptr,
                         SymFunctionTableAccess64, SymGetModuleBase64, nullptr) ||
            frame.AddrPC.Offset == 0)
            break;
        char buffer[sizeof(SYMBOL_INFO) + 512];
        auto *symbol = reinterpret_cast<SYMBOL_INFO *>(buffer);
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol->MaxNameLen = 511;
        DWORD64 displacement = 0;
        IMAGEHLP_LINE64 line{};
        line.SizeOfStruct = sizeof(line);
        DWORD lineDisplacement = 0;
        const bool hasSymbol = SymFromAddr(process, frame.AddrPC.Offset, &displacement, symbol);
        const bool hasLine = SymGetLineFromAddr64(process, frame.AddrPC.Offset, &lineDisplacement, &line);
        std::fprintf(stderr, "  #%d %s", i, hasSymbol ? symbol->Name : "?");
        if (hasLine)
            std::fprintf(stderr, " (%s:%lu)", line.FileName, line.LineNumber);
        std::fprintf(stderr, "\n");
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
} // namespace
#endif

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
#if defined(_WIN32)
    SetUnhandledExceptionFilter(&printCrash);
#endif
    const char *filter = argc > 1 ? argv[1] : nullptr;
    int ran = 0;
    for (const auto &test : cyeip::test::cases()) {
        if (filter && std::strstr(test.name, filter) == nullptr)
            continue;
        const int before = cyeip::test::failures();
        std::printf("[ .. ] %s\n", test.name);
        test.run();
        ++ran;
        std::printf("[%s] %s\n", cyeip::test::failures() == before ? " ok " : "FAIL", test.name);
    }
    if (ran == 0) {
        std::fprintf(stderr, "no test matches '%s'\n", filter ? filter : "");
        return 1;
    }
    std::printf("%d test(s), %d failed check(s)\n", ran, cyeip::test::failures());
    return cyeip::test::failures() == 0 ? 0 : 1;
}
