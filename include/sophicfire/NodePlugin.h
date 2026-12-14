/* Copyright (c) 2026 Wendong Wang */
/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Sophicfire native node packs: the public interface (card 40D, docs/commands/nodes.md, "Native node packs").
 *
 * A native node pack is a shared library (.dylib on macOS, .so on Linux, .dll on Windows) that adds node kinds written
 * in C or C++. It is built against this header only: it never includes the app's own headers and never links against
 * the app. Everything crosses the boundary as the plain C structs below, so a pack built with another compiler or
 * standard library still loads.
 *
 * Where packs are found: the user nodes folder (the settings folder's nodes/, next to the .dnnode files, or one of its
 * sub-folders) and the app's built-in packs folder. Nowhere else.
 *
 * TRUST: loading a native pack runs its code with all of the app's rights (files, network, everything you can do).
 * Sophicfire asks once for each new or changed library file (remembered by the file's SHA-256) before it loads it.
 * Only install packs from people you trust.
 *
 * What a pack exports (both with C linkage):
 *
 *     SF_EXPORT uint32_t sophicfire_node_pack_api(void);            // returns SF_NODE_API_VERSION it was built with
 *     SF_EXPORT const SfPackInfo* sophicfire_node_pack(const SfHost* host);
 *
 * The app first calls sophicfire_node_pack_api(); when the number is not one it supports, the pack is refused (and
 * nothing else of it runs). Then it calls sophicfire_node_pack() once, which returns the pack's description: its name,
 * version, dependencies, and its node kinds. The returned struct and everything it points to must stay valid until the
 * pack's shutdown is called (static data is simplest). Return NULL to refuse loading (host->log says why).
 *
 * Compute: a kind's compute function is called once for each run of a node (item by item along the longest input
 * list, as the app's own nodes run; an input marked SF_PORT_WHOLE_LIST gets its whole list in one run instead). It
 * reads its inputs, and gives its outputs with host->emit(). It returns 1 when it worked, 0 when it failed (after
 * host->fail()). It may be called from a worker thread (never two runs of the same node at once, but different nodes
 * may run at the same time): keep no unguarded global state. It must not throw (a C++ exception that leaks out is
 * caught and reported as the node's error, but do not count on it). Long loops should call host->stopped() now and
 * then and return early when it says so.
 *
 * Values: the inputs the app passes and the outputs a pack emits are SfValue. Geometry crosses as meshes and polylines:
 * an input of type SF_MESH takes the app's meshes, surfaces, polysurfaces and extrusions (meshed for it); SF_POLYLINE
 * takes curves (as polylines: a straight segment as its two ends, a curve sampled finely). All pointers in an input
 * value belong to the app and are valid only during the call; an emitted value is copied at once.
 *
 * Versioning: SF_NODE_API_VERSION goes up when anything in this header changes in a way an older pack would misread.
 * Structs carry their size first, so fields may be added at the end without a new version; the app reads only what
 * the given size covers.
 */
#ifndef SOPHICFIRE_NODE_PLUGIN_H
#define SOPHICFIRE_NODE_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SF_NODE_API_VERSION 1u

#if defined(_WIN32)
#define SF_EXPORT __declspec(dllexport)
#else
#define SF_EXPORT __attribute__((visibility("default")))
#endif

/* The two symbols a pack exports. */
#define SF_NODE_PACK_API_SYMBOL "sophicfire_node_pack_api"
#define SF_NODE_PACK_ENTRY_SYMBOL "sophicfire_node_pack"

/* ---- values */

typedef enum SfType {
    SF_EMPTY = 0,    /* nothing (an empty item) */
    SF_NUMBER = 1,   /* num[0] */
    SF_INTEGER = 2,  /* integer */
    SF_BOOLEAN = 3,  /* integer: 0 or 1 */
    SF_TEXT = 4,     /* text: UTF-8, NUL-terminated */
    SF_POINT = 5,    /* num[0..2] */
    SF_VECTOR = 6,   /* num[0..2] */
    SF_PLANE = 7,    /* num[0..2] origin, num[3..5] x axis, num[6..8] y axis (unit, at right angles) */
    SF_POLYLINE = 8, /* points (xyz triples), point_count of them; integer 1 when closed (last point repeats first) */
    SF_MESH = 9,     /* points: vertices (xyz triples); faces: 4 vertex indices a face (a triangle repeats its third);
                        colours: optional, 4 floats (r, g, b, a in 0..1) a vertex, or NULL */
    SF_COLOUR = 10,  /* num[0..3]: r, g, b, a in 0..1 (a: opacity) */
    SF_ANY = 100     /* a port type only: takes any value as it comes */
} SfType;

typedef struct SfValue {
    int32_t type; /* SfType */
    int32_t reserved;
    int64_t integer;
    double num[9];
    const char* text;
    const double* points;
    size_t point_count;
    const int32_t* faces;
    size_t face_count;
    const float* colours;
} SfValue;

/* ---- what one run is given */

typedef struct SfRun SfRun; /* the app's, opaque */

typedef struct SfInput {
    const SfValue* values; /* one value for an item-by-item input; the whole list for SF_PORT_WHOLE_LIST */
    size_t count;
} SfInput;

/* The app's services, handed to sophicfire_node_pack() and kept by the pack; also reachable from every run. */
typedef struct SfHost {
    uint32_t struct_size;
    uint32_t api_version;  /* the app's SF_NODE_API_VERSION */
    const char* app_version; /* "0.0.1" ... */
    /* Gives an output value of this run (copied). An output that is not SF_PORT_LIST takes one value a run. */
    void (*emit)(SfRun* run, uint32_t output, const SfValue* value);
    /* The run failed: the node shows this message. Return 0 from compute after it. */
    void (*fail)(SfRun* run, const char* message);
    /* A warning on the node; the run goes on. */
    void (*warn)(SfRun* run, const char* message);
    /* Nonzero when the person pressed Stop or the node's time is up: return from compute soon. */
    int (*stopped)(SfRun* run);
    /* Which run of the node this is (0 ...) and how many there are. */
    int (*run_index)(SfRun* run);
    int (*run_count)(SfRun* run);
    /* A line in the app's log (loading and other messages that belong to no run). */
    void (*log)(const char* message);
    /* Card 41E (added at the end, same API version): how far this run has got, 0..1, for the app's progress bar.
       May be NULL, and an older app's SfHost ends before it: use it only when struct_size covers it, e.g.
       host->struct_size >= offsetof(SfHost, progress) + sizeof(host->progress) && host->progress. */
    void (*progress)(SfRun* run, double fraction);
} SfHost;

/* Returns 1 when it worked; 0 after host->fail(). */
typedef int (*SfComputeFn)(const SfHost* host, SfRun* run, const SfInput* inputs, uint32_t input_count);

/* ---- what a pack describes */

enum SfPortFlags {
    SF_PORT_WHOLE_LIST = 1, /* input: the whole list in one run. output: gives a list on each run */
    SF_PORT_OPTIONAL = 2    /* input: may be empty without stopping the node */
};

typedef struct SfPortInfo {
    const char* name;          /* English, unique among the kind's inputs (or outputs) */
    int32_t type;              /* SfType; SF_ANY for any */
    uint32_t flags;            /* SfPortFlags */
    const char* default_value; /* an input's default as typed ("5", "0,0,1", "Yes"), or NULL / "" for none */
    const char* description;   /* one line, or NULL */
} SfPortInfo;

typedef struct SfKindInfo {
    uint32_t struct_size;
    const char* key;         /* unique in the pack: letters, digits, '.', '_', '-' ("sun.position") */
    const char* name;        /* English, shown on the node ("Sun Position") */
    const char* category;    /* the library section ("Environment") */
    const char* description; /* one sentence (the library and the node's help) */
    const char* help;        /* more help as plain text or simple HTML, or NULL */
    const char* icon_svg;    /* an SVG document as text (24 x 24), or NULL */
    const SfPortInfo* inputs;
    uint32_t input_count;
    const SfPortInfo* outputs;
    uint32_t output_count;
    SfComputeFn compute;
} SfKindInfo;

typedef struct SfDependency {
    const char* name;        /* "sophicfire" (the app), or another native pack's name */
    const char* min_version; /* dotted numbers ("1.2"); NULL or "" for any */
} SfDependency;

typedef struct SfPackInfo {
    uint32_t struct_size;
    uint32_t api_version; /* SF_NODE_API_VERSION the pack was built with */
    const char* name;     /* unique among packs ("Environment") */
    const char* version;  /* dotted numbers ("1.0.0") */
    const char* description;
    const char* author;
    const SfDependency* dependencies;
    uint32_t dependency_count;
    const SfKindInfo* kinds;
    uint32_t kind_count;
    /* Called once before the library is closed (the app quits, or the pack is turned off and unloaded); NULL: none. */
    void (*shutdown)(void);
} SfPackInfo;

typedef uint32_t (*SfPackApiFn)(void);
typedef const SfPackInfo* (*SfPackEntryFn)(const SfHost* host);

#ifdef __cplusplus
}
#endif

#endif /* SOPHICFIRE_NODE_PLUGIN_H */
