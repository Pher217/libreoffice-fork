#!/usr/bin/env bash
# test-build-sandbox.sh — tests for build-sandbox.sh.
#
# Drives the real script against throwaway git repos, so the guard and sync
# logic are exercised without a LibreOffice build (BUILD_CMD=true replaces
# gmake). Run: ./test-build-sandbox.sh

set -uo pipefail
SUT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/build-sandbox.sh"
REAL_FORK="/Users/philippehermann/dev/Officelabs-suite/libreoffice-fork"
PASS=0; FAIL=0; FIXTURE=""

ok()  { PASS=$((PASS+1)); printf '  PASS  %s\n' "$1"; }
bad() { FAIL=$((FAIL+1)); printf '  FAIL  %s\n          expected: [%s]\n          actual:   [%s]\n' "$1" "$2" "$3"; }
eq()  { [ "$2" = "$3" ] && ok "$1" || bad "$1" "$2" "$3"; }

# Sets FIXTURE. Never prints to stdout: a previous version captured the path via
# $(...) and a git hook's warning landed in the variable, pointing the whole
# suite at the real fork. Hence also the hard stop below.
new_fixture() {
  FIXTURE=$(mktemp -d)
  {
    git -C "$FIXTURE" init -q .
    git -C "$FIXTURE" config user.email t@t
    git -C "$FIXTURE" config user.name t
    git -C "$FIXTURE" config core.hooksPath /dev/null   # fixture must not run the fork's hooks
    mkdir -p "$FIXTURE/officelabs" "$FIXTURE/other"
    echo original > "$FIXTURE/officelabs/a.cxx"
    echo shared   > "$FIXTURE/other/b.cxx"
    git -C "$FIXTURE" add -A
    git -C "$FIXTURE" commit -q -m base
    base=$(git -C "$FIXTURE" rev-parse HEAD)
    echo patched > "$FIXTURE/officelabs/a.cxx"
    git -C "$FIXTURE" add -A
    git -C "$FIXTURE" commit -q -m feature
    git -C "$FIXTURE" branch -f feature HEAD
    git -C "$FIXTURE" reset -q --hard "$base"
  } >/dev/null 2>&1
  cd "$FIXTURE" || exit 1
  case "$(pwd -P)" in
    "$REAL_FORK"*) echo "FATAL: fixture resolved into the real fork — refusing"; exit 1 ;;
  esac
}

echo "== build-sandbox.sh =="
new_fixture

# The check whose absence let an earlier version of this suite pass while
# exercising the real fork: prove the script resolved OUR fixture.
resolved=$("$SUT" --sandbox "$FIXTURE" --branch feature --paths officelabs --dry-run 2>&1 | sed -n 's/^sandbox: //p')
eq "the script resolves the fixture, not the real checkout" "$(cd "$FIXTURE" && pwd -P)" "$(cd "$resolved" && pwd -P)"

# --- usage ------------------------------------------------------------------
"$SUT" --sandbox "$FIXTURE" --dry-run >/dev/null 2>&1;                        eq "no --branch exits 2 (usage)" 2 $?
"$SUT" --sandbox "$FIXTURE" --branch nope --dry-run >/dev/null 2>&1;          eq "unknown branch exits 1" 1 $?

# --- dry run on a clean sandbox writes nothing -------------------------------
before=$(md5 -q officelabs/a.cxx)
out=$("$SUT" --sandbox "$FIXTURE" --branch feature --paths officelabs --dry-run 2>&1); rc=$?
eq "clean dry-run exits 0" 0 "$rc"
eq "clean dry-run leaves the sandbox untouched" "$before" "$(md5 -q officelabs/a.cxx)"
case "$out" in *officelabs/a.cxx*) ok "dry-run names the file it would rewrite" ;;
  *) bad "dry-run names the file it would rewrite" "mentions officelabs/a.cxx" "$out" ;; esac

# --- the guard: a dirty sandbox is refused and left alone --------------------
echo "deliberate probe" > other/b.cxx
probe=$(md5 -q other/b.cxx)
"$SUT" --sandbox "$FIXTURE" --branch feature --paths officelabs >/dev/null 2>&1
eq "dirty sandbox refuses with exit 1" 1 $?
eq "refusal leaves the probe byte-identical" "$probe" "$(md5 -q other/b.cxx)"
eq "refusal does not sync the branch either" "original" "$(cat officelabs/a.cxx)"
"$SUT" --sandbox "$FIXTURE" --branch feature --paths officelabs --dry-run >/dev/null 2>&1
eq "dry-run still succeeds on a dirty sandbox" 0 $?
git -C "$FIXTURE" checkout -q -- other/b.cxx

