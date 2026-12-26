#!/bin/bash
# selftest.sh [case...]: the tester tests itself. It must pass the reference
# projects, Codexion in project/ and Philosophers in philo/, with no warning
# but those that depend on the machine (too few cores, too busy), and catch
# each copy of them that a patch of bugs/ breaks. All are solutions to the
# subjects, hence in a private repository: fairy-selftest, cloned beside this
# one, or the folder SELFTEST_FIXTURES names. The header of a patch says:
#   project: philo   it breaks philo/ (project/ otherwise)
#   only: <runs>     the runs that show the bug, the only ones done (FAIRY_ONLY)
#   flags: <flags>   what run.sh is given (-x)
#   env: <NAME=...>  what is in its environment
#   git: no          the project is not a git repository
#   exit: 0          the bug only warns
#   expect: <line>   a line the output must have
#   never: <line>    a line it must not have
# SELFTEST_PART=2/3 runs one case in three, from the second: the CI shares them
# out so. With SELFTEST_LOGS set to a folder, the trace of each run is kept
# there. The scenarios where nobody may burn out run once (FAIRY_REPEAT=1). The
# projects are in a folder whose name has a space: paths must come through whole.

set -u

SELF=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(dirname "$SELF")
TESTER=$(basename "$REPO")
FIXTURES=${SELFTEST_FIXTURES:-$(dirname "$REPO")/fairy-selftest/${TESTER%-fairy}}
[[ -d $FIXTURES/project && -d $FIXTURES/philo && -d $FIXTURES/bugs ]] || {
    echo "$0: no project, philo or bugs in $FIXTURES: they are solutions, hence in a private repository" >&2
    exit 2
}
WORK=$(mktemp -d "/tmp/$TESTER selftest.XXXXXX") || exit 1
trap 'rm -rf "$WORK"' EXIT
[[ -z ${SELFTEST_LOGS:-} ]] || mkdir -p "$SELFTEST_LOGS" || exit 1
export FAIRY_REPEAT=${FAIRY_REPEAT:-1}
PART=${SELFTEST_PART:-1/1}
[[ $PART =~ ^([1-9])/([1-9])$ && ${PART%/*} -le ${PART#*/} ]] || { echo "$0: SELFTEST_PART=$PART: 1/3, 2/3 or 3/3 expected, for three parts" >&2; exit 2; }

# check <case> [patch]: runs the tester, as cloned, on a git repository of the
# reference project, the patch applied; says whether it did what was expected
check() {
    local name=$1 patch=${2:-} dir=$WORK/$1 want=0 only="" flags="" env="" git="" rc line issues=() project=project
    [[ $name == reference-philo ]] && project=philo
    [[ -n $patch ]] && grep -q '^project: philo$' "$patch" && project=philo
    mkdir "$dir" && cp -R "$FIXTURES/$project/." "$dir" || return 1
    if [[ -n $patch ]]; then
        patch -s -p1 -d "$dir" < "$patch" || { echo "✘ $name: the patch does not apply"; return 1; }
        want=$(sed -n 's/^exit: //p' "$patch")
        want=${want:-1}
        only=$(sed -n 's/^only: //p' "$patch")
        flags=$(sed -n 's/^flags: //p' "$patch")
        env=$(sed -n 's/^env: //p' "$patch")
        git=$(sed -n 's/^git: //p' "$patch")
    fi
    if [[ $git != no ]]; then
        git -C "$dir" init -q && git -C "$dir" add -A \
            && git -C "$dir" -c user.name=selftest -c user.email=selftest@localhost commit -qm "$name" || return 1
    fi
    mkdir "$dir/$TESTER" && tar -C "$REPO" --exclude=./selftest --exclude=./.git -cf - . | tar -xf - -C "$dir/$TESTER" \
        || return 1
    (cd "$dir" && env FAIRY_ONLY="$only" $env "./$TESTER/run.sh" $flags ${SELFTEST_LOGS:+"--log=$SELFTEST_LOGS/$name.log"}) > "$dir.out" 2>&1
    rc=$?
    [[ $rc -eq $want ]] || issues+=("exit status $rc, expected $want")
    # on the references, only the warnings that depend on the machine (its cores, its load)
    [[ -n $patch ]] || ! grep '⚠' "$dir.out" | grep -v '^⚠ warnings above' \
        | grep -qvE 'too few to judge|a late wake-up uses up|late wake-ups or .* taken late|on a machine this noisy|a busy machine|keeps .* of the CPU busy' \
        || issues+=("warnings on the reference")
    while IFS= read -r line; do
        grep -qF -- "$line" "$dir.out" || issues+=("missing: $line")
    done < <([[ -z $patch ]] || sed -n 's/^expect: //p' "$patch")
    while IFS= read -r line; do
        ! grep -qF -- "$line" "$dir.out" || issues+=("not expected: $line")
    done < <([[ -z $patch ]] || sed -n 's/^never: //p' "$patch")
    if [[ ${#issues[@]} -eq 0 ]]; then
        printf '✔ %s\n' "$name"
        return 0
    fi
    printf '✘ %s\n' "$name"
    printf '   ↳ %s\n' "${issues[@]}"
    sed 's/^/     | /' "$dir.out"
    return 1
}

failed=0
cases=("$@")
[[ $# -gt 0 ]] || cases=(reference reference-philo $(cd "$FIXTURES/bugs" && ls *.patch | sed 's/\.patch$//'))
for ((i = ${PART%/*} - 1; i < ${#cases[@]}; i += ${PART#*/})); do
    name=${cases[i]}
    if [[ $name == reference* ]]; then check "$name"; else check "$name" "$FIXTURES/bugs/$name.patch"; fi || failed=1
done
exit $failed
