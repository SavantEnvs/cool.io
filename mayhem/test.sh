#!/usr/bin/env bash
#
# mayhem/test.sh — RUN this repo's OWN functional test suite (already built by mayhem/build.sh).
# exit 0 = pass. EDIT per repo. PATCH-grade oracle: after an agent patches the source, the grader
# rebuilds (build.sh) then runs this. DELETE this file if the repo has no meaningful tests.
#
# IMPORTANT:
#  * Must assert BEHAVIOR/OUTPUT, not just exit status. The oracle has to check asserted values /
#    golden-output diffs / known-answer results — so a PATCH that "fixes" a bug by making the program
#    exit(0) (or any no-op) FAILS here. Running inputs and checking only "exit 0 / didn't crash" is
#    NOT a functional test (it's trivially reward-hackable) — use the project's real assertion suite.
#  * Do NOT build here — mayhem/build.sh already compiled the test suite (with the project's normal
#    flags). This script only RUNS the pre-built tests and reports counts. If the test runner is
#    missing, that's a build.sh bug — fail loudly rather than silently rebuilding.
#  * REQUIRED OUTPUT — a CTRF (https://ctrf.io) summary so Mayhem/the PATCH grader reads the counts:
#      - writes a CTRF JSON report to ${CTRF_REPORT:-$SRC/ctrf-report.json}, and
#      - prints a one-line `CTRF {...}` marker to stdout (same JSON, compact).
#    Only `results.summary` (with tests/passed/failed/pending/skipped/other) is required.
#    Use the emit_ctrf helper below; it computes tests = passed+failed+skipped and sets the exit
#    code (0 iff failed==0). Map your framework's output to passed/failed/skipped.
set -uo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${MAYHEM_JOBS:=$(nproc)}"   # build parallelism; env-overridable, falls back to nproc (use -j"$MAYHEM_JOBS")
cd "$SRC"

# emit_ctrf <tool> <passed> <failed> [skipped] [pending] [other]
# Writes a CTRF report (file + stdout `CTRF {...}` marker) and returns non-zero iff failed>0.
emit_ctrf() {
  local tool="$1" passed="$2" failed="$3" skipped="${4:-0}" pending="${5:-0}" other="${6:-0}"
  local tests=$(( passed + failed + skipped + pending + other ))
  cat > "${CTRF_REPORT:-$SRC/ctrf-report.json}" <<JSON
{
  "results": {
    "tool": { "name": "$tool" },
    "summary": {
      "tests": $tests,
      "passed": $passed,
      "failed": $failed,
      "pending": $pending,
      "skipped": $skipped,
      "other": $other
    }
  }
}
JSON
  printf 'CTRF {"results":{"tool":{"name":"%s"},"summary":{"tests":%d,"passed":%d,"failed":%d,"pending":%d,"skipped":%d,"other":%d}}}\n' \
    "$tool" "$tests" "$passed" "$failed" "$pending" "$skipped" "$other"
  [ "$failed" -eq 0 ]
}

# Upstream's rspec suite, run by mayhem/build-test/coolio-ruby: a ruby with the cool.io extension
# (built by build.sh with normal flags) linked in, so the specs exercise this tree's C code.
# Excluded: the kqueue/Windows-only specs, and (mayhem/rspec_offline.rb) the two dns_spec examples
# that resolve and connect to real hostnames over the network; the rest of dns_spec runs offline.
RUNNER="$SRC/mayhem/build-test/coolio-ruby"
[ -x "$RUNNER" ] || { echo "test.sh: $RUNNER missing — run mayhem/build.sh first" >&2; emit_ctrf rspec 0 1; exit 1; }
RSPEC=$(command -v rspec) || { echo "test.sh: rspec not installed" >&2; emit_ctrf rspec 0 1; exit 1; }

SPECS=()
for f in spec/*_spec.rb; do
  case "$f" in
    spec/kqueue_*|spec/windows_*) ;;
    *) SPECS+=("$f") ;;
  esac
done

OUT=$(mktemp -d)
COOLIO_RUBY="$RUNNER" "$RUNNER" -Ilib -Ispec -r"$SRC/mayhem/coolio_rbconfig.rb" "$RSPEC" --require "$SRC/mayhem/rspec_offline.rb" --format progress --format json --out "$OUT/rspec.json" "${SPECS[@]}"
rc=$?
echo "rspec exit: $rc"

if [ -s "$OUT/rspec.json" ]; then
  read -r total failed pending < <(ruby -rjson -e 's=JSON.parse(File.read(ARGV[0]))["summary"]; puts [s["example_count"], s["failure_count"], s["pending_count"]].join(" ")' "$OUT/rspec.json")
else
  total=0; failed=0; pending=0
fi
rm -rf "$OUT"
passed=$(( total - failed - pending ))
# No report, no examples, or a non-zero rspec exit with no failure counted is itself a failure.
if [ "$total" -eq 0 ] || { [ "$rc" -ne 0 ] && [ "$failed" -eq 0 ]; }; then failed=$(( failed + 1 )); fi
emit_ctrf rspec "$passed" "$failed" "$pending"
