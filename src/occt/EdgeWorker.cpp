// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Windows only: SophicfireEdgeWorker.exe, OCCT's fillet or chamfer of one request in a process of its own, so a crash or
// a hang there is not Sophicfire's (OcctFillet.h, inChild; on the Mac a fork does this).
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <windows.h>

#include "core/File3dm.h"
#include "occt/OcctFillet.h"

int main()
{
    _setmode(_fileno(stdin), _O_BINARY);
    // The answer's own channel: what OCCT prints goes to standard error, never into the answer.
    const int answer = _dup(_fileno(stdout));
    _dup2(_fileno(stderr), _fileno(stdout));
    _setmode(answer, _O_BINARY);
    std::FILE* out = _fdopen(answer, "wb");
    if (!out) return 4;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);  // a crash is an answer here, not a window
    dn::initOpenNurbs();
    return dn::occt::edgeWorkerMain(stdin, out);
}
