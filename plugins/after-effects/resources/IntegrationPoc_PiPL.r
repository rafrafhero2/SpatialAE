// PiPL resource for the SpatialAe integration proof of concept (an AEGP, entry point EntryPointFunc).
// Compiled on Windows by cmake/CompilePiPL.cmake with the SDK's PiPLTool.

#include "AEConfig.h"

#ifndef AE_OS_WIN
    #include "AE_General.r"
#endif

resource 'PiPL' (16000) {
    {
        Kind { AEGP },
        Name { "SpatialAe Integration PoC" },
        Category { "General Plugin" },
        Version { 65536 },
#ifdef AE_OS_WIN
        CodeWin64X86 { "EntryPointFunc" },
#endif
    }
};
