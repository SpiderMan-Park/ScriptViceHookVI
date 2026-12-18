// Deliberately independent of the editor, the SHVI tables and JSON files.
#include <windows.h>
extern "C" __declspec(dllimport) void scriptRegister(HMODULE, void (*)());
extern "C" __declspec(dllimport) void scriptWait(DWORD);

namespace {
unsigned runs=0;
void script() {
    for (;;) {
        ++runs;
        scriptWait(0);
    }
}
}

extern "C" __declspec(dllexport) unsigned sample_runs() { return runs; }
BOOL WINAPI DllMain(HMODULE module,DWORD reason,LPVOID) {
    if (reason==DLL_PROCESS_ATTACH) scriptRegister(module,script);
    return TRUE;
}
