# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
# The build's record (src/core/Provenance.h, docs/legal/provenance.md), run at every build:
#   cmake -DSRC=<source dir> -DOUT=<generated/core/ProvenanceData.inc> -P tools/license/provenance.cmake
# With git: the source tree's hash (git rev-parse HEAD^{tree}), the commit, and whether there are changes not committed.
# Without git (a source archive): a SHA-256 of the source files' content (src, include, nodepacks, CMakeLists.txt).
# OUT is written only when it changes, so an unchanged build compiles nothing again.

set(kind "content")
set(hash "")
set(commit "")
set(dirty "")
find_program(DN_GIT git)
if(DN_GIT AND EXISTS "${SRC}/.git")
  execute_process(COMMAND "${DN_GIT}" -C "${SRC}" rev-parse "HEAD^{tree}" OUTPUT_VARIABLE tree RESULT_VARIABLE r1
                  OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  execute_process(COMMAND "${DN_GIT}" -C "${SRC}" rev-parse HEAD OUTPUT_VARIABLE head RESULT_VARIABLE r2
                  OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(r1 EQUAL 0 AND r2 EQUAL 0 AND tree MATCHES "^[0-9a-f]+$")
    set(kind "git tree")
    set(hash "${tree}")
    set(commit "${head}")
    execute_process(COMMAND "${DN_GIT}" -C "${SRC}" status --porcelain --untracked-files=no --ignore-submodules=all
                    OUTPUT_VARIABLE changes RESULT_VARIABLE r3 ERROR_QUIET)
    if(r3 EQUAL 0 AND NOT changes STREQUAL "")
      set(dirty "+")
    endif()
  endif()
endif()
if(hash STREQUAL "")
  file(GLOB_RECURSE files LIST_DIRECTORIES false RELATIVE "${SRC}"
       "${SRC}/src/*.cpp" "${SRC}/src/*.h" "${SRC}/src/*.mm" "${SRC}/include/*.h" "${SRC}/nodepacks/*.cpp" "${SRC}/nodepacks/*.h")
  list(APPEND files CMakeLists.txt)
  list(SORT files)
  set(all "")
  foreach(f IN LISTS files)
    file(SHA256 "${SRC}/${f}" h)
    string(APPEND all "${h}  ${f}\n")
  endforeach()
  string(SHA256 hash "${all}")
endif()
string(SUBSTRING "${hash}" 0 12 short)
set(text "#define DN_PROV_SOURCE_KIND \"${kind}\"\n#define DN_PROV_SOURCE_HASH \"${hash}\"\n#define DN_PROV_COMMIT \"${commit}\"\n#define DN_PROV_BUILD_ID \"${short}${dirty}\"\n")
set(old "")
if(EXISTS "${OUT}")
  file(READ "${OUT}" old)
endif()
if(NOT old STREQUAL text)
  file(WRITE "${OUT}" "${text}")
endif()