# --- a real run syncs, rewriting only what differs ---------------------------
head_before=$(git -C "$FIXTURE" rev-parse HEAD)
touch -t 200001010000 officelabs/a.cxx other/b.cxx
BUILD_CMD=true "$SUT" --sandbox "$FIXTURE" --branch feature --paths . >/dev/null 2>&1
eq "clean real run exits 0" 0 $?
eq "the differing file was synced" "patched" "$(cat officelabs/a.cxx)"
a=$(stat -f %m officelabs/a.cxx); b=$(stat -f %m other/b.cxx)
[ "$a" -gt "$b" ] && ok "only the differing file was rewritten (identical kept its mtime)" \
                  || bad "only the differing file was rewritten" "a.cxx mtime > b.cxx mtime" "$a vs $b"
eq "HEAD was not moved" "$head_before" "$(git -C "$FIXTURE" rev-parse HEAD)"
eq "the index was not staged" "" "$(git -C "$FIXTURE" diff --cached --name-only)"

# --- the gaps an adversarial review found: both destroy work ----------------

# --restore used to sit ABOVE the dirty guard, so the one command documented as
# "put the sandbox back" was the one that would delete a staged probe.
echo "probe" > other/b.cxx
probe=$(md5 -q other/b.cxx)
"$SUT" --sandbox "$FIXTURE" --restore >/dev/null 2>&1
eq "--restore refuses on a dirty sandbox" 1 $?
eq "--restore leaves the probe byte-identical" "$probe" "$(md5 -q other/b.cxx)"
"$SUT" --sandbox "$FIXTURE" --restore --force >/dev/null 2>&1
eq "--restore --force is allowed through" 0 $?
git -C "$FIXTURE" checkout -q -- other/b.cxx

# An untracked file at a path the branch tracks is in no git object, so
# overwriting it is unrecoverable -- and the dirty guard cannot see it.
echo "unsaved" > officelabs/a.cxx.new
git -C "$FIXTURE" show feature:officelabs/a.cxx > /dev/null 2>&1
cp officelabs/a.cxx.new officelabs/a.cxx.untracked
rm -f officelabs/a.cxx.new
# make the clash real: an untracked file at a path `feature` also tracks
rm -f officelabs/a.cxx && echo "unsaved work" > officelabs/a.cxx
eq "untracked file at a branch-tracked path is refused" 1 \
   "$(BUILD_CMD=true "$SUT" --sandbox "$FIXTURE" --branch feature --paths . >/dev/null 2>&1; echo $?)"
eq "  and it is left untouched" "unsaved work" "$(cat officelabs/a.cxx)"
git -C "$FIXTURE" checkout -q -- officelabs/a.cxx 2>/dev/null || true

# --- --force restores only the files the dry run lists (project#309) --------
# `feature` changes only officelabs/a.cxx. A dirty file outside that set is the
# staged-probe case: --force must sync the branch diff and leave the probe alone.
git -C "$FIXTURE" checkout -q -- officelabs/a.cxx 2>/dev/null || true
git -C "$FIXTURE" reset -q --hard HEAD
echo "deliberate probe" > other/b.cxx
probe=$(md5 -q other/b.cxx)
BUILD_CMD=true "$SUT" --sandbox "$FIXTURE" --branch feature --paths . --force >/dev/null 2>&1
eq "--force with a dirty file outside the branch diff exits 0" 0 $?
eq "--force leaves the dirty file outside the diff byte-identical" "$probe" "$(md5 -q other/b.cxx)"
eq "--force still syncs the file the branch diff lists" "patched" "$(cat officelabs/a.cxx)"
eq "--force does not stage anything" "" "$(git -C "$FIXTURE" diff --cached --name-only)"

# The exact report: the dry run lists 0 files because the branch equals HEAD.
git -C "$FIXTURE" reset -q --hard HEAD
git -C "$FIXTURE" branch -f same HEAD
echo "deliberate probe" > other/b.cxx
probe=$(md5 -q other/b.cxx)
dry=$("$SUT" --sandbox "$FIXTURE" --branch same --paths . --dry-run 2>&1)
case "$dry" in *"(0 file(s))"*) ok "the dry run lists 0 files for a branch equal to HEAD" ;;
  *) bad "the dry run lists 0 files for a branch equal to HEAD" "(0 file(s))" "$dry" ;; esac
BUILD_CMD=true "$SUT" --sandbox "$FIXTURE" --branch same --paths . --force >/dev/null 2>&1
eq "--force on a 0-file dry run exits 0" 0 $?
eq "--force on a 0-file dry run leaves the probe byte-identical" "$probe" "$(md5 -q other/b.cxx)"

cd /; rm -rf "$FIXTURE"
echo; echo "  $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
