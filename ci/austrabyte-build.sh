#!/usr/bin/env bash
# Build and verify the development checkout. Never install or launch a public/inherited daemon.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
cd "$root"
if [[ $# -ne 0 ]]; then
    echo 'Usage: BUILD_JOBS=2 bash ci/austrabyte-build.sh' >&2
    exit 2
fi
jobs=${BUILD_JOBS:-2}
if [[ ! "$jobs" =~ ^[1-9][0-9]*$ ]]; then
    echo 'BUILD_JOBS must be a positive integer' >&2
    exit 2
fi
qt_mode=${AUSTRA_QT_MODE:-no}
depends_qt=(NO_QT=1 USE_SYSTEM_QT=)
configure_qt=(--with-gui=no)
case "$qt_mode" in
    no) ;;
    system)
        depends_qt=(NO_QT= USE_SYSTEM_QT=1)
        configure_qt=(--with-gui=qt6 --with-qtdbus=no)
        ;;
    *) echo 'AUSTRA_QT_MODE must be no or system' >&2; exit 2 ;;
esac
if [[ $(uname -s) != Linux ]]; then
    echo 'Require native Linux' >&2
    exit 2
fi
case "$(uname -m)" in
    x86_64) native_host=x86_64-pc-linux-gnu ;;
    aarch64) native_host=aarch64-linux-gnu ;;
    *) echo 'Require native Linux x86_64 or aarch64' >&2; exit 2 ;;
esac
if [[ -n ${AUSTRA_EXPECT_HOST:-} && "$native_host" != "$AUSTRA_EXPECT_HOST" ]]; then
    echo "Unexpected native host: $native_host" >&2
    exit 2
fi
tracked_status=$(git status --porcelain --untracked-files=no)
if [[ -n "$tracked_status" ]]; then
    echo 'Use a dedicated clean checkout; tracked files have local changes' >&2
    exit 2
fi
if [[ -n ${AUSTRA_BUILD_LOG_DIR:-} ]]; then
    mkdir -p -- "$AUSTRA_BUILD_LOG_DIR"
    logs=$(mktemp -d -- "${AUSTRA_BUILD_LOG_DIR%/}/run-XXXXXX")
else
    logs=$(mktemp -d -- "${TMPDIR:-/tmp}/austrabyte-build-XXXXXX")
fi
logs=$(cd -- "$logs" && pwd -P)
printf 'Build logs: %s\n' "$logs"
trap 'rc=$?; printf "Build gate exit=%s; logs: %s\n" "$rc" "$logs"' EXIT
{
    git rev-parse HEAD
    uname -a
    g++ --version
    printf 'BUILD_JOBS=%s\n' "$jobs"
    printf 'AUSTRA_QT_MODE=%s\n' "$qt_mode"
} > "$logs/environment.txt"
run() {
    local stage=$1
    shift
    printf '\n=== %s ===\n' "$stage"
    "$@" 2>&1 | tee "$logs/$stage.log"
}
export PYTHONDONTWRITEBYTECODE=1
# Produce a full tracked-source inventory, including filenames and binary
# assets requiring manual review. This is not a claim of complete rebranding.
run branding-inventory python3 ci/audit_austrabyte_branding.py
grep -Fq 'AUSTRABYTE_BRANDING_INVENTORY=1' "$logs/branding-inventory.log"
# Reject remaining active legacy header names and guard references.
# Only the historical migration record and this check are excluded.
if git grep -I -n -i -E 'yerbas-config\.h|YERBAS_CONFIG_H' -- . ':(exclude)ci/austrabyte-build.sh' ':(exclude)doc/austrabyte-rebranding.md' > "$logs/branding-config-references.log"; then
    cat "$logs/branding-config-references.log"
    echo 'Old configuration header reference remains' >&2
    exit 1
else
    rc=$?
    if [[ "$rc" -ne 1 ]]; then
        echo 'Configuration header reference audit failed' >&2
        exit "$rc"
    fi
