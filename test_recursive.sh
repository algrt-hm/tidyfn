#!/bin/sh
# Integration tests for tidyfn recursive mode (-r).
# Exercises: traversal, symlink safety, destination escaping,
# directory-name sanitisation, rename ordering, and status messages.

set -e

TIDYFN="$(cd "$(dirname "$0")" && pwd)/tidyfn"
PASS=0
FAIL=0
TMPDIR_BASE=$(mktemp -d)

cleanup() { rm -rf "$TMPDIR_BASE"; }
trap cleanup EXIT

fail() {
  FAIL=$((FAIL + 1))
  printf "FAIL: %s\n" "$1"
  if [ -n "$2" ]; then printf "  expected: %s\n" "$2"; fi
  if [ -n "$3" ]; then printf "  actual:   %s\n" "$3"; fi
}

pass() {
  PASS=$((PASS + 1))
}

# Helper: run tidyfn in a temp directory and capture stdout+stderr
run_in() {
  dir="$1"; shift
  (cd "$dir" && "$TIDYFN" "$@" 2>&1)
}

# --- Test 1: symlink loop is not followed ---
t="$TMPDIR_BASE/t1"
mkdir -p "$t/sub"
touch "$t/sub/file.txt"
ln -s . "$t/self"
out=$(run_in "$t" -r)
if echo "$out" | grep -q "self/"; then
  fail "symlink followed" "no self/ prefix" "$out"
else
  pass
fi

# --- Test 2: destination path is shell-escaped ---
t="$TMPDIR_BASE/t2"
mkdir -p "$t/bad\$dir"
touch "$t/bad\$dir/file name.txt"
out=$(run_in "$t" -r)
# Both old and new paths must escape $
old_ok=$(echo "$out" | grep 'file name.txt' | grep -c 'bad\\\$dir.*bad\\\$dir')
if [ "$old_ok" -ge 1 ]; then
  pass
else
  fail "destination path not escaped" "both sides escape \$" "$out"
fi

# --- Test 3: no placeholder collision (dir named qlpq) ---
t="$TMPDIR_BASE/t3"
mkdir -p "$t/qlpq"
touch "$t/qlpq/test.txt"
out=$(run_in "$t" -r)
if echo "$out" | grep -q '('; then
  fail "placeholder collision with qlpq" "no parens in output" "$out"
else
  pass
fi

# --- Test 4: parens preserved in directory names ---
t="$TMPDIR_BASE/t4"
mkdir -p "$t/Stanford (2025)"
touch "$t/Stanford (2025)/test.txt"
out=$(run_in "$t" -r)
if echo "$out" | grep -q 'Stanford_(2025)'; then
  pass
else
  fail "parens not preserved in dir name" "Stanford_(2025)" "$out"
fi

# --- Test 5: dots replaced with underscores in dir names ---
t="$TMPDIR_BASE/t5"
mkdir -p "$t/some.dir.name"
touch "$t/some.dir.name/test.txt"
out=$(run_in "$t" -r)
if echo "$out" | grep -q 'some_dir_name'; then
  pass
else
  fail "dots not replaced in dir name" "some_dir_name" "$out"
fi

# --- Test 6: directory rename printed after file renames ---
t="$TMPDIR_BASE/t6"
mkdir -p "$t/Bad Dir"
touch "$t/Bad Dir/Messy File.txt"
out=$(run_in "$t" -r)
file_line=$(echo "$out" | grep -n 'Messy' | head -1 | cut -d: -f1)
dir_line=$(echo "$out" | grep -n '"Bad Dir"' | grep -v Messy | head -1 | cut -d: -f1)
if [ -n "$file_line" ] && [ -n "$dir_line" ] && [ "$file_line" -lt "$dir_line" ]; then
  pass
else
  fail "directory rename not after file rename" "file line < dir line" "$out"
fi

# --- Test 7: no spurious "no regular files" when only dirs are renamed ---
t="$TMPDIR_BASE/t7"
mkdir -p "$t/Bad Dir"
out=$(run_in "$t" -r)
if echo "$out" | grep -q "no regular files"; then
  fail "spurious 'no regular files' with dir renames" "no such message" "$out"
