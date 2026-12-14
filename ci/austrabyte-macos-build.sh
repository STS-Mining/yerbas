#!/usr/bin/env bash
# Actual private macOS backend gate. Never run an inherited/public daemon.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
cd "$root"
[[ $# == 0 && $(uname -s) == Darwin && $(uname -m) == x86_64 ]] || {
    echo 'Require native Intel macOS and no positional arguments' >&2; exit 2;
}
[[ -z $(git status --porcelain --untracked-files=no) ]] || {
    echo 'Use a clean dedicated checkout' >&2; exit 2;
}
jobs=${BUILD_JOBS:-2}
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || exit 2
mkdir -p ci-macos-evidence
logs=$(mktemp -d "$root/ci-macos-evidence/run-XXXXXX")
run() { local name=$1; shift; "$@" 2>&1 | tee "$logs/$name.log"; }
trap 'rc=$?; printf "macOS private backend exit=%s logs=%s\n" "$rc" "$logs"' EXIT
export PYTHONDONTWRITEBYTECODE=1
host=x86_64-apple-darwin24
run ccache-reset ccache --zero-stats
run depends make -C depends -j"$jobs" HOST="$host" NO_QT=1 NO_UPNP=1 NO_WALLET= OSX_MIN_VERSION=11.0
site="$root/depends/$host/share/config.site"
test -s "$site"
if [[ -n ${GITHUB_OUTPUT:-} ]]; then printf 'depends_verified=true\n' >> "$GITHUB_OUTPUT"; fi
run autogen bash ./autogen.sh
run configure env CONFIG_SITE="$site" ./configure --prefix="$root/depends/$host" \
    --with-gui=no --without-miniupnpc --enable-bench --enable-wallet --enable-tests --enable-ccache
run build make -j"$jobs"
run ccache-stats ccache --show-stats
for binary in src/austrabyted src/austrabyte-cli src/test/test_austrabyte src/bench/bench_austrabyte; do test -x "$binary"; done
run daemon-help src/austrabyted -help
run cli-help src/austrabyte-cli -help
grep -Fq AustraByte "$logs/daemon-help.log"
grep -Fq AustraByte "$logs/cli-help.log"
mkdir -m 700 "$logs/home" "$logs/tmp" "$logs/config" "$logs/data" "$logs/cache"
export HOME="$logs/home" TMPDIR="$logs/tmp" XDG_CONFIG_HOME="$logs/config" \
    XDG_DATA_HOME="$logs/data" XDG_CACHE_HOME="$logs/cache" AUSTRABYTE_MINE_GENESIS=0 AUSTRABYTE_MINE_FIRST_BLOCK=0
run report-selftest python3 -m unittest discover -s ci/tests -p 'test_austrabyte_*.py' -v
run fund-python python3 -m unittest discover -s contrib/austrabyte -p test_development_fund.py -v
run genesis-serialization python3 contrib/austrabyte/genesis_candidate.py
run native-all src/test/test_austrabyte --log_level=test_suite --report_format=XML \
    --report_level=detailed --report_sink="$logs/native-all.xml"
run native-verify python3 ci/verify_austrabyte_report.py "$logs/native-all.xml"
run runtime python3 ci/test_austrabyte_local_runtime.py
# Require every existing runtime success marker, not just a process exit.
python3 - <<'MARKERS' > "$logs/runtime-markers.txt"
import pathlib, re
text = pathlib.Path('ci/austrabyte-build.sh').read_text()
markers = re.findall(r"grep -Fq '(AUSTRABYTE_[A-Z_]+=1)' \"\$logs/standalone-local-runtime.log\"", text)
assert len(markers) >= 17 and len(markers) == len(set(markers))
print('\n'.join(markers))
MARKERS
while IFS= read -r marker; do
    grep -Fq "$marker" "$logs/runtime.log"
done < "$logs/runtime-markers.txt"
run first-block-smoke env AUSTRABYTE_MINE_FIRST_BLOCK=1 src/test/test_austrabyte \
    --run_test=austrabyte_native_connect_tests/first_real_ghostrider_block_smoke \
    --log_level=test_suite --report_format=XML --report_level=detailed --report_sink="$logs/first-block-smoke.xml"
grep -Fq 'AUSTRABYTE_FIRST_BLOCK_CONNECTED=1' "$logs/first-block-smoke.log"
run generator make -C src/univalue gen/gen
run generator-verify python3 -c 'import pathlib,subprocess; assert subprocess.check_output(["src/univalue/gen/gen"]) == pathlib.Path("src/univalue/lib/univalue_escapes.h").read_bytes()'
run source-dist make -j"$jobs" dist
archives=(austrabyte-development-*.tar.gz)
[[ ${#archives[@]} == 1 && -f ${archives[0]} ]]
run source-dist-verify python3 ci/verify_austrabyte_optional.py --archive "${archives[0]}"
run private-branding python3 ci/verify_private_austrabyte_identity.py
run source-rebuild python3 ci/verify_austrabyte_source_build.py --archive "${archives[0]}" \
    --logs "$logs" --site "$site" --prefix "$root/depends/$host" --jobs "$jobs"
grep -Fq 'AUSTRABYTE_SOURCE_REBUILD=1' "$logs/source-rebuild.log"
# Verify the freshly extracted private headless package; never publish the archive.
run development-package python3 ci/package_austrabyte_development.py \
    --revision "$(git rev-parse HEAD)" --epoch "$(git show -s --format=%ct HEAD)" --output "$logs"
grep -Fq 'AUSTRABYTE_MACOS_HEADLESS_PACKAGE=1' "$logs/development-package.log"
printf 'AUSTRABYTE_MACOS_PRIVATE_BACKEND=1\n' | tee "$logs/result.txt"
