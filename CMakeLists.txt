cmake_minimum_required(VERSION 3.20)
project(quire VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTKMM REQUIRED gtkmm-4.0)
# s003 -- poppler-glib, for the preview. Deliberately NOT found before
# quire_core is declared, and deliberately never added to it: the core stays
# PDF-library-free the same way it stays GTK-free, by build graph rather than by
# intention. A stray `#include <poppler.h>` under src/core/ fails to compile.
pkg_check_modules(POPPLER REQUIRED poppler-glib)
# s007 -- qpdf, and this is the milestone it was always going to arrive at.
# ARCHITECTURE parked it here: the placement engine is qpdf-free by design and
# the preview renders through poppler at core-computed placements, so the
# exporter is its FIRST REAL CONSUMER. Found after quire_core is declared, for
# the same reason poppler is, and never added to it.
#
# NOT `REQUIRED`, and the reason is a real failure on Scott's machine: qpdf is
# the first dependency here that some distributions ship WITHOUT a .pc file, so
# a bare pkg_check_modules aborts with "Package 'libqpdf' not found" -- which
# names a pkg-config module nobody installs and not a package anybody can. So:
# ask pkg-config, fall back to looking for the header and the library directly,
# and if both miss, say the package name for each distro. A build that cannot
# proceed should still tell you the command that would fix it.
pkg_check_modules(QPDF QUIET libqpdf)
if(NOT QPDF_FOUND)
    find_path(QPDF_INCLUDE_DIR qpdf/QPDF.hh)
    find_library(QPDF_LIBRARY NAMES qpdf)
    if(QPDF_INCLUDE_DIR AND QPDF_LIBRARY)
        set(QPDF_INCLUDE_DIRS "${QPDF_INCLUDE_DIR}")
        set(QPDF_LIBRARIES    "${QPDF_LIBRARY}")
        set(QPDF_LIBRARY_DIRS "")
        message(STATUS "Found qpdf without pkg-config: ${QPDF_LIBRARY}")
    else()
        message(FATAL_ERROR
            "qpdf development files not found (needed by quire_export, s007).\n"
            "  Fedora/RHEL:   sudo dnf install qpdf-devel\n"
            "  Debian/Ubuntu: sudo apt install libqpdf-dev\n"
            "  Arch:          sudo pacman -S qpdf")
    endif()
endif()
find_package(spdlog REQUIRED)
# s010 chunk 3 -- libcups, for WATCHING the run (job state, printer-state-
# reasons such as media-jam). GTK's print dialog still does the sending; this
# only asks cupsd questions. Same shape as qpdf: pkg-config if it has a .pc,
# else the header and library directly, else say the package to install.
pkg_check_modules(CUPS QUIET cups)
if(NOT CUPS_FOUND)
    find_path(CUPS_INCLUDE_DIR cups/cups.h)
    find_library(CUPS_LIBRARY NAMES cups)
    if(CUPS_INCLUDE_DIR AND CUPS_LIBRARY)
        set(CUPS_INCLUDE_DIRS "${CUPS_INCLUDE_DIR}")
        set(CUPS_LIBRARIES    "${CUPS_LIBRARY}")
        message(STATUS "Found libcups without pkg-config: ${CUPS_LIBRARY}")
    else()
        message(FATAL_ERROR
            "libcups development files not found (needed to watch the print run, s010).\n"
            "  Fedora/RHEL:   sudo dnf install cups-devel\n"
            "  Debian/Ubuntu: sudo apt install libcups2-dev\n"
            "  Arch:          sudo pacman -S libcups")
    endif()
endif()