else
  pass
fi

# --- Test 8: "no regular files" shown (with hint) when truly empty ---
t="$TMPDIR_BASE/t8"
mkdir -p "$t/clean_dir"
out=$(run_in "$t")
if echo "$out" | grep -q "no regular files" && echo "$out" | grep -q "\-r"; then
  pass
else
  fail "missing 'no regular files' message or -r hint" "message with -r hint" "$out"
fi

# --- Test 9: non-recursive mode ignores subdirectory contents ---
t="$TMPDIR_BASE/t9"
mkdir -p "$t/sub"
touch "$t/sub/Bad File.txt"
out=$(run_in "$t")
if echo "$out" | grep -q "Bad File"; then
  fail "non-recursive mode processed subdirectory file" "no output" "$out"
else
  pass
fi

# --- Test 10: deeply nested recursion works ---
t="$TMPDIR_BASE/t10"
mkdir -p "$t/a/b/c"
touch "$t/a/b/c/Deep File.txt"
out=$(run_in "$t" -r)
if echo "$out" | grep -q 'a/b/c/Deep_File.txt'; then
  pass
else
  fail "deep recursion path wrong" "a/b/c/Deep_File.txt" "$out"
fi

# --- Test 11: collision detection — two files sanitise to the same name ---
t="$TMPDIR_BASE/t11"
mkdir -p "$t"
touch "$t/Hello World.txt"
touch "$t/Hello_World.txt"
out=$(run_in "$t" -r)
# Hello_World.txt is already clean, so Hello World.txt must get a suffix
if echo "$out" | grep -q 'Hello_World_2.txt'; then
  pass
else
  fail "collision not resolved" "Hello_World_2.txt" "$out"
fi

# --- Test 12: collision detection — file would collide with existing dir ---
t="$TMPDIR_BASE/t12"
mkdir -p "$t/foo_bar"
touch "$t/foo_bar/clean.txt"
touch "$t/FOO BAR"
out=$(run_in "$t" -r)
if echo "$out" | grep -q 'foo_bar_2'; then
  pass
else
  fail "file-dir collision not resolved" "foo_bar_2" "$out"
fi

# --- Test 13: extension preserved when special char precedes dot ---
t="$TMPDIR_BASE/t13"
mkdir -p "$t"
touch "$t/item_.png"
touch "$t/emote__.png"
out=$(run_in "$t")
if echo "$out" | grep -q '"item.png"' && echo "$out" | grep -q '"emote.png"'; then
  pass
else
  fail "extension not preserved" "item.png and emote.png" "$out"
fi

# --- Test 14: case-only renames use two-step via temp name ---
t="$TMPDIR_BASE/t14"
mkdir -p "$t"
touch "$t/LICENSE.md"
out=$(run_in "$t")
if echo "$out" | grep -q 'tidyfn_tmp'; then
  pass
else
  fail "case-only rename missing two-step" "tidyfn_tmp intermediate" "$out"
fi

# --- Test 15: filenames with control characters are skipped ---
# Regression test for the macOS custom-folder-icon file, which is literally named
# "Icon" followed by a carriage return ("Icon\r"). Such a name must never produce an
# mv command: the embedded control byte sits inside the quoted source name and gets
# mangled when the output is copy-pasted back into a shell (the \r is read as a line
# break), so the rename targets a file that does not exist. The skip warning must go
# to stderr only, never to stdout — stdout is the payload the user pipes to pbcopy.
t="$TMPDIR_BASE/t15"
mkdir -p "$t"
printf 'x' > "$t/$(printf 'Icon\r')"  # "Icon" + carriage return, as Finder creates it
touch "$t/Bad File.txt"               # a normal file that should still be renamed
stdout=$(cd "$t" && "$TIDYFN" 2>/dev/null)      # the copy-paste payload
stderr=$(cd "$t" && "$TIDYFN" 2>&1 1>/dev/null) # the warnings
if echo "$stdout" | grep -q 'Icon'; then
  fail "control-char filename emitted an mv command" "no Icon line on stdout" "$stdout"
elif ! echo "$stdout" | grep -q 'Bad_File.txt'; then
  fail "normal file not renamed alongside skipped icon" "Bad_File.txt on stdout" "$stdout"
