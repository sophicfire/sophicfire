// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 44B (docs/commands/nodes_poly_edit.md, “缓存到磁盘”): Cache to Disk, a block (a subnet, like For Each and Branch)
// whose inside is computed once and written to a file; the next time it is computed with the same inputs and the same
// inside, the outputs are read back from the file and the inside is not computed at all (a slow mesh repair, a
// thousand booleans, an analysis). Its key is a hash of the inside's graph, its input values (geometry byte for byte,
// with attributes) and its salt (prop "cache.salt": changed by Clear Cache, so the next run computes again).
//
// The file: File (an absolute path, e.g. next to the model; a relative one goes in the cache folder; empty: a file named
// after the inside's hash in the cache folder). The cache folder is DNURBS_NODE_CACHE_DIR when set, else
// <temp>/sophicfire_node_cache. One file per block: a run with a different key writes over it.

#include <string>
#include <vector>

#include "core/nodes/NodeKinds.h"
#include "core/nodes/Subnet.h"

namespace dn::nodes {

constexpr const char* kCacheKind = "cache";
constexpr const char* kCacheFile = "File";
constexpr const char* kCacheStatus = "Status";
constexpr const char* kCacheSaltProp = "cache.salt";

NodeKind cacheKind(const std::string& key, const SubnetPorts& p);
// The folder for relative and unnamed cache files (made when written to).
std::string cacheFolder();
// The file a Cache node writes (its File, or the name from its inside's hash).
std::string cacheFileOf(const Node& n);
// Clear Cache: the node's file removed and its salt changed (so it computes again). Gives whether a file was removed.
bool clearCache(Graph& g, NodeId id);

// Exposed for the tests: the key of a set of input trees and a text, and a file of trees written and read back.
std::string cacheKey(const std::string& text, const std::vector<Tree>& inputs);
bool writeCacheFile(const std::string& path, const std::string& key, const std::vector<Tree>& trees, std::string& error);
// False (no error) when the file is not there or has another key; false with `error` when it is damaged.
bool readCacheFile(const std::string& path, const std::string& key, std::vector<Tree>& trees, std::string& error);

}  // namespace dn::nodes
