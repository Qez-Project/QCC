#!/bin/sh
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
QCC="$ROOT/build/qcc"
QEZVM=${QEZVM:-"$ROOT/../QezVM/qezvm"}

if [ ! -x "$QCC" ]; then
    echo "integration test: $QCC not found; run 'make' first" >&2
    exit 1
fi

if [ ! -x "$QEZVM" ]; then
    echo "integration test: QezVM executable not found at $QEZVM" >&2
    exit 1
fi

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

run_case() {
    name=$1
    source=$2
    expected=$3
    expected_status=$4

    if ! "$QCC" "$source" -o "$TMP/$name.qc" >"$TMP/$name.qcc.stdout" 2>"$TMP/$name.qcc.stderr"; then
        echo "integration test: QCC failed to compile $name.q" >&2
        cat "$TMP/$name.qcc.stderr" >&2
        return 1
    fi

    (ulimit -t 10; "$QEZVM" "$TMP/$name.qc") >"$TMP/$name.vm.stdout" 2>"$TMP/$name.vm.stderr"
    actual_status=$?
    if [ "$actual_status" -ne "$expected_status" ]; then
        echo "integration test: QezVM returned $actual_status for $name.qc, expected $expected_status" >&2
        cat "$TMP/$name.vm.stderr" >&2
        return 1
    fi

    if ! diff -u "$expected" "$TMP/$name.vm.stdout"; then
        echo "integration test: QezVM output for $name differs from expected output" >&2
        return 1
    fi

    echo "ok   qcc-to-qezvm $name"
}

run_from_tmp() {
    printf 'import qio;\nint main() { println("привет"); return 0; }\n' >"$TMP/main.q"
    if ! (cd "$TMP" && "$QCC" "$TMP/main.q" -o "$TMP/qio_from_tmp.qc") \
        >"$TMP/qio_from_tmp.qcc.stdout" 2>"$TMP/qio_from_tmp.qcc.stderr"; then
        echo "integration test: QCC could not resolve qio from /tmp-style cwd" >&2
        cat "$TMP/qio_from_tmp.qcc.stderr" >&2
        return 1
    fi
    if ! "$QEZVM" "$TMP/qio_from_tmp.qc" >"$TMP/qio_from_tmp.stdout" 2>"$TMP/qio_from_tmp.stderr"; then
        echo "integration test: QezVM failed for qio compiled outside the repository" >&2
        cat "$TMP/qio_from_tmp.stderr" >&2
        return 1
    fi
    if ! diff -u "$ROOT/tests/expected_vm/import_qio.stdout" "$TMP/qio_from_tmp.stdout"; then
        echo "integration test: qio output differs when QCC runs outside the repository" >&2
        return 1
    fi
    echo "ok   qcc-to-qezvm import_qio_from_tmp"
}

run_array_bounds_case() {
    name=$1
    source=$2

    if ! "$QCC" "$source" -o "$TMP/$name.qc" \
        >"$TMP/$name.qcc.stdout" 2>"$TMP/$name.qcc.stderr"; then
        echo "integration test: QCC failed to compile $name.q" >&2
        cat "$TMP/$name.qcc.stderr" >&2
        return 1
    fi

    "$QEZVM" -v "$TMP/$name.qc" \
        >"$TMP/$name.vm.stdout" 2>"$TMP/$name.vm.stderr"
    actual_status=$?
    if [ "$actual_status" -eq 0 ] ||
        ! grep -q "Array index out of bounds" "$TMP/$name.vm.stdout"; then
        echo "integration test: QezVM did not reject an out-of-bounds array access" >&2
        cat "$TMP/$name.vm.stdout" "$TMP/$name.vm.stderr" >&2
        return 1
    fi
    echo "ok   qcc-to-qezvm $name"
}

run_array_bounds() {
    run_array_bounds_case arrays_bounds "$ROOT/tests/cases/arrays_bounds.q" &&
        run_array_bounds_case arrays_store_bounds "$ROOT/tests/cases/arrays_store_bounds.q"
}

run_case while "$ROOT/tests/cases/while.q" "$ROOT/tests/expected_vm/while.stdout" 0 &&
    run_case for "$ROOT/tests/cases/for.q" "$ROOT/tests/expected_vm/for.stdout" 0 &&
    run_case break_continue "$ROOT/tests/cases/break_continue.q" "$ROOT/tests/expected_vm/break_continue.stdout" 0 &&
    # Confirms that a computed return value becomes main's process exit status.
    run_case return_expression "$ROOT/tests/cases/return_expression.q" "$ROOT/tests/expected_vm/return_expression.stdout" 5 &&
    # Verifies argument passing and an integer result across a function call.
    run_case functions_add "$ROOT/tests/cases/functions_add.q" "$ROOT/tests/expected_vm/functions_add.stdout" 0 &&
    # Verifies that a void call returns without leaving an operand on the stack.
    run_case functions_void "$ROOT/tests/cases/functions_void.q" "$ROOT/tests/expected_vm/functions_void.stdout" 0 &&
    # Verifies recursive frames and the computed factorial result.
    run_case functions_recursion "$ROOT/tests/cases/functions_recursion.q" "$ROOT/tests/expected_vm/functions_recursion.stdout" 0 &&
    # Verifies that callee locals do not overwrite the caller's local values.
    run_case functions_frame_isolation "$ROOT/tests/cases/functions_frame_isolation.q" "$ROOT/tests/expected_vm/functions_frame_isolation.stdout" 0 &&
    run_case functions_add "$ROOT/tests/cases/functions_add.q" "$ROOT/tests/expected_vm/functions_add.stdout" 0 &&
    run_case functions_void "$ROOT/tests/cases/functions_void.q" "$ROOT/tests/expected_vm/functions_void.stdout" 0 &&
    run_case functions_recursion "$ROOT/tests/cases/functions_recursion.q" "$ROOT/tests/expected_vm/functions_recursion.stdout" 0 &&
    run_case functions_frame_isolation "$ROOT/tests/cases/functions_frame_isolation.q" "$ROOT/tests/expected_vm/functions_frame_isolation.stdout" 0 &&
    run_case import_add "$ROOT/tests/cases/import_add.q" "$ROOT/tests/expected_vm/import_add.stdout" 0 &&
    run_case import_qio "$ROOT/tests/cases/import_qio.q" "$ROOT/tests/expected_vm/import_qio.stdout" 0 &&
    run_case import_qio_print "$ROOT/tests/cases/import_qio_print.q" "$ROOT/tests/expected_vm/import_qio_print.stdout" 0 &&
    run_case arrays "$ROOT/tests/cases/arrays.q" "$ROOT/tests/expected_vm/arrays.stdout" 0 &&
    run_case arrays_loop "$ROOT/tests/cases/arrays_loop.q" "$ROOT/tests/expected_vm/arrays_loop.stdout" 0 &&
    run_case arrays_repeated_scope "$ROOT/tests/cases/arrays_repeated_scope.q" "$ROOT/tests/expected_vm/arrays_repeated_scope.stdout" 0 &&
    run_array_bounds &&
    run_from_tmp