elif ! echo "$stderr" | grep -q 'control character'; then
  fail "no skip warning on stderr" "control character warning" "$stderr"
else
  pass
fi

# --- Test 16: library/dependency directories are excluded ---
# node_modules etc. must be neither recursed into nor renamed. __pycache__ is the
# interesting rename case: without the exclusion its leading/trailing underscores
# would be trimmed, producing a rename to "pycache".
t="$TMPDIR_BASE/t16"
mkdir -p "$t/node_modules/some-pkg" "$t/__pycache__" "$t/venv/lib" "$t/Messy Dir"
touch "$t/node_modules/some-pkg/Messy File.txt"
touch "$t/__pycache__/Mod Name.pyc"
touch "$t/venv/lib/Messy Lib.py"
touch "$t/Messy Dir/Keep Me.txt"
out=$(run_in "$t" -r)
if echo "$out" | grep -q 'node_modules\|pycache\|venv'; then
  fail "library dir processed" "no node_modules/__pycache__/venv in output" "$out"
elif ! echo "$out" | grep -q 'Messy Dir/Keep Me.txt'; then
  fail "normal dir not processed alongside excluded dirs" "Messy Dir/Keep Me.txt rename" "$out"
else
  pass
fi

# --- Test 17: stats mode — per-folder counts match a -r run inside the folder ---
t="$TMPDIR_BASE/t17"
mkdir -p "$t/Pod Casts/Nested Dir" "$t/clean_dir" "$t/node_modules/pkg"
for i in $(seq 1 15); do touch "$t/Pod Casts/Episode $i!.mp3"; done
touch "$t/Pod Casts/Nested Dir/Messy File.txt"
touch "$t/clean_dir/already_fine.txt"
touch "$t/node_modules/pkg/Messy File.js"
touch "$t/Loose Top File.txt"
out=$(run_in "$t" -s)
# "Pod Casts": 15 episodes + 1 nested file + 1 dir rename = 17
if ! echo "$out" | grep -q '^Pod Casts: 17 renames$'; then
  fail "stats count wrong for Pod Casts" "Pod Casts: 17 renames" "$out"
elif ! echo "$out" | grep -q '^clean_dir: 0 renames$'; then
  fail "stats missing zero-rename folder" "clean_dir: 0 renames" "$out"
elif echo "$out" | grep -q 'node_modules'; then
  fail "stats mode processed excluded dir" "no node_modules in output" "$out"
elif echo "$out" | grep -q 'Loose Top File'; then
  fail "stats mode reported a top-level file" "folders only" "$out"
else
  pass
fi

# --- Test 18: stats mode — samples capped at 10 and drawn from the folder ---
t="$TMPDIR_BASE/t18"
mkdir -p "$t/Big Folder"
for i in $(seq 1 30); do touch "$t/Big Folder/Messy File $i.txt"; done
out=$(run_in "$t" -s)
sample_lines=$(echo "$out" | grep -c '^  ')
if [ "$sample_lines" -ne 10 ]; then
  fail "stats sample not capped at 10" "10 sample lines" "$sample_lines"
elif ! echo "$out" | grep -q '^  Big Folder/Messy File .* -> Big Folder/Messy_File_.*\.txt$'; then
  fail "stats sample lines malformed" "old -> new with folder prefix" "$out"
else
  pass
fi

# --- Test 19: stats mode — fewer than 10 renames shows all of them ---
t="$TMPDIR_BASE/t19"
mkdir -p "$t/Small Folder"
touch "$t/Small Folder/File One!.txt" "$t/Small Folder/File Two!.txt"
out=$(run_in "$t" -s)
sample_lines=$(echo "$out" | grep -c '^  ')
if [ "$sample_lines" -eq 2 ] && echo "$out" | grep -q '^Small Folder: 2 renames$'; then
  pass
else
  fail "stats with <10 renames wrong" "2 sample lines and count 2" "$out"
fi