# ── quire_core -- the GTK-free core (the model side of the one real seam) ──────
# No gtkmm on this library's link line, BY DESIGN: a stray UI include under
# core/ fails to compile, so the seam is enforced by the build graph and the
# core stays headless-testable. (docs/two-layer-seam.md.)
add_library(quire_core STATIC
    src/core/Recents.cpp
    src/core/TextMap.cpp
    # s002 -- the imposition model. Pure data + arithmetic, no gtkmm and no PDF
    # library: what a book IS, before anything renders or exports it. Paper and
    # Press are the remembered facts (stock, grain, caliper; the duplex offset
    # that currently gets re-found by eye every time). Binding is the hard
    # constraint that decides which signature sizes exist at all. Signature
    # holds the PLAN -- a list, not a size, because a book rarely divides evenly
    # and the short gathering goes where the binder puts it.
    src/core/Paper.cpp
    src/core/Press.cpp
    src/core/PrintOptions.cpp   # s009 3c: what the print dialog is preset to, as data
    src/core/CollatingMarks.cpp # s010 3b: the stair on the spine
    src/core/Preflight.cpp      # s010: preflight findings, worst first
    src/core/PrintRun.cpp       # s010: req 8, the run as a persisted state machine
    # s006 -- the persistence pump for the two remembered things. Encode and
    # decode adjacent in one file so a write can't skew from its read; the
    # caller resolves the path, so the core still doesn't know what XDG is. The
    # seeded tables above become the FIRST-RUN SEED rather than the library.
    src/core/Profiles.cpp
    # s007 -- requirement 7, the book archived. In CORE and not beside the
    # exporter, because it is data and arithmetic: what a book WAS, in the terms
    # impose() takes. It embeds a Paper and a Press whole rather than naming
    # them, so a book stays described by the stock it was printed on even after
    # that table entry is edited. It cannot count the manuscript's pages -- core
    # links no PDF library -- so it asks, and a caller with poppler answers.
    src/core/Project.cpp
    src/core/Binding.cpp
    src/core/Signature.cpp
    src/core/PlanSolver.cpp
    # s003 -- the solver run backwards. PlanSolver asks "the extent is fixed,
    # how do we gather it"; Scott's actual process fixes the GATHERING and
    # tracks the text until the extent lands on it. The advisor answers his
    # question, and answers it by CALLING solve_plans rather than re-ranking,
    # so there is one scoring policy in the project and not two.
    src/core/TargetAdvisor.cpp
    src/core/Creep.cpp
    # s004 -- the placement engine, and the milestone's gate: PREVIEW AND EXPORT
    # SHARE THE MATH. Two consumers (the imposed-sheet view now, the exporter at
    # s006) read this one model, and it knows neither qpdf nor gtkmm -- which the
    # link line, not the reviewer, is what enforces. A Placement is six numbers,
    # because that is a PDF transform matrix AND a Cairo one, so there is no
    # translation layer where the two could drift.
    src/core/Imposition.cpp
    # s007 -- the printed instrument, as GEOMETRY. Same seam and same reason as
    # Imposition above: the sheet is a MODEL that renderers consume, not Cairo
    # calls buried in a widget. The route is Cairo-to-PDF, so putting the
    # drawing here would have been the easy shortcut and the s004 mistake in
    # different clothes. No cairomm on this link line, so a stray include fails.
    src/core/CalibrationSheet.cpp
    # The SHORTCUT-REGISTRY paradigm: one list, two consumers (App wires accels
    # from it, ShortcutsDialog renders from it) so a key and its advertised row
    # can't drift. GTK-free, so it lives in core and the selftest guards it
    # headless -- a pure test proves no two chords collide.
    src/core/Shortcuts.cpp
)
target_include_directories(quire_core PUBLIC include)
# Vendored nlohmann/json (header-only, MIT), PRIVATE -- an implementation detail
# of the pump, no consumer inherits the include (CANON: surprise-free build).
target_include_directories(quire_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)

# ── quire_export -- requirement 6, and the only place qpdf exists ─────────────
# A LIBRARY, not a source on the app target, and the reason is the harness. The
# exporter needs no GTK -- only qpdf and the core -- so putting it beside Shell
# would have cost it the headless selftest for nothing. s006's chunk 3 shipped
# with Scott's eye as its only evidence because the logic lived in Shell where
# the harness cannot reach; requirement 6 is arithmetic landing on paper and
# deserves the trace channel too. So: linked into BOTH quire and
# quire_selftest, and quire_core still has neither qpdf nor gtkmm on its line.
add_library(quire_export STATIC
    src/export/SignatureExport.cpp
)
target_include_directories(quire_export PUBLIC include)
target_include_directories(quire_export PRIVATE ${QPDF_INCLUDE_DIRS})
target_link_libraries(quire_export      PUBLIC  quire_core)
target_link_libraries(quire_export      PRIVATE ${QPDF_LIBRARIES})
target_link_directories(quire_export    PRIVATE ${QPDF_LIBRARY_DIRS})

# ── Headless selftest -- exercises the core with no display ────────────────────
add_executable(quire_selftest src/selftest.cpp)
target_link_libraries(quire_selftest PRIVATE quire_core quire_export)
# qpdf reaches the HARNESS as well as the exporter, and deliberately. The seam
# this project guards is quire_core's link line, not the test binary's: a test
# that can build its own source PDF and then READ BACK the file the exporter
# wrote is the difference between asserting the exporter returned ok and
# asserting the six numbers on the page are the six numbers core computed.
target_include_directories(quire_selftest PRIVATE ${QPDF_INCLUDE_DIRS})
target_link_libraries(quire_selftest      PRIVATE ${QPDF_LIBRARIES})
target_link_directories(quire_selftest    PRIVATE ${QPDF_LIBRARY_DIRS})

