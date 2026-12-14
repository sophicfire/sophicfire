# Copyright (c) 2026 Wendong Wang
# SPDX-License-Identifier: MPL-2.0
# Card 58B: the tutorial's HTML-to-PDF printer. Not part of Sophicfire's own build (it needs Qt WebEngine, which the app
# does not): tools/tutorial_book/build_book.py configures and builds it into build/tutorial_book/tool on first use.
cmake_minimum_required(VERSION 3.21)
project(sophicfire_html2pdf LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Qt6 REQUIRED COMPONENTS Widgets WebEngineCore WebEngineWidgets)
add_executable(sophicfire_html2pdf main.cpp)
target_link_libraries(sophicfire_html2pdf PRIVATE Qt6::Widgets Qt6::WebEngineCore Qt6::WebEngineWidgets)