# --- Test 20: Zone.Identifier artifacts are skipped entirely ---
t="$TMPDIR_BASE/t20"
mkdir -p "$t"
touch "$t/report.pdf:Zone.Identifier"
touch "$t/Some Doc.pdf:Zone.Identifier"
touch "$t/Messy File.txt"
out=$(run_in "$t")
if echo "$out" | grep -q 'Zone.Identifier'; then
  fail "Zone.Identifier file processed" "no Zone.Identifier in output" "$out"
elif ! echo "$out" | grep -q 'Messy_File.txt'; then
  fail "normal file not renamed alongside Zone.Identifier files" "Messy_File.txt rename" "$out"
else
  pass
fi

# --- Test 21: CJK names are left untouched (no rename, no collision warning) ---
t="$TMPDIR_BASE/t21"
mkdir -p "$t/中文 目录"
touch "$t/数学分析教程-常庚哲_史济怀-下册-2003.pdf"
touch "$t/中文 目录/Messy File.txt"
out=$(run_in "$t" -r)
if echo "$out" | grep -q '数学'; then
  fail "CJK filename renamed" "no CJK mv lines" "$out"
elif echo "$out" | grep -v 'Messy' | grep -q '中文'; then
  fail "CJK dirname renamed" "no CJK dir mv line" "$out"
elif ! echo "$out" | grep -q '中文 目录/Messy_File.txt'; then
  fail "file inside CJK dir not renamed" "中文 目录/Messy_File.txt rename" "$out"
else
  pass
fi

# --- Test 22: uppercase camera files (.JPG/.HEIC) keep their names ---
t="$TMPDIR_BASE/t22"
mkdir -p "$t"
touch "$t/IMG_E1692.JPG" "$t/DCCZ4920.JPG" "$t/IMG_0687.HEIC" "$t/HOLIDAY SCAN.PDF"
out=$(run_in "$t")
if echo "$out" | grep -q 'IMG\|DCCZ'; then
  fail "camera file renamed" "no mv for camera files" "$out"
elif ! echo "$out" | grep -q 'holiday_scan.pdf'; then
  fail "non-camera caps file not lowercased" "holiday_scan.pdf rename" "$out"
else
  pass
fi

# --- Test 23: DVD-Video rips are left untouched ---
# The volume-label root (any dir directly containing VIDEO_TS), the VIDEO_TS
# structure dir itself, and the uppercase .VOB/.IFO/.BUP files inside must all
# keep their names; a messy file elsewhere must still be renamed.
t="$TMPDIR_BASE/t23"
mkdir -p "$t/MY_GREAT_DVD/VIDEO_TS"
touch "$t/MY_GREAT_DVD/VIDEO_TS/VIDEO_TS.IFO" \
      "$t/MY_GREAT_DVD/VIDEO_TS/VIDEO_TS.BUP" \
      "$t/MY_GREAT_DVD/VIDEO_TS/VIDEO_TS.VOB" \
      "$t/MY_GREAT_DVD/VIDEO_TS/VTS_01_1.VOB"
touch "$t/MESSY LOOSE FILE.TXT"
out=$(run_in "$t" -r)
if echo "$out" | grep -q 'MY_GREAT_DVD\|VIDEO_TS\|VTS_01'; then
  fail "DVD rip structure renamed" "no mv for DVD entries" "$out"
elif ! echo "$out" | grep -q 'messy_loose_file.txt'; then
  fail "normal file not renamed alongside DVD rip" "messy_loose_file.txt rename" "$out"
else
  pass
fi

# --- Test 24: stats mode — scan of a folder stops after 1000 renames ---
# A folder with well over 1000 renamable files must be reported as "1000+"
# (scan cut short), while other folders are still surveyed normally.
t="$TMPDIR_BASE/t24"
mkdir -p "$t/Huge Folder/Nested Dir" "$t/Small Folder"
(cd "$t/Huge Folder" && seq 1 1200 | while read i; do : > "Messy File $i!.txt"; done)
touch "$t/Huge Folder/Nested Dir/Messy Too.txt"
touch "$t/Small Folder/File One!.txt"
out=$(run_in "$t" -s)
if ! echo "$out" | grep -q '^Huge Folder: 1000+ renames'; then
  fail "stats scan not capped at 1000" "Huge Folder: 1000+ renames" "$out"
