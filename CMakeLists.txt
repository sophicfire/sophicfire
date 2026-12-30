# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
cmake_minimum_required(VERSION 3.24)
project(DNURBS VERSION 0.6.1 LANGUAGES C CXX)
if(WIN32)
  enable_language(RC)
endif()

# Optimised by default (still with debug information): a Debug build runs the geometry and the drawing
# several times slower, which shows as lag on dense surfaces. Pass -DCMAKE_BUILD_TYPE=Debug to debug.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

# A Release build names its source files by their place in the project (asserts and openNURBS messages hold __FILE__).
if(NOT WIN32)
  add_compile_options($<$<CONFIG:Release>:-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.>
                      $<$<CONFIG:Release>:-ffile-prefix-map=${CMAKE_BINARY_DIR}=build>)
  set(DNURBS_WARNINGS -Wall -Wextra)
else()
  # Windows (docs/commands/release.md, "Windows"): clang-cl with Microsoft's library. Not cl.exe: it takes no string
  # literal over 64 KB, and the tables in data/ are built in as such. /W4 is clang-cl's -Wall -Wextra.
  if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "On Windows Sophicfire is built with clang-cl (-DCMAKE_CXX_COMPILER=clang-cl)")
  endif()
  add_compile_options($<$<CONFIG:Release>:/clang:-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.>
                      $<$<CONFIG:Release>:/clang:-ffile-prefix-map=${CMAKE_BINARY_DIR}=build>)
  add_compile_options(/bigobj /EHsc /clang:-fno-strict-aliasing)
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
  add_link_options(/STACK:8388608)  # 8 MB, the Mac's main thread's
  set(DNURBS_WARNINGS /W4)
endif()

# Linux (docs/commands/linux.md): GCC and GNU's library.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(DNURBS_LINUX TRUE)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
  add_compile_options(-fno-strict-aliasing)  # as on Windows
  add_link_options("LINKER:--disable-new-dtags")  # the OCCT libraries find each other through the program's own search path
endif()

# Qt is linked dynamically (LGPL). Only LGPL modules are used.
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Svg OpenGL OpenGLWidgets Network PrintSupport LinguistTools Qml)  # Qml: card 37F's QJSEngine

# openNURBS: official McNeel repository, git submodule pinned to a release tag.
add_subdirectory(third_party/opennurbs EXCLUDE_FROM_ALL SYSTEM)
if(WIN32)  # clang takes an enum of -1 as an error where Microsoft's own compiler does not
  target_compile_options(opennurbsStatic PRIVATE -Wno-c++11-narrowing -w)
endif()
if(DNURBS_LINUX)  # openNURBS and its zlib need each other: these two of openNURBS's are taken before zlib is read
  target_link_options(opennurbsStatic INTERFACE "LINKER:-u,zcalloc" "LINKER:-u,zcfree")
endif()
# ON_Surface::IsSphere reads one number past the end of its list (a loop up to and with the last span, its neighbour over
# the spans alone): our own copy of that one file with the loop put right, made in the build folder. The submodule stays as
# it is. A later release that has it right, or another text there, is taken as it comes.
file(READ third_party/opennurbs/opennurbs_revsurface.cpp DNURBS_REVSURFACE)
string(REPLACE "for ( int j = 0; j <= sc1; j++ )" "for ( int j = 0; j < sc1; j++ )" DNURBS_REVSURFACE_FIXED "${DNURBS_REVSURFACE}")
if(NOT DNURBS_REVSURFACE STREQUAL DNURBS_REVSURFACE_FIXED)
  file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/opennurbs_fixed/opennurbs_revsurface.cpp CONTENT "@DNURBS_REVSURFACE_FIXED@" @ONLY)
  get_target_property(DNURBS_ON_SOURCES opennurbsStatic SOURCES)
  list(FILTER DNURBS_ON_SOURCES EXCLUDE REGEX "opennurbs_revsurface\\.cpp$")
  set_property(TARGET opennurbsStatic PROPERTY SOURCES ${DNURBS_ON_SOURCES})
  target_sources(opennurbsStatic PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/opennurbs_fixed/opennurbs_revsurface.cpp)
  target_include_directories(opennurbsStatic PRIVATE third_party/opennurbs)
endif()

