#!/bin/bash
# selftest.sh [case...]: the tester tests itself. It must pass the reference
# projects, Codexion in project/ and Philosophers in philo/, without a
# warning but those that depend on the machine (too few cores, too busy), and fail each copy of them that a patch of bugs/ breaks, with every
# line the patch's header expects ("expect: ..."; "exit: 0" for a bug that
# only warns, "exit: any" for one whose other effects depend on the machine;
# "project: philo" for a patch of philo/). With SELFTEST_LOGS set
# to a folder, the trace of each run is kept there. The scenarios where
# nobody may burn out run once (FAIRY_REPEAT=1): the bugs here show at once.

set -u

SELF=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
REPO=$(dirname "$SELF")
TESTER=$(basename "$REPO")
WORK=$(mktemp -d "/tmp/$TESTER-selftest.XXXXXX") || exit 1
trap 'rm -rf "$WORK"' EXIT
[[ -z ${SELFTEST_LOGS:-} ]] || mkdir -p "$SELFTEST_LOGS" || exit 1
export FAIRY_REPEAT=${FAIRY_REPEAT:-1}

# check <case> [patch]: runs the tester, as cloned, on a git repository of the
# reference project, the patch applied; says whether it did what was expected
check() {
    local name=$1 patch=${2:-} dir=$WORK/$1 want=0 rc line issues=() project=project
    [[ $name == reference-philo ]] && project=philo
    [[ -n $patch ]] && grep -q '^project: philo$' "$patch" && project=philo
    mkdir "$dir" && cp -R "$SELF/$project/." "$dir" || return 1
    if [[ -n $patch ]]; then
        patch -s -p1 -d "$dir" < "$patch" || { echo "✘ $name: the patch does not apply"; return 1; }
        want=$(sed -n 's/^exit: //p' "$patch")
        want=${want:-1}
    fi
    git -C "$dir" init -q && git -C "$dir" add -A \
        && git -C "$dir" -c user.name=selftest -c user.email=selftest@localhost commit -qm "$name" \
        && mkdir "$dir/$TESTER" && tar -C "$REPO" --exclude=./selftest --exclude=./.git -cf - . | tar -xf - -C "$dir/$TESTER" \
        || return 1
    (cd "$dir" && "./$TESTER/run.sh" ${SELFTEST_LOGS:+"--log=$SELFTEST_LOGS/$name.log"}) > "$dir.out" 2>&1
    rc=$?
    [[ $want == any || $rc -eq $want ]] || issues+=("exit status $rc, expected $want")
    # on the references, only the warnings that depend on the machine (its cores, its load)
    [[ -n $patch ]] || ! grep '⚠' "$dir.out" | grep -v '^⚠ warnings above' \
        | grep -qvE 'a core for 25 to judge|too few to judge|a late wake-up uses up|could not keep .* to their times|on a machine this noisy|a busy machine|keeps .* of the CPU busy' \
        || issues+=("warnings on the reference")
    while IFS= read -r line; do
        grep -qF -- "$line" "$dir.out" || issues+=("missing: $line")
    done < <([[ -z $patch ]] || sed -n 's/^expect: //p' "$patch")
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
[[ $# -gt 0 ]] || cases=(reference reference-philo $(cd "$SELF/bugs" && ls *.patch | sed 's/\.patch$//'))
for name in "${cases[@]}"; do
    if [[ $name == reference* ]]; then check "$name"; else check "$name" "$SELF/bugs/$name.patch"; fi || failed=1
done
exit $failed