elif ! echo "$out" | grep -q '^Small Folder: 1 rename$'; then
  fail "folder after capped one not surveyed" "Small Folder: 1 rename" "$out"
else
  pass
fi

# --- Test 25: explicit filename args — only specified files are renamed ---
t="$TMPDIR_BASE/t25"
mkdir -p "$t"
touch "$t/Pick Me!.txt" "$t/And Me Too.pdf" "$t/Leave Alone!.txt"
out=$(run_in "$t" "Pick Me!.txt" "And Me Too.pdf")
if echo "$out" | grep -q 'Leave Alone'; then
  fail "unlisted file was renamed" "no Leave Alone in output" "$out"
elif ! echo "$out" | grep -q '"Pick Me!.txt" "Pick_Me.txt"'; then
  fail "first specified file not renamed" "Pick_Me.txt" "$out"
elif ! echo "$out" | grep -q '"And Me Too.pdf" "And_Me_Too.pdf"'; then
  fail "second specified file not renamed" "And_Me_Too.pdf" "$out"
else
  pass
fi

# --- Test 26: explicit filename args with directory prefix (relative & absolute) ---
t="$TMPDIR_BASE/t26"
mkdir -p "$t/sub\$dir"
touch "$t/sub\$dir/Messy File.txt" "$t/sub\$dir/Other Bad.txt"
out_rel=$(run_in "$t" "sub\$dir/Messy File.txt")
out_abs=$("$TIDYFN" "$t/sub\$dir/Messy File.txt" 2>&1)
if echo "$out_rel" | grep -q 'Other Bad'; then
  fail "unlisted sibling in subdir renamed" "no Other Bad" "$out_rel"
elif ! echo "$out_rel" | grep -q '"sub\\\$dir/Messy File.txt" "sub\\\$dir/Messy_File.txt"'; then
  fail "relative subdir path wrong or unescaped" "escaped sub\$dir prefix" "$out_rel"
elif ! echo "$out_abs" | grep -q "\"$t/sub\\\\\$dir/Messy File.txt\" \"$t/sub\\\\\$dir/Messy_File.txt\""; then
  fail "absolute path rename wrong" "absolute path with Messy_File.txt" "$out_abs"
else
  pass
fi

# --- Test 27: explicit filename args — collision with existing sibling & between args ---
t="$TMPDIR_BASE/t27"
mkdir -p "$t"
touch "$t/Hello_World.txt" "$t/Hello World.txt" "$t/Hello  World.txt"
stdout=$(cd "$t" && "$TIDYFN" "Hello World.txt" "Hello  World.txt" 2>/dev/null)
stderr=$(cd "$t" && "$TIDYFN" "Hello World.txt" "Hello  World.txt" 2>&1 1>/dev/null)
if ! echo "$stdout" | grep -q '"Hello World.txt" "Hello_World_2.txt"'; then
  fail "collision with unmentioned existing sibling not avoided" "Hello_World_2.txt" "$stdout"
elif ! echo "$stdout" | grep -q '"Hello  World.txt" "Hello_World_3.txt"'; then
  fail "collision between two explicit args not avoided" "Hello_World_3.txt" "$stdout"
elif ! echo "$stderr" | grep -q 'collision avoided'; then
  fail "missing collision warning on stderr" "collision avoided" "$stderr"
else
  pass
fi

# --- Test 28: explicit args in different dirs do not collide ---
t="$TMPDIR_BASE/t28"
mkdir -p "$t/dir_a" "$t/dir_b"
touch "$t/dir_a/Same Name.txt" "$t/dir_b/Same Name.txt"
out=$(run_in "$t" "dir_a/Same Name.txt" "dir_b/Same Name.txt")
if echo "$out" | grep -q '_2'; then
  fail "files in different dirs falsely collided" "no _2 suffix" "$out"
elif ! echo "$out" | grep -q '"dir_a/Same Name.txt" "dir_a/Same_Name.txt"' || \
     ! echo "$out" | grep -q '"dir_b/Same Name.txt" "dir_b/Same_Name.txt"'; then
  fail "different-dir args not both renamed cleanly" "both Same_Name.txt" "$out"
else
  pass
fi

