packages:=boost openssl libevent zeromq gmp chia_bls backtrace immer
native_packages:=native_cmake

qt_native_packages =
qt_packages = qrencode zlib
ifeq ($(AUSTRA_WINDOWS_NATIVE),1)
# Native MSYS2 supplies CMake and Qt (including its zlib). The other
# dependency source recipes and checksums remain pinned.
ifeq ($(build_os)_$(host_os),mingw32_mingw32)
native_packages :=
qt_packages = qrencode
else
$(error AUSTRA_WINDOWS_NATIVE requires native MinGW build and host)
endif
endif

wallet_packages=bdb

upnp_packages=miniupnpc

# Native macOS builds use Xcode; obsolete cross/DMG toolchains are retired.
darwin_native_packages =
