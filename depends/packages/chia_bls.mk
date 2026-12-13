package=chia_bls
$(package)_version=bls-signatures-20181101
# It's actually from https://github.com/Chia-Network/bls-signatures, but we have so many patches atm that it's forked
$(package)_download_path=https://github.com/The-Yerbas-Endeavor/bls-signatures/releases/download/v20181101/
$(package)_file_name=$($(package)_version).tar.gz
$(package)_sha256_hash=b3776ec5e32c26397480b43fb0d35e153976118e116ec79056d09c11d61ebb39
$(package)_dependencies=gmp native_cmake
$(package)_cmake=$(build_prefix)/bin/cmake
$(package)_generator=
ifeq ($(AUSTRA_WINDOWS_NATIVE),1)
$(package)_dependencies=gmp
$(package)_cmake=cmake
$(package)_generator=-G "MSYS Makefiles"
chia_bls_native_prefix := $(shell cygpath -m "$(host_prefix)")
chia_bls_native_staging = $(shell cygpath -m "$(chia_bls_staging_prefix_dir)")
endif
$(package)_patches=relic-symbol-namespace.patch

define $(package)_preprocess_cmds
  patch -p1 < $($(package)_patch_dir)/relic-symbol-namespace.patch
endef

define $(package)_set_vars
  $(package)_config_opts=-DCMAKE_INSTALL_PREFIX=$($(package)_staging_dir)/$(host_prefix)
  $(package)_config_opts+= -DCMAKE_POLICY_VERSION_MINIMUM=3.5
  ifeq ($(AUSTRA_WINDOWS_NATIVE),1)
    # The historical Findgmp.cmake and RELIC gmp.cmake both unset cached
    # GMP paths before searching. Pin the search directories themselves.
    $(package)_config_opts+= -DCMAKE_INSTALL_PREFIX="$(chia_bls_native_staging)"
    $(package)_config_opts+= -DCMAKE_PREFIX_PATH="$(chia_bls_native_prefix)"
    $(package)_config_opts+= -DCMAKE_INCLUDE_PATH="$(chia_bls_native_prefix)/include"
    $(package)_config_opts+= -DCMAKE_LIBRARY_PATH="$(chia_bls_native_prefix)/lib"
    $(package)_config_opts+= -DGMP_INCLUDE_DIR:PATH="$(chia_bls_native_prefix)/include"
    $(package)_config_opts+= -DGMP_LIBRARIES:FILEPATH="$(chia_bls_native_prefix)/lib/libgmp.a"
    $(package)_config_opts+= -DCMAKE_FIND_ROOT_PATH="$(chia_bls_native_prefix)"
    $(package)_config_opts+= -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY
    # RELIC replaces CMAKE_C_FLAGS after CMake compiler detection. CMake
    # can classify the include passed during detection as implicit and
    # omit it later, causing the system DLL header to win. Carry the
    # pinned include explicitly in RELIC's final COMP flags.
    $(package)_config_opts+= -DCOMP:STRING="-O3 -funroll-loops -fomit-frame-pointer -I$(chia_bls_native_prefix)/include"
    $(package)_config_opts+= -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DCMAKE_VERBOSE_MAKEFILE=ON
  else
    $(package)_config_opts+= -DCMAKE_PREFIX_PATH=$($(package)_staging_dir)/$(host_prefix)
  endif
  # Namespace RELIC symbols (including bn_init) away from OpenSSL.
  $(package)_config_opts+= -DLABEL=yerbas_bls
  $(package)_config_opts+= -DSTLIB=ON -DSHLIB=OFF -DSTBIN=ON
  $(package)_config_opts_linux=-DOPSYS=LINUX -DCMAKE_SYSTEM_NAME=Linux
  $(package)_config_opts_darwin=-DOPSYS=MACOSX -DCMAKE_SYSTEM_NAME=Darwin
  $(package)_config_opts_mingw32=-DOPSYS=WINDOWS -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SHARED_LIBRARY_LINK_C_FLAGS="" -DCMAKE_SHARED_LIBRARY_LINK_CXX_FLAGS=""
  $(package)_config_opts_i686+= -DWSIZE=32
  $(package)_config_opts_x86_64+= -DWSIZE=64
  $(package)_config_opts_arm+= -DWSIZE=32
  $(package)_config_opts_armv7l+= -DWSIZE=32
  $(package)_config_opts_debug=-DDEBUG=ON -DCMAKE_BUILD_TYPE=Debug

  ifneq ($(darwin_native_toolchain),)
    $(package)_config_opts_darwin+= -DCMAKE_AR="$(host_prefix)/native/bin/$($(package)_ar)"
    $(package)_config_opts_darwin+= -DCMAKE_RANLIB="$(host_prefix)/native/bin/$($(package)_ranlib)"
  endif
