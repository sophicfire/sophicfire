# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
# Packs the OCCT libraries DNURBS uses into Sophicfire.app (docs/commands/fillet_drag.md, decision 6), run after each link
# of the app: cmake -DAPP=<Sophicfire.app> -DOCCT_LIB_DIR=<dir> -DOCCT_DOC_DIR=<dir> -DTBB_LIB_DIR=<dir> -DLIBS=TKernel,TKMath,...
#   -P bundle_occt.cmake
#
# The libraries are copied unmodified in content (OCCT 7.9 is LGPL 2.1 with the Open CASCADE exception; TBB, which
# OCCT's foundation classes need, is Apache 2.0); only their install names are changed so that they are found inside
# the app (@rpath = Contents/Frameworks) and not in Homebrew. The licences and where to get the sources go to
# Contents/Resources/ThirdParty.
cmake_minimum_required(VERSION 3.24)
foreach(v APP OCCT_LIB_DIR OCCT_DOC_DIR TBB_LIB_DIR LIBS)
  if(NOT DEFINED ${v})
    message(FATAL_ERROR "bundle_occt.cmake: ${v} not given")
  endif()
endforeach()

string(REPLACE "," ";" LIBS "${LIBS}")
set(fw "${APP}/Contents/Frameworks")
set(exe "${APP}/Contents/MacOS/Sophicfire")
set(third "${APP}/Contents/Resources/ThirdParty")
file(MAKE_DIRECTORY "${fw}" "${third}/OCCT" "${third}/oneTBB")

# The files to copy, under the names the libraries know each other by (their install names' file names).
set(files "")
foreach(l IN LISTS LIBS)
  file(GLOB found "${OCCT_LIB_DIR}/lib${l}.[0-9]*.[0-9]*.dylib")
  list(FILTER found EXCLUDE REGEX "\\.[0-9]+\\.[0-9]+\\.[0-9]+\\.dylib$")
  if(NOT found)
    message(FATAL_ERROR "bundle_occt.cmake: lib${l} not found in ${OCCT_LIB_DIR}")
  endif()
  list(APPEND files ${found})
endforeach()
list(APPEND files "${TBB_LIB_DIR}/libtbb.12.dylib" "${TBB_LIB_DIR}/libtbbmalloc.2.dylib")

set(names "")
foreach(f IN LISTS files)
  get_filename_component(name "${f}" NAME)
  get_filename_component(real "${f}" REALPATH)
  set(dst "${fw}/${name}")
  if(NOT EXISTS "${dst}" OR "${real}" IS_NEWER_THAN "${dst}")
    file(COPY_FILE "${real}" "${dst}")
    file(CHMOD "${dst}" PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ)
  endif()
  list(APPEND names "${name}")
endforeach()

function(run)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT rc EQUAL 0 AND NOT err MATCHES "would duplicate|no LC_RPATH load command")
    message(FATAL_ERROR "bundle_occt.cmake: ${ARGN}: ${err}")
  endif()
endfunction()

# The -change arguments that point a file's references to these libraries (wherever they were) at @rpath/<name>.
function(changes_for file out)
  execute_process(COMMAND otool -L "${file}" OUTPUT_VARIABLE listing)
  string(REPLACE "\n" ";" lines "${listing}")
  set(args "")
  foreach(line IN LISTS lines)
    if(line MATCHES "^[ \t]+([^ ]+) \\(compatibility")
      set(ref "${CMAKE_MATCH_1}")
      get_filename_component(refName "${ref}" NAME)
      if(NOT ref MATCHES "^@" AND refName IN_LIST names)
        list(APPEND args "-change" "${ref}" "@rpath/${refName}")
      endif()
    endif()
  endforeach()
  set(${out} "${args}" PARENT_SCOPE)
endfunction()

foreach(name IN LISTS names)
  set(dst "${fw}/${name}")
  changes_for("${dst}" ch)
  run(install_name_tool -id "@rpath/${name}" ${ch} "${dst}")
  # OCCT finds its siblings through @rpath: here that is the folder they are in.
  run(install_name_tool -add_rpath "@loader_path" "${dst}")
  run(codesign --force --sign - "${dst}")
endforeach()

# The program: OCCT and TBB from Frameworks, and no Homebrew OCCT or TBB folder to look in.
changes_for("${exe}" ch)
if(ch)
  run(install_name_tool ${ch} "${exe}")
endif()
execute_process(COMMAND otool -l "${exe}" OUTPUT_VARIABLE loads)
string(REGEX MATCHALL "path [^ ]+ \\(offset" rpaths "${loads}")
foreach(r IN LISTS rpaths)
  string(REGEX REPLACE "^path ([^ ]+) .*" "\\1" r "${r}")
  if(r MATCHES "opencascade|/tbb")
    run(install_name_tool -delete_rpath "${r}" "${exe}")
  endif()
endforeach()

file(COPY "${OCCT_DOC_DIR}/LICENSE_LGPL_21.txt" "${OCCT_DOC_DIR}/OCCT_LGPL_EXCEPTION.txt" DESTINATION "${third}/OCCT")
get_filename_component(tbbHome "${TBB_LIB_DIR}" DIRECTORY)
if(EXISTS "${tbbHome}/LICENSE.txt")
  file(COPY "${tbbHome}/LICENSE.txt" DESTINATION "${third}/oneTBB")
endif()
file(WRITE "${third}/README.txt"
"Third-party libraries in Sophicfire.app/Contents/Frameworks

Open CASCADE Technology (OCCT) 7.9.3: libTK*.dylib
  Licence: GNU LGPL 2.1 with the Open CASCADE exception (OCCT/LICENSE_LGPL_21.txt, OCCT/OCCT_LGPL_EXCEPTION.txt).
  Used unmodified, linked dynamically: you may replace these libraries with your own build of the same version.
  Source: https://github.com/Open-Cascade-SAS/OCCT/releases/tag/V7_9_3
          (also https://dev.opencascade.org/release). Sophicfire uses the modules TKernel TKMath TKG2d TKG3d TKGeomBase
          TKBRep TKGeomAlgo TKTopAlgo TKPrim TKShHealing TKBO TKBool TKFillet TKOffset, and for STEP and IGES files
          TKDE TKXSBase TKDESTEP TKDEIGES TKXCAF TKLCAF TKCDF with the modules those load (TKCAF TKVCAF TKV3d
          TKService TKMesh TKHLR).

oneTBB 2022 (libtbb.12.dylib, libtbbmalloc.2.dylib), needed by OCCT's foundation classes.
  Licence: Apache License 2.0 (oneTBB/LICENSE.txt).
  Source: https://github.com/uxlfoundation/oneTBB/releases

Only the libraries' install names were changed (so they are found inside the app); their code is as built by Homebrew.
")

# Signed last (ad hoc, as the linker does), so the seal covers the files added above.
run(codesign --force --sign - "${APP}")
