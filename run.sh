#!/bin/bash
# codexion-fairy: a tester for 42's Codexion (subject v1.5), and for
# Philosophers (v13.0) and its bonus, the project Codexion replaces.
# Clone it inside your project, then: ./run.sh [-v|--verbose] [-x|--fail-fast] [--log[=FILE]]

# ═════════════════════════════════ fairy core ═════════════════════════════════
# Identical in the four fairy testers (libft, printf, gnl, codexion): display,
# steps, the checks their subjects share, and the parallel test runner.

set -u

# Linux and bash 4.4+ only: stop before anything fails obscurely (macOS ships bash 3.2)
if [[ $(uname -s) != Linux ]] || (( BASH_VERSINFO[0] * 100 + BASH_VERSINFO[1] < 404 )); then
    echo "$0: needs Linux and bash 4.4+, not $(uname -s) and bash $BASH_VERSION" >&2
    exit 2
fi

# Colors on a terminal only, and never with NO_COLOR set (no-color.org)
if [[ -t 1 && -z ${NO_COLOR:-} ]]; then
    RED=$'\033[31m' GREEN=$'\033[32m' YELLOW=$'\033[33m' PINK=$'\033[95m'
    BOLD=$'\033[1m' DIM=$'\033[2m' RESET=$'\033[0m'
else
    RED="" GREEN="" YELLOW="" PINK="" BOLD="" DIM="" RESET=""
fi
COLOR_CODE=$'\e\\[[0-9;]*m'
WIDTH=46                       # banner width; every status word ends there
JOBS=$(nproc 2> /dev/null || echo 4)
TESTER_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
TESTER=$(basename "$TESTER_DIR")
VERBOSE=0 TRACE="" FAIL_FAST="" ARGS="$*"

usage() { echo "usage: $0 [-v|--verbose] [-x|--fail-fast] [--log[=FILE]]"; }
for arg in "$@"; do
    case $arg in
        -v|--verbose) VERBOSE=1 ;;
        -x|--fail-fast) FAIL_FAST=1 ;;
        --log)        TRACE=$TESTER_DIR/trace.log ;;
        --log=?*)     TRACE=${arg#--log=}; [[ $TRACE == /* ]] || TRACE=$PWD/$TRACE ;;
        -h|--help)    usage; exit 0 ;;
        *)            usage >&2; exit 2 ;;
    esac
done

cd "$TESTER_DIR/.." || exit 1
# The trace of --log: what the run shows, with every test as -v shows them
if [[ -n $TRACE ]] && ! { : > "$TRACE"; } 2> /dev/null; then
    echo "$0: cannot write $TRACE" >&2; exit 2
fi
[[ -z $TRACE ]] || exec 3> "$TRACE"
TMP=$(mktemp -d "/tmp/$TESTER.XXXXXX") || exit 1
export FAIRY_STATS=$TMP/stats   # each test binary appends "passed failed warned", a Valgrind run "... vg"
export FAIRY_TESTER_DIR=$TESTER_DIR  # the test binaries tell the project's code from the tester's
export FAIRY_TMP=$TMP               # and from the copies of the project made there
[[ -z $FAIL_FAST ]] || export FAIRY_FAIL_FAST=1   # -x: a test binary stops at its first failure
VG_LOG=$TESTER_DIR/valgrind.log # the full reports of the Valgrind runs that found something
export FAIRY_SANITIZER_LOG=$TESTER/sanitizer.log    # the full sanitizer reports (relative: shown as is)
rm -f "$VG_LOG" "$FAIRY_SANITIZER_LOG"
FAILED=0 WARNED=0 FAILED_STEPS="" START=$(date +%s%N)
SEP=0                           # details printed, a blank line before the next step: 1 terminal, 2 trace
declare -A PIDS