fi
printf 'AUSTRABYTE_CONFIG_REFERENCE_LINES=0\n' | tee -a "$logs/branding-config-references.log"
printf 'AUSTRABYTE_CONFIG_REFERENCE_INVENTORY=1\n' | tee -a "$logs/branding-config-references.log"
# Inventory both source-package and inherited application consumers.
# Their identities must remain distinct during the development transition.
if git grep -I -n -i -E 'yerbascore|PACKAGE_(NAME|TARNAME|STRING|BUGREPORT|URL)|INHERITED_APP_(NAME|TARNAME|URL)|AC_INIT\(' -- . ':(exclude)ci/austrabyte-build.sh' > "$logs/branding-package-references.log"; then
    cat "$logs/branding-package-references.log"
else
    rc=$?
    if [[ "$rc" -ne 1 ]]; then
        echo 'Package identifier reference inventory failed' >&2
        exit "$rc"
    fi
fi
printf 'AUSTRABYTE_PACKAGE_REFERENCE_LINES=%s\n' "$(wc -l < "$logs/branding-package-references.log")"
printf 'AUSTRABYTE_PACKAGE_REFERENCE_INVENTORY=1\n' | tee -a "$logs/branding-package-references.log"
# The generated source-package name must not leak into inherited C/C++
# application labels or Windows resources. The translation recipe retains
# its legacy environment variable and passes the explicit inherited value.
if git grep -I -n -E '(^|[^[:alnum:]_])PACKAGE_(NAME|TARNAME|STRING|URL|BUGREPORT)([^[:alnum:]_]|$)' -- ':(glob)src/**/*.cpp' ':(glob)src/**/*.h' ':(glob)src/**/*.c' ':(glob)src/**/*.rc' ':(glob)src/**/*.mm' > "$logs/branding-inherited-app.log"; then
    cat "$logs/branding-inherited-app.log"
    echo 'Source-package identity used by inherited application source' >&2
    exit 1
else
    rc=$?
    if [[ "$rc" -ne 1 ]]; then
        echo 'Application identity audit failed' >&2
        exit "$rc"
    fi
fi
printf 'AUSTRABYTE_INHERITED_APP_IDENTITY=1\n' | tee -a "$logs/branding-inherited-app.log"
# CI requires ccache; local builds still use configure's automatic detection.
ccache_args=()
if [[ ${AUSTRA_REQUIRE_CCACHE:-0} == 1 ]]; then
    run ccache-version ccache --version
    run ccache-reset ccache --zero-stats
    ccache_args+=(--enable-ccache)
fi
# The existing dependency build pins its library versions, including BDB.
host=$native_host
run depends make -C depends -j"$jobs" HOST="$host" "${depends_qt[@]}" NO_UPNP=1 NO_WALLET=
site="$root/depends/$host/share/config.site"
test -f "$site"
if [[ -n ${GITHUB_OUTPUT:-} ]]; then
    printf 'depends_verified=true\n' >> "$GITHUB_OUTPUT"
fi
if [[ "$qt_mode" == system && ${AUSTRA_BUILD_PINNED_QT:-0} == 1 ]]; then
    export QT_NATIVE_PREFIX="$root/qt-native"
    if [[ ! -f "$QT_NATIVE_PREFIX/.complete" ]]; then
        run native-qt-build env CMAKE_C_COMPILER_LAUNCHER=ccache CMAKE_CXX_COMPILER_LAUNCHER=ccache \
            python3 ci/build-native-qt.py --prefix "$QT_NATIVE_PREFIX" --static-linux \
            --cmake "$root/depends/$host/native/bin/cmake" --jobs "$jobs"
    fi
    grep -Fxq static-linux "$QT_NATIVE_PREFIX/.complete"
    run native-qt-version env PKG_CONFIG_PATH="$QT_NATIVE_PREFIX/lib/pkgconfig" pkg-config \
        --atleast-version=6.8 Qt6Core Qt6Gui Qt6Widgets Qt6Network Qt6Core5Compat Qt6Test
    if [[ -n ${GITHUB_OUTPUT:-} ]]; then printf 'qt_verified=true\n' >> "$GITHUB_OUTPUT"; fi
