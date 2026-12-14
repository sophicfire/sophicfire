// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40D: small native node packs for the loader's core test (tests/test_native_packs_40d.cpp), one source built
// several times with a different SF_TEST_VARIANT each:
//   1 good:        "Test Good" with one kind "add" (A + B), one that fails with a message, and one that throws
//   2 wrong API:   sophicfire_node_pack_api returns 999
//   3 no entry:    exports the API symbol but not sophicfire_node_pack
//   4 throws:      sophicfire_node_pack throws while registering
//   5 dependency:  needs a pack "Missing Pack" 2.0
//   6 dependent:   needs "Test Good" 1.0 (met): kind "twice"
//   7 not a pack:  exports nothing of ours
#include <stdexcept>

#include "sophicfire/NodePlugin.h"

#ifndef SF_TEST_VARIANT
#define SF_TEST_VARIANT 1
#endif

namespace {

const SfHost* g_host = nullptr;
int g_shutdowns = 0;

double number(const SfInput& in)
{
    if (!in.count) return 0;
    const SfValue& v = in.values[0];
    return v.type == SF_NUMBER ? v.num[0] : v.type == SF_INTEGER ? double(v.integer) : 0;
}

int add(const SfHost* host, SfRun* run, const SfInput* in, uint32_t n)
{
    if (n != 2) return host->fail(run, "two inputs expected"), 0;
    SfValue v{};
    v.type = SF_NUMBER;
    v.num[0] = number(in[0]) + number(in[1]);
    host->emit(run, 0, &v);
    return 1;
}

int fails(const SfHost* host, SfRun* run, const SfInput*, uint32_t)
{
    host->fail(run, "this node always fails");
    return 0;
}

int throws(const SfHost*, SfRun*, const SfInput*, uint32_t) { throw std::runtime_error("boom in compute"); }

int twice(const SfHost* host, SfRun* run, const SfInput* in, uint32_t)
{
    SfValue v{};
    v.type = SF_NUMBER;
    v.num[0] = 2 * number(in[0]);
    host->emit(run, 0, &v);
    return 1;
}

void shutdown() { ++g_shutdowns; }

const SfPortInfo kAddIn[] = {{"A", SF_NUMBER, 0, "1", nullptr}, {"B", SF_NUMBER, 0, "2", nullptr}};
const SfPortInfo kOneIn[] = {{"X", SF_NUMBER, 0, "3", nullptr}};
const SfPortInfo kOut[] = {{"Result", SF_NUMBER, 0, nullptr, nullptr}};

#if SF_TEST_VARIANT == 6
const SfKindInfo kKinds[] = {{sizeof(SfKindInfo), "twice", "Twice", "Test", "Doubles X.", nullptr, nullptr, kOneIn, 1, kOut, 1, twice}};
const SfDependency kDeps[] = {{"Test Good", "1.0"}, {"sophicfire", ""}};
const SfPackInfo kPack = {sizeof(SfPackInfo), SF_NODE_API_VERSION, "Test Dependent", "1.0", "", "", kDeps, 2, kKinds, 1, shutdown};
#elif SF_TEST_VARIANT == 5
const SfKindInfo kKinds[] = {{sizeof(SfKindInfo), "never", "Never", "Test", "", nullptr, nullptr, kOneIn, 1, kOut, 1, twice}};
const SfDependency kDeps[] = {{"Missing Pack", "2.0"}};
const SfPackInfo kPack = {sizeof(SfPackInfo), SF_NODE_API_VERSION, "Test Needs Missing", "1.0", "", "", kDeps, 1, kKinds, 1, shutdown};
#else
const SfKindInfo kKinds[] = {
    {sizeof(SfKindInfo), "add", "Add Native", "Test", "Adds A and B.", "Help text of Add Native.", "<svg xmlns='http://www.w3.org/2000/svg'/>", kAddIn, 2, kOut, 1, add},
    {sizeof(SfKindInfo), "fails", "Fails", "Test", "Always fails.", nullptr, nullptr, kOneIn, 1, kOut, 1, fails},
    {sizeof(SfKindInfo), "throws", "Throws", "Test", "Always throws.", nullptr, nullptr, kOneIn, 1, kOut, 1, throws},
};
const SfPackInfo kPack = {sizeof(SfPackInfo), SF_NODE_API_VERSION, "Test Good", "1.2.0", "A test pack.", "tests", nullptr, 0, kKinds, 3, shutdown};
#endif

}  // namespace

#if SF_TEST_VARIANT != 7
extern "C" SF_EXPORT uint32_t sophicfire_node_pack_api(void) { return SF_TEST_VARIANT == 2 ? 999u : SF_NODE_API_VERSION; }
#endif

#if SF_TEST_VARIANT != 3 && SF_TEST_VARIANT != 7
extern "C" SF_EXPORT const SfPackInfo* sophicfire_node_pack(const SfHost* host)
{
#if SF_TEST_VARIANT == 4
    (void)host;
    throw std::runtime_error("registration failed on purpose");
#else
    g_host = host;
    if (host && host->log) host->log("test pack registering");
    return &kPack;
#endif
}
#endif

// How many times shutdown ran (the test reads it through dlsym).
extern "C" SF_EXPORT int sf_test_shutdowns(void) { return g_shutdowns; }
