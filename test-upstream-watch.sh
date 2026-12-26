#!/usr/bin/env bash
# test-upstream-watch.sh — tests for .github/workflows/upstream-watch.yml.
#
# Runs the workflow's own `run:` blocks the way the runner does (`bash -e`), with
# a stub upstream-sync.sh and a stub gh, so no network or upstream history is
# needed. Run: ./test-upstream-watch.sh

set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
WORKFLOW="$ROOT/.github/workflows/upstream-watch.yml"
PASS=0; FAIL=0

ok()  { PASS=$((PASS+1)); printf '  PASS  %s\n' "$1"; }
bad() { FAIL=$((FAIL+1)); printf '  FAIL  %s\n          expected: [%s]\n          actual:   [%s]\n' "$1" "$2" "$3"; }
eq()  { [ "$2" = "$3" ] && ok "$1" || bad "$1" "$2" "$3"; }
has() { case "$3" in *"$2"*) ok "$1" ;; *) bad "$1" "$2" "$3" ;; esac; }

# The shell of one named step, dedented.
step() {
  awk -v name="$1" '
    $0 == "      - name: " name { found = 1; next }
    found && /^      - / { exit }
    found && $0 == "        run: |" { body = 1; next }
    body { sub(/^          /, ""); print }
  ' "$WORKFLOW" | sed 's/\${{ inputs\.tag }}//g'
}

# run_watch <registry rc> <report rc> <token> <open issue number>
# Sets REG_OUT, REP_OUT, RC, LOG, SUMMARY and CALLS.
run_watch() {
  local dir; dir=$(mktemp -d) || exit 1
  mkdir "$dir/bin"
  cat > "$dir/upstream-sync.sh" <<STUB
#!/usr/bin/env bash
case "\$1" in
  registry) echo "registry says $1"; exit $1 ;;
  report)   echo "report says $2"; exit $2 ;;
esac
STUB
  cat > "$dir/bin/gh" <<'STUB'
#!/usr/bin/env bash
printf '%s\n' "$*" >> "$CALLS_FILE"
[ "$1 $2" = "issue list" ] && printf '%s\n' "$OPEN_ISSUE"
exit 0
STUB
  chmod +x "$dir/upstream-sync.sh" "$dir/bin/gh"
  step "Registry drift"    > "$dir/registry.step"
  step "Conflict dry-run"  > "$dir/report.step"
  step "File the report"   > "$dir/file.step"
  : > "$dir/calls"; : > "$dir/summary"; : > "$dir/out.registry"; : > "$dir/out.report"

  ( cd "$dir" && GITHUB_OUTPUT="$dir/out.registry" bash -e registry.step >/dev/null 2>&1 )
  ( cd "$dir" && GITHUB_OUTPUT="$dir/out.report"   bash -e report.step   >/dev/null 2>&1 )
  REG_OUT=$(cat "$dir/out.registry"); REP_OUT=$(cat "$dir/out.report")

  LOG=$(cd "$dir" && PATH="$dir/bin:$PATH" CALLS_FILE="$dir/calls" OPEN_ISSUE="$4" \
    GH_TOKEN="$3" REG_RC="${REG_OUT#rc=}" REP_RC="${REP_OUT#rc=}" \
    GITHUB_STEP_SUMMARY="$dir/summary" GITHUB_SERVER_URL=https://github.com \
    GITHUB_REPOSITORY=o/r GITHUB_RUN_ID=1 bash -e file.step 2>&1); RC=$?
  SUMMARY=$(cat "$dir/summary"); CALLS=$(cat "$dir/calls")
  rm -rf "$dir"
}

echo "== upstream-watch.yml =="

# The env wiring the simulation above stands in for.
has "REG_RC comes from the registry step" 'REG_RC: ${{ steps.registry.outputs.rc }}' "$(cat "$WORKFLOW")"
has "REP_RC comes from the report step"   'REP_RC: ${{ steps.report.outputs.rc }}'   "$(cat "$WORKFLOW")"

# GIVEN a dry-run with conflicts WHEN the steps run THEN an issue is filed
run_watch 0 1 token ""
eq  "a conflict exit code is passed on"           "rc=1" "$REP_OUT"
has "a conflict result creates the report issue"  "issue create -R Creative-Pandas-Sarl/officelabs-project" "$CALLS"
has "the issue carries the conflict report"       "report says 1" "$CALLS"

# GIVEN an open report issue WHEN there are conflicts THEN it gets a comment
run_watch 0 1 token 7
has "a conflict result updates the open issue"    "issue comment 7" "$CALLS"

# GIVEN registry drift only WHEN the steps run THEN it is reported
run_watch 2 0 token ""
eq  "a registry drift exit code is passed on"     "rc=2" "$REG_OUT"
has "registry drift creates the report issue"     "issue create" "$CALLS"

# GIVEN the script errors WHEN the steps run THEN it is not read as clean
run_watch 0 3 token ""
eq  "an error exit code is passed on"             "rc=3" "$REP_OUT"
has "an error creates the report issue"           "issue create" "$CALLS"

# GIVEN nothing to report WHEN the steps run THEN nothing is filed
run_watch 0 0 "" ""
eq  "a clean result succeeds"                     0 "$RC"
eq  "a clean result calls gh not at all"          "" "$CALLS"

# GIVEN findings and no token WHEN the steps run THEN the run fails and says why
run_watch 0 1 "" ""
eq  "a missing token fails the run"               1 "$RC"
has "the failure is an error annotation"          "::error title=UPSTREAM_WATCH_TOKEN is missing::" "$LOG"
has "the failure says what the owner has to do"   "gh secret set UPSTREAM_WATCH_TOKEN -R Pher217/libreoffice-fork" "$LOG"
has "the run summary says it too"                 "gh secret set UPSTREAM_WATCH_TOKEN" "$SUMMARY"
eq  "a missing token calls gh not at all"         "" "$CALLS"

echo; echo "  $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