fi
run autogen bash ./autogen.sh
run configure env CONFIG_SITE="$site" ./configure --prefix="$root/depends/$host" \
    "${configure_qt[@]}" --without-miniupnpc --enable-bench --enable-wallet --enable-tests "${ccache_args[@]}"
# Require the canonical generated configuration and reject stale compatibility
# output; use a fresh checkout when migrating from the previous build stage.
test -s src/config/austrabyte-config.h
test -s src/config/austrabyte-config.h.in
grep -Fxq '#define AUSTRABYTE_CONFIG_H' src/config/austrabyte-config.h
if [[ -e src/config/yerbas-config.h || -L src/config/yerbas-config.h ||
      -e src/config/yerbas-config.h.in || -L src/config/yerbas-config.h.in ||
      -e src/config/stamp-h2 || -L src/config/stamp-h2 ]]; then
    echo 'Stale legacy configuration output; use a fresh build checkout' >&2
    exit 1
fi
if grep -Eq 'YERBAS_CONFIG_H' src/config/austrabyte-config.h src/config/austrabyte-config.h.in; then
    echo 'Old guard remains in generated configuration' >&2
    exit 1
fi
printf 'AUSTRABYTE_CONFIG_HEADER=1\n' | tee "$logs/branding-config-header.log"
# Verify the real generated build metadata, including the inherited
# installer template. Do not install, deploy or run inherited binaries.
grep -Fxq '#define PACKAGE_NAME "AustraByte Development"' src/config/austrabyte-config.h
grep -Fxq '#define PACKAGE_TARNAME "austrabyte-development"' src/config/austrabyte-config.h
grep -Fxq '#define INHERITED_APP_NAME "Yerbas Core"' src/config/austrabyte-config.h
grep -Fxq 'PACKAGE = austrabyte-development' Makefile
grep -Fxq 'PACKAGE_NAME = AustraByte Development' Makefile
grep -Fxq 'PACKAGE_TARNAME = austrabyte-development' Makefile
grep -Fxq 'INHERITED_APP_NAME = Yerbas Core' Makefile
grep -Fxq 'INHERITED_APP_TARNAME = yerbascore' Makefile
grep -Fxq 'PACKAGE_NAME=AustraByte Development' test/config.ini
grep -Fq 'Name "Yerbas Core (' share/setup.nsi
grep -Eq '^OutFile .*/yerbascore-' share/setup.nsi
if [[ -f libyerbasconsensus.pc ]]; then
    grep -Fxq 'Name: Yerbas Core consensus library' libyerbasconsensus.pc
fi
printf 'AUSTRABYTE_PACKAGE_IDENTITY=1\n' | tee "$logs/branding-package-identity.log"
run build make -j"$jobs"
if [[ ${AUSTRA_REQUIRE_CCACHE:-0} == 1 ]]; then
    run ccache-stats ccache --show-stats
fi
for binary in src/yerbasd src/yerbas-cli src/austrabyted src/austrabyte-cli src/test/test_austrabyte; do
    test -x "$binary"
done
# Internal archive names have changed, but the inherited executables
# and shared consensus ABI are intentionally separate from the private
# AustraByte runtime. Optional ZMQ/Qt/SIMD archives depend on configuration.
for archive in server common consensus cli util wallet; do
    test -s "src/libaustrabyte_$archive.a"
done
test -s src/crypto/libaustrabyte_crypto_base.a
# Check the actual Automake target definitions as well as built archives.
# Existing ignored files in an incremental local build are not evidence
# of a stale target: the CI checkout is fresh.
if grep -Eq 'libyerbas_|libyerbasqt' src/Makefile.am src/Makefile.qt.include; then
    echo 'Old internal library target remains' >&2
    exit 1
