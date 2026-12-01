#!/usr/bin/env bash

mkdir -p bin/verification outputs/verification

CC=gcc
CFLAGS="-Wall -Wextra -Wno-unused-parameter -std=c11 -Iinclude"

SOURCES=()
for f in src/*.c; do
    [[ "$f" == "src/main.c" ]] || SOURCES+=("$f")
done

TESTS=(
    gc_select_victim_test
    gc_watermark_test
    gc_event_observer_test
    gc_longrun
    workload_test
    wear_leveling_test
    recovery_test
    forensic_test
    gc_event_screen
)

REPORT="outputs/verification/verification-summary.txt"
: > "$REPORT"

echo "======================================"
echo "       FLASHSIM-LITE VERIFICATION"
echo "======================================"

for test in "${TESTS[@]}"; do
    echo ""
    echo "Building: $test"

    if $CC $CFLAGS "work/$test.c" "${SOURCES[@]}" \
        -o "bin/verification/$test.exe" \
        2>"outputs/verification/$test-build.log"; then

        echo "BUILD: PASS"

        if [[ "$test" == "gc_event_screen" ]]; then
            echo "$test: COMPILED - NOT RUN (long experiment)" | tee -a "$REPORT"
            continue
        fi

        echo "Running: $test"

        if command -v timeout >/dev/null 2>&1; then
            timeout 60s "bin/verification/$test.exe" \
                >"outputs/verification/$test-run.log" 2>&1
            result=$?
        else
            "bin/verification/$test.exe" \
                >"outputs/verification/$test-run.log" 2>&1
            result=$?
        fi

        if [[ $result -eq 0 ]]; then
            echo "$test: PASS" | tee -a "$REPORT"
        elif [[ $result -eq 124 ]]; then
            echo "$test: TIMEOUT" | tee -a "$REPORT"
        else
            echo "$test: FAIL (exit $result)" | tee -a "$REPORT"
        fi

        echo "--- Last 15 output lines ---"
        tail -n 15 "outputs/verification/$test-run.log"

    else
        echo "$test: BUILD FAILED" | tee -a "$REPORT"
        cat "outputs/verification/$test-build.log"
    fi
done

echo ""
echo "======================================"
echo "       VERIFICATION SUMMARY"
echo "======================================"
cat "$REPORT"
echo ""
echo "Full logs: outputs/verification/"