# --- Test 29: duplicate explicit args are deduplicated ---
t="$TMPDIR_BASE/t29"
mkdir -p "$t"
touch "$t/Dup File.txt"
out=$(run_in "$t" "Dup File.txt" "./Dup File.txt" "Dup File.txt")
line_count=$(echo "$out" | grep -c '^mv ')
if [ "$line_count" -ne 1 ]; then
  fail "duplicate args emitted multiple mv commands" "1 mv line" "$out"
else
  pass
fi

# --- Test 30: case-only rename on explicit file arg uses two-step temp name ---
t="$TMPDIR_BASE/t30"
mkdir -p "$t"
touch "$t/LICENSE.md"
out=$(run_in "$t" "LICENSE.md")
if ! echo "$out" | grep -q 'LICENSE.md.tidyfn_tmp.*"license.md"'; then
  fail "case-only explicit arg missing two-step rename" "tidyfn_tmp -> license.md" "$out"
elif echo "$out" | grep -q '_2'; then
  fail "case-only explicit arg self-collided" "no _2 suffix" "$out"
else
  pass
fi

# --- Test 31: leading-dash filename via '--' emits executable 'mv --' ---
t="$TMPDIR_BASE/t31"
mkdir -p "$t"
touch "$t/-leading dash.txt"
stdout=$(cd "$t" && "$TIDYFN" -- "-leading dash.txt" 2>/dev/null)
if ! echo "$stdout" | grep -q '^mv -- "-leading dash.txt" "leading_dash.txt"$'; then
  fail "leading-dash filename did not emit mv --" 'mv -- "-leading dash.txt" "leading_dash.txt"' "$stdout"
else
  # Verify the generated command actually executes cleanly
  (cd "$t" && sh -c "$stdout")
  if [ -f "$t/leading_dash.txt" ] && [ ! -f "$t/-leading dash.txt" ]; then
    pass
  else
    fail "generated mv -- command did not rename file" "leading_dash.txt exists" "$(ls -A "$t")"
  fi
fi

# --- Test 32: missing file exits 1 and still processes valid files ---
t="$TMPDIR_BASE/t32"
mkdir -p "$t"
touch "$t/Good Arg!.txt"
rc=0
stdout=$(cd "$t" && "$TIDYFN" "no_such_file.txt" "Good Arg!.txt" 2>/dev/null) || rc=$?
stderr=$(cd "$t" && "$TIDYFN" "no_such_file.txt" "Good Arg!.txt" 2>&1 1>/dev/null) || true
if [ "$rc" -ne 1 ]; then
  fail "missing file arg did not exit 1" "exit code 1" "$rc"
elif ! echo "$stdout" | grep -q '"Good Arg!.txt" "Good_Arg.txt"'; then
  fail "valid file not processed alongside missing file" "Good_Arg.txt" "$stdout"
elif ! echo "$stderr" | grep -q 'no_such_file.txt'; then
  fail "missing file error not printed to stderr" "no_such_file.txt" "$stderr"
else
  pass
fi

# --- Test 33: directory arg without -r renames only the dir itself; with -r also recurses ---
t="$TMPDIR_BASE/t33"
mkdir -p "$t/Some.Album_(2026)" "$t/Other Dir"
touch "$t/Some.Album_(2026)/Messy File.txt" "$t/Other Dir/Ignored File.txt"
out_nor=$(run_in "$t" "./Some.Album_(2026)")
out_r=$(run_in "$t" -r "Some.Album_(2026)/")
file_line=$(echo "$out_r" | grep -n 'Messy File' | head -1 | cut -d: -f1)
dir_line=$(echo "$out_r" | grep -n '"Some.Album_(2026)" "Some_Album_(2026)"' | head -1 | cut -d: -f1)
if echo "$out_nor" | grep -q 'Messy File\|Other Dir\|Ignored File'; then
  fail "dir arg without -r recursed or touched other dirs" "only dir rename" "$out_nor"
elif ! echo "$out_nor" | grep -q '^mv "\./Some\.Album_(2026)" "\./Some_Album_(2026)"$'; then
  fail "dir arg without -r did not rename dir itself" 'mv "./Some.Album_(2026)" "./Some_Album_(2026)"' "$out_nor"