fi
printf 'AUSTRABYTE_INTERNAL_ARCHIVES=1\n' | tee "$logs/branding-archives.log"
# Test/benchmark names must move together with sources and build variables.
# Search tracked text, excluding historical documentation and this check.
if git grep -I -n -i -E 'test_yerbas|bench_yerbas|(^|[^[:alnum:]_])yerbas_test(_check|_clean)?([^[:alnum:]_]|$)' -- . ':(exclude)doc/**' ':(exclude)README.yerbas.md' ':(exclude)ci/austrabyte-build.sh' > "$logs/branding-test-names.log"; then
    cat "$logs/branding-test-names.log"
    echo 'Old test or benchmark reference remains in tracked source/build files' >&2
    exit 1
else
    rc=$?
    if [[ "$rc" -ne 1 ]]; then
        echo 'Test name audit could not run' >&2
        exit "$rc"
    fi
fi
for source in src/test/test_austrabyte.cpp src/test/test_austrabyte.h \
              src/test/test_austrabyte_main.cpp src/test/test_austrabyte_fuzzy.cpp \
              src/bench/bench_austrabyte.cpp; do
    test -f "$source"
done
# Compile/link the renamed benchmark, without executing inherited benchmarks.
# Qt test compilation still needs the separate GUI configuration.
test -x src/bench/bench_austrabyte
printf 'AUSTRABYTE_BENCHMARK_BUILD=1\n' | tee "$logs/branding-benchmark.log"
test -x src/test/test_austrabyte_fuzzy
printf 'AUSTRABYTE_TEST_TARGET_NAMES=1\n' | tee -a "$logs/branding-test-names.log"
# No test sees the user's existing wallets, configuration or data directory.
# The upstream unit test binary creates test-specific state below HOME/TMPDIR.
mkdir -p "$logs/test-home" "$logs/test-tmp" "$logs/test-config" "$logs/test-data" "$logs/test-cache"
export HOME="$logs/test-home" TMPDIR="$logs/test-tmp" XDG_CONFIG_HOME="$logs/test-config" \
    XDG_DATA_HOME="$logs/test-data" XDG_CACHE_HOME="$logs/test-cache" AUSTRABYTE_MINE_GENESIS=0 AUSTRABYTE_MINE_FIRST_BLOCK=0
run report-selftest python3 -m unittest discover -s ci/tests -p 'test_austrabyte_*.py' -v
# Ubuntu 22.04 uses OpenSSL 3.0, where RIPEMD-160 may require its legacy
# provider. Enable that provider only in the disposable fund-vector test
# process, alongside the default provider; never change system policy.
fund_hash_probe='import hashlib; assert hashlib.new("ripemd160", b"").hexdigest() == "9c1185a5c5e9fc54612808977ee8f548b2258d31"'
fund_env=()
if ! run fund-hash-probe python3 -c "$fund_hash_probe"; then
    if [[ $(. /etc/os-release; printf '%s:%s' "$ID" "$VERSION_ID") != ubuntu:22.04 ]]; then
        echo 'RIPEMD-160 probe failed outside the known Ubuntu 22.04 profile' >&2
        exit 1
    fi
    fund_openssl_conf="$logs/fund-openssl.cnf"
    cat > "$fund_openssl_conf" <<'OPENSSL'
openssl_conf = openssl_init
[openssl_init]
providers = providers
[providers]
default = default_sect
legacy = legacy_sect
[default_sect]
activate = 1
[legacy_sect]
activate = 1
OPENSSL
    fund_env=(env "OPENSSL_CONF=$fund_openssl_conf")
    run fund-hash-provider-probe "${fund_env[@]}" python3 -c "$fund_hash_probe"
