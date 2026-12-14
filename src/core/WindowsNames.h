// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Windows only, put before every file of ours by the build (CMakeLists.txt, /FI): Microsoft's headers make macros of
// plain words (near, far, small, interface, OUT ...) that are names in our code and in Qt's. They are read here once, so
// later includes of them do nothing, and the words are given back.
#if defined(_WIN32) && defined(__cplusplus)
#include <winsock2.h>
#include <windows.h>

#include <rpc.h>
#include <rpcndr.h>
#include <shellapi.h>

#undef near
#undef far
#undef NEAR
#undef FAR
#define NEAR  // used by Microsoft's own headers, where they stand for nothing
#define FAR
#undef small
#undef hyper
#undef interface
#undef IN
#undef OUT
#undef OPTIONAL
#define OPTIONAL
#undef ERROR
#undef DELETE
#undef ABSOLUTE
#undef RELATIVE
#undef TRANSPARENT
#undef OPAQUE
#undef ALTERNATE
#undef WINDING
#undef DIFFERENCE
#undef NO_ERROR
#undef GetObject
#undef DrawText
#undef CreateWindow
#undef LoadImage
#undef CopyFile
#undef MoveFile
#undef DeleteFile
#undef GetCurrentTime
#undef Yield
#endif