elif echo "$out_r" | grep -q 'Other Dir\|Ignored File'; then
  fail "-r with dir arg touched unlisted dir" "no Other Dir" "$out_r"
elif [ -z "$file_line" ] || [ -z "$dir_line" ] || [ "$file_line" -ge "$dir_line" ]; then
  fail "-r with dir arg did not rename contents before dir" "file line < dir line" "$out_r"
else
  pass
fi

# --- Test 34: already-clean specified files/dirs produce no stdout and clean stderr note ---
t="$TMPDIR_BASE/t34"
mkdir -p "$t/clean_dir"
touch "$t/clean_one.txt" "$t/Messy Unlisted.txt"
stdout=$(cd "$t" && "$TIDYFN" "clean_one.txt" 2>/dev/null)
stderr=$(cd "$t" && "$TIDYFN" "clean_one.txt" 2>&1 1>/dev/null)
stdout_dir=$(cd "$t" && "$TIDYFN" "clean_dir" 2>/dev/null)
stderr_dir=$(cd "$t" && "$TIDYFN" "clean_dir" 2>&1 1>/dev/null)
stderr_dot=$(cd "$t" && "$TIDYFN" "." 2>&1 1>/dev/null)
if [ -n "$stdout" ] || [ -n "$stdout_dir" ]; then
  fail "clean explicit entry emitted stdout" "empty stdout" "$stdout / $stdout_dir"
elif ! echo "$stderr" | grep -q 'sensible name' || ! echo "$stderr_dir" | grep -q 'sensible name'; then
  fail "clean explicit entry missing stderr note" "sensible name message" "$stderr / $stderr_dir"
elif ! echo "$stderr_dot" | grep -q 'Skipping directory'; then
  fail "special dir '.' without -r missing skip note" "Skipping directory" "$stderr_dot"
else
  pass
fi

# --- Test 35: skip rules still apply to explicit args (dotfile, symlink, control char) ---
t="$TMPDIR_BASE/t35"
mkdir -p "$t"
touch "$t/.hidden bad.txt" "$t/Real Bad.txt"
ln -s "Real Bad.txt" "$t/link bad.txt"
printf 'x' > "$t/$(printf 'Icon\r')"
stdout=$(cd "$t" && "$TIDYFN" ".hidden bad.txt" "link bad.txt" "$(printf 'Icon\r')" "Real Bad.txt" 2>/dev/null)
if echo "$stdout" | grep -q 'hidden\|link\|Icon'; then
  fail "skipped explicit args emitted mv commands" "only Real Bad.txt" "$stdout"
elif ! echo "$stdout" | grep -q '"Real Bad.txt" "Real_Bad.txt"'; then
  fail "normal explicit arg not renamed alongside skipped args" "Real_Bad.txt" "$stdout"
else
  pass
fi

# --- Test 36: CLI option validation (-s with args, unknown flag, --help) ---
t="$TMPDIR_BASE/t36"
mkdir -p "$t"
touch "$t/a.txt"
rc_s=0; (cd "$t" && "$TIDYFN" -s "a.txt" >/dev/null 2>&1) || rc_s=$?
rc_sr=0; (cd "$t" && "$TIDYFN" -s -r >/dev/null 2>&1) || rc_sr=$?
rc_bad=0; (cd "$t" && "$TIDYFN" -z >/dev/null 2>&1) || rc_bad=$?
rc_help=0; help_out=$("$TIDYFN" --help 2>&1) || rc_help=$?
if [ "$rc_s" -ne 2 ] || [ "$rc_sr" -ne 2 ] || [ "$rc_bad" -ne 2 ]; then
  fail "invalid CLI options did not exit 2" "2, 2, 2" "$rc_s, $rc_sr, $rc_bad"
elif [ "$rc_help" -ne 0 ] || ! echo "$help_out" | grep -q 'Usage:'; then
  fail "--help did not exit 0 with Usage" "exit 0 and Usage:" "$rc_help / $help_out"
else
  pass
fi