# ── App resources (gresource) -- the RESOURCE-PIPELINE paradigm ────────────────
# glib-compile-resources embeds resources/quire.gresource.xml into a C source;
# App::on_activate registers it and points the icon theme at the bundle so
# set_icon_name("quire-logo-symbolic") resolves out of the binary. The generated
# .c compiles as C (project enables C above) so quire_resources_get_resource()
# has C linkage, matching the extern "C" prototype in App.cpp. Adding an icon:
# drop the .svg in resources/icons/scalable/apps/, list it in the .xml, rebuild.
# (docs/resources-and-dialog-lifetime.md)
find_program(GLIB_COMPILE_RESOURCES glib-compile-resources REQUIRED)
set(QUIRE_GRESOURCE_XML "${CMAKE_CURRENT_SOURCE_DIR}/resources/quire.gresource.xml")
set(QUIRE_RESOURCES_C   "${CMAKE_CURRENT_BINARY_DIR}/quire-resources.c")
file(GLOB QUIRE_RESOURCE_FILES
     "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/scalable/apps/*.svg")
add_custom_command(
    OUTPUT  "${QUIRE_RESOURCES_C}"
    COMMAND "${GLIB_COMPILE_RESOURCES}"
            --target "${QUIRE_RESOURCES_C}"
            --generate-source
            --c-name quire_resources
            quire.gresource.xml
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/resources"
    DEPENDS "${QUIRE_GRESOURCE_XML}" ${QUIRE_RESOURCE_FILES}
    COMMENT "Compiling gresource bundle (quire-resources.c)"
    VERBATIM)

# ── quire -- the GTK app ───────────────────────────────────────────────────────
# The Shell is a SPLIT CLASS across TUs by category (see the index in
# include/Shell.hpp); all parts compile into the one quire::Shell.
add_executable(quire
    ${QUIRE_RESOURCES_C}
    src/main.cpp
    src/App.cpp
    # Follows the desktop's light/dark preference (GTK4 will not do it for us
    # and we do not link libadwaita). Needs no new dependency: the D-Bus and
    # GSettings calls are GIO, which gtkmm-4.0 already brings in.
    src/Appearance.cpp
    src/Shell.cpp
    src/Shell_zones.cpp
    src/Shell_bindings.cpp
    src/Shell_handlers.cpp
    src/Shell_helpers.cpp
    src/Shell_print.cpp     # s010: the signature run (req 8)
    src/PrintSpool.cpp      # s010: the ONE TU with <cups/cups.h>; watches the run
    src/AboutWindow.cpp
    src/ShortcutsDialog.cpp
    src/StockEditor.cpp
    src/PressEditor.cpp     # s010 chunk 4: presses.json gets an editor
    # s003 -- the first surfaces with a visual channel (req 1, 2). PdfDoc is the
    # ONLY translation unit in the project that includes <poppler.h>; PageView
    # and ThumbStrip go through it and know nothing of poppler.
    src/PdfDoc.cpp
    src/PageView.cpp
    src/ThumbStrip.cpp
    # s005 -- requirement 3, the SHEET's view (the strip is the BOOK's). It reads
    # core::Placement matrices and composes ONE flip, because paper space counts
    # y up and Cairo counts it down. No placement arithmetic lives here: that is
    # the s004 gate, and the build graph cannot enforce this one, so the header
    # says it and a selftest pins the identity it rests on.
    src/ImposedView.cpp
    # s007 -- the calibration sheet, put onto paper (req 5). Cairo to a PDF
    # file: the sheet is drawn GEOMETRY, not composed source pages, so it needs
    # no page-copying library and qpdf stays where ARCHITECTURE put it --
    # arriving with the exporter, which is its first real consumer. Owns no
    # geometry of its own; every number comes from core::CalibrationDrawing.
    src/CalSheetWriter.cpp
    src/Registry.cpp
    src/Log.cpp
)
target_include_directories(quire PRIVATE include ${GTKMM_INCLUDE_DIRS} ${POPPLER_INCLUDE_DIRS} ${CUPS_INCLUDE_DIRS})
target_link_libraries(quire     PRIVATE ${GTKMM_LIBRARIES} ${POPPLER_LIBRARIES} ${CUPS_LIBRARIES} quire_core quire_export spdlog::spdlog)
target_link_directories(quire   PRIVATE ${GTKMM_LIBRARY_DIRS} ${POPPLER_LIBRARY_DIRS})
target_compile_options(quire    PRIVATE ${GTKMM_CFLAGS_OTHER} ${POPPLER_CFLAGS_OTHER})