# ---- display -----------------------------------------------------------------
# out <printf args>: prints to the terminal and to the trace, which never has
# colors. TO=term or TO=trace, set for one call, prints to that one only.
out() {
    local s
    printf -v s "$@"
    if [[ ${TO:-} != trace ]]; then [[ -n $RESET ]] || uncolor s; printf '%s' "$s"; fi
    if [[ -n $TRACE && ${TO:-} != term ]]; then uncolor s; printf '%s' "$s" >&3; fi
}
# uncolor <var>: removes the color codes from the variable named (the test
# binaries and norminette always print them)
uncolor() { local -n v_=$1; while [[ $v_ =~ $COLOR_CODE ]]; do v_=${v_//"${BASH_REMATCH[0]}"/}; done; }

# box <color> <text> [emoji]: a WIDTH-wide double-line box, text centered
box() {
    local text=$2 w=${#2} bar l
    [[ -n ${3:-} ]] && text+=" $3" w=$((w + 3))
    printf -v bar '%*s' $((WIDTH - 2)) ''
    l=$(( (WIDTH - 2 - w) / 2 ))
    out '%s╔%s╗\n║%*s%s%*s║\n╚%s╝%s\n' "$1" "${bar// /═}" $l '' "$text" \
        $((WIDTH - 2 - w - l)) '' "${bar// /═}" "$RESET"
}

# step <emoji> <label> opens a step line, after a blank one if the previous step
# printed details (SEP); ok, fail, warn or note closes it with a dot leader and
# a status word ending in column WIDTH. Details go below.
step() {
    [[ -n $FAIL_FAST && $FAILED -eq 1 ]] && exit 1     # -x: no step after a failed one
    (( SEP & 1 )) && TO=term out '\n'
    (( SEP & 2 )) && TO=trace out '\n'
    SEP=0 STEP=$2 STEP_COL=$((${#2} + 4))
    out '%s %s ' "$1" "$2"
}
status() {
    local dots
    printf -v dots '%*s' $((WIDTH - STEP_COL - ${#2} - 1)) ''
    out '%s%s%s %s%s%s\n' "$DIM" "${dots// /.}" "$RESET" "$1" "$2" "$RESET"
}
ok()   { status "$GREEN" Done; }
fail() { FAILED=1 SEP=3 FAILED_STEPS+="${FAILED_STEPS:+, }$STEP"; status "$RED" Failed; }
warn() { WARNED=1 SEP=3; status "$YELLOW" Warning; }
note() { status "$BOLD" "$1"; }
# verdict <issues...>: fails with one line per issue, or succeeds
verdict() { if [[ $# -eq 0 ]]; then ok; else fail; for i in "$@"; do say "$i"; done; fi; }

say() { out '   ↳ %s\n' "$*"; }              # one detail line under a step
quote() {                                   # indents what it reads
    local s
    s=$(sed 's/^/     /')
    [[ -z $s ]] || out '%s\n' "$s"
}

# section <title>: the header of a block of results, as test binaries print it
section() {
    local line n=$((WIDTH - ${#1} - 4))
    printf -v line '%*s' $((n > 3 ? n : 3)) ''
    out '\n%s──%s %s%s%s %s%s%s\n' "$DIM" "$RESET" "$BOLD" "$1" "$RESET" "$DIM" "${line// /─}" "$RESET"
}

# banner <name> [<key> <value>]...: the title box. The trace opens with what
# tells the run apart: date, versions, and the pairs given (BUFFER_SIZE...).
banner() {
    local name=$1
    shift
    if [[ -n $TRACE ]]; then
        TO=trace out '%s trace · %s\n\n' "$TESTER" "$(date '+%Y-%m-%d %H:%M:%S %z')"
        TO=trace out '%-12s %s\n' command "$TESTER/run.sh${ARGS:+ $ARGS}" tester "$(version "$TESTER_DIR")" \
            project "$(version .)" system "$(uname -srm), $JOBS cores" tools "$(tools)" "$@"
    fi
    out '\n'; box "$PINK" "$name" 🧚; out '\n'
}

# version <dir>: the commit of the git repository at dir, and its date
version() {
    local top id
    if ! top=$(git -C "$1" rev-parse --show-toplevel 2> /dev/null); then
        echo "not a git repository"; return
    fi
    # a tester copied into the project, not cloned, has no commit of its own
    [[ $1 != "$TESTER_DIR" || $top == "$TESTER_DIR" ]] || { echo "unknown, not a git clone"; return; }
    id=$(git -C "$1" describe --tags --always 2> /dev/null) || { echo "no commit yet"; return; }
    id+=" ($(git -C "$1" log -1 --format=%cs))"
    git -C "$1" diff --quiet HEAD -- . 2> /dev/null || id+=", uncommitted changes"
    echo "$id"
}

# tools: the versions of the compiler, valgrind and norminette
tools() {
    local t v list=""
    for t in cc valgrind norminette; do
        v=$($t --version 2> /dev/null | head -n 1)
        case $t:$v in cc:*clang*) t="cc (clang)" ;; cc:?*) t="cc (gcc)" ;; esac
        v=$(grep -oE '[0-9]+(\.[0-9]+)+' <<< "$v" | head -n 1)
        list+="${list:+ · }$t ${v:-not found}"
    done
    echo "$list"
}

# ---- end of run: cleanup and verdict -----------------------------------------
clean_project() { :; }
kill_tree() { local c; for c in $(pgrep -P "$1" 2> /dev/null); do kill_tree "$c"; done; kill "$1" 2> /dev/null; }

finish() {
    local rc=$? pid total=0 ko=0 runs=0 bad=0 warned=0 secs counts stopped=$FAIL_FAST
    FAIL_FAST=""                # its own step, Cleanup, must run
    for pid in $(pgrep -P $$ 2> /dev/null); do kill_tree "$pid"; done
    if [[ -n ${ABORT:-} ]]; then
        clean_project; rm -rf "$TMP"
        out '\n%s%s: no verdict.%s\n\n' "$YELLOW" "$ABORT" "$RESET"
        trace_path
        return
    fi
    step 🧹 Cleanup; clean_project; ok
    [[ -f $FAIRY_STATS ]] && read -r total ko runs bad warned < <(awk '{w += $3} $4 == "vg" {vp += $1; vf += $2; next}
        {p += $1; f += $2} END {print p + f, f + 0, vp + vf, vf + 0, w + 0}' "$FAIRY_STATS")
    rm -rf "$TMP"
    secs=$(( ($(date +%s%N) - START) / 10000000 ))
    printf -v secs '%d.%02ds' $((secs / 100)) $((secs % 100))
    out '\n'
    if [[ $FAILED -eq 0 ]]; then
        counts="$total tests"
        [[ $runs -gt 0 ]] && counts+=" and $runs Valgrind run$( ((runs > 1)) && echo s)"
        box "$GREEN" "OH MY, YOU PASSED!"
        out '\n%s✔ %s passed in %s%s\n' "$GREEN" "$counts" "$secs" "$RESET"
    else
        [[ $ko -gt 0 ]] && counts="$ko/$total tests"
        [[ $bad -gt 0 ]] && counts+="${counts:+ and }$bad/$runs Valgrind run$( ((runs > 1)) && echo s)"
        [[ -n $stopped ]] && counts=""      # the runs beside it went on for a while: only luck tells how many failed
        box "$RED" "OH NO... YOU FAILED!"
        out '\n%s✘ %s%s · %s%s\n' "$RED" "$FAILED_STEPS" "${counts:+ · $counts failed}" "$secs" "$RESET"
        [[ -n $stopped ]] && out '%s-x: stopped at the first failure, what came after it did not run%s\n' "$DIM" "$RESET"
    fi
    # Under the green or red line, a step that warned or a test run that reported
    # a warning (a failed run lists them too: the tests count them apart)
    [[ $WARNED -eq 1 || $warned -gt 0 ]] && out '%s⚠ warnings above: not failures, worth a look%s\n' "$YELLOW" "$RESET"
    out '\n'
    trace_path
}
# trace_path: where the trace is, last on the terminal
trace_path() { [[ -z $TRACE ]] || TO=term out '%sfull trace: %s%s\n\n' "$DIM" "${TRACE#"$PWD"/}" "$RESET"; }
trap finish EXIT
trap 'ABORT=Interrupted; exit 130' INT TERM

# ---- requirements ------------------------------------------------------------
# require <tools...>: stops the run, without a verdict, when a tool it cannot
# do without is missing, and says which package installs it. Valgrind and
# norminette only skip their check, with a warning.
require() {
    local t missing=""
    for t in "$@"; do command -v "$t" > /dev/null || missing+=" $t"; done
    [[ -z $missing ]] && return
    step 🧰 Tools; status "$RED" Missing
    say "not found:$missing"
    say "to install:" "$(install_hint $(for t in $missing; do package "$t"; done | sort -u))"
    ABORT="Missing tools"
    exit 2
}
package() {
    case $1 in
        cc|make) echo build-essential ;;
        ar|nm|size) echo binutils ;;
        timeout) echo coreutils ;;
        *) echo "$1" ;;
    esac
}
# install_hint <packages...>: the command on Debian and Ubuntu, as on 42's machines
install_hint() {
    if command -v apt-get > /dev/null; then echo "sudo apt install $*"; else echo "$* (Debian package names)"; fi
}

# ---- background jobs ---------------------------------------------------------
# job <name> <cmd...>: runs cmd in the background, at most JOBS at once. Its
# output lands in $TMP/<name>.log, its exit status in $TMP/<name>.rc; cmd
# finds its name in JOB. run_queue shows the output, to the trace too.
job() {
    local name=$1
    shift
    while [[ $(jobs -rp | wc -l) -ge $JOBS ]]; do wait -n; done
    { JOB=$name TRACE=""; "$@" > "$TMP/$name.log" 2>&1 3>&-; echo $? > "$TMP/$name.rc"; } &
    PIDS[$name]=$!
}
await() { local n; for n in "$@"; do wait "${PIDS[$n]}" 2> /dev/null; done; }
rc() { cat "$TMP/$1.rc" 2> /dev/null || echo 1; }

# ---- checks shared by the subjects -------------------------------------------
in_git() { git rev-parse --is-inside-work-tree > /dev/null 2>&1; }

# local_test <file>: a .c with an active main() (comments do not count: a test
# main left in a comment is common) that the project does not build, hence a
# local test. A Makefile in the file's folder or above names what is built;
# $KEEP names the files of a project without Makefile. A main() left active in
# a library source is a defect, not a test: the file stays graded.
local_test() {
    local base=${1##*/} dir=${1%/*}
    [[ $dir == "$1" ]] && dir=.
    [[ " ${KEEP:-} " == *" $1 "* ]] && return 1
    while grep -qswF -e "$base" -e "${base%.c}" "$dir/Makefile" && return 1; [[ $dir != . ]]; do
        [[ $dir == */* ]] && dir=${dir%/*} || dir=.
    done
    { perl -0777 -pe 's{/\*.*?\*/}{ }gs; s{//[^\n]*}{}g' "$1" 2> /dev/null || cat "$1"; } \
        | grep -qE '^[[:space:]]*int[[:space:]]+main[[:space:]]*\('
}

# sources: the .c and .h files a grader gets. In a git repository that already
# tracks some: the tracked ones still on disk (a local main.c is fine).
# Otherwise all, but the local tests.
sources() {
    local files=""
    in_git && files=$(git ls-files -- '*.c' '*.h' | grep -v "^$TESTER/" \
        | while read -r f; do [[ -f $f ]] && echo "$f"; done)
    [[ -z $files ]] && files=$(find . -path "./$TESTER" -prune -o -type f \( -name '*.c' -o -name '*.h' \) -print \
        | sed 's|^\./||' | sort | while read -r f; do [[ $f == *.c ]] && local_test "$f" || echo "$f"; done)
    [[ -n $files ]] && printf '%s\n' "$files"
}

# report_untracked <pathspecs...>: warns about the project files git would not
# hand to the grader, and about those deleted but still committed. Outside git,
# about the local tests that sources() leaves out. Returns 1 when there is none.
report_untracked() {
    local new old
    if ! in_git; then
        new=$(find . -path "./$TESTER" -prune -o -type f -name '*.c' -print | sed 's|^\./||' | sort \
            | while read -r f; do local_test "$f" && echo "$f"; done | xargs)
        [[ -n $new ]] || return 1
        warn; say "not a git repository: left out as local tests, they define main() and nothing builds them: $new"
        return
    fi
    new=$(git ls-files -o --exclude-standard -- "$@" | grep -v "^$TESTER/" | xargs)
    old=$(git ls-files -d -- Makefile README.md '*.c' '*.h' | grep -v "^$TESTER/" | xargs)
    [[ -n $new$old ]] || return 1
    warn
    [[ -z $new ]] || say "not committed, hence not graded: $new"
    [[ -z $old ]] || say "deleted but still committed, hence graded: $old"
}

# Norminette starts in the background at once: it is the slowest check.
norm_start() { [[ -n $(sources) ]] && job norm norminette $(sources); }
check_norm() {
    step 📝 Norm
    await norm
    if ! command -v norminette > /dev/null; then
        warn; say "norminette not found: the norm was NOT checked"
        say "to install it: pipx install norminette"
    elif [[ -z $(sources) ]]; then
        fail; say "no .c or .h file to check"
    elif [[ $(rc norm) -eq 0 ]]; then
        ok
    else
        fail
        grep -Ev 'OK!$|^Setting locale' "$TMP/norm.log" \
            | awk 'NR <= 20; END {if (NR > 20) print "… " NR - 20 " more lines"}' | quote
    fi
}

# in_english <file>: are one word in 25 or more among the commonest of English?
# Its prose has one in ten at least, other languages next to none. Code and the
# subject's first line do not count; under 50 words, it cannot be told: yes.
in_english() {
    awk '/^[ \t]*(```|~~~)/ {f = !f; next} f || /This project has been created/ {next}
        {gsub(/`[^`]*`|<[^>]*>|https?:[^ )]*/, " "); print tolower($0)}' "$1" | tr -cs 'a-z' '\n' \
        | awk '/^(the|of|and|to|with|that|this|each|when|from|are)$/ {e++} /./ {n++} END {exit !(n < 50 || e * 25 >= n)}'
}

# check_readme [english]: README.md as the subjects describe it. A missing one
# fails; its shape only warns, and only on what a pattern can tell for sure, so
# a README in any language passes: a first line that is not the English
# sentence may be its translation, of which only the italics and the "42"
# are checked, and sections not named in English are counted. With "english",
# as Codexion and Philosophers ask, another language warns, and the first line
# must be the sentence of the subject, word for word.
check_readme() {
    local issues=() readme=README.md top first text italic=0 n missing=() s english=0 named=0
    local sentence='^This project has been created as part of the 42 curriculum by [[:alnum:]-]+(, [[:alnum:]-]+)*\.?$'
    step 📖 README
    # the root of the git repository may be above the project
    if [[ ! -f $readme ]] && top=$(git rev-parse --show-toplevel 2>/dev/null) && [[ -f $top/README.md ]]; then
        readme=$top/README.md
    fi
    if [[ ! -f $readme ]]; then
        fail
        s=$(ls -d [Rr][Ee][Aa][Dd][Mm][Ee].[Mm][Dd] 2>/dev/null | head -n 1)
        if [[ -n $s ]]; then say "$s found, but the subject asks for README.md"; else say "no README.md at the root of the repository"; fi
        return
    fi
    [[ ${1:-} == english ]] && english=1 named=1
    # told once: the sections are then checked as in any language
    if [[ $english -eq 1 ]] && ! in_english "$readme"; then
        issues+=("not written in English: the subject asks for it")
        named=0
    fi
    # the first line with text, without a quote mark, a line break or HTML
    # wrappers: none of them changes how it shows
    first=$(sed $'1s/^\xEF\xBB\xBF//; s/\r$//' "$readme" | grep -m 1 '[^[:space:]]' \
        | sed -E 's/^[[:space:]]*(>[[:space:]]*)?//; s#[[:space:]]*(<br */?>|\\)?[[:space:]]*$##I
            :a; s#^<(p|div|span|sub|sup|center)( [^>]*)?>[[:space:]]*##I; s#[[:space:]]*</(p|div|span|sub|sup|center)>$##I; ta')
    # *x*, ***x***, **_x_**, _x_, ___x___, <i>x</i> or <em>x</em>, but not **bold**
    grep -qiE '^(\*[^*](.*[^*])?\*|\*\*\*.+\*\*\*|\*\*_.+_\*\*|_[^_](.*[^_])?_|___.+___|__\*.+\*__|<(i|em)>.*</(i|em)>)\.?$' <<< "$first" && italic=1
    text=$(sed -E 's#^(\*+|_+|<(i|em)>)+##I; s#(\*+|_+|</(i|em)>)+\.?$##I; s/[[:space:]]+/ /g' <<< "$first")
    if [[ $english -eq 1 ]]; then
        # as it shows: without the link or the emphasis a login may have
        s=$(sed -E 's/\[([^]]*)\]\([^)]*\)/\1/g; s#</?a( [^>]*)?>##gI; s/[*_`]//g' <<< "$text")
        if [[ $first != *'<login'* && ! $s =~ $sentence ]]; then
            issues+=("first line, in italics and word for word: *This project has been created as part of the 42 curriculum by <login1>[, <login2>...].*")
            italic=1
        fi
    elif grep -qi '^This project' <<< "$text"; then
        grep -qiE "^This project has been created as part of (the )?42[^ ]*( [^ ]+)? curriculum by [^ ]" <<< "$text" \
            || issues+=("first line: should read *This project has been created as part of the 42 curriculum by <login>*")
    elif [[ $text != *42* || $first == '#'* ]] || [[ $italic -eq 0 && ${#text} -lt 25 ]]; then
        issues+=("first line, in italics: *This project has been created as part of the 42 curriculum by <login>*, or its translation")
        italic=1
    fi
    [[ $italic -eq 0 ]] && issues+=("first line: not in italics, write it *like this*")
    [[ $first == *'<login'* ]] && issues+=("first line: replace <login1>, <login2>... with your login")
    for s in Description Instructions Res+ources; do
        grep -qiE "^\s*(#+|[*_]{1,2}|<h[1-6][^>]*>).*$s" "$readme" || missing+=("${s/s+/s}")
    done
    if [[ ${#missing[@]} -gt 0 && $named -eq 1 ]]; then
        printf -v s '%s, ' "${missing[@]}"
        issues+=("no ${s%, } section")
    elif [[ ${#missing[@]} -gt 0 ]]; then
        # headings in #, HTML, bold or underlined, outside code blocks
        n=$(awk '{sub(/\r$/, "")} /^[ \t]*(```|~~~)/ {f = !f; prev = ""; next} f {next}
            /^ ? ? ?#+[ \t]+[^ \t]/ || /^[ \t]*<[hH][1-6][ >]/ || /^[ \t]*(\*\*|__)[^*_].*(\*\*|__)[ \t]*:?[ \t]*$/ {n++}
            /^ ? ? ?(=+|-+)[ \t]*$/ && prev ~ /[^ \t]/ && prev !~ /^[ \t]*([-*+>]|[0-9]+\.)/ {n++}
            {prev = $0} END {print n + 0}' "$readme")
        printf -v s '%s, ' "${missing[@]}"
        [[ $n -lt 3 ]] && issues+=("no ${s%, } section, nor three sections in another language")
    fi
    # AI and IA only in capitals, as with -i the French "j'ai" would count;
    # ASCII bounds, as \b sees no edge between "AI" and a Japanese letter
    grep -qE '(^|[^A-Za-z])(AI|A\.I\.|IA|KI|LLMs?|GPT)([^A-Za-z]|$)' "$readme" \
        || grep -qiE 'artificial intelligence|intelligence artificielle|inteligencia artificial|inteligência artificial|intelligenza artificiale|künstliche intelligenz|kunstmatige intelligentie|sztuczn|yapay zek|искусствен|нейросет|ИИ|人工智能|人工知能|인공지능|الذكاء الاصطناعي|ปัญญาประดิษฐ์|chatgpt|openai|claude|anthropic|copilot|gemini|mistral|deepseek|perplexity' "$readme" \
        || issues+=("Resources: say how AI was used, for which tasks and parts")
    if [[ ${#issues[@]} -eq 0 ]]; then
        ok
    else
        warn; for s in "${issues[@]}"; do say "$s"; done
    fi
}

# emitted <symbol>: a call the compiler emits on its own (array initializer,
# struct copy, stack protector), never written in the sources (comments aside)
emitted() {
    [[ -f $TMP/code ]] || sources | grep '\.c$' | xargs -r cat \
        | { perl -0777 -pe 's{/\*.*?\*/}{ }gs; s{//[^\n]*}{}g' 2> /dev/null || cat; } > "$TMP/code"
    [[ $1 =~ ^(memset|memcpy|memmove|__stack_chk_fail|_GLOBAL_OFFSET_TABLE_)$ ]] && ! grep -qw -- "$1" "$TMP/code"
}

# ---- AddressSanitizer --------------------------------------------------------
# In the functional tests it catches overflows and uses after free where they
# happen, crash or not. Leaks stay Valgrind's: it cannot run a sanitized
# binary. asan_start tries ASan in the background; asan_ready sets ASAN to its
# flags, or empty, with a warning once, when it does not work here.
ASAN_FLAGS="-fsanitize=address -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0:allocator_may_return_null=1
asan_start() {
    printf 'int main(void) { return 0; }\n' > "$TMP/probe.c"
    job asan sh -c "cc $ASAN_FLAGS '$TMP/probe.c' -o '$TMP/probe' && timeout 10 '$TMP/probe'"
}
asan_ready() {
    await asan
    ASAN=$ASAN_FLAGS
    [[ $(rc asan) -eq 0 ]] && return
    ASAN=""
    [[ -n ${ASAN_SAID:-} ]] && return
    ASAN_SAID=1
    step 🧯 AddressSanitizer
    warn; say "does not work here: memory errors are caught only when they crash"
    head -n 1 "$TMP/asan.log" | cut -c 1-100 | quote
    # built but stopped: older ASan versions fail on kernels with more ASLR entropy
    [[ -x $TMP/probe ]] && say "if the kernel is recent: sudo sysctl vm.mmap_rnd_bits=28"
}

# ---- Valgrind ----------------------------------------------------------------
# Without the debug symbols of the C library, it may not start, or accuse
# correct code. valgrind_start tries it in the background; valgrind_ready sets
# VALGRIND: 0 when it works, 127 when it is not there.
valgrind_start() { job valgrind valgrind --error-exitcode=1 true; }
valgrind_ready() { await valgrind; VALGRIND=$(rc valgrind); }

# ---- test runs ---------------------------------------------------------------
# died <status>: why a run under timeout ended badly
died() {
    if [[ $1 -eq 124 ]]; then echo "timed out"
    elif [[ $1 -gt 128 ]]; then echo "crashed: SIG$(kill -l $(($1 - 128)) 2> /dev/null)"
    else echo "exited with status $1"; fi
}

# big_static <binary>: static data of a GB or more may not load at all on a
# machine with less memory than the one that built it: say so
big_static() {
    local gb
    gb=$(size "$1" 2> /dev/null | awk 'NR == 2 && $2 + $3 >= 2^30 {printf "%.1f", ($2 + $3) / 2^30}')
    [[ -z $gb ]] || say "static data of $gb GB: if this machine cannot map it, the program dies before it runs"
}

# tests <title> <binary>: a test binary prints the sections that did not pass
# and exits 0, 1 (failure) or 2 (warnings). Anything else is reported here.
tests() {
    local rc
    # A group, not a subshell: the "Segmentation fault" notice when the binary is killed is the
    # shell's own, only a redirect of the shell itself hides it
    { timeout --foreground 600 "$2" 2>&1; } 2> /dev/null
    rc=$?
    [[ $rc -le 2 ]] && return $rc
    section "$1"
    say "$(died $rc)"
    [[ $rc -eq 124 ]] || big_static "$2"
    if [[ -n ${LENIENT:-} ]]; then echo "1 0 1" >> "$FAIRY_STATS"; return 2; fi
    echo "0 1 0" >> "$FAIRY_STATS"
    return 1
}

# memcheck <title> <binary> [args...]: runs it under Valgrind, where VG_LEAKS
# are the leak kinds that fail. The report is never printed, -v included: its
# issues go to $TMP/$JOB.vg for vg_summary, the report itself to valgrind.log.
memcheck() {
    local log=$TMP/vg.$BASHPID rc note="" mode=KO
    echo "$1" > "$TMP/$JOB.vgt"
    if [[ $VALGRIND -ne 0 ]]; then      # vg_summary says it once
        echo "0 0 1 vg" >> "$FAIRY_STATS"
        return 2
    fi
    : > "$TMP/$JOB.vg"
    # --fullpath-after= (empty): full source paths, to tell the project's code from the tester's
    { timeout --foreground 30 valgrind --leak-check=full --show-leak-kinds=all \
        --errors-for-leak-kinds="$VG_LEAKS" --error-exitcode=42 --track-origins=yes \
        --fullpath-after= --log-file="$log" "${@:2}" > /dev/null 2>&1; } 2> /dev/null   # a group: see tests()
    rc=$?
    if [[ $rc -ne 0 ]] && grep -q "very large text, data or bss" "$log"; then
        rc=2 mode="" note="Valgrind cannot load it (huge static data): leaks NOT checked"
    elif [[ $rc -eq 0 ]] && grep -qE "(still reachable|possibly lost): [1-9]" "$log"; then
        rc=2 mode=HELD
    elif [[ $rc -ne 0 && $rc -ne 42 ]]; then
        note=$(died $rc) rc=1
    elif [[ $rc -eq 42 ]]; then
        rc=1
    fi
    [[ $rc -eq 1 && -n ${LENIENT:-} ]] && rc=2 mode=WARN
    echo "$((rc != 1)) $((rc == 1)) $((rc == 2)) vg" >> "$FAIRY_STATS"
    [[ $rc -eq 0 ]] && return 0
    vg_clean < "$log" > "$TMP/$JOB.vgraw"
    [[ -n $mode ]] && vg_records "$1" "$mode" < "$TMP/$JOB.vgraw" > "$TMP/$JOB.vg"
    # a crash Valgrind located shows in the summary, where it happened
    [[ $note == crashed* ]] && grep -q $'\tcrashed (' "$TMP/$JOB.vg" && note=""
    if [[ -n $note ]]; then
        section "valgrind · $1"
        say "$note"
    fi
    return $rc
}

# vg_clean: a Valgrind report without its banner, pid prefixes and hints
vg_clean() {
    sed -E 's/^==[0-9]+== ?//' | awk '
        /^If you believe this happened/ {skip = 1} skip {skip = !/stack size used/; next}
        /^(Memcheck,|Copyright|Using Valgrind|Command:|Parent PID:)/ || /rerun with/ {next}
        /^$/ {if (!blank++ && shown) print; next} {blank = 0; shown = 1; print}'
}

# vg_records <title> <mode>: one tab-separated line per issue of a cleaned
# report: status, leak (1) or error (0), what, its first frame in the project's
# code, the caller there, a detail, bytes, blocks, run title, test (the tester
# function main called). KO keeps the failures, WARN makes them warnings (a
# lenient run), HELD keeps the memory held at exit.
vg_records() {
    local k fails=""
    for k in ${VG_LEAKS//,/ }; do
        case $k in
            all)       fails+="|definitely|indirectly|possibly|reachable" ;;
            definite)  fails+="|definitely" ;;
            indirect)  fails+="|indirectly" ;;
            possible)  fails+="|possibly" ;;
            reachable) fails+="|reachable" ;;
        esac
    done
    awk -v title="$1" -v mode="$2" -v fails="(${fails#|})" -v tdir="$TESTER_DIR" -v pdir="$PWD" -v tmp="$TMP" '
    # frame: "code" (the project, or its copy built with -g), "tester" or "lib";
    # sets fn, and at, the frame as shown
    function frame(line,    s, loc, file, i) {
        s = line; sub(/^ +(at|by) 0x[0-9A-Fa-f]+: /, "", s)
        fn = s; loc = ""
        # "fn (/path/f.c:12)" or "fn (in /path/lib.so)": a path may hold spaces and parentheses
        if ((i = index(s, " (/")) || (i = index(s, " (in /"))) { fn = substr(s, 1, i - 1); loc = substr(s, i + 2, length(s) - i - 2) }
        at = fn
        if (loc ~ /^in /) return index(substr(loc, 4), tmp "/") == 1 ? "code" : "lib"   # no debug info
        if (loc !~ /:[0-9]+$/) return "lib"
        file = loc; sub(/:[0-9]+$/, "", file)
        if (index(file, tdir "/") == 1) return "tester"
        if (index(file, pdir "/") == 1) loc = substr(loc, length(pdir) + 2)
        else if (index(file, tmp "/") == 1) { loc = substr(loc, length(tmp) + 2); sub(/^[^\/]+\//, "", loc) }
        else return "lib"
        at = fn " (" loc ")"
        return "code"
    }
    function reset() {
        kind = what = site = sitefn = caller = prev = test = detail = innersite = first = bytes = blocks = ""
        n = inner = 0
    }
    function flush(    fail, st) {
        if (kind != "" && n > 0) {
            fail = kind == "error" || what ~ fails
            st = mode == "HELD" ? (fail ? "" : "WARN") : (!fail ? "" : mode == "WARN" ? "WARN" : "KO")
            if (detail != "" && innersite != "")
                detail = detail (detail ~ /(alloc|free)'"'"'d$/ ? " by " : detail ~ / at$/ ? " " : ", in ") innersite
            if (what ~ /^Process terminating with default action of signal/) {
                what = "crashed (" (match(what, /\(SIG[A-Z]+\)/) ? substr(what, RSTART + 1, RLENGTH - 2) : "signal") ")"
                if (detail ~ /at address 0x0$/) detail = "on a NULL pointer"
            }
            if (st != "")
                printf "%s\t%d\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n", st, kind == "leak", what,
                    site != "" ? site : "=" first, caller, detail, bytes, blocks, title, test   # "=": not the project
        }
        reset()
    }
    BEGIN { reset() }
    /^[0-9,]+ (\([^)]*\) )?bytes in [0-9,]+ blocks are .* in loss record/ {
        flush(); kind = "leak"
        bytes = $1; gsub(/,/, "", bytes)
        match($0, /in [0-9,]+ blocks/); blocks = substr($0, RSTART + 3, RLENGTH - 10); gsub(/,/, "", blocks)
        what = $0; sub(/.* blocks are /, "", what); sub(/ in loss record.*/, "", what)
        next
    }
    /^ +(at|by) 0x/ {
        if (kind == "") next
        c = frame($0)
        if (inner) { if (c == "code" && innersite == "") innersite = at; next }
        n++
        if (first == "" && c != "lib" && fn !~ /^__wrap_/) first = at
        if (c == "code") {
            prev = ""
            if (site == "") { site = at; sitefn = fn }
            else if (caller == "" && fn != sitefn) caller = at
        } else if (c == "tester") {
            if (fn == "main") { if (test == "") test = prev }
            else if (fn !~ /^__wrap_/) prev = fn
        }
        next
    }
    /^ {1,2}[^ ]/ {                     # a detail: before the stack, or the start of a second one
        if (kind == "") next
        s = $0; sub(/^ +/, "", s); sub(/^Address 0x[0-9A-Fa-f]+ is /, "", s)
        if (s ~ /^not stack.d, malloc.d or \(recently\) free.d/) s = "the address is not allocated memory (NULL, garbage, or freed long ago)"
        if (n == 0) detail = s
        else if (!inner) { inner = 1; if (detail == "") detail = s }
        next
    }
    /^$/ { flush(); next }
    /^[^ ]/ { flush(); kind = "error"; what = $0 }
    END { flush() }'
}

# vg_summary <runs...>: one section for the Valgrind runs of a list. An issue
# found by several runs or tests shows once, where it starts in the project's
# code; the full reports go to valgrind.log. -v and the trace show every
# issue, and the clean runs in one line.
vg_summary() {
    local name total=0 files=() clean=""
    for name in "$@"; do
        [[ -f $TMP/$name.vgt ]] || continue
        total=$((total + 1))
        if [[ ! -s $TMP/$name.vg ]]; then
            clean+="${clean:+$'\034'}$(cat "$TMP/$name.vgt")"
            continue
        fi
        files+=("$TMP/$name.vg")
        { printf '═══ %s\n\n' "$(cat "$TMP/$name.vgt")"; cat "$TMP/$name.vgraw"; echo; } >> "$VG_LOG"
    done
    [[ $total -eq 0 ]] && return
    if [[ $VALGRIND -ne 0 ]]; then
        section "valgrind"
        if [[ $VALGRIND -eq 127 ]]; then
            say "valgrind not found: leaks NOT checked"
            say "to install it: $(install_hint valgrind)"
        else
            say "valgrind does not work here: leaks NOT checked"
            if grep -q "function redirection" "$TMP/valgrind.log"; then
                say "it needs the debug symbols of the C library: $(install_hint libc6-dbg)"
            else
                tail -n 3 "$TMP/valgrind.log" | cut -c 1-100 | quote
            fi
        fi
        SEP=3
        return
    fi
    if [[ ${#files[@]} -gt 0 || $VERBOSE -eq 1 ]]; then TO=term vg_report "$VERBOSE"; SEP=$((SEP | 1)); fi
    if [[ -n $TRACE ]]; then TO=trace vg_report 1; SEP=$((SEP | 2)); fi
}

# vg_report <verbose>: the section of vg_summary, from its total, files and clean
vg_report() {
    local report
    report=$(awk -F '\t' -v total="$total" -v logf="$TESTER/valgrind.log" -v clean="$clean" -v verbose="$1" \
        -v green="$GREEN" -v red="$RED" -v yellow="$YELLOW" -v dim="$DIM" -v reset="$RESET" '
    function add(list, item,    i, n, a) {         # a list without duplicates
        if (item == "") return list
        n = split(list, a, SUBSEP)
        for (i = 1; i <= n; i++) if (a[i] == item) return list
        return list == "" ? item : list SUBSEP item
    }
    function join(list, max,    i, n, a, s) {
        n = split(list, a, SUBSEP)
        for (i = 1; i <= n && i <= max; i++) s = s (i > 1 ? ", " : "") a[i]
        return n > max ? s ", …" : s
    }
    function commas(x,    s, r) {
        s = sprintf("%.0f", x)
        while (length(s) > 3) { r = "," substr(s, length(s) - 2) r; s = substr(s, 1, length(s) - 3) }
        return s r
    }
    function plural(x, word) { return commas(x) " " word (x == 1 ? "" : "s") }
    # runs: "leak_tests · BUFFER_SIZE=1", "leak_tests · BUFFER_SIZE=42" read
    # "leak_tests · BUFFER_SIZE=1, 42"
    function runs(list,    i, n, a, k, v, key, heads, vals) {
        n = split(list, a, SUBSEP)
        for (i = 1; i <= n; i++) {
            if (!match(a[i], / · [^ =]+=[^ ]+$/)) return join(list, 4)
            # cut with sub(), not offsets: " · " is 3 characters to gawk, 4 bytes to mawk
            k = substr(a[i], RSTART); sub(/^ · /, "", k)
            v = k; sub(/^[^=]*=/, "", v); sub(/=.*/, "", k)
            if (key != "" && k != key) return join(list, 4)
            key = k
            heads = add(heads, substr(a[i], 1, RSTART - 1))
            vals = add(vals, v)
        }
        return join(heads, 4) " · " key "=" join(vals, 6)
    }
    function rank(k) { return (st[k] == "KO" ? 0 : 2) + leak[k] }
    {
        k = $1 SUBSEP $2 SUBSEP $3 SUBSEP $4
        if (!(k in st)) { order[++ng] = k; st[k] = $1; leak[k] = $2; what[k] = $3; site[k] = $4; detail[k] = $6 }
        callers[k] = add(callers[k], $5); bytes[k] += $7; blocks[k] += $8
        rl[k] = add(rl[k], $9); tl[k] = add(tl[k], $10)
    }
    END {
        # A crash at the site of an invalid access ends that error: one entry
        for (i = 1; i <= ng; i++) {
            k = order[i]
            if (what[k] !~ /^crashed \(/) continue
            for (j = 1; j <= ng; j++) {
                a = order[j]
                if (a != k && !leak[a] && st[a] == st[k] && site[a] == site[k] && what[a] !~ /^crashed \(|, then crashed/) {
                    what[a] = what[a] ", then " what[k]; gone[k] = 1; break
                }
            }
        }
        for (i = 1; i <= ng; i++) if (!gone[order[i]]) order[++n2] = order[i]
        ng = n2
        for (i = 2; i <= ng; i++)       # errors first, then leaks, the biggest first; failures before warnings
            for (j = i; j > 1; j--) {
                a = order[j - 1]; b = order[j]
                if (rank(a) < rank(b) || (rank(a) == rank(b) && bytes[a] >= bytes[b])) break
                order[j - 1] = b; order[j] = a
            }
        for (i = 1; i <= ng; i++) if (st[order[i]] == "KO") nko++; else nw++
        nbad = total - (clean == "" ? 0 : split(clean, cl, SUBSEP))
        s = nko ? plural(nko, "issue") : ""
        if (nw) s = s (s != "" ? ", " : "") plural(nw, "warning")
        if (ng) print "valgrind · " s " in " nbad " of " plural(total, "run")
        else print "valgrind · no issue in " plural(total, "run")
        if (verbose && clean != "") printf "%s[OK]%s nothing found in %s\n", green, reset, runs(clean)
        max = verbose ? ng : 5
        for (i = 1; i <= ng && i <= max; i++) {
            k = order[i]
            printf "%s[%s]%s %s", st[k] == "KO" ? red : yellow, st[k], reset, what[k]
            if (leak[k]) {
                printf ": %s in %s", plural(bytes[k], "byte"), plural(blocks[k], "block")
                if (st[k] == "WARN" && what[k] !~ /definitely|indirectly/) printf " (held at exit: not a leak for Valgrind, worth freeing)"
                if (site[k] ~ /^=/) printf "\n     ↳ allocated by the tester (%s), for the project to free\n", substr(site[k], 2)
                else printf "\n     ↳ allocated at %s\n", site[k]
            } else if (site[k] ~ /^=/)
                printf "\n     ↳ seen in the tester (%s), on memory your code handled\n", substr(site[k], 2)
            else
                printf "\n     ↳ at %s\n", site[k]
            if (callers[k] != "") printf "       called from %s\n", join(callers[k], 3)
            if (detail[k] != "") printf "       %s\n", detail[k]
            printf "       in %s\n", runs(rl[k])
            if (tl[k] != "") printf "       tests: %s\n", join(tl[k], 4)
        }
        if (ng > max) printf "     … %d more in the full reports (or with -v)\n", ng - max
        if (ng) printf "     %sfull reports: %s%s\n", dim, logf, reset
    }' "${files[@]:-/dev/null}" 2> /dev/null)
    if [[ $report != valgrind* ]]; then     # never hide a failure behind a broken summary
        section valgrind; say "issues found, see $TESTER/valgrind.log"; return
    fi
    section "${report%%$'\n'*}"
    [[ $report != *$'\n'* ]] || out '%s\n' "${report#*$'\n'}"
}

# lenient <cmd...>: runs tests or memcheck where a failure only warns
# (outside the subject, or debatable)
lenient() { LENIENT=1 "$@"; }

# queue <list> <name> <cmd...>: starts a run in the background, in a named
# list. run_queue <list> waits for the list, closes the step with the worst
# status and prints the reports in order, -v's view of them to the trace.
queue() { local list=$1; shift; eval "Q_$list+=(\"\$1\")"; job "$@"; }
run_queue() {
    local -n runs=Q_$1
    local name worst=0 code
    [[ -n $FAIL_FAST ]] && for name in "${runs[@]}"; do       # -x: the first run
        await "$name"                                          # that fails ends it
        [[ $(rc "$name") -eq 1 ]] || continue
        fail; for code in "${runs[@]}"; do show "$TMP/$code.log"; [[ $code == "$name" ]] && exit 1; done
    done
    await "${runs[@]}"
    for name in "${runs[@]}"; do
        code=$(rc "$name")
        if [[ $code -eq 2 ]]; then [[ $worst -eq 0 ]] && worst=2; elif [[ $code -ne 0 ]]; then worst=1; fi
    done
    case $worst in 0) ok ;; 2) warn ;; *) fail ;; esac
    for name in "${runs[@]}"; do show "$TMP/$name.log"; done
    vg_summary "${runs[@]}"
}

# show <log>: a test run's output, in the view of the terminal and in that of
# the trace. The test binaries print every test, and tag the lines -v shows
# alone with \x01, those it does not show with \x02.
show() {
    local s
    s=$(view "$VERBOSE" < "$1")
    if [[ -n $s ]]; then TO=term out '%s\n' "$s"; SEP=$((SEP | 1)); fi
    [[ -n $TRACE ]] || return 0
    s=$(view 1 < "$1")
    if [[ -n $s ]]; then TO=trace out '%s\n' "$s"; SEP=$((SEP | 2)); fi
}
view() { if [[ $1 -eq 1 ]]; then sed '/^\x02/d; s/^\x01//'; else sed '/^\x01/d; s/^\x02//' | fold_same; fi; }

# fold_same: the terminal's view without the tests whose first reason (their
# ↳ or ⚠ line) repeats an earlier test's: that one says how many more there
# are, and names three. A section left empty goes too; -v and the trace keep
# every test.
fold_same() {
    awk -v dim="$DIM" -v reset="$RESET" '
    function plain(s) { gsub(/\033\[[0-9;]*m/, "", s); return s }
    function same(k,   n, j, names, s) {
        n = split(substr(list[k], 2), names, SUBSEP)
        s = sprintf("     %s… the same in %d more test%s%s%s\n", dim, more[k], more[k] > 1 ? "s" : "",
            more[k] > n ? " (-v shows each), such as:" : ":", reset)
        for (j = 1; j <= n; j++) s = s sprintf("       %s%s%s\n", dim, names[j], reset)
        return s
    }
    function flush() { if (filled) printf "%s%s", head, body; head = body = ""; filled = 0 }
    {
        line[NR] = $0; p = plain($0)
        if (p ~ /^── /) { sec = p; sub(/^── /, "", sec); if (index(sec, " ──")) sec = substr(sec, 1, index(sec, " ──") - 1) }
        if (p ~ /^\[(OK|KO|WARN)\] /) { b = NR; name[b] = p; sub(/^[^ ]* /, "", name[b]); tag[b] = substr(p, 2, 2); in_sec[b] = sec }
        else if (b && p ~ /^     /) { if (!(b in why) && p ~ /^     (↳|⚠) /) why[b] = tag[b] SUBSEP p }
        else b = 0
        blk[NR] = b
    }
    END {
        for (i = 1; i <= NR; i++) {
            if (!(i in why)) continue
            k = why[i]
            if (!(k in first)) { first[k] = i; continue }
            hide[i] = 1; more[k]++
            n = name[i] (in_sec[i] != in_sec[first[k]] ? " (in " in_sec[i] ")" : "")
            if (shown[k] < 3 && !index(list[k] SUBSEP, SUBSEP n SUBSEP)) { list[k] = list[k] SUBSEP n; shown[k]++ }
        }
        for (i = 1; i <= NR; i++) {
            p = plain(line[i])
            if (p == "" && i < NR && plain(line[i + 1]) ~ /^── /) { flush(); head = line[i] "\n"; inhead = 1; continue }
            if (p ~ /^── /) { if (!inhead) flush(); head = head line[i] "\n"; inhead = 0; continue }
            inhead = 0; b = blk[i]
            if (b in hide) continue
            body = body line[i] "\n"; if (p != "") filled = 1
            if ((b in why) && first[why[b]] == b && more[why[b]] && (i == NR || blk[i + 1] != b)) body = body same(why[b])
        }
        flush()
    }'
}

# ═══════════════════════════════ end of core ══════════════════════════════════


# ---- make: identical in libft-fairy, printf-fairy and codexion-fairy ---------
# rule <regex>: the Makefile has a rule for a target that matches
rule() { grep -qE "^([^#:=]+[[:space:]])?($1)([[:space:]][^#:=]*)?[[:space:]]*:([^=]|$)" Makefile; }

# makefile_issues: what the subjects ask of the Makefile, read in it and in
# what make really runs (CMDS, from make -nB, variables expanded), added to
# issues; sets COMPILES, the compile commands
makefile_issues() {
    local r flag
    rule '\$[({]NAME[)}]|'"${NAME//./\\.}" || issues+=("no \$(NAME) rule")
    for r in all clean fclean re; do rule "$r" || issues+=("no '$r' rule"); done
    # $(wildcard) and $(shell) count only when they list .c files: a progress
    # bar may well use them
    grep -vE '^\s*#' Makefile | grep -qE '\$\((wildcard|shell)\b.*\.c\b|^[^#[:space:]][^#]*=[^#]*\*\.c' \
        && issues+=("sources listed with a wildcard: name each file")
    # a compile: -c, or cc (gcc, clang) given the .c files, all in one go
    COMPILES=$(grep -E '(^|\s)-c(\s|$)|(^|[;&|/[:space:]])(cc|gcc|clang)\s.*\.c(\s|$)' <<< "$CMDS")
    if [[ -z $COMPILES ]]; then
        issues+=("make -n shows no compilation")
    else
        grep -vqE '(^|[;&|/[:space:]])cc\s' <<< "$COMPILES" && issues+=("sources not compiled with cc")
        for flag in -Wall -Wextra -Werror; do
            grep -vq -- "$flag" <<< "$COMPILES" && issues+=("sources compiled without $flag")
        done
    fi
    grep -qE '(^|[;&|/[:space:]])libtool\s' <<< "$CMDS" && issues+=("libtool is forbidden")
    [[ $NAME != *.a ]] || grep -qE '(^|[;&|/[:space:]])ar\s' <<< "$CMDS" || issues+=("$NAME not created with ar")
}

# build <label> [goal]: a build from scratch (in parallel; sequential if that
# fails, as some valid Makefiles do not support -j), then the same goal
# again, which must not relink
build() {
    local stamp
    step 📦 "$1"
    make fclean > /dev/null 2>&1
    if ! { make -j"$JOBS" ${2:-} > /dev/null 2>&1 && [[ -f $NAME ]]; } \
        && ! { make fclean > /dev/null 2>&1; make ${2:-} > "$TMP/make.log" 2>&1 && [[ -f $NAME ]]; }; then
        fail; tail -n 15 "$TMP/make.log" | quote
        [[ -f $NAME ]] || say "'make${2:+ $2}' did not create $NAME at the root"
        exit 1
    fi
    stamp=$(stat -c %y "$NAME")
    make ${2:-} > /dev/null 2>&1
    if [[ $(stat -c %y "$NAME") == "$stamp" ]]; then ok; else fail; say "relinks: a second 'make${2:+ $2}' rebuilds $NAME"; fi
}

# leftovers: the objects and libraries a build leaves in the project, one per
# line; few: the first four, and how many there are
leftovers() {
    find . \( -path ./.git -o -path "./$TESTER" \) -prune -o -type f \( -name '*.o' -o -name '*.a' \) -print \
        | sed 's|^\./||' | sort
}
few() { awk 'NR <= 4 {printf "%s%s", sep, $0; sep = " "} END {if (NR > 4) printf " ... (%d in all)", NR}'; }

# rules_job: build, make clean, make re, make fclean, in a copy of the project,
# so that it runs beside the other steps. make re rebuilds everything, which
# fclean then has to remove. Between them, the headers are touched: do objects
# depend on them? One line per problem: "fail: ...", "warn: ..." or "note: ...".
rules_job() {
    local dir=$TMP/rules left before
    mkdir "$dir" && tar --exclude=.git --exclude="$TESTER" -cf - . | tar -xf - -C "$dir" && cd "$dir" || return 1
    make fclean > /dev/null 2>&1
    make -j"$JOBS" > /dev/null 2>&1 || make > /dev/null 2>&1
    make clean > /dev/null 2>&1 || echo "fail: make clean fails"
    left=$(leftovers | grep '\.o$' | few)
    [[ -z $left ]] || echo "fail: make clean leaves objects: $left"
    [[ -f $NAME ]] || echo "warn: make clean removes $NAME: only the objects should go"
    before=$(stat -c %y "$NAME" 2> /dev/null)
    if ! make re > /dev/null 2>&1; then echo "fail: make re fails"
    elif [[ ! -f $NAME || $(stat -c %y "$NAME") == "$before" ]]; then echo "fail: make re does not rebuild $NAME"
    elif [[ -n $(find . -name '*.h' -print -exec touch {} +) ]]; then
        before=$(stat -c %y "$NAME")
        make -j"$JOBS" > /dev/null 2>&1 || make > /dev/null 2>&1
        [[ $(stat -c %y "$NAME" 2> /dev/null) != "$before" ]] \
            || echo "note: a header changed, make rebuilds nothing: no object depends on it (not in the subject)"
    fi
    make fclean > /dev/null 2>&1 || echo "fail: make fclean fails"
    left=$(leftovers | few)
    [[ -z $left ]] || echo "fail: make fclean leaves: $left"
}

# check_clean_rules [label]: the verdict of rules_job, started with `job rules rules_job`
check_clean_rules() {
    local issues=() notes=() infos=() line
    step 🧼 "${1:-Clean rules}"
    await rules
    [[ $(rc rules) -eq 0 ]] || notes+=("could not copy the project to try the rules")
    while IFS= read -r line; do
        case $line in
            fail:*) issues+=("${line#fail: }") ;;
            warn:*) notes+=("${line#warn: }") ;;
            note:*) infos+=("${line#note: }") ;;    # said, without a warning: most projects have it
        esac
    done < "$TMP/rules.log"
    if [[ ${#issues[@]} -gt 0 ]]; then verdict "${issues[@]}"
    elif [[ ${#notes[@]} -gt 0 ]]; then warn
    else ok; fi
    for line in "${notes[@]}" "${infos[@]}"; do say "$line"; done
}
# ---- end of make -------------------------------------------------------------


VG_LEAKS=definite,indirect      # memory still held at exit only warns
export FAIRY_THREADS_LOG=$TESTER/threads.log    # the full Helgrind, DRD and ThreadSanitizer reports
rm -f "$FAIRY_THREADS_LOG"
export TSAN_OPTIONS=halt_on_error=0:report_signal_unsafe=0:second_deadlock_stack=1
ROOT=$PWD

# ---- the subject -------------------------------------------------------------
# Codexion: a Makefile at the root, the sources anywhere. Philosophers: philo/
# and philo_bonus/, a program each. PARTS: "dir:program:prefix", the prefix of
# the bonus's step labels.
if [[ -d philo || -d philo_bonus ]]; then
    SUBJECT=philo PARTS="philo:philo:"
    [[ -d philo_bonus ]] && PARTS+=" philo_bonus:philo_bonus:Bonus"
else
    SUBJECT=codexion PARTS=".:codexion:"
fi
clean_project() {
    local p
    for p in $PARTS; do (cd "${p%%:*}" 2> /dev/null && make fclean > /dev/null 2>&1); done
}

# FAIRY_ONLY="burnout threads": the static checks, then these runs only, for a
# quick look at one, and for the self-test
TIMED="burnout liveness arbitration ladder drift cpu"
RUNS="static arguments $TIMED faults threads"
export FAIRY_ONLY=${FAIRY_ONLY:-}
# wanted <runs...>: is one of them to run?
wanted() {
    local r
    [[ -z $FAIRY_ONLY ]] && return
    for r in "$@"; do [[ " $FAIRY_ONLY " == *" $r "* ]] && return; done
    return 1
}
for only in $FAIRY_ONLY; do
    [[ " $RUNS " == *" $only "* ]] && continue
    echo "$0: FAIRY_ONLY: no '$only' among: $RUNS" >&2
    ABORT="Unknown run"; exit 2
done

# with_env <VAR=value...> <cmd...>: cmd with those variables, in its own job
with_env() { while [[ $1 == *=* ]]; do export "$1"; shift; done; "$@"; }

# label <step>: the step's label in the current part ("Bonus build")
label() { if [[ -n $pfx ]]; then echo "$pfx ${1,}"; else echo "$1"; fi; }

# part_sources <dir> [.c|.h]: the graded sources of a part, from the root
part_sources() {
    if [[ $1 == . ]]; then sources; else sources | grep "^$1/"; fi | grep -E "\\${2:-.[ch]}\$"
}

# includes <dir>: -I for every directory of the part that holds a header
includes() { part_sources "$1" .h | xargs -r -n 1 dirname | sort -u | sed 's|^|-I|'; }

# ThreadSanitizer, as asan_start and asan_ready: tsan_ready sets TSAN to its
# flags, or empty, with a warning, when it does not work here. Where the kernel
# randomizes addresses a lot, it dies at start, but not every time: setarch -R
# turns that off (FAIRY_NOASLR, for tool_tests.c), and it must start ten times.
tsan_start() {
    export FAIRY_NOASLR
    FAIRY_NOASLR=$(uname -m)
    setarch "$FAIRY_NOASLR" -R true 2> /dev/null || FAIRY_NOASLR=""
    job tsan tsan_probe
}
tsan_probe() {
    local i
    cc -fsanitize=thread "$TMP/probe.c" -o "$TMP/tprobe" || return 1
    for i in {1..10}; do timeout 10 ${FAIRY_NOASLR:+setarch "$FAIRY_NOASLR" -R} "$TMP/tprobe" || return 1; done
}
tsan_ready() {
    await tsan
    TSAN=-fsanitize=thread
    [[ $(rc tsan) -eq 0 ]] && return
    TSAN=""
    step 🧯 ThreadSanitizer
    warn; say "does not work here: data races are left to Helgrind and DRD"
    head -n 1 "$TMP/tsan.log" | cut -c 1-100 | quote
    [[ -x $TMP/tprobe ]] && say "if the kernel is recent: sudo sysctl vm.mmap_rnd_bits=28"
}

# ---- static checks of a part -------------------------------------------------
# allowed <program>: the external functions of its subject
allowed() {
    case $1 in
        codexion) echo "pthread_create pthread_join pthread_mutex_init pthread_mutex_lock pthread_mutex_unlock
            pthread_mutex_destroy pthread_cond_init pthread_cond_wait pthread_cond_timedwait pthread_cond_signal
            pthread_cond_broadcast pthread_cond_destroy gettimeofday clock_gettime usleep write malloc free
            printf fprintf strcmp strlen atoi memset stderr stdout" ;;
        philo) echo "memset printf malloc free write usleep gettimeofday pthread_create pthread_detach
            pthread_join pthread_mutex_init pthread_mutex_destroy pthread_mutex_lock pthread_mutex_unlock" ;;
        philo_bonus) echo "memset printf malloc free write fork kill exit pthread_create pthread_detach
            pthread_join usleep gettimeofday waitpid sem_open sem_close sem_post sem_wait sem_unlink" ;;
    esac
}

# check_part <dir> <program>: the Makefile, the build, the symbols
check_part() {
    local dir=$1 tag=${2:0:2} src objs="" o issues=() globals statics sym
    NAME=$2
    cd "$dir" || exit 1
    step 🔧 "$(label Makefile)"
    issues=()
    CMDS=$(make -nB 2> /dev/null)
    makefile_issues
    [[ $NAME == codexion && -n $COMPILES ]] && grep -vq -- '-pthread' <<< "$COMPILES" \
        && issues+=("sources compiled without -pthread: the subject asks for -Wall -Wextra -Werror -pthread")
    verdict "${issues[@]}"
    build "$(label Build)"
    rm -rf "$TMP/rules"
    job rules rules_job
    check_clean_rules "$(label "Clean rules")"
    cd "$ROOT" || exit 1

    # Each source compiled again without builtins: printf stays printf
    step 🔍 "$(label "External functions")"
    issues=()
    mkdir -p "$TMP/obj_$tag"
    for src in $(part_sources "$dir" .c); do
        o=$TMP/obj_$tag/$(tr / _ <<< "${src%.c}").o
        cc -c -fno-builtin -w -pthread $(includes "$dir") "$src" -o "$o" 2>> "$TMP/obj_$tag.err" \
            && objs+=" $o" || issues+=("$src does not compile on its own")
    done
    for sym in $(nm -u $objs 2> /dev/null | awk '{print $2}' | sort -u); do
        nm --defined-only $objs | awk '{print $3}' | grep -qx -- "$sym" && continue
        [[ " $(allowed "$NAME" | xargs) " == *" $sym "* ]] || emitted "$sym" || issues+=("forbidden: $sym")
    done
    verdict "${issues[@]}"

    # As in gnl-fairy: uppercase data symbols are globals, forbidden; a static
    # outside any function is one for most evaluators: a warning
    step 🌍 "$(label "Global variables")"
    globals=$(nm $objs 2> /dev/null | awk '$2 ~ /^[BCDGRS]$/ {print $3}' | grep -vx 'stderr\|stdout' | xargs)
    statics=$(nm $objs 2> /dev/null | awk '$2 ~ /^[bdgs]$/ && $3 !~ /\./ {print $3}' | xargs)
    if [[ -n $globals ]]; then
        fail; say "global variables are forbidden: $globals"
    elif [[ -n $statics ]]; then
        warn; say "static variables declared outside any function: $statics"
    else
        ok
    fi

    # Codexion asks for a priority queue of its own: a name tells it, in the code
    # or of a file (comments do not count), or the evaluator does
    [[ $NAME == codexion ]] || return 0
    step 🧮 "Priority queue"
    if { part_sources "$dir"; part_sources "$dir" | xargs -r cat \
        | { perl -0777 -pe 's{/\*.*?\*/}{ }gs; s{//[^\n]*}{}g' 2> /dev/null || cat; }; } \
        | grep -iE 'heap|sift|priority|percolate|bubble_?(up|down)|pqueue' > /dev/null; then
        ok
    else
        warn; say "no heap, sift or priority in the sources: the subject asks for a priority queue, show it to your evaluator"
    fi
}

# readme_sections: the two sections Codexion adds to the README
readme_sections() {
    local readme=README.md top s missing=()
    [[ -f $readme ]] || { top=$(git rev-parse --show-toplevel 2> /dev/null) && readme=$top/README.md; }
    [[ -f $readme ]] || return 0
    step 📑 "README sections"
    for s in "Blocking cases" "Thread synchroni[sz]ation"; do
        grep -qiE "^\s*(#+|[*_]{1,2}|<h[1-6][^>]*>).*$s" "$readme" || missing+=("${s/\[sz\]/z}")
    done
    if [[ ${#missing[@]} -eq 0 ]]; then ok; else
        warn; for s in "${missing[@]}"; do say "no \"$s\" section: the subject asks for one"; done
    fi
}

# ---- the run -----------------------------------------------------------------
banner CODEXION-FAIRY subject "$SUBJECT"
require cc make nm timeout
norm_start
asan_start
tsan_start
valgrind_start

step 🔖 Subject
case $SUBJECT:$PARTS in
    codexion:*) note Codexion ;;
    *bonus*) note "Philosophers, bonus" ;;
    *) note Philosophers ;;
esac
[[ -z $FAIRY_ONLY ]] || { step 🎯 Only; note "$FAIRY_ONLY"; }

step 📂 Files
issues=()
if [[ $SUBJECT == codexion ]]; then
    [[ -f Makefile ]] || issues+=("no Makefile at the root")
    [[ -n $(part_sources . .c) ]] || issues+=("no .c file")
else
    for p in $PARTS; do
        [[ -f ${p%%:*}/Makefile ]] || issues+=("no Makefile in ${p%%:*}/")
        [[ -n $(part_sources "${p%%:*}" .c) ]] || issues+=("no .c file in ${p%%:*}/")
    done
    for f in $(sources); do [[ $f == philo/* || $f == philo_bonus/* ]] || issues+=("outside philo/ and philo_bonus/: $f"); done
fi
if [[ ${#issues[@]} -gt 0 ]]; then verdict "${issues[@]}"; exit 1; fi
report_untracked Makefile README.md '*.c' '*.h' '*/Makefile' || ok

check_readme english
[[ $SUBJECT == codexion ]] && readme_sections
check_norm

for p in $PARTS; do
    IFS=: read -r dir name pfx <<< "$p"
    check_part "$dir" "$name"
done
pfx=""

# The machine's timing, once it is quiet: how late it wakes a sleeping thread,
# with 16 threads, then 200 (the evaluation's limit). And whether something
# else keeps its CPU busy meanwhile, as socrates checks.
# cpu_busy: the share of the CPU in use, in %, over the next 0.3 s
cpu_busy() {
    local a b
    a=$(head -n 1 /proc/stat 2> /dev/null); sleep 0.3; b=$(head -n 1 /proc/stat 2> /dev/null)
    awk -v a="$a" -v b="$b" 'BEGIN {
        n = split(a, x); split(b, y); for (i = 2; i <= n; i++) { t += y[i] - x[i]; if (i == 5 || i == 6) idle += y[i] - x[i] }
        printf "%d", (t > 0 ? 100 * (t - idle) / t : 0) }'
}
timing() {
    step ⏳ Timing
    BUSY=$(cpu_busy)
    cc -O2 -pthread "$TESTER/calib.c" -o "$TMP/calib" 2> /dev/null && read -r P99 PMAX < <("$TMP/calib") \
        && read -r H99 HMAX < <("$TMP/calib" 200)
    export FAIRY_SLACK FAIRY_SLACK_HEAVY
    FAIRY_SLACK=$(awk -v p="${P99:-1}" 'BEGIN {s = p * 3; if (s < 2) s = 2; printf "%.1f", s}')
    FAIRY_SLACK_HEAVY=$(awk -v p="${H99:-1}" 'BEGIN {s = p * 3; if (s < 2) s = 2; printf "%.1f", s}')
    if awk -v s="$FAIRY_SLACK" -v h="$FAIRY_SLACK_HEAVY" -v b="$BUSY" 'BEGIN {exit !(s > 4 || h > 4 || b > 50)}'; then
        warn
        [[ $BUSY -gt 50 ]] && say "something else keeps ${BUSY}% of the CPU busy: close it for results you can trust"
        say "a sleeping thread wakes up to ${P99} ms late here, ${H99} ms among 200 (99th percentile): a busy machine"
        say "the timing checks allow $FAIRY_SLACK ms over the subject's 10 ($FAIRY_SLACK_HEAVY ms with 50 threads or more), and tight scenarios only warn"
    else
        note "±$FAIRY_SLACK ms"
    fi
    [[ -z $TRACE ]] || TO=trace out '   ↳ wake-up delay (99th percentile, worst): %s ms, %s ms; among 200 threads: %s ms, %s ms; tolerance %s ms, %s ms with 50 threads or more; CPU busy beforehand: %s%%\n' \
        "${P99:-?}" "${PMAX:-?}" "${H99:-?}" "${HMAX:-?}" "$FAIRY_SLACK" "$FAIRY_SLACK_HEAVY" "$BUSY"
}
if wanted $TIMED; then timing; fi

# The tester's binaries, and the project's sources built again for the tools:
# -g for Valgrind, ThreadSanitizer, AddressSanitizer, all with full paths so
# that their reports point to the project's files
asan_ready
tsan_ready
valgrind_ready
step 🔨 "Test build"
issues=()
for t in args_tests sim_tests tool_tests fault_tests; do
    job "b_$t" cc -g -Wall -Wextra -Wno-missing-field-initializers -Wno-format-truncation -I"$TESTER" \
        "$TESTER/$t.c" "$TESTER/utils.c" "$TESTER/log.c" -o "$TMP/$t"
done
for p in $PARTS; do
    IFS=: read -r dir name pfx <<< "$p"
    mapfile -t srcs < <(part_sources "$dir" .c)
    for kind in g tsan asan fault; do
        case $kind in
            g) flags=() ;; tsan) flags=($TSAN) ;; asan) flags=($ASAN) ;;
            fault) flags=("$TESTER/fault.c" -Wl,--wrap=malloc,--wrap=pthread_create,--wrap=fork,--wrap=pthread_mutex_unlock,--wrap=sem_post) ;;
        esac
        [[ $kind != g && ${#flags[@]} -eq 0 ]] && continue
        [[ $kind == tsan && $name == philo_bonus ]] && continue
        job "b_${name}_$kind" cc -g -pthread "${flags[@]}" $(includes "$dir") "${srcs[@]/#/"$ROOT/"}" -o "$TMP/${name}_$kind"
    done
done
for t in args_tests sim_tests tool_tests fault_tests; do
    await "b_$t"
    [[ $(rc "b_$t") -eq 0 ]] || { issues+=("$t does not build"); head -n 6 "$TMP/b_$t.log" > "$TMP/build.err"; }
done
notes=()
for p in $PARTS; do
    IFS=: read -r dir name pfx <<< "$p"
    for kind in g tsan asan fault; do
        [[ -n ${PIDS[b_${name}_$kind]:-} ]] || continue
        await "b_${name}_$kind"
        [[ $(rc "b_${name}_$kind") -eq 0 ]] || notes+=("$name does not build as is with $kind: its runs under that tool are skipped")
    done
done
if [[ ${#issues[@]} -gt 0 ]]; then verdict "${issues[@]}"; quote < "$TMP/build.err"; exit 1
elif [[ ${#notes[@]} -gt 0 ]]; then warn; for n in "${notes[@]}"; do say "$n"; done
else ok; fi
pfx=""

# The timed runs first, one part at a time, nothing else running beside them:
# then the tools, which slow everything down, all at once
for p in $PARTS; do
    wanted arguments $TIMED || break
    IFS=: read -r dir name pfx <<< "$p"
    step 🧪 "$(label Tests)"
    prog=$ROOT/$dir/$name
    if wanted arguments; then
        queue "t_$name" "args_$name" with_env FAIRY_SUBJECT=$name FAIRY_PROG="$prog" tests "arguments" "$TMP/args_tests"
        await "args_$name"
        [[ -n $FAIL_FAST && $(rc "args_$name") -eq 1 ]] && { run_queue "t_$name"; continue; }  # -x
    fi
    if wanted $TIMED; then
        queue "t_$name" "sim_$name" with_env FAIRY_SUBJECT=$name FAIRY_PROG="$prog" tests "simulation" "$TMP/sim_tests"
    fi
    run_queue "t_$name"
done

# Each malloc, pthread_create and fork failing in turn (fault.c): no crash,
# no hang, no process left behind
for p in $PARTS; do
    IFS=: read -r dir name pfx <<< "$p"
    wanted faults && [[ -x $TMP/${name}_fault ]] || continue
    step 💥 "$(label Faults)"
    queue "f_$name" "fault_$name" with_env FAIRY_SUBJECT=$name FAIRY_PROG="$TMP/${name}_fault" tests faults "$TMP/fault_tests"
    run_queue "f_$name"
done

# All at once, except for the bonus: its named semaphores are the same for
# every run, two at a time would share their forks
cores=$JOBS
for p in $PARTS; do
    wanted threads || break
    IFS=: read -r dir name pfx <<< "$p"
    step 🧵 "$(label "Thread checks")"
    [[ $name == philo_bonus ]] && JOBS=1
    env="FAIRY_SUBJECT=$name"
    bin=$TMP/${name}_g
    if [[ -x $TMP/${name}_tsan ]]; then
        queue "th_$name" "tsan_$name" with_env $env FAIRY_TOOL=tsan FAIRY_PROG="$TMP/${name}_tsan" tests ThreadSanitizer "$TMP/tool_tests"
    fi
    if [[ -x $bin && $name != philo_bonus && $VALGRIND -eq 0 ]]; then
        queue "th_$name" "hg_$name" with_env $env FAIRY_TOOL=helgrind FAIRY_PROG="$bin" tests Helgrind "$TMP/tool_tests"
        queue "th_$name" "drd_$name" with_env $env FAIRY_TOOL=drd FAIRY_PROG="$bin" tests DRD "$TMP/tool_tests"
    fi
    if [[ -x $TMP/${name}_asan ]]; then
        queue "th_$name" "asan_$name" with_env $env FAIRY_TOOL=asan FAIRY_PROG="$TMP/${name}_asan" tests AddressSanitizer "$TMP/tool_tests"
    fi
    # Leaks: a run to its count, ones ending in a burnout. In the bonus, of
    # the main process: a philosopher dies from its own monitor thread,
    # whose stack Valgrind always finds "possibly lost" (memory errors in the
    # philosophers are AddressSanitizer's, above)
    if [[ -x $bin ]]; then
        case $name in
            codexion) runs=("4 2000 50 50 50 2 10 edf" "1 300 50 50 50 2 0 fifo" "4 260 200 50 50 3 0 edf") ;;
            *) runs=("4 2000 60 60 2" "1 300 60 60" "4 260 200 60 3") ;;
        esac
        vgopts=""
        [[ $name == philo_bonus ]] && vgopts=--child-silent-after-fork=yes
        for i in "${!runs[@]}"; do
            queue "th_$name" "vg_${name}_$i" with_env VALGRIND_OPTS=$vgopts memcheck "leaks · ${runs[$i]}" "$bin" ${runs[$i]}
        done
    fi
    run_queue "th_$name"
    [[ $VALGRIND -eq 0 || $name == philo_bonus ]] \
        || say "Helgrind and DRD, its tools for threads, did not run either"
    JOBS=$cores
done
pfx=""

exit $FAILED
