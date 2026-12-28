// Unhandled exceptions: writes a readable call stack to the log before the process ends.
#include "base/base.h"
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")

namespace core {
static LONG WINAPI onCrash(EXCEPTION_POINTERS* x) {
    static LONG once = 0; if (InterlockedExchange(&once, 1)) return EXCEPTION_CONTINUE_SEARCH; const DWORD code = x->ExceptionRecord->ExceptionCode; HANDLE p = GetCurrentProcess(); SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS); SymInitialize(p, nullptr, TRUE); string s = format("CRASH: exception 0x%08X", code);
    if (code == EXCEPTION_ACCESS_VIOLATION && x->ExceptionRecord->NumberParameters >= 2) s += format(", cannot %s address 0x%llx", x->ExceptionRecord->ExceptionInformation[0] ? "write" : "read", u64(x->ExceptionRecord->ExceptionInformation[1]));
    if (code == 0xE06D7363) s += " (C++ exception)"; CONTEXT c = *x->ContextRecord; STACKFRAME64 f{}; f.AddrPC = {c.Rip, 0, AddrModeFlat}; f.AddrFrame = {c.Rbp, 0, AddrModeFlat}; f.AddrStack = {c.Rsp, 0, AddrModeFlat};
    for (int i = 0; i < 32 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, p, GetCurrentThread(), &f, &c, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) && f.AddrPC.Offset; i++) {
        alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 512]; auto* sy = reinterpret_cast<SYMBOL_INFO*>(buf); sy->SizeOfStruct = sizeof(SYMBOL_INFO); sy->MaxNameLen = 500; DWORD64 off = 0; IMAGEHLP_LINE64 l{sizeof l}; DWORD d = 0; const u64 a = f.AddrPC.Offset - (i ? 1 : 0); bool n = SymFromAddr(p, a, &off, sy), ln = SymGetLineFromAddr64(p, a, &d, &l); s += format("\n    %s", n ? sy->Name : format("0x%llx", a).c_str()); if (ln) s += format("  (%s:%lu)", l.FileName, l.LineNumber);
    }
    CORE_ERROR("%s", s.c_str()); if (!g_headless) MessageBoxA(nullptr, "The program stopped because of an error. Details are in the log.", "Core Engine", MB_ICONERROR | MB_OK); return EXCEPTION_EXECUTE_HANDLER;
}
void installCrashHandler() { SetUnhandledExceptionFilter(onCrash); }
} // namespace core
