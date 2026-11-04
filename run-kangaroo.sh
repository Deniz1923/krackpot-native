#!/usr/bin/env bash
# Offline Puzzle #140 launcher. Runtime files stay relative to this repository.
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
BINARY="${SCRIPT_DIR}/rckangaroo/build/rckangaroo"
RUN_DIR="${SCRIPT_DIR}/runs/puzzle140-dp22"
CHECKPOINT="${RUN_DIR}/session.rck"

usage() {
    cat <<'EOF'
Usage: ./run-kangaroo.sh [--dry-run | --help]

Starts the offline Puzzle #140 search on GPU 0 with DP 22, one block,
50 ms between batches, and a checkpoint every 60 seconds.
Existing launcher checkpoints resume automatically. Ctrl+C saves and stops.
Run files: runs/puzzle140-dp22/ (relative to the repository).
--dry-run prints the command without creating files or starting the GPU.
EOF
}

if (( $# > 1 )); then
    usage >&2
    exit 2
fi
case "${1:-}" in
    --help|-h) usage; exit 0 ;;
    --dry-run|'') ;;
    *) usage >&2; exit 2 ;;
esac

if [[ ! -x "$BINARY" ]]; then
    printf 'Solver executable is missing. Build it with:\n' >&2
    printf '  cmake -S "%s/rckangaroo" -B "%s/rckangaroo/build" -DCMAKE_BUILD_TYPE=Release\n' "$SCRIPT_DIR" "$SCRIPT_DIR" >&2
    printf '  cmake --build "%s/rckangaroo/build" -j2\n' "$SCRIPT_DIR" >&2
    exit 1
fi

ARGS=(
    -gpu 0
    -pubkey 031f6a332d3c5c4f2de2378c012f429cd109ba07d69690c6c701b6bb87860d6640
    -start 80000000000000000000000000000000000
    -range 139
    -dp 22
    -blocks 1
    -delay-ms 50
    -save-seconds 60
)
if [[ -e "$CHECKPOINT" || -L "$CHECKPOINT" ]]; then
    ARGS+=(-resume "$CHECKPOINT")
    ACTION="Resuming"
else
    ARGS+=(-checkpoint "$CHECKPOINT")
    ACTION="Starting"
fi

if [[ "${1:-}" == --dry-run ]]; then
    printf '%q ' "$BINARY" "${ARGS[@]}"
    printf '\n'
    exit 0
fi

umask 077
mkdir -p -- "$RUN_DIR"
cd -- "$RUN_DIR"
printf '%s Puzzle #140 on GPU 0, DP 22, one block, 50 ms batch gap.\n' "$ACTION"
printf 'Checkpoint: %s\n' "$CHECKPOINT"
printf 'Verified solutions: %s/RESULTS.TXT\n' "$RUN_DIR"
printf 'Press Ctrl+C to save and stop.\n\n'
exec "$BINARY" "${ARGS[@]}"
