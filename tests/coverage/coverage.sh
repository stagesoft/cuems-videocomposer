#!/bin/bash
# SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
# SPDX-License-Identifier: GPL-3.0-or-later
# Line coverage of cuems-videocomposer 0.1.2-16: unit tests, end-to-end run, and both combined.
# See README.md and CRITERION.md.
#   coverage.sh check | build | unit | media | e2e | e2e-local | report
# Environment: COV_WORK (/var/lib/cuems-coverage), COV_RESULTS ($COV_WORK/results), GCOVR (gcovr), NDI_SDK_DIR,
#   ALLOW_NO_NDI=1, COV_OUTPUTS=HDMI-A-2,HDMI-A-4, COV_PROJECT (engine project name for case C18).
set -euo pipefail
TAG=v0.1.2-16
THRESHOLD=45   # percent of lines; achievement = coverage / THRESHOLD (CRITERION.md)
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$(realpath "$HERE/../..")
export COV_WORK=${COV_WORK:-/var/lib/cuems-coverage}
RES=${COV_RESULTS:-$COV_WORK/results}
BUILD=$SRC/build-cov
BIN=$BUILD/cuems-videocomposer
GCOVR=${GCOVR:-gcovr}
PRODUCT=(-- src ':(exclude)src/cuems_videocomposer/cpp/test')
export LD_LIBRARY_PATH=/usr/lib/cuems-videocomposer${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
export PYTHONDONTWRITEBYTECODE=1

die() { echo "coverage: $*" >&2; exit 1; }
gc() { (cd "$SRC" && "$GCOVR" -r . "$@"); }
collect() { gc --object-directory build-cov --gcov-exclude-directories '.*CompilerId.*' \
    --filter src/cuems_videocomposer/cpp/ --exclude src/cuems_videocomposer/cpp/test/ "$@"; }
wipe() { find "$BUILD" -name '*.gcda' -delete; }
built() { [ -x "$BIN" ] || die "not built: run 'coverage.sh build'"; mkdir -p "$RES"; }

check() {  # the figure describes the released code only if the program source is that code
    git -C "$SRC" rev-parse -q --verify "$TAG^{commit}" >/dev/null || die "tag $TAG not found (git fetch --tags)"
    git -C "$SRC" diff --quiet "$TAG" "${PRODUCT[@]}" || die "program source differs from $TAG"
    [ -z "$(git -C "$SRC" status --porcelain --untracked-files=all "${PRODUCT[@]}")" ] \
        || die "program source has uncommitted changes"
    echo "program source identical to $TAG"
}

build() {
    check
    for tool in cmake ffmpeg ffprobe "$GCOVR"; do command -v "$tool" >/dev/null || die "missing: $tool"; done
    rm -rf "$BUILD"
    cmake -S "$SRC" -B "$BUILD" -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTS=ON -DBUILD_UNIT_EXTENDED=ON -DENABLE_NDI=ON \
        -DCMAKE_C_FLAGS=--coverage -DCMAKE_CXX_FLAGS=--coverage -DCMAKE_EXE_LINKER_FLAGS=--coverage \
        -DCMAKE_C_FLAGS_DEBUG="-g -O0" -DCMAKE_CXX_FLAGS_DEBUG="-g -O0" 2>&1 | tee "$BUILD.cmake.log"
    if grep -q 'NDI SDK not found' "$BUILD.cmake.log" && [ "${ALLOW_NO_NDI:-0}" != 1 ]; then
        die "NDI SDK not found: the line total would not match the recorded one. Set NDI_SDK_DIR, or ALLOW_NO_NDI=1"
    fi
    cmake --build "$BUILD" -j"$(nproc)"
}

unit() {  # two figures: the test program of the release alone, then with the extended tests added
    built; wipe; rm -f "$RES/unit.json" "$RES/unit-original.json"
    (cd "$BUILD" && ./cuems_videocomposer_test) >"$RES/unit.log" 2>&1 || die "unit tests failed: $RES/unit.log"
    grep '^Results' "$RES/unit.log"
    echo "tests that skipped themselves (they are counted as passed by the test program):"
    grep -E '\(.*skipped' "$RES/unit.log" || echo "  none"
    ! grep -q 'skipped: no ffmpeg' "$RES/unit.log" || die "ffmpeg is needed by the tests"
    collect --json "$RES/unit-original.json"
    # software OpenGL, so that the pixel values the drawing tests expect do not depend on the box's GPU
    (cd "$BUILD" && LIBGL_ALWAYS_SOFTWARE=1 ./cuems_videocomposer_unit) >"$RES/unit-extended.log" 2>&1 \
        || die "extended unit tests failed: $RES/unit-extended.log"
    grep '^Results' "$RES/unit-extended.log"
    grep 'SKIPPED (' "$RES/unit-extended.log" || true
    ! grep -qE 'SKIPPED \((no offscreen OpenGL|no EGL|no compatibility|no ffmpeg)' "$RES/unit-extended.log" \
        || die "drawing or clip tests skipped: the figure would be missing a whole group"
    collect --json "$RES/unit.json"
}

media() { mkdir -p "$COV_WORK"; python3 "$HERE/media.py" "$COV_WORK/media" --verify; }

e2e() {
    built; check; wipe; rm -f "$RES/e2e.json"
    [ $# -eq 0 ] || echo "END-TO-END STAGE WAS PARTIAL ($*): NOT A COUNTED RUN" >"$RES/e2e.kind"
    sudo chgrp -R cuems "$BUILD" && sudo chmod -R g+rwX "$BUILD"   # the service user writes the counters
    sudo env COV_WORK="$COV_WORK" COV_OUTPUTS="${COV_OUTPUTS:-}" COV_PROJECT="${COV_PROJECT:-}" \
        PYTHONDONTWRITEBYTECODE=1 python3 "$HERE/run_e2e.py" --yes --binary "$BIN" --results "$RES" "$@" \
        | tee -i "$RES/e2e.log"
    collect --json "$RES/e2e.json"
}

e2e_local() {  # development only, never counted: X11 backend, sweep only
    built; wipe; rm -f "$RES/e2e.json"
    local x=(); [ -n "${DISPLAY:-}" ] || x=(xvfb-run -a -s "-screen 0 1920x1080x24")
    "${x[@]}" python3 "$HERE/run_e2e.py" --local --binary "$BIN" --results "$RES"
    collect --json "$RES/e2e.json"
    echo "END-TO-END STAGE WAS LOCAL (X11, development): NOT A COUNTED RUN" >"$RES/e2e.kind"
}

report() {
    mkdir -p "$RES"
    [ -f "$RES/unit.json" ] && [ -f "$RES/e2e.json" ] || die "run 'unit' and 'e2e' first"
    {
        echo "tag $TAG $(git -C "$SRC" rev-parse "$TAG^{commit}")"
        echo "branch head $(git -C "$SRC" rev-parse HEAD)"
        echo "date $(date -Is)   host $(uname -n)   kernel $(uname -r)"
        echo "gcovr $("$GCOVR" --version | head -1)"
        grep -q 'NDI SDK not found' "$BUILD.cmake.log" && echo "NDI: OFF" || echo "NDI: on"
        cat "$RES/e2e.kind" 2>/dev/null || true
        echo "uncommitted changes:"; git -C "$SRC" status --porcelain -- tests CMakeLists.txt
        echo "build file changes against the tag:"; git -C "$SRC" diff --stat "$TAG" -- CMakeLists.txt
    } >"$RES/meta.txt"
    for kind in unit-original unit e2e combined; do
        local add=(-a "$RES/$kind.json")
        [ "$kind" = combined ] && add=(-a "$RES/unit.json" -a "$RES/e2e.json")
        gc "${add[@]}" --csv "$RES/$kind.csv" --txt "$RES/$kind.txt" --print-summary | grep -E '^(lines|functions|branches)' >"$RES/$kind.summary"
        awk -F'[( )]+' -v t="$THRESHOLD" '/^lines/ { printf "achievement: %.1f%% of the %d%% line threshold\n", $3 * 10000 / ($6 * t), t; exit }' \
            "$RES/$kind.summary" >"$RES/$kind.achievement"
        cat "$RES/$kind.achievement" >>"$RES/$kind.summary"
        rm "$RES/$kind.achievement"
    done
    cat "$RES/meta.txt"; for kind in unit-original unit e2e combined; do echo "== $kind"; cat "$RES/$kind.summary"; done
}

case ${1:-} in
    check) check ;;
    build) build ;;
    unit) unit ;;
    media) media ;;
    e2e) shift; rm -f "$RES/e2e.kind"; e2e "$@" ;;
    e2e-local) e2e_local ;;
    report) report ;;
    *) die "usage: coverage.sh check|build|unit|media|e2e|e2e-local|report" ;;
esac