# --- Test 37: nested directory args are renamed child-first ---
t="$TMPDIR_BASE/t37"
mkdir -p "$t/A Dir/B Dir/C Dir" "$t/Hello World" "$t/Hello  World"
stdout=$(cd "$t" && "$TIDYFN" "A Dir" "A Dir/B Dir" "A Dir/B Dir/C Dir" "Hello World" "Hello  World" 2>/dev/null)
if (cd "$t" && eval "$stdout") >/dev/null 2>&1 && [ -d "$t/A_Dir/B_Dir/C_Dir" ] && \
   [ -d "$t/Hello_World" ] && [ -d "$t/Hello_World_2" ] && \
   echo "$stdout" | grep -q '"Hello World" "Hello_World"' && \
   echo "$stdout" | grep -q '"Hello  World" "Hello_World_2"'; then
  pass
else
  fail "nested directory args emitted in wrong order" "A_Dir/B_Dir/C_Dir and sibling order preserved" "$stdout"
fi

# --- Test 38: -r with overlapping args emits each rename once ---
t="$TMPDIR_BASE/t38"
mkdir -p "$t/A Dir/B Dir"
touch "$t/A Dir/Bad File.txt"
stdout=$(cd "$t" && "$TIDYFN" -r "A Dir" "A Dir/." "A Dir/Bad File.txt" "A Dir/B Dir" 2>/dev/null)
n_file=$(echo "$stdout" | grep -c 'Bad File.txt' || true)
n_bdir=$(echo "$stdout" | grep -c 'B Dir' || true)
if [ "$n_file" -ne 1 ] || [ "$n_bdir" -ne 1 ]; then
  fail "overlapping -r args emitted duplicate renames" "1 line each for Bad File.txt and B Dir" "$stdout"
elif (cd "$t" && eval "$stdout") >/dev/null 2>&1 && [ -f "$t/A_Dir/Bad_File.txt" ] && [ -d "$t/A_Dir/B_Dir" ]; then
  pass
else
  fail "overlapping -r args produced commands that fail" "A_Dir/Bad_File.txt and A_Dir/B_Dir" "$stdout"
fi

# --- Test 39: unlistable parent directory emits no mv and exits 1 ---
if [ "$(id -u)" -ne 0 ]; then
  t="$TMPDIR_BASE/t39"
  mkdir -p "$t/d"
  touch "$t/d/Hello World.txt" "$t/d/Hello_World.txt"
  chmod 311 "$t/d"
  rc=0
  stdout=$(cd "$t" && "$TIDYFN" "d/Hello World.txt" 2>/dev/null) || rc=$?
  stderr=$(cd "$t" && "$TIDYFN" "d/Hello World.txt" 2>&1 1>/dev/null) || true
  chmod 755 "$t/d"
  if [ -n "$stdout" ] || [ "$rc" -ne 1 ]; then
    fail "unlistable parent still emitted mv" "no output, exit 1" "rc=$rc / $stdout"
  elif echo "$stderr" | grep -q 'sensible name'; then
    fail "unlistable parent printed spurious 'sensible name' message" "collision error only" "$stderr"
  else
    pass
  fi
fi

# --- Test 40: control character in the directory part of an explicit arg ---
t="$TMPDIR_BASE/t40"
d=$(printf 'bad\rdir')
mkdir -p "$t/$d"
touch "$t/$d/Messy File.txt"
stdout_file=$(cd "$t" && "$TIDYFN" "$d/Messy File.txt" 2>/dev/null)
stdout_dot=$(cd "$t" && "$TIDYFN" -r "$d/." 2>/dev/null)
stderr_file=$(cd "$t" && "$TIDYFN" "$d/Messy File.txt" 2>&1 1>/dev/null)
if [ -n "$stdout_file" ] || [ -n "$stdout_dot" ]; then
  fail "control character in directory part still emitted mv" "no output" "$stdout_file / $stdout_dot"
elif ! echo "$stderr_file" | grep -q 'control character'; then
  fail "control character in directory part missing stderr warning" "control character warning" "$stderr_file"
else
  pass
fi

# --- Summary ---
total=$((PASS + FAIL))
printf "\n%d/%d integration tests passed\n" "$PASS" "$total"
if [ "$FAIL" -gt 0 ]; then
  exit 1
fi
