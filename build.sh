#!/usr/bin/env bash
# Quire build.
# Deps (Ubuntu/Debian): libgtkmm-4.0-dev libpoppler-glib-dev libspdlog-dev
#                       libqpdf-dev libcups2-dev cmake g++
# Deps (Fedora):        gtkmm4.0-devel poppler-glib-devel spdlog-devel
#                       qpdf-devel cups-devel cmake gcc-c++
set -e
cd "$(dirname "${BASH_SOURCE[0]}")"
cmake -B build
cmake --build build -- -j"$(nproc)"
echo ""
echo "Built: ./build/quire  and  ./build/quire_selftest"
echo "Smoke: ./build/quire_selftest"
