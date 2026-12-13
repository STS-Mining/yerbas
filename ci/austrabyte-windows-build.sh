#!/usr/bin/env bash
# Full native private Windows candidate; never publish or install.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
cd "$root"
host=x86_64-w64-mingw32
jobs=${BUILD_JOBS:-2}
prefix=${AUSTRA_WINDOWS_PREFIX:-$root/depends/$host}
logs=${AUSTRA_WINDOWS_LOG_DIR:-$root/windows-ci-logs}
mkdir -p "$logs"
logs=$(cd "$logs" && pwd -P)
[[ "${MSYSTEM:-}" == UCRT64 ]]
[[ $(gcc -dumpmachine) == "$host" ]]
[[ -n "${MINGW_PREFIX:-}" && -x "$MINGW_PREFIX/bin/g++.exe" ]]
[[ $("$MINGW_PREFIX/bin/g++.exe" -dumpmachine) == "$host" ]]
python3 -c 'import os,struct; assert os.name == "nt" and struct.calcsize("P") == 8'
export CCACHE_MAXSIZE=2G CCACHE_COMPILERCHECK=content
export AUSTRABYTE_MINE_GENESIS=0 AUSTRABYTE_MINE_FIRST_BLOCK=0
run() {
    local label=$1
    shift
    printf '\n== %s ==\n' "$label"
    "$@" 2>&1 | tee "$logs/$label.log"
}
check() {
    local label=$1
    shift
    if run "$label" "$@"; then
        printf 'PASS %s\n' "$label" | tee -a "$logs/gates.txt"
    else
        printf 'FAIL %s\n' "$label" | tee -a "$logs/gates.txt"
        failures=$((failures + 1))
    fi
}
marker() {
    if ! grep -Fq "$2" "$logs/$1.log"; then
        printf 'FAIL %s missing %s\n' "$1" "$2" | tee -a "$logs/gates.txt"
        failures=$((failures + 1))
    fi
}
# Native Qt pkg-config may return DOS paths with a drive-letter colon;
# Autoconf AC_PATH_PROGS interprets that colon as a PATH separator.
# Discover package-owned Qt executables and pass shell-compatible absolute
# paths to configure instead of relying on a generic PATH search.
qt_tool() {
    local tool=$1 package=$2 inventory candidate
    local -a exact=() aliases=() candidates=()
    inventory=$(pacman -Qlq "$package") || return 1
    while IFS= read -r candidate; do
        [[ "$candidate" == "$MINGW_PREFIX/"* && -f "$candidate" && -x "$candidate" ]] || continue
        case "${candidate##*/}" in
            "$tool.exe") exact+=("$candidate") ;;
            "$tool-qt6.exe"|"$tool"6.exe) aliases+=("$candidate") ;;
        esac
    done <<< "$inventory"
    if (( ${#exact[@]} > 0 )); then
        candidates=("${exact[@]}")
    else
        candidates=("${aliases[@]}")
    fi
    if (( ${#candidates[@]} != 1 )); then
        printf 'Expected one native Qt %s executable in %s; found %s\n' \
            "$tool" "$package" "${#candidates[@]}" >&2
        printf '%s\n' "${candidates[@]}" >&2
        return 1
    fi
    printf '%s\n' "${candidates[0]}"
}
qt_tool_version() {
    local path=$1 qt_version=$2 version status
    if version=$("$path" -version 2>&1); then
        version=$(printf '%s' "$version" | tr -d '\r') || return 1
        printf 'Native Qt tool: %s -> %s\n' "$path" "$version"
        case "$version" in
            *" $qt_version"|*" $qt_version "*) return 0 ;;
            *)
                printf 'Qt tool version differs from Qt6Core %s: %s\n' "$qt_version" "$path" >&2
                return 1
                ;;
        esac
    else
        status=$?
        printf 'Qt tool failed to start: %s (exit %s)\n%s\n' "$path" "$status" "$version" >&2
        return 1
    fi
}

configure_qt_tools() {
    local base=mingw-w64-ucrt-x86_64-qt6-base
    local linguist=mingw-w64-ucrt-x86_64-qt6-tools
    local qt_version path optional
    qt_version=$(pkg-config --modversion Qt6Core) || return 1
    [[ "$qt_version" =~ ^6\.[0-9]+\.[0-9]+$ ]] || {
        printf 'Unexpected Qt6Core version: %s\n' "$qt_version" >&2
        return 1
    }
    MOC=$(qt_tool moc "$base") || return 1
    UIC=$(qt_tool uic "$base") || return 1
    RCC=$(qt_tool rcc "$base") || return 1
    LRELEASE=$(qt_tool lrelease "$linguist") || return 1
    export MOC UIC RCC LRELEASE
    for path in "$MOC" "$UIC" "$RCC" "$LRELEASE"; do
        qt_tool_version "$path" "$qt_version" || return 1
    done

    # lupdate regenerates .ts sources only for the explicit translate
    # maintenance target. The existing Qt configure macro already treats
    # it as optional. Never allow a failed optional probe to prevent the
    # normal wallet build, or to reselect the same broken executable in
    # AC_PATH_PROGS. lrelease remains mandatory for compiled translations.
    LUPDATE=
    if optional=$(qt_tool lupdate "$linguist") &&
        qt_tool_version "$optional" "$qt_version"; then
        LUPDATE=$optional
        printf 'AUSTRABYTE_WINDOWS_QT_LUPDATE=1\n'
    else
        printf 'WARNING: optional lupdate unavailable; translation-source regeneration disabled for this build.\n' >&2
        printf 'AUSTRABYTE_WINDOWS_QT_LUPDATE=0\n'
    fi
    export LUPDATE
    ac_cv_path_LUPDATE=$LUPDATE
    export ac_cv_path_LUPDATE
    echo AUSTRABYTE_WINDOWS_QT_TOOLS=1
}
configure_build() {
    test -f "$prefix/share/config.site"
    export CONFIG_SITE="$prefix/share/config.site"
    export CXXFLAGS="-O2 -g0"
    # Do not pipe this function through run()/tee: its exports must remain
    # in the configure_build shell for configure and generated Makefiles.
    configure_qt_tools > "$logs/qt-tools.log" 2>&1 || {
        cat "$logs/qt-tools.log"
        return 1
    }
    cat "$logs/qt-tools.log"
    run configure bash ./configure --build="$host" --host="$host" \
        --prefix="$prefix" --with-gui=qt6 --with-qtdbus=no --with-qrencode \
        --with-qt-libexecdir="$(dirname "$MOC")" --with-qt-bindir="$(dirname "$LRELEASE")" \
        --without-miniupnpc --enable-wallet --enable-tests --enable-bench --enable-ccache
    run ccache-zero ccache --zero-stats
    trap 'ccache --show-stats 2>&1 | tee "$logs/ccache-stats.log" || true' EXIT
    run build make -j"$jobs"
    for binary in src/austrabyted.exe src/austrabyte-cli.exe src/qt/austrabyte-qt.exe \
        src/test/test_austrabyte.exe src/qt/test/test_austrabyte-qt.exe \
        src/qt/test/test_austrabyte-local-qt.exe src/bench/bench_austrabyte.exe; do
        test -f "$binary"
        objdump -f "$binary" > "$logs/$(basename "$binary").pe.log"
        grep -Fq 'pei-x86-64' "$logs/$(basename "$binary").pe.log"
    done
    printf 'AUSTRABYTE_WINDOWS_ACTUAL_BUILD=1\n' | tee "$logs/build-marker.txt"
}
tests() {
    local profile=$1
    failures=0
    : > "$logs/gates.txt"
    local isolated
    isolated=$(mktemp -d "$logs/test-env-XXXXXX")
    mkdir -p "$isolated"/{home,tmp,config,data,cache,appdata,localappdata}
    export HOME="$isolated/home" TMPDIR="$isolated/tmp" TEMP="$(cygpath -w "$isolated/tmp")" TMP="$(cygpath -w "$isolated/tmp")"
    export XDG_CONFIG_HOME="$isolated/config" XDG_DATA_HOME="$isolated/data" XDG_CACHE_HOME="$isolated/cache"
    export APPDATA="$(cygpath -w "$isolated/appdata")" LOCALAPPDATA="$(cygpath -w "$isolated/localappdata")"
    check report-selftest python3 -m unittest discover -s ci/tests -p 'test_austrabyte_*.py' -v
    check fund-python python3 -m unittest discover -s contrib/austrabyte -p test_development_fund.py -v
    check genesis-serialization python3 contrib/austrabyte/genesis_candidate.py
    local suite
    for suite in austrabyte_consensus_tests austrabyte_genesis_tests austrabyte_network_tests \
        austrabyte_reward_transition_tests austrabyte_coinbase_tests austrabyte_native_coinbase_tests \
        austrabyte_fund_tests austrabyte_smartnode_tests austrabyte_native_smartnode_tests \
        austrabyte_native_money_tests austrabyte_payment_rules_tests austrabyte_native_payment_tests \
        austrabyte_native_registration_tests austrabyte_native_connect_tests; do
        check "$suite" "$root/src/test/test_austrabyte.exe" --run_test="$suite" --log_level=test_suite \
            --report_format=XML --report_level=detailed --report_sink="$(cygpath -m "$logs/$suite.xml")"
        check "$suite-verify" python3 ci/verify_austrabyte_report.py "$logs/$suite.xml" --suite "$suite"
    done
    check native-all "$root/src/test/test_austrabyte.exe" --log_level=test_suite --report_format=XML \
        --report_level=detailed --report_sink="$(cygpath -m "$logs/native-all.xml")"
    check native-all-verify python3 ci/verify_austrabyte_report.py "$logs/native-all.xml"
    check standalone-local-runtime python3 ci/test_austrabyte_local_runtime.py
    for value in AUSTRABYTE_STANDALONE_LOCAL_RUNTIME AUSTRABYTE_DIRECTORY_IDENTITY \
        AUSTRABYTE_RPC_IDENTITY AUSTRABYTE_PRIVATE_DASHBOARD_RPC AUSTRABYTE_PRIVATE_PROCESS_SYNC \
        AUSTRABYTE_LOOPBACK_AUTO_SYNC AUSTRABYTE_INCREMENTAL_MULTI_PEER_SYNC \
        AUSTRABYTE_HEADER_FIRST_VALIDATION AUSTRABYTE_PERSISTENT_LOCAL_PEERS \
        AUSTRABYTE_PEER_HANDSHAKE_DISCOVERY AUSTRABYTE_LOCAL_MEMPOOL_RPC \
        AUSTRABYTE_LOOPBACK_TRANSACTION_RELAY AUSTRABYTE_PERSISTENT_MEMPOOL_RUNTIME \
        AUSTRABYTE_OFFLINE_ENCRYPTED_WALLET AUSTRABYTE_OFFLINE_WALLET_BALANCE \
        AUSTRABYTE_OFFLINE_WALLET_SIGNING_RUNTIME AUSTRABYTE_READONLY_WALLET_RPC; do
        marker standalone-local-runtime "$value=1"
    done
    mkdir -p "$logs/test-results"
    cd "$logs"
    check qt-tests env QT_QPA_PLATFORM=windows "$root/src/qt/test/test_austrabyte-qt.exe"
    check private-qt-tests env QT_QPA_PLATFORM=windows "$root/src/qt/test/test_austrabyte-local-qt.exe" \
        -o -,txt -o test-results/qt-AustraByteLocalClientTests.log,txt \
        -o test-results/qt-AustraByteLocalClientTests.xml,junitxml
    if [[ -f test-results/qt-AustraByteLocalClientTests.log ]]; then
        cat test-results/qt-AustraByteLocalClientTests.log
    else
        echo "Private Qt text report was not generated" >&2
    fi
    cd "$root"
    check qt-reports python3 ci/verify_austrabyte_optional.py --qt-reports "$logs/test-results"
    marker qt-reports AUSTRABYTE_QT_REPORTS=1
    local private_gui="$root/src/qt/austrabyte-qt.exe"
    if [[ -f "$root/src/qt/.libs/austrabyte-qt.exe" ]]; then private_gui="$root/src/qt/.libs/austrabyte-qt.exe"; fi
    check private-qt-symbols nm -C "$private_gui"
    if grep -E 'AppInitMain|BitcoinApplication|CWallet::|WalletModel::|qInitResources_yerbas' "$logs/private-qt-symbols.log" ||
       ! grep -Fq 'qInitResources_austrabyte_development' "$logs/private-qt-symbols.log"; then
        printf 'FAIL private Qt linked isolation\n' | tee -a "$logs/gates.txt"
        failures=$((failures + 1))
    fi
    check first-block-smoke env AUSTRABYTE_MINE_FIRST_BLOCK=1 "$root/src/test/test_austrabyte.exe" \
        --run_test=austrabyte_native_connect_tests/first_real_ghostrider_block_smoke \
        --log_level=test_suite --report_format=XML --report_level=detailed \
        --report_sink="$(cygpath -m "$logs/first-block-smoke.xml")"
    marker first-block-smoke AUSTRABYTE_FIRST_BLOCK_CONNECTED=1
    check univalue-generator make -C src/univalue gen/gen.exe
    check univalue-generator-verify python3 -c 'import pathlib,subprocess,sys; a=subprocess.check_output([sys.argv[1]]); b=pathlib.Path(sys.argv[2]).read_bytes(); assert a.replace(b"\r\n",b"\n")==b.replace(b"\r\n",b"\n"); print("AUSTRABYTE_UNIVALUE_GENERATOR=1")' \
        "$root/src/univalue/gen/gen.exe" "$root/src/univalue/lib/univalue_escapes.h"
    if [[ "$profile" == checkout ]]; then
        check private-product-branding python3 ci/verify_private_austrabyte_identity.py
        marker private-product-branding AUSTRABYTE_PRIVATE_PRODUCT_BRANDING=1
        check branding-inventory python3 ci/audit_austrabyte_branding.py
        check source-dist make -j"$jobs" dist
        shopt -s nullglob
        local archives=(austrabyte-development-*.tar.gz)
        if [[ "${#archives[@]}" == 1 ]]; then
            check source-dist-verify python3 ci/verify_austrabyte_optional.py --archive "${archives[0]}"
            marker source-dist-verify AUSTRABYTE_SOURCE_DISTRIBUTION=1
        else
            printf 'FAIL missing or ambiguous source archive\n' | tee -a "$logs/gates.txt"
            failures=$((failures + 1))
        fi
    fi
    if ((failures)); then
        printf 'Windows test gates failed: %s\n' "$failures"
        return 1
    fi
    printf 'AUSTRABYTE_WINDOWS_FULL_TESTS=1\n' | tee "$logs/test-marker.txt"
}
case "${1:-}" in
    deps)
        pacman -Q > "$logs/msys2-packages.txt"
        gcc --version > "$logs/gcc-version.txt"
        { printf 'Native Boost compiler: %s\n' "$(cygpath -m "$MINGW_PREFIX/bin/g++.exe")"; "$MINGW_PREFIX/bin/g++.exe" --version; } | tee "$logs/boost-toolchain.txt"
        cmake --version > "$logs/cmake-version.txt"
        pkg-config --atleast-version=6.8 Qt6Core Qt6Gui Qt6Widgets Qt6Network Qt6Core5Compat Qt6Test
        fingerprint=$(sha256sum "$logs/msys2-packages.txt" | cut -d' ' -f1)
        run depends make -C depends -j"$jobs" BUILD="$host" HOST="$host" \
            USE_SYSTEM_QT=1 AUSTRA_WINDOWS_NATIVE=1 NO_UPNP=1 NO_WALLET= \
            BUILD_ID_SALT="$fingerprint" HOST_ID_SALT="$fingerprint"
        test -f "$prefix/share/config.site"
        ;;
    cache-verify)
        # Verify complete archives using the same GNU checksum format as
        # depends. MSYS2 may use binary-mode '*' rather than a text-mode
        # space before the filename. Do not silently accept other paths,
        # missing stamps, symlinks, malformed digests or mismatched bytes.
        cache_root="depends/built/$host"
        if [[ ! -d "$cache_root" ]]; then
            echo "Partial cache directory missing: $cache_root" >&2
            exit 1
        fi
        count=0
        while IFS= read -r -d '' archive; do
            stamp="$archive.hash"
            echo "Verifying $archive"
            if [[ ! -f "$stamp" || -L "$stamp" || -L "$archive" ]]; then
                echo "Missing or unsafe archive checksum: $stamp" >&2
                exit 1
            fi
            digest_line=$(cat -- "$stamp")
            digest_line=$(printf '%s' "$digest_line" | tr -d '\r')
            # GNU sha256sum emits hash + space + mode marker + basename.
            # Require exactly one record naming this specific archive.
            digest="${digest_line:0:64}"
            separator="${digest_line:64:2}"
            filename="${digest_line:66}"
            if [[ ! "$digest" =~ ^[[:xdigit:]]{64}$ ||
                  ( "$separator" != '  ' && "$separator" != ' *' ) ||
                  "$filename" != "$(basename "$archive")" ]]; then
                echo "Malformed or unexpected archive checksum: $stamp" >&2
                printf 'Checksum record: %q\n' "$digest_line" >&2
                exit 1
            fi
            if ! (cd "$(dirname "$archive")" && sha256sum -c "$(basename "$stamp")"); then
                echo "Archive checksum failed: $archive" >&2
                exit 1
            fi
            count=$((count + 1))
        done < <(find "$cache_root" -type f -name '*.tar.gz' -print0)
        if (( count == 0 )); then
            echo "No completed dependency archives found in $cache_root" >&2
            exit 1
        fi
        printf 'AUSTRABYTE_WINDOWS_PARTIAL_DEPENDENCIES=%s\n' "$count" | tee "$logs/partial-dependency-cache.txt"
        ;;
    build)
        run autogen bash ./autogen.sh
        configure_build
        ;;
    test)
        tests checkout
        ;;
    package)
        test -f "$logs/build-marker.txt"
        test -f "$logs/test-marker.txt"
        run package python3 ci/package_austrabyte_windows.py --revision "$GITHUB_SHA" \
            --output "$logs/verified-package" --toolchain-packages "$logs/msys2-packages.txt"
        ;;
    source)
        shopt -s nullglob
        archives=(austrabyte-development-*.tar.gz)
        [[ "${#archives[@]}" == 1 ]]
        run source-archive-layout python3 ci/verify_austrabyte_optional.py --archive "${archives[0]}"
        # Stable extraction path matching the successful #89 compilation.
        # Reuse compatible compiler objects, never a previous source tree.
        # Exclusive mkdir rejects a pre-existing path before cleanup is set.
        unpacked="$logs/source-build-oIqEj9"
        mkdir -- "$unpacked"
        trap 'rm -rf -- "$unpacked"' EXIT
        tar -xzf "${archives[0]}" -C "$unpacked"
        children=("$unpacked"/austrabyte-development-*)
        [[ "${#children[@]}" == 1 && -d "${children[0]}" && ! -e "${children[0]}/.git" ]]
        export BITCOIN_GENBUILD_NO_GIT=1
        export AUSTRA_WINDOWS_PREFIX="$prefix"
        export AUSTRA_WINDOWS_LOG_DIR="$logs/source-rebuild"
        run source-rebuild bash "${children[0]}/ci/austrabyte-windows-build.sh" source-tree
        grep -Fq AUSTRABYTE_WINDOWS_SOURCE_REBUILD=1 "$logs/source-rebuild.log"
        ;;
    source-tree)
        configure_build
        tests archive
        printf 'AUSTRABYTE_WINDOWS_SOURCE_REBUILD=1\n'
        ;;
    *) echo 'Usage: austrabyte-windows-build.sh deps|build|test|package|source' >&2; exit 1 ;;
esac
