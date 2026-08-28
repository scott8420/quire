#!/usr/bin/env bash
# Quire build. Deps (Ubuntu/Debian): libgtkmm-4.0-dev libspdlog-dev cmake g++.
set -e
cd "$(dirname "${BASH_SOURCE[0]}")"
cmake -B build
cmake --build build -- -j"$(nproc)"
echo ""
echo "Built: ./build/quire  and  ./build/quire_selftest"
echo "Smoke: ./build/quire_selftest"