fi
run fund-python "${fund_env[@]}" python3 -m unittest discover -s contrib/austrabyte -p test_development_fund.py -v
run genesis-serialization python3 contrib/austrabyte/genesis_candidate.py
# Explicitly execute each new suite first, then the full native unit suite.
# A zero exit status alone is insufficient: require complete XML evidence.
for suite in austrabyte_consensus_tests austrabyte_genesis_tests austrabyte_network_tests \
    austrabyte_reward_transition_tests austrabyte_coinbase_tests austrabyte_native_coinbase_tests \
    austrabyte_fund_tests austrabyte_smartnode_tests austrabyte_native_smartnode_tests \
    austrabyte_native_money_tests austrabyte_payment_rules_tests \
    austrabyte_native_payment_tests \
    austrabyte_native_registration_tests \
    austrabyte_native_connect_tests; do
    run "$suite" src/test/test_austrabyte --run_test="$suite" --log_level=test_suite \
        --report_format=XML --report_level=detailed --report_sink="$logs/$suite.xml"
    run "$suite-verify" python3 ci/verify_austrabyte_report.py "$logs/$suite.xml" --suite "$suite"
done
run native-all src/test/test_austrabyte --log_level=test_suite --report_format=XML \
    --report_level=detailed --report_sink="$logs/native-all.xml"
run native-all-verify python3 ci/verify_austrabyte_report.py "$logs/native-all.xml"
# Only the new local-only development binaries, with disposable private dirs.
run standalone-local-runtime python3 ci/test_austrabyte_local_runtime.py
grep -Fq 'AUSTRABYTE_STANDALONE_LOCAL_RUNTIME=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_DIRECTORY_IDENTITY=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_RPC_IDENTITY=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_PRIVATE_DASHBOARD_RPC=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_PRIVATE_PROCESS_SYNC=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_LOOPBACK_AUTO_SYNC=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_INCREMENTAL_MULTI_PEER_SYNC=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_HEADER_FIRST_VALIDATION=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_PERSISTENT_LOCAL_PEERS=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_PEER_HANDSHAKE_DISCOVERY=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_LOCAL_MEMPOOL_RPC=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_LOOPBACK_TRANSACTION_RELAY=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_PERSISTENT_MEMPOOL_RUNTIME=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_OFFLINE_ENCRYPTED_WALLET=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_OFFLINE_WALLET_BALANCE=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_OFFLINE_WALLET_SIGNING_RUNTIME=1' "$logs/standalone-local-runtime.log"
grep -Fq 'AUSTRABYTE_READONLY_WALLET_RPC=1' "$logs/standalone-local-runtime.log"
if [[ "$qt_mode" == system ]]; then
    test -s src/qt/libaustrabyteqt.a
    test -x src/qt/yerbas-qt
    test -x src/qt/test/test_austrabyte-qt
    test -x src/qt/austrabyte-qt
    test -x src/qt/test/test_austrabyte-local-qt
    # Exercise inherited Qt unit fixtures only, never the normal GUI/node.
    # HOME, TMPDIR and XDG paths are already disposable and private.
    (cd "$logs"; run qt-tests env QT_QPA_PLATFORM=minimal "$root/src/qt/test/test_austrabyte-qt")
    (cd "$logs"; run private-qt-tests env QT_QPA_PLATFORM=minimal:enable_fonts "$root/src/qt/test/test_austrabyte-local-qt" \
        -o -,txt -o test-results/qt-AustraByteLocalClientTests.log,txt \
        -o test-results/qt-AustraByteLocalClientTests.xml,junitxml)
    private_gui=src/qt/austrabyte-qt
    if [[ -f src/qt/.libs/austrabyte-qt ]]; then private_gui=src/qt/.libs/austrabyte-qt; fi
    nm -C "$private_gui" > "$logs/private-qt-symbols.log"
    if grep -E 'AppInitMain|BitcoinApplication|CWallet::|WalletModel::|qInitResources_yerbas' "$logs/private-qt-symbols.log"; then
        echo 'Inherited runtime, wallet or artwork linked into private Qt frontend' >&2
        exit 1
    fi
    grep -Fq 'qInitResources_austrabyte_development' "$logs/private-qt-symbols.log"
    printf 'AUSTRABYTE_PRIVATE_QT_ISOLATION=1\n' | tee "$logs/private-qt-isolation.log"
    run qt-reports python3 ci/verify_austrabyte_optional.py --qt-reports "$logs/test-results"
    grep -Fq 'AUSTRABYTE_QT_REPORTS=1' "$logs/qt-reports.log"
    printf 'AUSTRABYTE_QT_BUILD=1\n' | tee "$logs/branding-qt.log"