# Core: document, files and commands. No Qt, so it can be tested on its own.
# Every .cpp under src/core (and its commands/) is part of it: a new file needs no line here, so work on different
# commands in parallel does not collide in this file. Re-run CMake (the build does it) when files come or go.
if(WIN32)  # src/core/WindowsNames.h: the words Microsoft's headers take, given back (not for openNURBS, above)
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/FI${CMAKE_CURRENT_SOURCE_DIR}/src/core/WindowsNames.h>")
endif()
file(GLOB DNURBS_CORE_SOURCES CONFIGURE_DEPENDS src/core/*.cpp src/core/commands/*.cpp src/core/nodes/*.cpp)  # nodes: batch 21, docs/commands/nodes.md
file(GLOB DNURBS_CORE_ARCH_SOURCES CONFIGURE_DEPENDS src/core/arch/*.cpp)  # batch 35: docs/commands/arch_objects_semantics.md
list(APPEND DNURBS_CORE_SOURCES ${DNURBS_CORE_ARCH_SOURCES})
# SketchUp files (docs/commands/skp.md): OpenSKP (third_party/openskp, MIT) and the miniz it uses (third_party/miniz, MIT).
file(GLOB DNURBS_OPENSKP_SOURCES CONFIGURE_DEPENDS third_party/openskp/src/*.cpp)
add_library(dnurbs_openskp STATIC ${DNURBS_OPENSKP_SOURCES} third_party/miniz/miniz.c third_party/miniz/miniz_tdef.c
    third_party/miniz/miniz_tinfl.c third_party/miniz/miniz_zip.c)
target_compile_features(dnurbs_openskp PUBLIC cxx_std_20)
target_compile_definitions(dnurbs_openskp PUBLIC OPENSKP_ENABLE_GLTF=0 OPENSKP_ENABLE_FRAGMENTS=0)
target_include_directories(dnurbs_openskp SYSTEM PUBLIC third_party/openskp/include)
target_include_directories(dnurbs_openskp SYSTEM PRIVATE third_party/openskp/src third_party/openskp/third_party/stb third_party/miniz)
if(NOT MSVC)
  target_compile_options(dnurbs_openskp PRIVATE -w)  # not our code
endif()
add_library(dnurbs_core STATIC ${DNURBS_CORE_SOURCES})
target_link_libraries(dnurbs_core PRIVATE dnurbs_openskp)
target_include_directories(dnurbs_core PUBLIC src)
target_link_libraries(dnurbs_core PUBLIC opennurbsStatic)
target_compile_options(dnurbs_core PRIVATE ${DNURBS_WARNINGS})
# Batch 18, jewelry card (docs/commands/jewelry.md): the tables in data/jewelry/*.json built into the core as text
# (generated/core/JewelryData.inc, read by core/Jewelry.cpp); CMake runs again when one of them changes.
set(DNURBS_JEWELRY_TEXT "")
foreach(jw_file ring_sizes metals gem_materials production)  # production: card 66E
  file(READ "${CMAKE_CURRENT_SOURCE_DIR}/data/jewelry/${jw_file}.json" jw_text)
  string(APPEND DNURBS_JEWELRY_TEXT "{\"${jw_file}\", R\"DNJSON(${jw_text})DNJSON\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/jewelry/${jw_file}.json")
endforeach()
set(jw_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/JewelryData.inc")
set(jw_old "")
if(EXISTS "${jw_inc}")
  file(READ "${jw_inc}" jw_old)
endif()
if(NOT jw_old STREQUAL DNURBS_JEWELRY_TEXT)
  file(WRITE "${jw_inc}" "${DNURBS_JEWELRY_TEXT}")
endif()
# Card 66S-1 (docs/commands/batch66_jewelry_language.md, 66S): the scales of the scale-free tools, data/scales.json,
# built in as generated/core/ScalesData.inc (read by core/Scales.cpp).
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/data/scales.json" sc_text)
set(sc_new "R\"DNSCALES(${sc_text})DNSCALES\"\n")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/scales.json")
set(sc_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/ScalesData.inc")
set(sc_old "")
if(EXISTS "${sc_inc}")
  file(READ "${sc_inc}" sc_old)
endif()
if(NOT sc_old STREQUAL sc_new)
  file(WRITE "${sc_inc}" "${sc_new}")
endif()
# Card 68A (docs/commands/batch68_garments.md): the body size tables and fabric presets, data/garment/sizes.json and
# fabrics.json, built in as generated/core/Garment{Sizes,Fabrics}Data.inc (read by core/Mannequin.cpp and core/Fabric.cpp).
foreach(gm_file sizes fabrics)
  file(READ "${CMAKE_CURRENT_SOURCE_DIR}/data/garment/${gm_file}.json" gm_text)
  set(gm_new "R\"DNGARMENT(${gm_text})DNGARMENT\"\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/garment/${gm_file}.json")
  if(gm_file STREQUAL "sizes")
    set(gm_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/GarmentSizesData.inc")
  else()
    set(gm_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/GarmentFabricsData.inc")
  endif()
  set(gm_old "")
  if(EXISTS "${gm_inc}")
    file(READ "${gm_inc}" gm_old)
  endif()
  if(NOT gm_old STREQUAL gm_new)
    file(WRITE "${gm_inc}" "${gm_new}")
  endif()
endforeach()
# Card 41B (docs/commands/diagram.md): the diagram styles, data/diagram_styles/*.json, built into the core as text
# (generated/core/DiagramStylesData.inc, read by core/DiagramStyle.cpp); CMake runs again when one changes.
file(GLOB DNURBS_DIAGRAM_STYLE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/diagram_styles/*.json")
set(DNURBS_DIAGRAM_STYLES_TEXT "")
foreach(ds_file ${DNURBS_DIAGRAM_STYLE_FILES})
  file(READ "${ds_file}" ds_text)
  get_filename_component(ds_name "${ds_file}" NAME_WE)
  string(APPEND DNURBS_DIAGRAM_STYLES_TEXT "{\"${ds_name}\", R\"DNSTYLE(${ds_text})DNSTYLE\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ds_file}")
endforeach()
set(ds_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/DiagramStylesData.inc")
set(ds_old "")
if(EXISTS "${ds_inc}")
  file(READ "${ds_inc}" ds_old)
endif()
if(NOT ds_old STREQUAL DNURBS_DIAGRAM_STYLES_TEXT)
  file(WRITE "${ds_inc}" "${DNURBS_DIAGRAM_STYLES_TEXT}")
endif()
# Card 41D (docs/commands/diagram.md, section 10): how each style draws analysis results, data/diagram_styles/analysis/
# *.json (named after the style they belong to), built in as generated/core/DiagramAnalysisStylesData.inc.
file(GLOB DNURBS_DIAGRAM_ANALYSIS_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/diagram_styles/analysis/*.json")
set(DNURBS_DIAGRAM_ANALYSIS_TEXT "")
foreach(da_file ${DNURBS_DIAGRAM_ANALYSIS_FILES})
  file(READ "${da_file}" da_text)
  get_filename_component(da_name "${da_file}" NAME_WE)
  string(APPEND DNURBS_DIAGRAM_ANALYSIS_TEXT "{\"${da_name}\", R\"DNSTYLE(${da_text})DNSTYLE\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${da_file}")
endforeach()
set(da_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/DiagramAnalysisStylesData.inc")
set(da_old "")
if(EXISTS "${da_inc}")
  file(READ "${da_inc}" da_old)
endif()
if(NOT da_old STREQUAL DNURBS_DIAGRAM_ANALYSIS_TEXT)
  file(WRITE "${da_inc}" "${DNURBS_DIAGRAM_ANALYSIS_TEXT}")
endif()
# Card 52E (docs/commands/batch52_structure.md): how each diagram style draws a structure, data/diagram_styles/structure/
# *.json (named after the style they belong to), built in as generated/core/DiagramStructureStylesData.inc.
file(GLOB DNURBS_DIAGRAM_STRUCTURE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/diagram_styles/structure/*.json")
set(DNURBS_DIAGRAM_STRUCTURE_TEXT "")
foreach(dst_file ${DNURBS_DIAGRAM_STRUCTURE_FILES})
  file(READ "${dst_file}" dst_text)
  get_filename_component(dst_name "${dst_file}" NAME_WE)
  string(APPEND DNURBS_DIAGRAM_STRUCTURE_TEXT "{\"${dst_name}\", R\"DNSTYLE(${dst_text})DNSTYLE\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${dst_file}")
endforeach()
set(dst_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/DiagramStructureStylesData.inc")
set(dst_old "")
if(EXISTS "${dst_inc}")
  file(READ "${dst_inc}" dst_old)
endif()
if(NOT dst_old STREQUAL DNURBS_DIAGRAM_STRUCTURE_TEXT)
  file(WRITE "${dst_inc}" "${DNURBS_DIAGRAM_STRUCTURE_TEXT}")
endif()
# Card 52A (docs/commands/structure.md): the candidate structural systems, data/struct_systems/*.json (schema.json is
# their schema), built in as generated/core/StructSystemsData.inc (read by core/StructureSuggest.cpp).
file(GLOB DNURBS_STRUCT_SYSTEM_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/struct_systems/*.json")
set(DNURBS_STRUCT_SYSTEMS_TEXT "")
foreach(ss_file ${DNURBS_STRUCT_SYSTEM_FILES})
  file(READ "${ss_file}" ss_text)
  get_filename_component(ss_name "${ss_file}" NAME_WE)
  string(APPEND DNURBS_STRUCT_SYSTEMS_TEXT "{\"${ss_name}\", R\"DNSTRUCT(${ss_text})DNSTRUCT\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ss_file}")
endforeach()
set(ss_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/StructSystemsData.inc")
set(ss_old "")
if(EXISTS "${ss_inc}")
  file(READ "${ss_inc}" ss_old)
endif()
if(NOT ss_old STREQUAL DNURBS_STRUCT_SYSTEMS_TEXT)
  file(WRITE "${ss_inc}" "${DNURBS_STRUCT_SYSTEMS_TEXT}")
endif()
# Card 52C (docs/commands/batch52_structure.md): how StructureLayout draws each system (grid source, member sections and
# rule-of-thumb sizes; card 52D's hook), data/struct_layout/layouts.json, built in as generated/core/StructLayoutData.inc.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/data/struct_layout/layouts.json" sl_text)
set(sl_new "R\"DNLAYOUT(${sl_text})DNLAYOUT\"\n")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/struct_layout/layouts.json")
set(sl_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/StructLayoutData.inc")
set(sl_old "")
if(EXISTS "${sl_inc}")
  file(READ "${sl_inc}" sl_old)
endif()
if(NOT sl_old STREQUAL sl_new)
  file(WRITE "${sl_inc}" "${sl_new}")
endif()
# Card 48B (docs/commands/proportions.md): proportion systems, data/proportion_systems/*.json (schema.json is the format),
# built in as generated/core/ProportionSystemsData.inc (read by core/Proportion.cpp).
file(GLOB DNURBS_PROPORTION_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/proportion_systems/*.json")
set(DNURBS_PROPORTION_TEXT "")
foreach(ps_file ${DNURBS_PROPORTION_FILES})
  file(READ "${ps_file}" ps_text)
  get_filename_component(ps_name "${ps_file}" NAME_WE)
  string(APPEND DNURBS_PROPORTION_TEXT "{\"${ps_name}\", R\"DNPROP(${ps_text})DNPROP\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ps_file}")
endforeach()
set(ps_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/ProportionSystemsData.inc")
set(ps_old "")
if(EXISTS "${ps_inc}")
  file(READ "${ps_inc}" ps_old)
endif()
if(NOT ps_old STREQUAL DNURBS_PROPORTION_TEXT)
  file(WRITE "${ps_inc}" "${DNURBS_PROPORTION_TEXT}")
endif()
# Card 48C (docs/commands/grammar.md): shape grammars, data/grammars/*.json (schema.json is the format), built in as
# generated/core/GrammarsData.inc (read by core/Grammar.cpp).
file(GLOB DNURBS_GRAMMAR_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/grammars/*.json")
set(DNURBS_GRAMMAR_TEXT "")
foreach(gr_file ${DNURBS_GRAMMAR_FILES})
  file(READ "${gr_file}" gr_text)
  get_filename_component(gr_name "${gr_file}" NAME_WE)
  string(APPEND DNURBS_GRAMMAR_TEXT "{\"${gr_name}\", R\"DNGRAM(${gr_text})DNGRAM\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${gr_file}")
endforeach()
set(gr_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/GrammarsData.inc")
set(gr_old "")
if(EXISTS "${gr_inc}")
  file(READ "${gr_inc}" gr_old)
endif()
if(NOT gr_old STREQUAL DNURBS_GRAMMAR_TEXT)
  file(WRITE "${gr_inc}" "${DNURBS_GRAMMAR_TEXT}")
endif()
# Card 49A (docs/commands/arch_styles.md): architectural styles, data/arch_styles/*.json (schema.json is the format),
# built in as generated/core/ArchStylesData.inc (read by core/arch/ArchStyle.cpp).
file(GLOB DNURBS_ARCH_STYLE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/arch_styles/*.json")
set(DNURBS_ARCH_STYLES_TEXT "")
foreach(as_file ${DNURBS_ARCH_STYLE_FILES})
  file(READ "${as_file}" as_text)
  get_filename_component(as_name "${as_file}" NAME_WE)
  string(APPEND DNURBS_ARCH_STYLES_TEXT "{\"${as_name}\", R\"DNSTYLE(${as_text})DNSTYLE\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${as_file}")
endforeach()
set(as_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/ArchStylesData.inc")
set(as_old "")
if(EXISTS "${as_inc}")
  file(READ "${as_inc}" as_old)
endif()
if(NOT as_old STREQUAL DNURBS_ARCH_STYLES_TEXT)
  file(WRITE "${as_inc}" "${DNURBS_ARCH_STYLES_TEXT}")
endif()
# Card 74A (docs/commands/batch74_design_moves_library.md): the design-moves library, data/design_moves/*.json
# (schema.json is the format), built in as generated/core/DesignMovesData.inc (read by core/arch/DesignMoves.cpp).
file(GLOB DNURBS_DESIGN_MOVE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/design_moves/*.json")
list(SORT DNURBS_DESIGN_MOVE_FILES)
set(DNURBS_DESIGN_MOVES_TEXT "")
foreach(dm_file ${DNURBS_DESIGN_MOVE_FILES})
  file(READ "${dm_file}" dm_text)
  get_filename_component(dm_name "${dm_file}" NAME_WE)
  string(APPEND DNURBS_DESIGN_MOVES_TEXT "{\"${dm_name}\", R\"DNMOVE(${dm_text})DNMOVE\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${dm_file}")
endforeach()
set(dm_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/DesignMovesData.inc")
set(dm_old "")
if(EXISTS "${dm_inc}")
  file(READ "${dm_inc}" dm_old)
endif()
if(NOT dm_old STREQUAL DNURBS_DESIGN_MOVES_TEXT)
  file(WRITE "${dm_inc}" "${DNURBS_DESIGN_MOVES_TEXT}")
endif()
# Card 61A (docs/commands/batch61_form_styles.md): form languages, data/form_styles/*.json (schema.json is the format),
# built in as generated/core/FormStylesData.inc (read by core/FormStyle.cpp).
file(GLOB DNURBS_FORM_STYLE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/form_styles/*.json")
set(DNURBS_FORM_STYLES_TEXT "")
foreach(fs_file ${DNURBS_FORM_STYLE_FILES})
  file(READ "${fs_file}" fs_text)
  get_filename_component(fs_name "${fs_file}" NAME_WE)
  string(APPEND DNURBS_FORM_STYLES_TEXT "{\"${fs_name}\", R\"DNSTYLE(${fs_text})DNSTYLE\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${fs_file}")
endforeach()
set(fs_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/FormStylesData.inc")
set(fs_old "")
if(EXISTS "${fs_inc}")
  file(READ "${fs_inc}" fs_old)
endif()
if(NOT fs_old STREQUAL DNURBS_FORM_STYLES_TEXT)
  file(WRITE "${fs_inc}" "${DNURBS_FORM_STYLES_TEXT}")
endif()
# Card 66A (docs/commands/batch66_jewelry_language.md): jewelry types and styles, data/jewelry_styles/*.json (schema.json
# is the format), built in as generated/core/JewelryStylesData.inc (read by core/JewelryStyle.cpp).
file(GLOB DNURBS_JEWELRY_STYLE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/jewelry_styles/*.json")
set(DNURBS_JEWELRY_STYLES_TEXT "")
foreach(js_file ${DNURBS_JEWELRY_STYLE_FILES})
  file(READ "${js_file}" js_text)
  get_filename_component(js_name "${js_file}" NAME_WE)
  string(APPEND DNURBS_JEWELRY_STYLES_TEXT "{\"${js_name}\", R\"DNSTYLE(${js_text})DNSTYLE\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${js_file}")
endforeach()
set(js_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/JewelryStylesData.inc")
set(js_old "")
if(EXISTS "${js_inc}")
  file(READ "${js_inc}" js_old)
endif()
if(NOT js_old STREQUAL DNURBS_JEWELRY_STYLES_TEXT)
  file(WRITE "${js_inc}" "${DNURBS_JEWELRY_STYLES_TEXT}")
endif()
# Card 66D: the style library's periods, regions and designers, data/jewelry_styles/library/*.json (the same format),
# built in as generated/core/JewelryStyleLibraryData.inc (read by core/JewelryStyleLibrary.cpp, over card 66A's entries).
file(GLOB DNURBS_JEWELRY_LIBRARY_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/jewelry_styles/library/*.json")
set(DNURBS_JEWELRY_LIBRARY_TEXT "")
foreach(jl_file ${DNURBS_JEWELRY_LIBRARY_FILES})
  file(READ "${jl_file}" jl_text)
  get_filename_component(jl_name "${jl_file}" NAME_WE)
  string(APPEND DNURBS_JEWELRY_LIBRARY_TEXT "{\"${jl_name}\", R\"DNSTYLE(${jl_text})DNSTYLE\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${jl_file}")
endforeach()
set(jl_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/JewelryStyleLibraryData.inc")
set(jl_old "")
if(EXISTS "${jl_inc}")
  file(READ "${jl_inc}" jl_old)
endif()
if(NOT jl_old STREQUAL DNURBS_JEWELRY_LIBRARY_TEXT)
  file(WRITE "${jl_inc}" "${DNURBS_JEWELRY_LIBRARY_TEXT}")
endif()
# Card 66B (docs/commands/batch66_jewelry_language.md "66B"): the jewelry piece types' skeletons, data/jewelry/types/*.json
# (schema.json is the format), built in as generated/core/JewelryTypesData.inc (read by core/JewelryPiece.cpp).
file(GLOB DNURBS_JEWELRY_TYPE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/jewelry/types/*.json")
set(DNURBS_JEWELRY_TYPES_TEXT "")
foreach(jt_file ${DNURBS_JEWELRY_TYPE_FILES})
  file(READ "${jt_file}" jt_text)
  get_filename_component(jt_name "${jt_file}" NAME_WE)
  string(APPEND DNURBS_JEWELRY_TYPES_TEXT "{\"${jt_name}\", R\"DNTYPE(${jt_text})DNTYPE\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${jt_file}")
endforeach()
set(jt_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/JewelryTypesData.inc")
set(jt_old "")
if(EXISTS "${jt_inc}")
  file(READ "${jt_inc}" jt_old)
endif()
if(NOT jt_old STREQUAL DNURBS_JEWELRY_TYPES_TEXT)
  file(WRITE "${jt_inc}" "${DNURBS_JEWELRY_TYPES_TEXT}")
endif()
# Card 67A (docs/commands/batch67_vehicles.md "67A"): the vehicle categories, data/vehicles/*.json (schema.json is the
# format) and card 67D's form languages, data/vehicles/languages/*.json (the same format and library;
# tools/vehicles/make_data.py writes them), built in as generated/core/VehiclesData.inc (read by core/Vehicle.cpp).
file(GLOB DNURBS_VEHICLE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/vehicles/*.json"
     "${CMAKE_CURRENT_SOURCE_DIR}/data/vehicles/languages/*.json")  # card 67D: the form languages, the same library
set(DNURBS_VEHICLES_TEXT "")
foreach(vh_file ${DNURBS_VEHICLE_FILES})
  file(READ "${vh_file}" vh_text)
  get_filename_component(vh_name "${vh_file}" NAME_WE)
  string(APPEND DNURBS_VEHICLES_TEXT "{\"${vh_name}\", R\"DNVEH(${vh_text})DNVEH\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${vh_file}")
endforeach()
set(vh_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/VehiclesData.inc")
set(vh_old "")
if(EXISTS "${vh_inc}")
  file(READ "${vh_inc}" vh_old)
endif()
if(NOT vh_old STREQUAL DNURBS_VEHICLES_TEXT)
  file(WRITE "${vh_inc}" "${DNURBS_VEHICLES_TEXT}")
endif()
# Card 50A (docs/commands/components.md): component types (windows, doors, frames, louvres, stairs ...),
# data/arch_components/*.json (schema.json is the format), built in as generated/core/ArchComponentsData.inc (read by
# core/arch/ComponentType.cpp).
file(GLOB DNURBS_ARCH_COMPONENT_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/arch_components/*.json")
set(DNURBS_ARCH_COMPONENTS_TEXT "")
foreach(ac_file ${DNURBS_ARCH_COMPONENT_FILES})
  file(READ "${ac_file}" ac_text)
  get_filename_component(ac_name "${ac_file}" NAME_WE)
  string(APPEND DNURBS_ARCH_COMPONENTS_TEXT "{\"${ac_name}\", R\"DNCOMP(${ac_text})DNCOMP\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ac_file}")
endforeach()
set(ac_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/ArchComponentsData.inc")
set(ac_old "")
if(EXISTS "${ac_inc}")
  file(READ "${ac_inc}" ac_old)
endif()
if(NOT ac_old STREQUAL DNURBS_ARCH_COMPONENTS_TEXT)
  file(WRITE "${ac_inc}" "${DNURBS_ARCH_COMPONENTS_TEXT}")
endif()
# Card 71E (docs/commands/batch71_blender_unreal.md): the built-in assets, data/assets/<folder>/*.json and *.dnnode, built
# in as generated/core/AssetsData.inc ({"<folder>/<file>", text}, read by core/Assets.cpp).
file(GLOB DNURBS_ASSET_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/assets/*/*.json" "${CMAKE_CURRENT_SOURCE_DIR}/data/assets/*/*.dnnode")
list(SORT DNURBS_ASSET_FILES)
set(DNURBS_ASSETS_TEXT "")
foreach(at_file ${DNURBS_ASSET_FILES})
  file(READ "${at_file}" at_text)
  file(RELATIVE_PATH at_name "${CMAKE_CURRENT_SOURCE_DIR}/data/assets" "${at_file}")
  string(APPEND DNURBS_ASSETS_TEXT "{\"${at_name}\", R\"DNASSET(${at_text})DNASSET\"},\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${at_file}")
endforeach()
set(at_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/AssetsData.inc")
set(at_old "")
if(EXISTS "${at_inc}")
  file(READ "${at_inc}" at_old)
endif()
if(NOT at_old STREQUAL DNURBS_ASSETS_TEXT OR NOT EXISTS "${at_inc}")
  file(WRITE "${at_inc}" "${DNURBS_ASSETS_TEXT}")
endif()
# Batch 26B (docs/commands/mcp_knowledge.md): the command guides MCP clients read, data/mcp/command_guides.json built
# into the core as text (generated/core/CommandGuidesData.inc, read by core/CommandGuides.cpp).
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/data/mcp/command_guides.json" cg_text)
set(cg_new "R\"DNGUIDES(${cg_text})DNGUIDES\"\n")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/mcp/command_guides.json")
set(cg_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/CommandGuidesData.inc")
set(cg_old "")
if(EXISTS "${cg_inc}")
  file(READ "${cg_inc}" cg_old)
endif()
if(NOT cg_old STREQUAL cg_new)
  file(WRITE "${cg_inc}" "${cg_new}")
endif()
# Batch 27C (docs/commands/mcp_ai_modeling.md): the modeling guide (get_guide, MCP resources), data/mcp/modeling_guide.json
# built in the same way (generated/core/ModelingGuideData.inc, read by core/ModelingGuide.cpp).
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/data/mcp/modeling_guide.json" mg_text)
set(mg_new "R\"DNGUIDE(${mg_text})DNGUIDE\"\n")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/mcp/modeling_guide.json")
set(mg_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/ModelingGuideData.inc")
set(mg_old "")
if(EXISTS "${mg_inc}")
  file(READ "${mg_inc}" mg_old)
endif()
if(NOT mg_old STREQUAL mg_new)
  file(WRITE "${mg_inc}" "${mg_new}")
endif()
# Card PAUSEAI: the domains paused for AI clients, data/mcp/paused_domains.json, the
# same way (generated/core/PausedDomainsData.inc, read by core/PausedDomains.cpp).
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/data/mcp/paused_domains.json" pd_text)
# Card 58E: src/Registry.cpp reads the same text (its hidden_in_ui domains leave the interface), in every target it is in.
set_source_files_properties(src/Registry.cpp PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(pd_new "R\"DNPAUSED(${pd_text})DNPAUSED\"\n")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/mcp/paused_domains.json")
set(pd_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/PausedDomainsData.inc")
set(pd_old "")
if(EXISTS "${pd_inc}")
  file(READ "${pd_inc}" pd_old)
endif()
if(NOT pd_old STREQUAL pd_new)
  file(WRITE "${pd_inc}" "${pd_new}")
endif()

# Batch 27D (docs/commands/mcp_ai_modeling.md): the node guides, data/mcp/node_guides.json, the same way
# (generated/core/NodeGuidesData.inc, read by core/NodeGuides.cpp).
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/data/mcp/node_guides.json" ng_text)
set(ng_new "R\"DNNODEGUIDES(${ng_text})DNNODEGUIDES\"\n")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/mcp/node_guides.json")
set(ng_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/NodeGuidesData.inc")
set(ng_old "")
if(EXISTS "${ng_inc}")
  file(READ "${ng_inc}" ng_old)
endif()
if(NOT ng_old STREQUAL ng_new)
  file(WRITE "${ng_inc}" "${ng_new}")
endif()
# Card 34E (docs/commands/ai_freeform.md): the node graph templates, data/mcp/node_templates.json, the same way
# (generated/core/NodeTemplatesData.inc, read by core/nodes/GraphBuild.cpp).
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/data/mcp/node_templates.json" nt_text)
set(nt_new "R\"DNNODETEMPLATES(${nt_text})DNNODETEMPLATES\"\n")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/mcp/node_templates.json")
set(nt_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/NodeTemplatesData.inc")
set(nt_old "")
if(EXISTS "${nt_inc}")
  file(READ "${nt_inc}" nt_old)
endif()
if(NOT nt_old STREQUAL nt_new)
  file(WRITE "${nt_inc}" "${nt_new}")
endif()
target_include_directories(dnurbs_core PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
# Card PROV (docs/legal/provenance.md): the build's record (src/core/Provenance.h): the source tree's hash and commit, or a
# hash of the source files without git, written to generated/core/ProvenanceData.inc at every build (only when it changes).
set(prov_inc "${CMAKE_CURRENT_BINARY_DIR}/generated/core/ProvenanceData.inc")
execute_process(COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DOUT=${prov_inc} -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/license/provenance.cmake)
add_custom_target(dnurbs_provenance ALL
  COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DOUT=${prov_inc} -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/license/provenance.cmake
  BYPRODUCTS ${prov_inc} VERBATIM)
add_dependencies(dnurbs_core dnurbs_provenance)

enable_testing()
# Every tests/test_*.cpp except the ones of the Qt test programs below.
file(GLOB DNURBS_CORE_TESTS CONFIGURE_DEPENDS tests/test_*.cpp)
list(FILTER DNURBS_CORE_TESTS EXCLUDE REGEX "test_(viewport|viewport_display_more|viewport_print|viewport_perf_dwg|text_outlines|layers_panel|where_is|shown_layout|dxf_converter)\\.cpp$")
add_executable(dnurbs_tests ${DNURBS_CORE_TESTS})
target_link_libraries(dnurbs_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" dnurbs_openskp)
target_compile_definitions(dnurbs_tests PRIVATE DNURBS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME core COMMAND dnurbs_tests)

# Card 40D: native node packs. The public interface is include/sophicfire/NodePlugin.h (a pack is built against it
# only); the core loads packs (src/core/nodes/NativePacks.*). The Environment pack is the first official one: its own
# library, copied into Sophicfire.app/Contents/PlugIns/nodepacks (the built-in packs folder).
target_include_directories(dnurbs_core PUBLIC include)
# Card RELEASE (docs/commands/release.md): the version is set in one place, project() above; PUBLIC so the app's
# QCoreApplication::applicationVersion(), the MCP server's serverInfo and Info.plist all take it from there.
target_compile_definitions(dnurbs_core PUBLIC DNURBS_APP_VERSION="${PROJECT_VERSION}")
target_link_libraries(dnurbs_core PUBLIC ${CMAKE_DL_LIBS})
add_library(sf_environment MODULE nodepacks/environment/EnvironmentPack.cpp nodepacks/environment/Solar.h
            nodepacks/environment/Epw.h nodepacks/environment/Rays.h include/sophicfire/NodePlugin.h
            nodepacks/environment/WindKinds.cpp nodepacks/environment/WindKinds.h nodepacks/environment/Lbm.h  # 41E: wind
            nodepacks/environment/DiagramKinds.cpp nodepacks/environment/DiagramKinds.h)  # 41D: diagram layers
target_include_directories(sf_environment PRIVATE include)
set_target_properties(sf_environment PROPERTIES PREFIX "" OUTPUT_NAME Environment CXX_VISIBILITY_PRESET hidden
                      LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/nodepacks")
if(APPLE)
  set_target_properties(sf_environment PROPERTIES SUFFIX ".dylib")
endif()
foreach(v 1 2 3 4 5 6 7)  # the loader test's packs (tests/nodepacks/test_pack.cpp)
  add_library(sf_test_pack_${v} MODULE tests/nodepacks/test_pack.cpp)
  target_include_directories(sf_test_pack_${v} PRIVATE include)
  target_compile_definitions(sf_test_pack_${v} PRIVATE SF_TEST_VARIANT=${v})
  set_target_properties(sf_test_pack_${v} PROPERTIES PREFIX "" OUTPUT_NAME test_pack_${v} CXX_VISIBILITY_PRESET hidden
                        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test_nodepacks")
  if(APPLE)
    set_target_properties(sf_test_pack_${v} PROPERTIES SUFFIX ".dylib")
  endif()
  add_dependencies(dnurbs_tests sf_test_pack_${v})
endforeach()
add_dependencies(dnurbs_tests sf_environment)
target_compile_definitions(dnurbs_tests PRIVATE DNURBS_TEST_PACK_DIR="${CMAKE_BINARY_DIR}/test_nodepacks"
                           DNURBS_ENV_PACK_DIR="${CMAKE_BINARY_DIR}/nodepacks")

qt_add_executable(dnurbs MACOSX_BUNDLE
    src/main.cpp
    src/Language.h src/Language.cpp
    src/SettingsDialog.h src/SettingsDialog.cpp
    src/ProgramOptions.h src/ProgramOptions.cpp src/DocumentPropertiesDialog.h src/DocumentPropertiesDialog.cpp src/MainWindowSettings.cpp
    src/DwgConverter.h src/DwgConverter.cpp  # card DWG-A: the user's DWG converter (docs/commands/dwg_import.md)
    src/SkpWorker.h src/SkpWorker.cpp  # SketchUp files in a process of their own (docs/commands/skp.md)
    src/Registry.h src/Registry.cpp
    src/WhereIs.h src/WhereIs.cpp
    src/PlaceholderIcon.h src/PlaceholderIcon.cpp
    src/CommandButton.h src/CommandButton.cpp
    src/ViewportWidget.h src/ViewportWidget.cpp
    src/GlLines.h src/GlLines.cpp src/GlPrograms.h src/GlPrograms.cpp
    src/GlPoints.h src/GlPoints.cpp
    src/GlShaded.h src/GlShaded.cpp
    src/GlSdf.h src/GlSdf.cpp  # card 37C: SDF objects ray-marched
    src/GlPictures.h src/GlPictures.cpp  # batch 19, views_windows card
    src/MainWindow.h src/MainWindow.cpp src/MainWindowControl.cpp
    src/ControlServer.h src/ControlServer.cpp
    src/AppAwake.h src/AppAwake.cpp  # card 56B
    src/LayersPanel.h src/LayersPanel.cpp
    src/LayerStatesDialog.h src/LayerStatesDialog.cpp
    src/NamedViewsPanel.h src/NamedViewsPanel.cpp
    src/BlocksPanel.h src/BlocksPanel.cpp
    src/SelectionFilterPanel.h src/SelectionFilterPanel.cpp
    src/MainWindowBlocks.cpp
    src/MainWindowCamera.cpp
    src/AnnotationStylesPanel.h src/AnnotationStylesPanel.cpp
    src/MainWindowSubD.cpp
    src/SubDPanel.h src/SubDPanel.cpp
    src/StatusBarFit.h src/StatusBarFit.cpp src/ToolTabBar.h  # card 77S: docs/commands/ui_placement.md
    src/PickModeSwitch.h src/PickModeSwitch.cpp  # card 77R: docs/commands/direct_pick_drag.md
    src/MainWindowSymmetry.cpp
    src/MainWindowSoftLasso.cpp
    src/MainWindowSketch.cpp
    src/MainWindowShadows.cpp
    src/MainWindowDisplayMore.cpp
    src/DisplayPanel.h
    src/DisplayPanel.cpp
    src/MainWindowUVN.cpp
    src/MainWindowOneShot.cpp
    src/MainWindowToolsFiles.cpp src/CommandHistoryWindow.h src/CommandHistoryWindow.cpp
    src/MainWindowNamedPanels.cpp src/NamedPanels.h src/NamedPanels.cpp src/WindowLayouts.h src/WindowLayouts.cpp
    src/MainWindowHistory.cpp
    src/MainWindowLayouts.cpp
    src/MainWindowFilesPrint.cpp src/PrintWindow.h src/PrintWindow.cpp
    src/DiagramPaint.h src/DiagramPaint.cpp src/DiagramWindow.h src/DiagramWindow.cpp src/MainWindowDiagram.cpp  # card 41B
    src/MainWindowDiagramAnalysis.cpp  # card 41D
    src/MainWindowProportions.cpp  # card 48B: Proportions' diagram
    src/MainWindowTraceryPlate.cpp  # card 47F: the tracery plate and its replay
    src/MainWindowRecipes.cpp  # card 45F: ExplodedAssembly
    src/MainWindowArchitecture.cpp src/ArchitectureLauncher.h src/ArchitectureLauncher.cpp  # card 45H: the Architecture window
    src/MainWindowAnalysis.cpp src/AnalysisWindow.h src/AnalysisWindow.cpp  # card 41F: the Analysis command
    src/MainWindowPointPick.cpp  # card 44G: points picked in a view for another window
    src/MainWindowMcpDiagram.cpp src/McpDiagram.h src/McpDiagram.cpp  # card 41C: MCP's diagram tool
    src/MainWindowUndoEdit.cpp
    src/MainWindowTerrain.cpp
    src/MainWindowSculpt.cpp
    src/MainWindowBalloon.cpp
    src/MainWindowTransformCPlane.cpp
    src/MainWindowFoldedShell.cpp src/FoldedShellPanel.h src/FoldedShellPanel.cpp
    src/MainWindowGenerative.cpp src/GenerativePanel.h src/GenerativePanel.cpp
    src/MainWindowVoxel.cpp
    src/MainWindowBricks.cpp  # batch 23, bricks card
    src/MainWindowSdf.cpp src/SdfRegionOptionsPanel.h src/SdfRegionOptionsPanel.cpp  # card SDFR-2: SDFRegion's options panel
    src/MainWindowMcp.cpp  # docs/commands/mcp.md
    src/GeneratorSliders.h src/GeneratorSliders.cpp  # card GENSLIDER: the generator's parameters as sliders
    src/MainWindowGenerators.cpp  # card CODEGEN: code generators kept in the model (docs/commands/code_generators.md)
    src/MainWindowMcpNodes.cpp  # batch 27D: nodes and scripts for MCP clients (docs/commands/mcp_ai_modeling.md)
    src/McpBridge.h src/McpBridge.cpp
    src/McpIntentPlace.h src/McpIntentPlace.cpp  # batch 33B: docs/commands/ai_native_intents.md
    src/McpIntentFreeform.h src/McpIntentFreeform.cpp  # batch 34B: docs/commands/ai_freeform.md
    src/McpIntentSubD.h src/McpIntentSubD.cpp  # card 34C: docs/commands/ai_freeform.md
    src/McpIntentHard.h src/McpIntentHard.cpp  # card 34D: docs/commands/ai_freeform.md
    src/McpIntentForm.h src/McpIntentForm.cpp  # card 61A: docs/commands/batch61_form_styles.md
    src/McpIntentJewelry.h src/McpIntentJewelry.cpp  # card 66G: docs/commands/batch66_jewelry_language.md
    src/McpIntentVehicle.h src/McpIntentVehicle.cpp  # card 67E: docs/commands/batch67_vehicles.md
    src/McpIntentDesign.h src/McpIntentDesign.cpp  # card 74D: docs/commands/batch74_design_moves_library.md
    src/McpIntentArch.h src/McpIntentArch.cpp src/MainWindowMcpArch.cpp  # card 35B: docs/commands/arch_objects_semantics.md
    src/McpNodesBuild.h src/McpNodesBuild.cpp  # card 34E: docs/commands/ai_freeform.md
    src/McpNodesOps.h src/McpNodesOps.cpp  # card NODEAI: docs/commands/nodes_for_ai.md
    src/McpNodesExplain.h src/McpNodesExplain.cpp  # card 40E: explain, savekind, node examples
    src/McpBuilding.h src/McpBuilding.cpp src/MainWindowMcpBuilding.cpp  # card 35C: docs/commands/arch_objects_semantics.md
    src/McpModelingLogic.h src/McpModelingLogic.cpp src/MainWindowMcpReference.cpp  # cards 35L-0 / 35L-A: docs/commands/ai_modeling_logic.md
    src/McpLook.h src/McpLook.cpp src/MainWindowMcpLook.cpp  # card 39M2a: what a call changed on screen
    src/McpStructure.h src/McpStructure.cpp  # card 39L: the part structure
    src/McpMesh.h src/McpMesh.cpp  # card 39N: reference_mesh
    src/McpSculpt.h src/McpSculpt.cpp  # card SCULPT-AI-A: sculpt (docs/commands/sculpt_ai.md)
    src/McpCameraPairs.h src/McpCameraPairs.cpp  # card 39Z: reference_image op=camera pairs=
    src/McpLikeness.h src/McpLikeness.cpp  # card LIKE: docs/commands/likeness.md (check likeness: options, images, pictures)
    src/McpConfig.h src/McpConfig.cpp
    src/MainWindowAiRender.cpp src/AiRender.h src/AiRender.cpp  # docs/commands/ai_render.md
    src/MainWindowGrowth.cpp
    src/GrowthPanel.h
    src/GrowthPanel.cpp
    src/MainWindowFilletDrag.cpp
    src/MainWindowDirectEdit.cpp  # batch 25: docs/commands/direct_pick_drag.md
    src/MainWindowMcpParts.cpp  # batch 27A: docs/commands/mcp_ai_modeling.md
    src/MainWindowCallouts.cpp src/CalloutView.h src/CalloutView.cpp  # card 39I: docs/commands/callout.md
    src/MainWindowRealInput.cpp  # card 39O1: real input through the window system (control_channel.md)
    src/CalloutsPanel.h src/CalloutsPanel.cpp  # card 39I2: the Callouts panel (callout.md §9)
    src/StrategyBoard.h src/StrategyBoard.cpp src/MainWindowStoryboard.cpp  # card 39X2: the modeling-strategy storyboard
    src/McpStoryboard.h src/McpStoryboard.cpp  # card 39X2: MCP's storyboard tool
    src/McpStyles.h src/McpStyles.cpp  # card 49A: describe_style, find_styles
    src/McpDesignMoves.h src/McpDesignMoves.cpp  # card 74B: find_moves, describe_move, apply_move
    src/ArchStyleWindow.h src/ArchStyleWindow.cpp  # the Architectural style window (2026-11-29)
    src/JewelryStyleWindow.h src/JewelryStyleWindow.cpp src/JewelrySheetPaint.h src/JewelrySheetPaint.cpp  # card 66A: the Jewelry window
    src/MainWindowJewelry.cpp  # card 66A: JewelryStyle alone opens the Jewelry window
    src/VehicleWindow.h src/VehicleWindow.cpp src/MainWindowVehicle.cpp  # card 67E: the Vehicle window, reference_image op=vehicle
    src/FormStyleWindow.h src/FormStyleWindow.cpp src/MainWindowFormStyles.cpp  # card 61D: the Form language window
    src/ImageTo3DDialog.h src/ImageTo3DDialog.cpp src/MainWindowImageTo3D.cpp  # card I3D: the Image to 3D window
    src/RenderWindow.h src/RenderWindow.cpp src/RenderWebView.h src/MainWindowRenderWindow.cpp  # card THREE-RENDER: the render window
    src/McpRenderWindow.h src/McpRenderWindow.cpp  # card THREE-RENDER: MCP's render_window tool
    src/RenderShowPanel.h src/RenderShowPanel.cpp  # card THREE-SHOW: the render window's Presentation list
    src/PresentationBoard.h src/PresentationBoard.cpp src/ShowSheetPaint.h src/ShowSheetPaint.cpp src/MainWindowPresentationBoard.cpp  # card SHOW-BOARD
    src/MainWindowStyles.cpp  # card 49F: own styles, write_style, reference_image op=style, compare_styles, ArchStyleSheet
    src/McpComponents.h src/McpComponents.cpp  # card 50A: describe_component
    src/SchedulePanel.h src/SchedulePanel.cpp src/MainWindowSchedule.cpp src/McpSchedule.h src/McpSchedule.cpp  # card 51B: the live schedule
    src/MainWindowDrawings.cpp src/McpDrawings.h src/McpDrawings.cpp  # batch 57: drawings and sheets
    src/CommandOptionsPanel.h src/CommandOptionsPanel.cpp src/MainWindowDrawCutPanel.cpp  # card DCUT-3: a command's own panel (DrawCut)
    src/CutterList.h src/CutterList.cpp  # card DCUT-LIST: the DrawCut panel's Cutters list
    src/DesignOptionsPanel.h src/DesignOptionsPanel.cpp src/MainWindowDesignOptions.cpp src/McpDesignOptions.h src/McpDesignOptions.cpp  # card 51C: design options
    src/MaterialsPanel.h src/MaterialsPanel.cpp src/MainWindowMaterials.cpp  # card THREE-MAT2: the Materials panel
    src/McpStructSystem.h src/McpStructSystem.cpp  # card 52E: the structure tool
    src/McpModifiers.h src/McpModifiers.cpp src/MainWindowModifiers.cpp  # card 62A: modifier stacks
    src/McpParams.h src/McpParams.cpp src/MainWindowParams.cpp  # card 62C: live parameters, kept relations
    src/McpFields.h src/McpFields.cpp src/MainWindowFields.cpp  # card 62D: field objects
    src/McpCloners.h src/McpCloners.cpp src/MainWindowCloners.cpp  # card 62E: cloners and effectors
    src/McpExport.h src/McpExport.cpp src/MainWindowExport.cpp  # card 71A: glTF and USD export
    src/AdjustLastPanel.h src/AdjustLastPanel.cpp src/McpAdjustLast.h src/McpAdjustLast.cpp src/MainWindowAdjustLast.cpp  # card 71C: adjust the last step
    src/MainWindowActions.cpp  # card 71D: every action as a command line
    src/McpAssets.h src/McpAssets.cpp src/MainWindowAssets.cpp src/AssetLibraryPanel.h src/AssetLibraryPanel.cpp  # card 71E: the asset library
    src/MainWindowNodeTools.cpp  # card 71F: node graphs saved as tools
    src/MainWindowLoops.cpp  # card 72B: loop rounds as storyboard frames
    src/MainWindowNodeUi.cpp src/NodeUiWindow.h src/NodeUiWindow.cpp  # card 72A: a node graph's own window
    src/ExploreUi.h src/ExploreUi.cpp src/McpExplore.h src/McpExplore.cpp src/MainWindowExplore.cpp  # card 72C: exploring a design space
    src/McpCloth.h src/McpCloth.cpp src/MainWindowCloth.cpp src/PatternOverlayPaint.h src/PatternOverlayPaint.cpp  # card 63A: pattern pieces and seams
    src/McpMusic.h src/McpMusic.cpp src/MainWindowMusic.cpp  # card 64A: scores read as data (read_music)
    src/McpDesignLoop.h src/McpDesignLoop.cpp src/MainWindowMcpDesignLoop.cpp  # batch 55: the AI design loop (design_loop)
    src/DiagramViewsWindow.h src/DiagramViewsWindow.cpp src/MainWindowDiagramViews.cpp  # card 51D: live diagram views
    src/MainWindowStructure.cpp  # card 52C: structure layouts drawn again a second after their form changed
    src/MainWindowMcpPlan.cpp  # batch 31A: docs/commands/ai_native_plan_check.md
    src/MainWindowMcpIntent.cpp  # batch 33A: docs/commands/ai_native_intents.md
    src/MainWindowMcpDesign.cpp  # batch 32C: docs/commands/ai_native_features.md
    src/MainWindowPausedAi.cpp  # card PAUSEAI: domains paused for AI clients (data/mcp/paused_domains.json)
    src/MainWindowMcpSubD.cpp  # card 34C: docs/commands/ai_freeform.md
    src/MainWindowMcpInputLog.cpp  # card 36B: docs/commands/batch36_gaps.md
    src/MainWindowGridSnap.cpp
    src/RelaxDialog.h src/RelaxDialog.cpp
    src/PropertiesPanel.h src/PropertiesPanel.cpp
    src/MarkupPanel.h src/MarkupPanel.cpp
    src/TextOutlines.h src/TextOutlines.cpp
    src/TextObjectDialog.h src/TextObjectDialog.cpp
    src/AnnotationTextDialog.h src/AnnotationTextDialog.cpp
    src/SmoothDialog.h src/SmoothDialog.cpp
    src/ReduceDialog.h src/ReduceDialog.cpp
    src/QuadRemeshDialog.h src/QuadRemeshDialog.cpp
    src/MainWindowBackground.cpp
    src/MainWindowProgress.cpp
    src/MainWindowViewsWindows.cpp src/ViewsWindowsPanels.h src/ViewsWindowsPanels.cpp  # batch 19, views_windows card
    src/MainWindowDrop.cpp  # 2026-11-22: files dragged in from Finder
    src/MainWindowScripting.cpp src/ScriptingPanels.h src/ScriptingPanels.cpp  # batch 20, scripting_extensions card
    src/MainWindowNodes.cpp src/NodeEditor.h src/NodeEditor.cpp src/NodeCanvas.h src/NodeCanvas.cpp src/NodeLibrary.h src/NodeLibrary.cpp  # batch 21, nodes card
    src/NodeImageExport.h src/NodeImageExport.cpp  # card NODEIMG: the graph as a picture
    src/NodeCommandOptionsUi.cpp  # 2026-12-07: command nodes' Options and Steps explained
    src/TilePicker.h src/TilePicker.cpp  # batch 23 card F (docs/commands/subd_nodes_tiles.md)
    src/TilePaint.h src/TilePaint.cpp  # card TILE-LIB: the units' 3 x 3 pictures
    src/NodeSubnetUi.h src/NodeSubnetUi.cpp  # batch 23, node editor card G
    src/NodeTreeUi.h src/NodeTreeUi.cpp  # batch 22 card C, data trees
    src/NodeExtras.h src/NodeScriptPanel.cpp src/NodeScriptWindow.cpp src/CodeEditor.h src/CodeEditor.cpp src/NodeHelp.cpp  # batch 22, node player card
    src/NodePhysicsUi.h src/NodePhysicsUi.cpp src/NodePhysicsGrab.cpp  # batch 23 card B, physics nodes
    src/NodeInputsUi.h src/NodeInputsUi.cpp  # batch 24 card N, special inputs and the solver
    src/NodeWedgeWindow.h src/NodeWedgeWindow.cpp  # card 44E, the Wedge window
    src/NodeWatch.h src/NodeWatch.cpp  # card 40K, watched values
    src/NodeHandlesUi.h src/NodeHandlesUi.cpp src/MainWindowNodeHandles.cpp  # card 44D, node handles in the viewports
    src/NodePointPickUi.h src/NodePointPickUi.cpp src/MainWindowNodePointPick.cpp  # card NPICK, Pick Points in the viewports
    src/TraceryHandlesUi.h src/TraceryHandlesUi.cpp src/MainWindowTraceryHandles.cpp  # card 47B, tracery grips in the viewports
    src/TraceryPanel.h src/TraceryPanel.cpp src/MainWindowTraceryPanel.cpp  # the Tracery panel (tracery.md section 19)
    src/NodeAttributeTable.h src/NodeAttributeTable.cpp  # card 43A, the attribute table
    src/WrapToolRow.h src/WrapToolRow.cpp  # toolbar tab rows that wrap (2026-12-01)
    src/MainWindowPlugins.cpp src/PluginManager.h src/PluginManager.cpp  # batch 23, plugins card
    src/LinetypeLook.h src/LinetypeLook.cpp
    assets/app/DNURBS.icns
)
# DNURBS's own app icon (made by tools/app_icon/make_app_icon.py from assets/app/DNURBS*.svg).
set_source_files_properties(assets/app/DNURBS.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
# Markup saves into <source>/testfiles/标注 when that folder exists (docs/commands/markup.md).
# A Release build (what people download) does not know the folder it was built from.
target_compile_definitions(dnurbs PRIVATE $<$<NOT:$<CONFIG:Release>>:DNURBS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}">)
# Card PROV (docs/legal/provenance.md): Help > About Sophicfire, and the texts it shows built in under :/legal/.
target_sources(dnurbs PRIVATE src/AboutDialog.h src/AboutDialog.cpp)
set(DNURBS_LEGAL_FILES NOTICE LICENSE third_party/opennurbs/LICENSE assets/fonts/OFL-NotoSansSC.txt
    assets/fonts/OFL-IBMPlexMono.txt assets/app/DNURBS.svg third_party/three/LICENSE third_party/rapier/LICENSE
    third_party/openskp/LICENSE third_party/miniz/LICENSE third_party/esbuild/LICENSE)
set_source_files_properties(third_party/esbuild/LICENSE PROPERTIES QT_RESOURCE_ALIAS esbuild-LICENSE.txt)  # card THREE-JS, item 1
set_source_files_properties(third_party/three/LICENSE PROPERTIES QT_RESOURCE_ALIAS three-LICENSE.txt)  # card THREE-RENDER
set_source_files_properties(third_party/rapier/LICENSE PROPERTIES QT_RESOURCE_ALIAS rapier-LICENSE.txt)  # card THREE-PHYS
set_source_files_properties(third_party/openskp/LICENSE PROPERTIES QT_RESOURCE_ALIAS openskp-LICENSE.txt)  # docs/commands/skp.md
set_source_files_properties(third_party/miniz/LICENSE PROPERTIES QT_RESOURCE_ALIAS miniz-LICENSE.txt)
set_source_files_properties(third_party/opennurbs/LICENSE PROPERTIES QT_RESOURCE_ALIAS opennurbs-LICENSE.txt)
set_source_files_properties(assets/fonts/OFL-NotoSansSC.txt PROPERTIES QT_RESOURCE_ALIAS OFL-NotoSansSC.txt)
set_source_files_properties(assets/fonts/OFL-IBMPlexMono.txt PROPERTIES QT_RESOURCE_ALIAS OFL-IBMPlexMono.txt)
set_source_files_properties(assets/app/DNURBS.svg PROPERTIES QT_RESOURCE_ALIAS app-icon.svg)
qt_add_resources(dnurbs legal PREFIX /legal FILES ${DNURBS_LEGAL_FILES})

# The registry is compiled into the app; --registry <dir> loads it from disk instead (for development).
# Card 41B (docs/commands/diagram.md): the diagram fonts (OFL, assets/fonts with their licences) in the bundle's
# Resources/fonts, and a small tool drawing the built-in examples to files (no window).
file(GLOB DNURBS_FONT_FILES CONFIGURE_DEPENDS assets/fonts/*.ttf assets/fonts/*.txt)
target_sources(dnurbs PRIVATE ${DNURBS_FONT_FILES})
set_source_files_properties(${DNURBS_FONT_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/fonts)
target_compile_definitions(dnurbs PRIVATE DNURBS_SOURCE_FONTS="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
add_executable(dnurbs_diagram_render tools/diagram_render/main.cpp src/DiagramPaint.h src/DiagramPaint.cpp)
target_include_directories(dnurbs_diagram_render PRIVATE src)
target_link_libraries(dnurbs_diagram_render PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" Qt6::Gui)
target_compile_definitions(dnurbs_diagram_render PRIVATE DNURBS_SOURCE_FONTS="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
# Card 61E: the form languages' preview pictures, without a window (tools/form_styles/make_previews.py runs it; OCCT's
# kernels linked below when it is built in, as the app has them).
add_executable(dnurbs_form_previews tools/form_previews/main.cpp src/DiagramPaint.h src/DiagramPaint.cpp)
target_include_directories(dnurbs_form_previews PRIVATE src)
target_link_libraries(dnurbs_form_previews PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" Qt6::Gui)
target_compile_definitions(dnurbs_form_previews PRIVATE DNURBS_SOURCE_FONTS="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
# Card 65A: the architectural styles' preview pictures on the slab test mass, without a window
# (tools/arch_styles/make_previews.py runs it).
add_executable(dnurbs_arch_previews tools/arch_previews/main.cpp src/DiagramPaint.h src/DiagramPaint.cpp)
target_include_directories(dnurbs_arch_previews PRIVATE src)
target_link_libraries(dnurbs_arch_previews PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" Qt6::Gui)
target_compile_definitions(dnurbs_arch_previews PRIVATE DNURBS_SOURCE_FONTS="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
# Card 66A: the jewelry types' and styles' preview pictures on the test pieces, without a window
# (tools/jewelry_styles/make_previews.py runs it; tools/eval/jewelry_sheet_eval.py too, for the blind baseline).
add_executable(dnurbs_jewelry_previews tools/jewelry_previews/main.cpp src/DiagramPaint.h src/DiagramPaint.cpp
               src/JewelrySheetPaint.h src/JewelrySheetPaint.cpp)
target_include_directories(dnurbs_jewelry_previews PRIVATE src)
target_link_libraries(dnurbs_jewelry_previews PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" Qt6::Gui)
target_compile_definitions(dnurbs_jewelry_previews PRIVATE DNURBS_SOURCE_FONTS="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
# Card 66B: the jewelry piece types' pictures (contact sheet, blind tiles, one piece, a size set), without a window
# (tools/eval/jewelry_sheet_eval.py --types runs it).
add_executable(dnurbs_jewelry_pieces tools/jewelry_pieces/main.cpp src/DiagramPaint.h src/DiagramPaint.cpp
               src/JewelrySheetPaint.h src/JewelrySheetPaint.cpp)
target_include_directories(dnurbs_jewelry_pieces PRIVATE src)
target_link_libraries(dnurbs_jewelry_pieces PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" Qt6::Gui)
target_compile_definitions(dnurbs_jewelry_pieces PRIVATE DNURBS_SOURCE_FONTS="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
# Card 67A: the vehicle categories' reference sheets and blind-test tiles, without a window (tools/vehicle_previews).
add_executable(dnurbs_vehicle_previews tools/vehicle_previews/main.cpp tools/vehicle_previews/shaded.cpp tools/vehicle_previews/shaded.h src/DiagramPaint.h src/DiagramPaint.cpp
               src/JewelrySheetPaint.h src/JewelrySheetPaint.cpp)
target_include_directories(dnurbs_vehicle_previews PRIVATE src)
target_link_libraries(dnurbs_vehicle_previews PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" Qt6::Gui)
target_compile_definitions(dnurbs_vehicle_previews PRIVATE DNURBS_SOURCE_FONTS="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
# Card TILE-LIB: the tile units' contact sheet and checks, without a window (tools/tile_previews/main.cpp).
add_executable(dnurbs_tile_previews tools/tile_previews/main.cpp src/TilePaint.h src/TilePaint.cpp)
target_include_directories(dnurbs_tile_previews PRIVATE src)
target_link_libraries(dnurbs_tile_previews PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" Qt6::Gui)
# Card 66C: the jewelry moves on the four test pieces, before and after, as sheets (tools/jewelry_moves/main.cpp).
add_executable(dnurbs_jewelry_moves tools/jewelry_moves/main.cpp src/DiagramPaint.h src/DiagramPaint.cpp src/JewelrySheetPaint.h
               src/JewelrySheetPaint.cpp)
target_include_directories(dnurbs_jewelry_moves PRIVATE src)
target_link_libraries(dnurbs_jewelry_moves PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" Qt6::Gui)
target_compile_definitions(dnurbs_jewelry_moves PRIVATE DNURBS_SOURCE_FONTS="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
# Card 41D: one small site through the Environment pack's analysis and diagram nodes, drawn as analysis sheets.
add_executable(dnurbs_analysis_render tools/diagram_analysis_render/main.cpp src/DiagramPaint.h src/DiagramPaint.cpp)
target_include_directories(dnurbs_analysis_render PRIVATE src)
target_link_libraries(dnurbs_analysis_render PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" Qt6::Gui)
target_compile_definitions(dnurbs_analysis_render PRIVATE DNURBS_SOURCE_FONTS="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts"
                           DNURBS_ENV_PACK_DIR="${CMAKE_BINARY_DIR}/nodepacks")
add_dependencies(dnurbs_analysis_render sf_environment)
file(GLOB_RECURSE REGISTRY_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS registry/*.json)
qt_add_resources(dnurbs registry
    PREFIX /
    FILES ${REGISTRY_FILES}
)
# The interface's translations (docs/commands/languages.md): translations/*.ts, kept up to date by
# tools/i18n/update_ts.py, compiled by lrelease and built in as :/i18n/dnurbs_<lang>.qm.
file(GLOB TS_FILES CONFIGURE_DEPENDS translations/dnurbs_*.ts)
qt_add_lrelease(TS_FILES ${TS_FILES} QM_FILES_OUTPUT_VARIABLE QM_FILES)
qt_add_resources(dnurbs i18n
    PREFIX /i18n
    BASE ${CMAKE_CURRENT_BINARY_DIR}
    FILES ${QM_FILES}
)
# Batch 19, views_windows card (docs/commands/views_windows.md): our own command cards, built in for CommandHelp / Help.
file(GLOB HELP_CARD_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS docs/commands/*.md)
qt_add_resources(dnurbs help_cards
    PREFIX /
    FILES ${HELP_CARD_FILES}
)
# Batch 20, scripting_extensions card: the module Python scripts import (dnurbs.py), built in as :/scripting/dnurbs.py.
qt_add_resources(dnurbs scripting
    PREFIX /
    BASE src
    FILES src/scripting/dnurbs.py src/scripting/dnurbs_plugin.py  # batch 23: the plugins' helper
)
# Card 40E: the node examples (our own graphs, data/node_examples), built in as :/node_examples/...
file(GLOB NODE_EXAMPLE_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS data/node_examples/*.dnnodes data/node_examples/index.json)
qt_add_resources(dnurbs node_examples
    PREFIX /
    BASE data
    FILES ${NODE_EXAMPLE_FILES}
)
# Card 45H: the Architecture window's thumbnails (drawn from our own examples by tools/arch_launcher/make_thumbnails.py).
file(GLOB ARCH_LAUNCHER_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS data/arch_launcher/*.png)
if(ARCH_LAUNCHER_FILES)
  qt_add_resources(dnurbs arch_launcher PREFIX / BASE data FILES ${ARCH_LAUNCHER_FILES})
endif()
# Card I3D: the Image to 3D window's platform list, built in for a program run without its sources (the window reads
# data/image_to_3d/platforms.json itself first, so a platform added there shows without a rebuild).
qt_add_resources(dnurbs image_to_3d PREFIX / BASE data FILES data/image_to_3d/platforms.json)
# Card 61E: the form languages' ready-made previews (data/form_styles/previews/<id>.png and .json, made by
# tools/form_styles/make_previews.py with dnurbs_form_previews below): the Form language window shows these.
file(GLOB FORM_PREVIEW_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS data/form_styles/previews/*.png data/form_styles/previews/*.json)
if(FORM_PREVIEW_FILES)
  qt_add_resources(dnurbs form_previews PREFIX / BASE data FILES ${FORM_PREVIEW_FILES})
endif()
# Card 65A: the architectural styles' ready-made previews (data/arch_styles/previews/<id>.png and .json, made by
# tools/arch_styles/make_previews.py with dnurbs_arch_previews): the Architectural style window shows these.
file(GLOB ARCH_PREVIEW_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS data/arch_styles/previews/*.png data/arch_styles/previews/*.json)
if(ARCH_PREVIEW_FILES)
  qt_add_resources(dnurbs arch_previews PREFIX / BASE data FILES ${ARCH_PREVIEW_FILES})
endif()
# Card 66A: the jewelry types' and styles' ready-made previews (data/jewelry_styles/previews/<id>.png and .json, made by
# tools/jewelry_styles/make_previews.py with dnurbs_jewelry_previews): the Jewelry window shows these.
file(GLOB JEWELRY_PREVIEW_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS data/jewelry_styles/previews/*.png data/jewelry_styles/previews/*.json)
if(JEWELRY_PREVIEW_FILES)
  qt_add_resources(dnurbs jewelry_previews PREFIX / BASE data FILES ${JEWELRY_PREVIEW_FILES})
endif()
# AI render's prompt templates (docs/commands/ai_render.md).
qt_add_resources(dnurbs ai_render
    PREFIX /
    FILES data/ai_render/templates.json
)
# DNURBS's own icons, one SVG per implemented command (docs/图标规范.md).
file(GLOB ICON_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS assets/icons/*.svg)
qt_add_resources(dnurbs icons
    PREFIX /
    FILES ${ICON_FILES}
)
# Card DCUT-3: the layouts of commands' own panels (src/CommandOptionsPanel.h), as :/command_panels/<Command>.json.
file(GLOB COMMAND_PANEL_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS data/command_panels/*.json)
qt_add_resources(dnurbs command_panels PREFIX / BASE data FILES ${COMMAND_PANEL_FILES})

set_target_properties(dnurbs PROPERTIES
    OUTPUT_NAME Sophicfire
    MACOSX_BUNDLE_BUNDLE_NAME Sophicfire
    MACOSX_BUNDLE_GUI_IDENTIFIER org.sophicfire.app
    MACOSX_BUNDLE_ICON_FILE DNURBS.icns
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"  # card RELEASE: from project() only
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_COPYRIGHT "Copyright (c) 2026 Wendong Wang"
)
target_compile_options(dnurbs PRIVATE ${DNURBS_WARNINGS})
# Card RELEASE (docs/commands/release.md, "Sparkle"): the in-app update check, built in when Sparkle.framework (MIT,
# tools/release/fetch_sparkle.sh) is in third_party/Sparkle. It checks only in a packaged app, whose Info.plist has the address.
set(DNURBS_SPARKLE_HERE OFF)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/Sparkle/Sparkle.framework")
  set(DNURBS_SPARKLE_HERE ON)
endif()
option(DNURBS_USE_SPARKLE "Build the update check with Sparkle.framework from third_party/Sparkle" ${DNURBS_SPARKLE_HERE})
if(DNURBS_USE_SPARKLE AND APPLE)
  find_library(DNURBS_SPARKLE_FRAMEWORK Sparkle PATHS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/Sparkle" NO_DEFAULT_PATH REQUIRED)
  target_sources(dnurbs PRIVATE src/UpdateCheck.h src/UpdateCheckSparkle.mm)
  set_source_files_properties(src/UpdateCheckSparkle.mm PROPERTIES LANGUAGE CXX COMPILE_OPTIONS "-xobjective-c++;-fobjc-arc")  # as C++, so with the same system headers as the rest
  target_link_libraries(dnurbs PRIVATE "${DNURBS_SPARKLE_FRAMEWORK}")
  target_compile_definitions(dnurbs PRIVATE DNURBS_HAS_SPARKLE=1)
  add_custom_command(TARGET dnurbs POST_BUILD
    COMMAND ditto "${DNURBS_SPARKLE_FRAMEWORK}" "$<TARGET_BUNDLE_CONTENT_DIR:dnurbs>/Frameworks/Sparkle.framework"
    COMMENT "Copying Sparkle.framework into Sophicfire.app" VERBATIM)
endif()
# Card THREE-RENDER (docs/commands/render_window.md): the render window's web view. On the Mac WebKit's WKWebView and,
# for its videos, AVFoundation (Objective-C++ with ARC, as UpdateCheckSparkle.mm); elsewhere one line says it is not
# there yet. three.js (third_party/three, MIT) and the page (data/render_window) go in Contents/Resources/render; a build
# run from its sources reads them from the source folders (RenderWindow::threeRoot, pageRoot).
if(APPLE)
  target_sources(dnurbs PRIVATE src/RenderWebViewMac.mm)
  set_source_files_properties(src/RenderWebViewMac.mm PROPERTIES LANGUAGE CXX COMPILE_OPTIONS "-xobjective-c++;-fobjc-arc")
  target_link_libraries(dnurbs PRIVATE "-framework WebKit" "-framework AVFoundation" "-framework CoreMedia" "-framework CoreVideo" "-framework Cocoa")
  add_custom_command(TARGET dnurbs POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:dnurbs>/Resources/render"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/third_party/three" "$<TARGET_BUNDLE_CONTENT_DIR:dnurbs>/Resources/render/three"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rapier" "$<TARGET_BUNDLE_CONTENT_DIR:dnurbs>/Resources/render/rapier"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/third_party/tidewater" "$<TARGET_BUNDLE_CONTENT_DIR:dnurbs>/Resources/render/tidewater"  # card ENV
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/data/render_window" "$<TARGET_BUNDLE_CONTENT_DIR:dnurbs>/Resources/render/render_window"
    COMMENT "Copying three.js, Rapier and the render window's page into Sophicfire.app"
    VERBATIM)
  # Card THREE-JS, item 1 (third_party/esbuild/README.md): the esbuild program that rewrites newer JavaScript, for this
  # Mac's kind of processor when it is in the source tree.
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
    set(DNURBS_ESBUILD "${CMAKE_CURRENT_SOURCE_DIR}/third_party/esbuild/darwin-arm64/esbuild")
  else()
    set(DNURBS_ESBUILD "${CMAKE_CURRENT_SOURCE_DIR}/third_party/esbuild/darwin-x64/esbuild")
  endif()
  if(EXISTS "${DNURBS_ESBUILD}")
    add_custom_command(TARGET dnurbs POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:dnurbs>/Resources/esbuild"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${DNURBS_ESBUILD}" "$<TARGET_BUNDLE_CONTENT_DIR:dnurbs>/Resources/esbuild/esbuild"
      COMMAND chmod 755 "$<TARGET_BUNDLE_CONTENT_DIR:dnurbs>/Resources/esbuild/esbuild"  # a checkout may not keep the mode
      COMMENT "Copying esbuild into Sophicfire.app" VERBATIM)
  endif()
elseif(WIN32 AND DNURBS_WEBVIEW2_DIR AND EXISTS "${DNURBS_WEBVIEW2_DIR}/build/native/include/WebView2.h")
  # Windows: Microsoft's WebView2 (Edge's engine, in Windows 10 and 11), its loader linked in statically from the SDK
  # (the NuGet package Microsoft.Web.WebView2, unpacked; .github/workflows/windows.yml), and Media Foundation for videos.
  # three.js, Rapier and the page go in render/ beside the program, where RenderWindow::threeRoot looks.
  target_sources(dnurbs PRIVATE src/RenderWebViewWin.cpp)
  target_include_directories(dnurbs PRIVATE "${DNURBS_WEBVIEW2_DIR}/build/native/include")
  target_link_libraries(dnurbs PRIVATE "${DNURBS_WEBVIEW2_DIR}/build/native/x64/WebView2LoaderStatic.lib"
    mfplat mfreadwrite mfuuid shlwapi version advapi32 ole32 oleaut32 shell32 user32)
  add_custom_command(TARGET dnurbs POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:dnurbs>/render"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/third_party/three" "$<TARGET_FILE_DIR:dnurbs>/render/three"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rapier" "$<TARGET_FILE_DIR:dnurbs>/render/rapier"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/third_party/tidewater" "$<TARGET_FILE_DIR:dnurbs>/render/tidewater"  # card ENV
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/data/render_window" "$<TARGET_FILE_DIR:dnurbs>/render/render_window"
    COMMENT "Copying three.js, Rapier and the render window's page beside Sophicfire.exe"
    VERBATIM)
else()
  target_sources(dnurbs PRIVATE src/RenderWebViewOther.cpp)
endif()
# Card 40D: the built-in node packs go inside the app (Contents/PlugIns/nodepacks).
add_dependencies(dnurbs sf_environment)
if(APPLE)  # elsewhere the build tree's nodepacks folder is beside the program already
add_custom_command(TARGET dnurbs POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:dnurbs>/PlugIns/nodepacks"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:sf_environment>" "$<TARGET_BUNDLE_CONTENT_DIR:dnurbs>/PlugIns/nodepacks/"
  COMMENT "Copying the built-in node packs into Sophicfire.app"
  VERBATIM)
endif()

add_executable(dnurbs_viewport_tests tests/test_viewport.cpp tests/test_viewport_display_more.cpp tests/test_viewport_print.cpp tests/test_viewport_perf_dwg.cpp src/Language.h src/Language.cpp src/ViewportWidget.h src/ViewportWidget.cpp src/GlLines.h src/GlLines.cpp src/GlPrograms.h src/GlPrograms.cpp src/GlPoints.h src/GlPoints.cpp src/GlShaded.h src/GlShaded.cpp src/GlSdf.h src/GlSdf.cpp src/GlPictures.h src/GlPictures.cpp src/CalloutView.h src/CalloutView.cpp)  # CalloutView: card 39I
target_include_directories(dnurbs_viewport_tests PRIVATE src)
target_link_libraries(dnurbs_viewport_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets)
add_test(NAME viewport COMMAND dnurbs_viewport_tests)
add_executable(dnurbs_text_tests tests/test_text_outlines.cpp src/Language.h src/Language.cpp src/TextOutlines.h src/TextOutlines.cpp)
target_include_directories(dnurbs_text_tests PRIVATE src)
target_link_libraries(dnurbs_text_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" Qt6::Widgets)
add_test(NAME text COMMAND dnurbs_text_tests)
add_executable(dnurbs_panel_tests tests/test_layers_panel.cpp src/Language.h src/Language.cpp src/AnnotationStylesPanel.h src/AnnotationStylesPanel.cpp src/BlocksPanel.h src/BlocksPanel.cpp src/SelectionFilterPanel.h src/SelectionFilterPanel.cpp src/LayersPanel.h src/LayersPanel.cpp src/LayerStatesDialog.h src/LayerStatesDialog.cpp src/NamedViewsPanel.h src/NamedViewsPanel.cpp src/PropertiesPanel.h src/PropertiesPanel.cpp src/GeneratorSliders.h src/GeneratorSliders.cpp src/LinetypeLook.h src/LinetypeLook.cpp src/PlaceholderIcon.h src/PlaceholderIcon.cpp src/SubDPanel.h src/SubDPanel.cpp src/CommandHistoryWindow.h src/CommandHistoryWindow.cpp src/DisplayPanel.h src/DisplayPanel.cpp src/NamedPanels.h src/NamedPanels.cpp src/WindowLayouts.h src/WindowLayouts.cpp)
# Card 77R: the status bar's pick mode switch (tests/panel/test_pick_mode_77r.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_pick_mode_77r.cpp src/PickModeSwitch.h src/PickModeSwitch.cpp)
# Card 77S: nothing in the status bar overlaps in a narrower window (tests/panel/test_status_bar_77s.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_status_bar_77s.cpp src/StatusBarFit.h src/StatusBarFit.cpp)
# Card PROV: the About window (tests/panel/test_about_prov.cpp), with the same :/legal/ texts.
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_about_prov.cpp src/AboutDialog.h src/AboutDialog.cpp)
qt_add_resources(dnurbs_panel_tests legal_for_tests PREFIX /legal FILES ${DNURBS_LEGAL_FILES})
# Card document_settings: the settings windows' checks (tests/panel/, called from the panel tests' main).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_settings_pages.cpp src/SettingsDialog.h src/SettingsDialog.cpp src/ProgramOptions.h src/ProgramOptions.cpp src/DocumentPropertiesDialog.h src/DocumentPropertiesDialog.cpp)
# Batch 18, jewelry card: the Properties panel's Gem row (tests/panel/test_gem_properties.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_gem_properties.cpp)
# Card 62A: the Properties panel's modifier list (tests/panel/test_modifiers_panel_62a.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_modifiers_panel_62a.cpp)
# Card 63A: the Properties panel's pattern piece rows and the pattern view's overlay (tests/panel/test_pattern_panel_63a.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_pattern_panel_63a.cpp src/PatternOverlayPaint.h src/PatternOverlayPaint.cpp)
# Card TILE-LIB: the Tile Units window (tests/panel/test_tile_picker.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_tile_picker.cpp src/TilePicker.h src/TilePicker.cpp src/TilePaint.h src/TilePaint.cpp)
# Card 71C: the panel that adjusts the step just done (tests/panel/test_adjust_last_panel_71c.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_adjust_last_panel_71c.cpp src/AdjustLastPanel.h src/AdjustLastPanel.cpp)
# Card GENSLIDER: a code generator's parameters as sliders (tests/panel/test_genslider_panel.cpp), a stand-in script engine.
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_genslider_panel.cpp)
# Card DCUT-3: the DrawCut panel (tests/panel/test_draw_cut_panel_dcut3.cpp), its layout compiled in as in the app.
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_draw_cut_panel_dcut3.cpp src/CommandOptionsPanel.h src/CommandOptionsPanel.cpp)
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_cutter_list.cpp src/CutterList.h src/CutterList.cpp)  # card DCUT-LIST
qt_add_resources(dnurbs_panel_tests command_panels_panel PREFIX / BASE data FILES ${COMMAND_PANEL_FILES})
# Card 71D: the CommandHistory window's All actions page (tests/panel/test_history_actions_71d.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_history_actions_71d.cpp)
# Batch 18, differential_growth card: the DiffGrowth panel (tests/panel/test_growth_panel.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_growth_panel.cpp src/GrowthPanel.h src/GrowthPanel.cpp)
# The Tracery panel (docs/commands/tracery.md section 19; tests/panel/test_tracery_panel.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_tracery_panel.cpp src/TraceryPanel.h src/TraceryPanel.cpp)
# Card THREE-MAT2: the Materials panel (tests/panel/test_materials_panel.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_materials_panel.cpp src/MaterialsPanel.h src/MaterialsPanel.cpp)
# Card THREE-SHOW: the render window's Presentation list (tests/panel/test_render_show_panel.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_render_show_panel.cpp src/RenderShowPanel.h src/RenderShowPanel.cpp)
# Card SHOW-BOARD: the Presentation Board and its PDF (tests/panel/test_presentation_board.cpp), with the program's own fonts.
target_compile_definitions(dnurbs_panel_tests PRIVATE DNURBS_SOURCE_FONTS="${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_presentation_board.cpp src/PresentationBoard.h src/PresentationBoard.cpp src/ShowSheetPaint.h src/ShowSheetPaint.cpp)
# Card SDFR-2: SDFRegion's options panel with a real SDFRegion behind it (tests/panel/test_sdf_region_panel_sdfr2.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_sdf_region_panel_sdfr2.cpp src/SdfRegionOptionsPanel.h src/SdfRegionOptionsPanel.cpp)
# Batch 18, folded_shell card: FoldedShell's panel (tests/panel/test_folded_shell_panel.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_folded_shell_panel.cpp src/FoldedShellPanel.h src/FoldedShellPanel.cpp)
# The Generative commands' shared panel (tests/panel/test_generative_panel.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_generative_panel.cpp src/GenerativePanel.h src/GenerativePanel.cpp)
# Batch 19, views_windows card: its panels (tests/panel/test_views_windows_panels.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_views_windows_panels.cpp src/ViewsWindowsPanels.h src/ViewsWindowsPanels.cpp)
# Batch 20, scripting_extensions card: its panels and windows (tests/panel/test_scripting_panels.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_scripting_panels.cpp src/ScriptingPanels.h src/ScriptingPanels.cpp src/code/CodeCreativeDocs.cpp)  # 39E: the examples
# Batch 21, nodes card: the NodeEditor window driven with the mouse (tests/panel/test_node_editor.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_canvas_bench_40b.cpp)  # card 40B: the canvas's frame time (DNURBS_CANVAS_BENCH)
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_canvas_lod_40h.cpp)  # card 40H: detail by zoom, the kept look
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_drag_nodedrag.cpp)  # card NODEDRAG: a value dragged, coalesced passes
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_preview_nodeopt.cpp)  # card NODEOPT: a previewed node's display meshes asked for on the computing thread
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_ai_nodeai.cpp)  # card NODEAI: a node added with a name, one undo step
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_timing_40i.cpp)  # card 40I: the timing heat map, the slowest
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_find_40j.cpp)  # card 40J: find nodes, the problems list
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_watch_40k.cpp src/NodeWatch.h src/NodeWatch.cpp)  # card 40K: watched values
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_handles_44d.cpp src/NodeHandlesUi.h src/NodeHandlesUi.cpp)  # card 44D: node handles
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_params_44f.cpp)  # card 44F: saved node parameters, template, dots
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_attributes_43a.cpp src/NodeAttributeTable.h src/NodeAttributeTable.cpp)  # card 43A: the attribute table
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_preview_freeze_40l.cpp)
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_form_style_window_61d.cpp src/FormStyleWindow.h src/FormStyleWindow.cpp)  # card 61D: the Form language window
if(FORM_PREVIEW_FILES)
  qt_add_resources(dnurbs_panel_tests form_previews_panel PREFIX / BASE data FILES ${FORM_PREVIEW_FILES})  # card 61E
endif()
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_arch_style_window_65a.cpp src/ArchStyleWindow.h src/ArchStyleWindow.cpp)  # card 65A: the Architectural style window
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_arch_style_window_65c.cpp)  # card 65C: its Mass: Keep / Regroup by style
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_arch_style_window_65f.cpp)  # card 65F: its Mix, Work, Strength and Save as my style
if(ARCH_PREVIEW_FILES)
  qt_add_resources(dnurbs_panel_tests arch_previews_panel PREFIX / BASE data FILES ${ARCH_PREVIEW_FILES})  # card 65A
endif()
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_jewelry_style_window_66a.cpp src/JewelryStyleWindow.h src/JewelryStyleWindow.cpp
               src/JewelrySheetPaint.h src/JewelrySheetPaint.cpp)  # card 66A: the Jewelry window
if(JEWELRY_PREVIEW_FILES)
  qt_add_resources(dnurbs_panel_tests jewelry_previews_panel PREFIX / BASE data FILES ${JEWELRY_PREVIEW_FILES})  # card 66A
endif()
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_vehicle_window_67e.cpp src/VehicleWindow.h src/VehicleWindow.cpp)  # card 67E: the Vehicle window
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_image_to_3d_window.cpp src/ImageTo3DDialog.h src/ImageTo3DDialog.cpp)  # card I3D: the Image to 3D window
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_ui_window_72a.cpp src/NodeUiWindow.h src/NodeUiWindow.cpp)  # card 72A: a node graph's own window
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_asset_library_71e.cpp src/AssetLibraryPanel.h src/AssetLibraryPanel.cpp)  # card 71E: the Asset Library
# UI placement card (docs/commands/ui_placement.md): the layout's new tabs and menu items, WhereIs, and the icons compiled in.
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_ui_placement.cpp src/Registry.h src/Registry.cpp src/WhereIs.h src/WhereIs.cpp)
qt_add_resources(dnurbs_panel_tests icons_panel PREFIX / FILES ${ICON_FILES})
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_choices.cpp)  # 2026-11-29: inputs with choices, closing hides results  # card 40L: previews at once, frozen nodes
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_wires_40m.cpp)  # card 40M: wire display, view bookmarks
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_explain_40e.cpp src/McpNodesExplain.h src/McpNodesExplain.cpp)  # card 40E: explain, savekind, the examples window
qt_add_resources(dnurbs_panel_tests node_examples_panel PREFIX / BASE data FILES ${NODE_EXAMPLE_FILES})  # card 40E
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_arch_launcher_45h.cpp src/ArchitectureLauncher.h src/ArchitectureLauncher.cpp)  # card 45H
if(ARCH_LAUNCHER_FILES)
  qt_add_resources(dnurbs_panel_tests arch_launcher_panel PREFIX / BASE data FILES ${ARCH_LAUNCHER_FILES})  # card 45H
endif()
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_editor.cpp src/NodeEditor.h src/NodeEditor.cpp src/NodeCanvas.h src/NodeCanvas.cpp src/NodeLibrary.h src/NodeLibrary.cpp src/NodeCommandOptionsUi.cpp src/NodePointPickUi.h src/NodePointPickUi.cpp)
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_image_nodeimg.cpp src/NodeImageExport.h src/NodeImageExport.cpp)  # card NODEIMG: the graph as a picture
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_point_pick.cpp)  # card NPICK: the Pick Points pick mode
target_sources(dnurbs_panel_tests PRIVATE src/NodeTreeUi.h src/NodeTreeUi.cpp)  # batch 22 card C, data trees
target_sources(dnurbs_panel_tests PRIVATE src/NodeExtras.h src/NodeScriptPanel.cpp src/NodeScriptWindow.cpp src/CodeEditor.h src/CodeEditor.cpp src/NodeHelp.cpp src/CodeEditorApi.cpp src/code/CodeApi.cpp)  # batch 22, node player card; 40A: the dn. list
target_sources(dnurbs_panel_tests PRIVATE src/NodePhysicsUi.h src/NodePhysicsUi.cpp)  # batch 23 card B, physics nodes
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_plugin_manager.cpp src/PluginManager.h src/PluginManager.cpp)  # batch 23, plugins card
target_sources(dnurbs_panel_tests PRIVATE src/NodeSubnetUi.h src/NodeSubnetUi.cpp)  # batch 23, node editor card G
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_inputs.cpp src/NodeInputsUi.h src/NodeInputsUi.cpp)  # batch 24 card N, special inputs and the solver
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_explore_72c.cpp src/ExploreUi.h src/ExploreUi.cpp)  # card 72C: the Explore window
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_node_wedge_44e.cpp src/NodeWedgeWindow.h src/NodeWedgeWindow.cpp)  # card 44E, the Wedge window
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_mcp_config.cpp src/McpConfig.h src/McpConfig.cpp)
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_ai_render.cpp src/AiRender.h src/AiRender.cpp)  # docs/commands/ai_render.md  # docs/commands/mcp.md: adding to a client's settings
# Card 41F: the Analysis window with the Environment pack's hidden graph (tests/panel/test_analysis_window_41f.cpp).
target_sources(dnurbs_panel_tests PRIVATE tests/panel/test_analysis_window_41f.cpp src/AnalysisWindow.h src/AnalysisWindow.cpp src/DiagramPaint.h src/DiagramPaint.cpp)
add_dependencies(dnurbs_panel_tests sf_environment)
target_compile_definitions(dnurbs_panel_tests PRIVATE DNURBS_ENV_PACK_DIR="${CMAKE_BINARY_DIR}/nodepacks")
target_compile_definitions(dnurbs_panel_tests PRIVATE DNURBS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(dnurbs_panel_tests PRIVATE src)
target_link_libraries(dnurbs_panel_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" Qt6::Widgets Qt6::Svg)
target_link_libraries(dnurbs_panel_tests PRIVATE Qt6::GuiPrivate)  # 修正 2026-11-23: key events through the window system (Delete in the Layers list)
add_test(NAME layers_panel COMMAND dnurbs_panel_tests)
add_executable(dnurbs_where_tests tests/test_where_is.cpp src/WhereIs.h src/WhereIs.cpp src/Registry.h src/Registry.cpp)
target_include_directories(dnurbs_where_tests PRIVATE src)
target_link_libraries(dnurbs_where_tests PRIVATE Qt6::Core)
target_compile_definitions(dnurbs_where_tests PRIVATE DNURBS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME where_is COMMAND dnurbs_where_tests)
# Batch 32E (docs/commands/ai_native_features.md): the interface without the skipped commands' buttons and menu items.
add_executable(dnurbs_shown_layout_tests tests/test_shown_layout.cpp src/WhereIs.h src/WhereIs.cpp src/Registry.h src/Registry.cpp)
target_include_directories(dnurbs_shown_layout_tests PRIVATE src)
target_link_libraries(dnurbs_shown_layout_tests PRIVATE Qt6::Core)
target_compile_definitions(dnurbs_shown_layout_tests PRIVATE DNURBS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME shown_layout COMMAND dnurbs_shown_layout_tests)
# Card 39M2a (docs/commands/batch39_plan.md): what MCP's bridge says a call changed on screen (src/McpLook.h).
add_executable(dnurbs_mcp_look_tests tests/mcplook/test_mcp_look.cpp src/McpLook.h src/McpLook.cpp)
target_include_directories(dnurbs_mcp_look_tests PRIVATE src tests)
target_link_libraries(dnurbs_mcp_look_tests PRIVATE Qt6::Core)
add_test(NAME mcp_look COMMAND dnurbs_mcp_look_tests)
# Card DWG-A (docs/commands/dwg_import.md): the DWG converter run as a program (a stand-in script here, never a real one).
add_executable(dnurbs_dxf_converter_tests tests/test_dxf_converter.cpp src/DwgConverter.h src/DwgConverter.cpp
               src/ProgramOptions.h src/ProgramOptions.cpp)
target_include_directories(dnurbs_dxf_converter_tests PRIVATE src tests)
target_link_libraries(dnurbs_dxf_converter_tests PRIVATE dnurbs_core Qt6::Core)
target_compile_definitions(dnurbs_dxf_converter_tests PRIVATE DNURBS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME dxf_converter COMMAND dnurbs_dxf_converter_tests)
# Every source file of DNURBS's own carries its licence line (CONTRIBUTING.md; --fix adds it).
add_test(NAME spdx COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/license/check_spdx.py)
# Card PROV: and the copyright line right above it (tools/license/add_copyright.py adds it), the icons included.
add_test(NAME copyright COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/license/add_copyright.py --check)
add_test(NAME i18n_plain COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/i18n/check_disambiguated.py)  # 修正 2026-11-24: the Standard tab showed 推
# 2026-12-26: every wrapped text has a translation (800 had been marked as gone from the sources, and read English).
add_test(NAME i18n_translated COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/i18n/check_untranslated.py --translations)
# 2026-12-24: no type is defined differently under one name in two files (the linker keeps one copy of its
# destructor and the like and uses it for both; docs/commands/same_named_types.md).
add_test(NAME same_named_types COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/source_checks/same_named_types.py)
# docs/commands/mcp.md: DNURBS --mcp speaks MCP (handshake, tools, no window reachable).
add_test(NAME mcp COMMAND python3 ${CMAKE_SOURCE_DIR}/tests/mcp/test_mcp_handshake.py $<TARGET_FILE:dnurbs>)
# 2026-12-23: a command longer than the bridge waits does not shift the answers after it.
add_test(NAME mcp_late_answer COMMAND python3 ${CMAKE_SOURCE_DIR}/tests/mcp/test_mcp_late_answer.py $<TARGET_FILE:dnurbs>)
add_test(NAME mcp_headless_watch COMMAND python3 ${CMAKE_SOURCE_DIR}/tests/mcp/test_mcp_headless_watch.py $<TARGET_FILE:dnurbs>)
# 2026-12-23 (docs/commands/mcp_tool_list.md): long answers are made to fit an AI client's context.
add_test(NAME mcp_answers_fit COMMAND python3 ${CMAKE_SOURCE_DIR}/tests/mcp/test_mcp_answers_fit.py $<TARGET_FILE:dnurbs>)
# Card 60D (docs/commands/batch60_ai_reliability.md): --headless (src/MainWindowHeadless.cpp); the handshake again through
# `--mcp --headless`, which starts a Sophicfire with no window of its own and works it.
target_sources(dnurbs PRIVATE src/MainWindowHeadless.cpp)
add_test(NAME mcp_headless COMMAND python3 ${CMAKE_SOURCE_DIR}/tests/mcp/test_mcp_handshake.py $<TARGET_FILE:dnurbs> --headless)
# Batch 30B (data/mcp/eval/README.md): every eval task is well formed, and the checker judges saved models right.
add_test(NAME eval_tasks COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/eval/well_formed.py)
# Card 75D: the scoring watchdog leaves a held or judged instance alone (an idle one is still stopped).
add_test(NAME eval_watchdog COMMAND python3 ${CMAKE_SOURCE_DIR}/tests/mcp/test_eval_watchdog.py)
# The core whole (not only the parts something names): a command registers itself from its own file (DN_COMMAND in
# core/Command.h), and nothing else names that file.
target_link_libraries(dnurbs PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Svg Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Network Qt6::PrintSupport)
# One private value (QGuiApplicationPrivate::mouse_buttons): the control channel's drags hold a button the way a real
# mouse does (src/MainWindowControl.cpp). Headers only; nothing more is linked.
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 REQUIRED COMPONENTS Gui)
if(NOT TARGET Qt6::GuiPrivate)  # a package of its own from Qt 6.9 on
  find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
endif()
target_link_libraries(dnurbs PRIVATE Qt6::GuiPrivate)
# Card 37F (docs/commands/batch37_plan.md): run_code, JavaScript in Qt's QJSEngine (Qt Qml, LGPL) on the model; its
# sources go into the app and into their own test (dnurbs_code_tests: the sandbox, the undo step, every example).
file(GLOB DNURBS_CODE_SOURCES CONFIGURE_DEPENDS src/code/*.cpp src/code/*.h)
target_sources(dnurbs PRIVATE ${DNURBS_CODE_SOURCES} src/MainWindowMcpCode.cpp src/McpCode.h src/McpCode.cpp src/MainWindowCreative.cpp src/CodeEditorApi.cpp)  # 39E: Script Editor JavaScript; 40A: the dn. list
target_link_libraries(dnurbs PRIVATE Qt6::Qml)
add_executable(dnurbs_code_tests tests/code/test_code.cpp tests/code/test_transpile.cpp tests/code/test_three3.cpp tests/code/test_script_render.cpp tests/code/test_creative.cpp tests/code/test_script_nodes_40a.cpp tests/code/test_script_bench_40a.cpp tests/code/test_node_bench_40b.cpp tests/code/test_node_examples_40e.cpp tests/code/test_js_kind_41a.cpp tests/code/test_generators.cpp tests/code/test_genslider.cpp tests/code/test_three.cpp tests/code/test_three2.cpp tests/code/test_walk.cpp tests/code/test_show.cpp ${DNURBS_CODE_SOURCES})  # THREE-SHOW: a stop's timing; THREE-PLAY: the walker; THREE-JS2: NURBS, add-ons, fonts, files; THREE-JS: three.js in scripts; CODEGEN: code generators; GENSLIDER: their sliders; 41A: JavaScript kinds; 39E: test_creative; 40A: script nodes; 40B: node benchmark driver; 40E: node examples
target_link_libraries(dnurbs_code_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>" Qt6::Core Qt6::Gui Qt6::Qml)  # THREE-JS2: Gui for dn.three.font
target_compile_definitions(dnurbs_code_tests PRIVATE DNURBS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}" DNURBS_BINARY_DIR="${CMAKE_CURRENT_BINARY_DIR}")
add_dependencies(dnurbs_code_tests sf_environment)  # card 40E: the Environment example
add_test(NAME code COMMAND dnurbs_code_tests)

# OCCT (docs/commands/occt_boolean_fillet.md, steps one and two): optional. Open CASCADE Technology 7.9 (LGPL 2.1 with
# the Open CASCADE exception), linked as unmodified dynamic libraries, only the modules for solids: foundation classes,
# modeling data and modeling algorithms (Boolean, fillets, offsets). Found from Homebrew (or OpenCASCADE_DIR); DNURBS
# builds as before without it (-DDNURBS_WITH_OCCT=OFF, or not installed). It builds the ON_Brep <-> TopoDS_Shape
# conversion and OCCT's FilletEdge / ChamferEdge (src/occt), their test (dnurbs_occt_tests) and the comparison of the
# hard cases (dnurbs_occt_compare); the app uses it for FilletEdge and ChamferEdge (below).
option(DNURBS_WITH_OCCT "Build the OCCT conversion, its test and the comparison tool when OCCT is found" ON)
if(DNURBS_WITH_OCCT)
  # No version in find_package: OCCT's version file accepts only an exact match.
  find_package(OpenCASCADE CONFIG QUIET
    HINTS /opt/homebrew/opt/opencascade/lib/cmake/opencascade /usr/local/opt/opencascade/lib/cmake/opencascade)
endif()
if(DNURBS_WITH_OCCT AND OpenCASCADE_FOUND AND OpenCASCADE_VERSION VERSION_GREATER_EQUAL 7.9)
  message(STATUS "OCCT ${OpenCASCADE_VERSION} found: building dnurbs_occt, dnurbs_occt_tests, dnurbs_occt_compare")
  set(DNURBS_OCCT_LIBS TKernel TKMath TKG2d TKG3d TKGeomBase TKBRep TKGeomAlgo TKTopAlgo TKPrim TKShHealing TKBO TKBool
      TKFillet TKOffset)
  # Card STEP-IGES (docs/commands/step_iges.md): OCCT's STEP and IGES readers and writers with names, colours and layers.
  # These libraries load OCCT's display libraries (TKV3d, TKService), which in OCCT's ready-made Windows package want
  # FreeImage, FFmpeg, OpenVR ...: the Windows build compiles OCCT without those (.github/workflows/windows.yml). With an
  # OCCT that lacks these libraries turn it off: Import and Export of .step / .igs then say the build cannot.
  option(DNURBS_CAD_EXCHANGE "STEP and IGES read and write through OCCT (card STEP-IGES)" ON)
  set(DNURBS_OCCT_LOADED_LIBS)
  if(DNURBS_CAD_EXCHANGE)
    list(APPEND DNURBS_OCCT_LIBS TKDE TKXSBase TKDESTEP TKDEIGES TKXCAF TKLCAF TKCDF)
    # Libraries of OCCT that the ones above load themselves (TKDESTEP and TKDEIGES are built against OCCT's whole
    # document framework): not linked by name, but packed into the app with the rest so that one set of OCCT is
    # loaded, not two.
    set(DNURBS_OCCT_LOADED_LIBS TKCAF TKVCAF TKV3d TKService TKMesh TKHLR)
  endif()
  add_library(dnurbs_occt STATIC src/occt/OcctConvert.h src/occt/OcctConvert.cpp src/occt/OcctFillet.h src/occt/OcctFillet.cpp
              src/occt/OcctMoveFace.h src/occt/OcctMoveFace.cpp  # batch 19: MoveFace on curved solids
              src/occt/OcctStretch.h src/occt/OcctStretch.cpp  # batch 25: direct_pick_drag.md
              src/occt/OcctFaceOps.h src/occt/OcctFaceOps.cpp  # batch 25B: DraftFace, Thicken
              src/occt/OcctRemoveFeature.h src/occt/OcctRemoveFeature.cpp  # batch 25C: RemoveFeature
              src/occt/OcctExchange.h src/occt/OcctExchange.cpp)  # card STEP-IGES: STEP and IGES files
  target_include_directories(dnurbs_occt PUBLIC src)
  target_include_directories(dnurbs_occt SYSTEM PUBLIC ${OpenCASCADE_INCLUDE_DIR})
  target_link_libraries(dnurbs_occt PUBLIC opennurbsStatic ${DNURBS_OCCT_LIBS})
  if(NOT DNURBS_CAD_EXCHANGE)
    target_compile_definitions(dnurbs_occt PRIVATE DNURBS_NO_CAD_EXCHANGE=1)  # OcctExchange.cpp: installs nothing
  endif()
  target_compile_options(dnurbs_occt PRIVATE ${DNURBS_WARNINGS})
  add_executable(dnurbs_occt_tests tests/occt/test_occt_convert.cpp tests/occt/test_occt_fillet.cpp tests/occt/test_occt_fillet_variable.cpp tests/occt/test_occt_move_face.cpp
                 tests/occt/test_occt_direct_edit.cpp
                 tests/occt/test_occt_diagram_44g.cpp  # card 44G: the press step (what was taken off needs OCCT's boolean)
                 tests/occt/test_occt_face_ops.cpp  # batch 25B
                 tests/occt/test_occt_remove_feature.cpp  # batch 25C
                 tests/occt/test_occt_object_info.cpp  # batch 26A
                 tests/occt/test_occt_parts_by_index.cpp  # batch 27A
                 tests/occt/test_occt_batch30.cpp  # batch 30C: FilletEdge's variable radius over MCP
                 tests/occt/test_occt_batch32.cpp  # batch 32A: Booleans of coaxial parts with OCCT
                 tests/occt/test_occt_batch33.cpp  # batch 33C: push_face's stretch keeps edges whole

                 tests/occt/test_occt_features.cpp  # batch 32B: list_features on filleted parts
                 tests/occt/test_occt_hard_surface.cpp  # card 34D: groove lips, Boolean seams, recess, chains with OCCT
                 tests/occt/test_occt_lamp_seams.cpp  # 2026-11-21: seams found building the 07 lamp
                 tests/occt/test_occt_batch36c.cpp  # card 36C: FilletEdge, edit of several chains
                 tests/occt/test_occt_batch37b.cpp  # card 37B: flat groove chamfers, cutters grazing bevels
                 tests/occt/test_occt_batch39c1.cpp  # card 39C1: a variable fillet's edit stays variable
                 tests/occt/test_occt_tracery_47e.cpp  # card 47E: swept tracery bars fused with OCCT
                 tests/occt/test_occt_drawcut_copies.cpp  # DrawCut follow-up 2: many copies in one Boolean, off the UI thread
                 tests/occt/test_occt_child_75b.cpp  # card 75B: OCCT's fillet and chamfer in a child process with a time limit
                 tests/occt/test_occt_move_edge_chamfered.cpp  # 2026-12-03: MoveEdge on an OCCT-chamfered box split round
                 tests/occt/test_occt_leftovers_75f.cpp  # card 75F (F07): the Fillet modifier on a twisted shape
                 tests/occt/test_occt_sdfconv.cpp  # card SDF-CONV: SDFToNURBS with the blends filled
                 tests/occt/test_occt_hs_nodes.cpp  # card HSNODE: the hard-surface node kinds with OCCT
                 $<$<BOOL:${DNURBS_CAD_EXCHANGE}>:tests/occt/test_occt_exchange.cpp>  # card STEP-IGES: STEP and IGES files there and back
                 tests/test_command_guides.cpp  # batch 26B: the guides' examples with OCCT, as in the app
                 tests/test_cut_wire.cpp  # card CUTWIRE: cut shapes drawn right, with OCCT's Boolean as in the app
                 tests/test_form_fix.cpp  # card FORMFIX: the merged bases and crossing grooves, with OCCT as in the app
                 tests/test_main.cpp)
  target_include_directories(dnurbs_occt_tests PRIVATE tests)
  target_link_libraries(dnurbs_occt_tests PRIVATE dnurbs_occt "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>")
  target_compile_definitions(dnurbs_occt_tests PRIVATE DNURBS_BINARY_DIR="${CMAKE_CURRENT_BINARY_DIR}"
                             DNURBS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}" DNURBS_GUIDES_WITH_OCCT=1)
  add_test(NAME occt COMMAND dnurbs_occt_tests)
  # Batch 16 (docs/commands/fillet_drag.md): FilletEdge and ChamferEdge use OCCT (Kernel=Auto), and the OCCT libraries
  # (with TBB, which OCCT's foundation classes need) are packed into Sophicfire.app/Contents/Frameworks after each link, with
  # their licences and where their sources are in Contents/Resources/ThirdParty.
  target_link_libraries(dnurbs PRIVATE dnurbs_occt)
  target_compile_definitions(dnurbs PRIVATE DNURBS_HAS_OCCT=1)
  target_link_libraries(dnurbs_form_previews PRIVATE dnurbs_occt)  # card 61E
  target_compile_definitions(dnurbs_form_previews PRIVATE DNURBS_HAS_OCCT=1)
  if(WIN32)  # OCCT's fillets in a process of their own (src/occt/EdgeWorker.cpp); the Mac forks
    add_executable(sophicfire_edge_worker src/occt/EdgeWorker.cpp)
    set_target_properties(sophicfire_edge_worker PROPERTIES OUTPUT_NAME SophicfireEdgeWorker)
    target_link_libraries(sophicfire_edge_worker PRIVATE dnurbs_occt dnurbs_core)
    add_dependencies(dnurbs sophicfire_edge_worker)
    add_dependencies(dnurbs_occt_tests sophicfire_edge_worker)
  endif()
  if(APPLE)
  find_path(DNURBS_TBB_LIB_DIR libtbb.12.dylib HINTS /opt/homebrew/opt/tbb/lib /usr/local/opt/tbb/lib)
  find_path(DNURBS_OCCT_DOC_DIR LICENSE_LGPL_21.txt
    HINTS /opt/homebrew/opt/opencascade/share/doc/opencascade /usr/local/opt/opencascade/share/doc/opencascade
          ${OpenCASCADE_INSTALL_PREFIX}/share/doc/opencascade)
  if(DNURBS_TBB_LIB_DIR AND DNURBS_OCCT_DOC_DIR)
    string(REPLACE ";" "," occt_libs_arg "${DNURBS_OCCT_LIBS};${DNURBS_OCCT_LOADED_LIBS}")
    add_custom_command(TARGET dnurbs POST_BUILD
      COMMAND ${CMAKE_COMMAND} -DAPP=$<TARGET_BUNDLE_DIR:dnurbs> -DOCCT_LIB_DIR=${OpenCASCADE_LIBRARY_DIR}
              -DOCCT_DOC_DIR=${DNURBS_OCCT_DOC_DIR} -DTBB_LIB_DIR=${DNURBS_TBB_LIB_DIR} "-DLIBS=${occt_libs_arg}"
              -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/occt/bundle_occt.cmake
      COMMENT "Packing OCCT into Sophicfire.app"
      VERBATIM)
  else()
    message(WARNING "OCCT's TBB or licence files not found: Sophicfire.app will use OCCT from where it is installed")
  endif()
  endif()
  add_executable(dnurbs_occt_compare tools/occt_compare.cpp)
  target_include_directories(dnurbs_occt_compare PRIVATE tests)
  target_link_libraries(dnurbs_occt_compare PRIVATE dnurbs_occt "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>")
elseif(DNURBS_WITH_OCCT)
  message(STATUS "OCCT not found: building without it")
endif()

# Card 60B (docs/commands/batch60_ai_reliability.md): the kernel ladder, tasks in levels with worked-out answers
# (tests/kernel_ladder), run by tools/kernel_ladder/run_ladder.py against tests/kernel_ladder/golden.json. ctest runs the
# fast subset (kernel_ladder); the whole ladder with -DDNURBS_KERNEL_LADDER_FULL=ON (kernel_ladder_full), or by hand:
# python3 tools/kernel_ladder/run_ladder.py --exe build/dnurbs_kernel_ladder [--levels 02,05] [--doc].
file(GLOB DNURBS_LADDER_SOURCES CONFIGURE_DEPENDS tests/kernel_ladder/*.cpp tests/kernel_ladder/*.h)
set(DNURBS_LADDER_TASKS ${DNURBS_LADDER_SOURCES})
list(FILTER DNURBS_LADDER_TASKS EXCLUDE REGEX "kernel_ladder/main\\.cpp$")
add_executable(dnurbs_kernel_ladder ${DNURBS_LADDER_SOURCES})
target_include_directories(dnurbs_kernel_ladder PRIVATE tests)
if(TARGET dnurbs_occt)
  target_link_libraries(dnurbs_kernel_ladder PRIVATE dnurbs_occt)
  target_compile_definitions(dnurbs_kernel_ladder PRIVATE SF_LADDER_OCCT=1)
  # The fast tasks again inside dnurbs_occt_tests (tests/occt/test_occt_kernel_ladder.cpp).
  target_sources(dnurbs_occt_tests PRIVATE ${DNURBS_LADDER_TASKS} tests/occt/test_occt_kernel_ladder.cpp)
  target_compile_definitions(dnurbs_occt_tests PRIVATE SF_LADDER_OCCT=1)
endif()
target_link_libraries(dnurbs_kernel_ladder PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>")
option(DNURBS_KERNEL_LADDER_FULL "ctest also runs the whole kernel ladder (kernel_ladder_full)" OFF)
add_test(NAME kernel_ladder COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/kernel_ladder/run_ladder.py
         --exe $<TARGET_FILE:dnurbs_kernel_ladder> --fast --check)
if(DNURBS_KERNEL_LADDER_FULL)
  add_test(NAME kernel_ladder_full COMMAND python3 ${CMAKE_SOURCE_DIR}/tools/kernel_ladder/run_ladder.py
           --exe $<TARGET_FILE:dnurbs_kernel_ladder> --check)
endif()

# Batch 30A (docs/commands/ai_native_schema.md): every done command's structure, walked from the command itself when
# DNURBS is built (tools/command_schema, core/CommandSchema.h) and built into the app as :/mcp/command_schema.json for
# MCP's describe_command and find_commands. Generated: never edited by hand; it changes with the commands.
add_executable(dnurbs_command_schema tools/command_schema/main.cpp)
target_link_libraries(dnurbs_command_schema PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,dnurbs_core>")
if(TARGET dnurbs_occt)
  target_link_libraries(dnurbs_command_schema PRIVATE dnurbs_occt)
  target_compile_definitions(dnurbs_command_schema PRIVATE DNURBS_SCHEMA_WITH_OCCT=1)
endif()
set(cs_dir "${CMAKE_CURRENT_BINARY_DIR}/generated/app")
set(cs_json "${cs_dir}/command_schema.json")
file(MAKE_DIRECTORY "${cs_dir}" "${CMAKE_CURRENT_BINARY_DIR}/generated/schema_work" "${CMAKE_CURRENT_BINARY_DIR}/generated/schema_settings")
if(NOT APPLE)  # Windows has no fork to walk them in; everywhere the same: the Mac's copy (data/command_schema/README.md)
add_custom_command(OUTPUT "${cs_json}"
  COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/data/command_schema/command_schema.json" "${cs_json}"
  DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/command_schema/command_schema.json"
  VERBATIM)
else()
add_custom_command(OUTPUT "${cs_json}"
  COMMAND ${CMAKE_COMMAND} -E env "DNURBS_SETTINGS_DIR=${CMAKE_CURRENT_BINARY_DIR}/generated/schema_settings"
          $<TARGET_FILE:dnurbs_command_schema> "${CMAKE_CURRENT_SOURCE_DIR}/registry/commands.json" "${cs_json}"
  DEPENDS dnurbs_command_schema "${CMAKE_CURRENT_SOURCE_DIR}/registry/commands.json"
  WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated/schema_work"
  COMMENT "Walking every command for its structure (batch 30A)"
  VERBATIM)
endif()
set_source_files_properties("${cs_json}" PROPERTIES GENERATED TRUE)
qt_add_resources(dnurbs command_schema
    PREFIX /mcp
    BASE "${cs_dir}"
    FILES "${cs_json}"
)
target_compile_definitions(dnurbs_tests PRIVATE DNURBS_COMMAND_SCHEMA_JSON="${cs_json}")
add_custom_target(dnurbs_command_schema_json DEPENDS "${cs_json}")
add_dependencies(dnurbs_tests dnurbs_command_schema_json)
# Card 56A (docs/commands/batch56_plan.md): the opt-in bench run; speed limits hold only here (tests/timing.h).
add_custom_target(bench COMMAND ${CMAKE_SOURCE_DIR}/tools/bench/run_bench.sh $<TARGET_FILE:dnurbs_tests> $<TARGET_FILE:dnurbs_panel_tests>
  DEPENDS dnurbs_tests dnurbs_panel_tests USES_TERMINAL)

# Windows: every program with UTF-8 as its code page (assets/app/utf8.manifest; Windows 10 1903 and later), so a path or a
# name in a std::string is UTF-8 there as on the Mac; the app with its icon and no console window.
if(WIN32)
  set_target_properties(dnurbs PROPERTIES WIN32_EXECUTABLE ON)
  target_sources(dnurbs PRIVATE assets/app/Sophicfire.rc)
  get_property(dn_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
  foreach(dn_target IN LISTS dn_targets)
    get_target_property(dn_type ${dn_target} TYPE)
    if(dn_type STREQUAL "EXECUTABLE")
      target_sources(${dn_target} PRIVATE assets/app/utf8.manifest)
      if(dn_target MATCHES "_tests$|_render$")
        target_include_directories(${dn_target} PRIVATE src tests/windows)  # unistd.h and the like for the tests
        target_compile_options(${dn_target} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/FI${CMAKE_CURRENT_SOURCE_DIR}/tests/windows/unistd.h>")
        target_link_options(${dn_target} PRIVATE /MAP)  # names for a crash's places (tests/windows/run_tests.py)
      endif()
    endif()
  endforeach()
endif()
# Linux: the few things of the Mac's that some tests include (where the program is, its memory), and where a crash was.
if(DNURBS_LINUX)
  get_property(dn_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
  foreach(dn_target IN LISTS dn_targets)
    if(dn_target MATCHES "_tests$")
      target_include_directories(${dn_target} PRIVATE src tests/linux)
      target_link_options(${dn_target} PRIVATE -rdynamic)  # names for a crash's places (tests/linux/crash.h)
    endif()
  endforeach()
endif()
