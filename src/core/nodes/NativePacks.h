// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 40D (docs/commands/nodes.md, "原生节点包"): node packs that bring C/C++ node kinds as a shared library built
// against the public header include/sophicfire/NodePlugin.h only. The loader looks in the user nodes folder (beside the
// .dnnode files, and one level of its sub-folders) and in the app's built-in packs folders, nowhere else; checks the
// API version and the dependencies; registers the kinds (keys "native:<pack>/<kind>") through registerKind. A library
// that fails (not a pack, missing symbol, wrong version, refused, throws while it registers, a dependency missing) is
// reported (NativePackStatus::error; loadNodePacks lists it as a pack with a problem) and the app goes on.
//
// Trust: a library outside the built-in folders runs only when the trust check (setNativePackTrust; the app asks the
// person once per file hash) says yes. Without a check set, such libraries are refused.

#include <functional>
#include <string>
#include <vector>

namespace dn::nodes {

struct NativePackStatus {
    std::string file;     // the library's path
    std::string sha256;   // its content's hash (hex)
    std::string name;     // the pack's name (the file's name until it is read)
    std::string version;
    std::string description;
    bool builtIn = false; // from a built-in folder (trusted)
    bool loaded = false;  // its kinds are registered
    std::string error;    // why it did not load (empty when it did)
    std::vector<std::string> kinds;  // registered kind keys
};

// Asked before a library outside the built-in folders is opened: true runs it. The app remembers the answer per hash.
using NativePackTrust = std::function<bool(const std::string& path, const std::string& sha256)>;
void setNativePackTrust(NativePackTrust trust);
// The app's built-in packs folders (inside the app bundle); their libraries load without asking.
void setBuiltInNativePackFolders(std::vector<std::string> folders);
const std::vector<std::string>& builtInNativePackFolders();
// Where log lines go (loading problems, a pack's own log); default: standard error.
void setNativePackLog(std::function<void(const std::string&)> log);

// Whether a file is a shared library by its name (.dylib, .so, .dll).
bool isNativeLibraryFile(const std::string& path);
// Finds and loads the packs in the built-in folders and in `userFolder` (and its direct sub-folders). A library already
// loaded (same path, same hash) stays as it is; one changed on disk since is reported (restart to load the new one).
// Returns every library found, loaded or not, built-in ones first.
std::vector<NativePackStatus> loadNativePacks(const std::string& userFolder);
// The libraries as last loaded.
const std::vector<NativePackStatus>& nativePacks();
// Closes every library (each pack's shutdown first). Their kinds stay listed but fail ("unloaded") when run. Called when
// the app quits; also safe to call more than once.
void unloadNativePacks();

// A native kind's one-line description, help text and icon (SVG text); empty when it has none or is not native.
std::string nativeKindDescription(const std::string& key);
std::string nativeKindHelp(const std::string& key);
std::string nativeKindIcon(const std::string& key);

// The SHA-256 of a file's content as lowercase hex (empty when it cannot be read). Own code from FIPS 180-4.
std::string sha256File(const std::string& path);
std::string sha256Hex(const void* data, size_t size);

}  // namespace dn::nodes