fi
# One explicit mining smoke run, separate from the fast regression suite.
# Once its verified nonce is captured, replace the search with a fixed fixture.
if [[ ${AUSTRA_FIRST_BLOCK_SMOKE:-0} == 1 ]]; then
    run first-block-smoke env AUSTRABYTE_MINE_FIRST_BLOCK=1 src/test/test_austrabyte \
        --run_test=austrabyte_native_connect_tests/first_real_ghostrider_block_smoke \
        --log_level=test_suite --report_format=XML --report_level=detailed \
        --report_sink="$logs/first-block-smoke.xml"
    grep -Fq 'AUSTRABYTE_FIRST_BLOCK_CONNECTED=1' "$logs/first-block-smoke.log"
fi
run univalue-generator make -C src/univalue gen/gen
run univalue-generator-verify python3 -c 'import pathlib, subprocess, sys; assert subprocess.check_output([sys.argv[1]]) == pathlib.Path(sys.argv[2]).read_bytes(); print("AUSTRABYTE_UNIVALUE_GENERATOR=1")' \
    "$root/src/univalue/gen/gen" "$root/src/univalue/lib/univalue_escapes.h"
run source-dist make -j"$jobs" dist
archives=(austrabyte-development-*.tar.gz)
[[ ${#archives[@]} == 1 && -f ${archives[0]} ]]
run source-dist-verify python3 ci/verify_austrabyte_optional.py --archive "${archives[0]}"
grep -Fq 'AUSTRABYTE_SOURCE_DISTRIBUTION=1' "$logs/source-dist-verify.log"
run private-product-branding python3 ci/verify_private_austrabyte_identity.py
grep -Fq 'AUSTRABYTE_PRIVATE_PRODUCT_BRANDING=1' "$logs/private-product-branding.log"
package_qt=()
if [[ "$qt_mode" == system ]]; then package_qt+=(--with-qt); fi
package_target=()
if [[ -n ${AUSTRA_RELEASE_TARGET:-} ]]; then
    package_target=(--release-target "$AUSTRA_RELEASE_TARGET")
fi
run development-package python3 ci/package_austrabyte_development.py \
    --revision "$(git rev-parse HEAD)" --epoch "$(git show -s --format=%ct HEAD)" \
    --output "$logs" "${package_qt[@]}" "${package_target[@]}"
grep -Fq 'AUSTRABYTE_PRIVATE_PACKAGE=1' "$logs/development-package.log"
if [[ -n ${AUSTRA_RELEASE_TARGET:-} ]]; then
    grep -Fq "AUSTRABYTE_RELEASE_CANDIDATE=1 target=$AUSTRA_RELEASE_TARGET archive=" "$logs/development-package.log"
fi
run source-rebuild python3 ci/verify_austrabyte_source_build.py \
    --archive "${archives[0]}" --logs "$logs" --site "$site" \
    --prefix "$root/depends/$host" --jobs "$jobs" "${package_qt[@]}"
grep -Fq 'AUSTRABYTE_SOURCE_REBUILD=1' "$logs/source-rebuild.log"
printf 'PASS: native build (%s), required tests, private runtime and selected optional checks; public runtime activation remains disabled.\n' "$qt_mode" | tee "$logs/result.txt"