endef

ifeq ($(AUSTRA_WINDOWS_NATIVE),1)
define $(package)_config_cmds
  test -f "$(chia_bls_native_prefix)/include/gmp.h" && \
  test -f "$(chia_bls_native_prefix)/lib/libgmp.a" && \
  printf '%s\n' '#include <gmp.h>' '#if __GMP_LIBGMP_DLL' '#error GMP header must describe the pinned static library' '#endif' 'int main(void) { mpz_t x; mpz_init_set_ui(x, 42); int ok = mpz_cmp_ui(x, 42) == 0; mpz_clear(x); return !ok; }' | \
    "$($(package)_cc)" -I"$(chia_bls_native_prefix)/include" -x c - -x none "$(chia_bls_native_prefix)/lib/libgmp.a" -o gmp-static-probe.exe && \
  ./gmp-static-probe.exe && \
  rm gmp-static-probe.exe && \
  export CC="$($(package)_cc)" && \
  export CXX="$($(package)_cxx)" && \
  export CFLAGS="$(subst $(host_prefix),$(chia_bls_native_prefix),$($(package)_cflags) $($(package)_cppflags))" && \
  export CXXFLAGS="$(subst $(host_prefix),$(chia_bls_native_prefix),$($(package)_cxxflags) $($(package)_cppflags))" && \
  export LDFLAGS="$(subst $(host_prefix),$(chia_bls_native_prefix),$($(package)_ldflags))" && \
  mkdir -p build && cd build && \
  $($(package)_cmake) $($(package)_generator) ../ $($(package)_config_opts) && \
  grep -Fx 'GMP_INCLUDE_DIR:PATH=$(chia_bls_native_prefix)/include' CMakeCache.txt && \
  grep -Fx 'GMP_LIBRARIES:FILEPATH=$(chia_bls_native_prefix)/lib/libgmp.a' CMakeCache.txt && \
  grep -E '^C_FLAGS = .* -I' contrib/relic/src/CMakeFiles/relic_s_yerbas_bls.dir/flags.make && \
  grep '^C_FLAGS = ' contrib/relic/src/CMakeFiles/relic_s_yerbas_bls.dir/flags.make | grep -F -- '-I$(chia_bls_native_prefix)/include' && \
  echo AUSTRABYTE_WINDOWS_PINNED_STATIC_GMP=1
endef
else
define $(package)_config_cmds
  export CC="$($(package)_cc)" && \
  export CXX="$($(package)_cxx)" && \
  export CFLAGS="$($(package)_cflags) $($(package)_cppflags)" && \
  export CXXFLAGS="$($(package)_cxxflags) $($(package)_cppflags)" && \
  export LDFLAGS="$($(package)_ldflags)" && \
  mkdir -p build && cd build && \
  $($(package)_cmake) $($(package)_generator) ../ $($(package)_config_opts)
endef
endif

ifeq ($(AUSTRA_WINDOWS_NATIVE),1)
define $(package)_build_cmds
  cd build && \
  $(MAKE) $($(package)_build_opts) && \
  "$($(package)_nm)" -u contrib/relic/lib/librelic_s_yerbas_bls.a > relic-undefined-symbols.txt && \
  if grep -E '__imp_+gmp(n|z|q|f)_' relic-undefined-symbols.txt; then \
    echo "RELIC still imports GMP DLL symbols" >&2; exit 1; \
  fi && \
  echo AUSTRABYTE_WINDOWS_RELIC_STATIC_GMP=1
endef
else
define $(package)_build_cmds
  cd build && \
  $(MAKE) $($(package)_build_opts)
endef
endif

define $(package)_stage_cmds
  cd build && \
  $(MAKE) install
endef
