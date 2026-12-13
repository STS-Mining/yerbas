package=boost
$(package)_version=1_92_0
$(package)_download_path=https://archives.boost.io/release/$(subst _,.,$($(package)_version))/source/
$(package)_file_name=$(package)_$($(package)_version).tar.bz2
$(package)_sha256_hash=5c1d40cb8e19adbf740a4ec2da35b3e58f3f5804b1dce44deb53df72193cbc6c

define $(package)_set_vars
$(package)_config_opts_release=variant=release
$(package)_config_opts_debug=variant=debug
$(package)_config_opts=--layout=tagged --user-config=user-config.jam
$(package)_config_opts+=threading=multi link=static -sNO_BZIP2=1 -sNO_ZLIB=1
# Restrict both stage and install, not just bootstrap (which only builds b2).
$(package)_config_opts+=--with-chrono --with-filesystem --with-program_options --with-thread --with-test

$(package)_config_opts_linux=threadapi=pthread runtime-link=shared
$(package)_config_opts_darwin=--toolset=clang-darwin runtime-link=shared
$(package)_config_opts_mingw32=binary-format=pe target-os=windows threadapi=win32 runtime-link=static

$(package)_config_opts_x86_64_mingw32=address-model=64
$(package)_config_opts_i686_mingw32=address-model=32
$(package)_config_opts_i686_linux=address-model=32 architecture=x86

$(package)_toolset_$(host_os)=gcc
$(package)_archiver_$(host_os)=$($(package)_ar)
$(package)_toolset_darwin=clang-darwin

$(package)_config_libraries=chrono,filesystem,program_options,thread,test

# Common flags for all platforms
$(package)_cxxflags=-std=c++17 -fvisibility=hidden

# macOS-only compatibility flags
$(package)_cxxflags_darwin=-Wno-enum-constexpr-conversion

$(package)_cxxflags_linux=-fPIC
endef

# Native B2 is a Windows executable, not an MSYS shell program. Paths
# embedded in Jam configuration are not converted by MSYS argument
# translation. Resolve the actual UCRT64 executables (including .exe)
# and convert the dependency paths before writing the native configuration.
ifeq ($(AUSTRA_WINDOWS_NATIVE),1)
boost_native_bin := $(shell cygpath -m "$(MINGW_PREFIX)/bin")
boost_native_prefix := $(shell cygpath -m "$(host_prefix)")
boost_native_staging_prefix = $(shell cygpath -m "$(boost_staging_prefix_dir)")
boost_native_cppflags = $(subst $(host_prefix),$(boost_native_prefix),$(boost_cppflags))
boost_native_ldflags = $(subst $(host_prefix),$(boost_native_prefix),$(boost_ldflags))

define $(package)_preprocess_cmds
  test -x "$(boost_native_bin)/g++.exe" && \
  test -x "$(boost_native_bin)/ar.exe" && \
  test -x "$(boost_native_bin)/strip.exe" && \
  test -x "$(boost_native_bin)/ranlib.exe" && \
  test -x "$(boost_native_bin)/windres.exe" && \
  printf '%s\n' 'using gcc : : "$(boost_native_bin)/g++.exe" : <cxxflags>"$(boost_cxxflags) $(boost_cxxflags_$(host_os)) $(boost_native_cppflags)" <linkflags>"$(boost_native_ldflags)" <archiver>"$(boost_native_bin)/ar.exe" <striper>"$(boost_native_bin)/strip.exe" <ranlib>"$(boost_native_bin)/ranlib.exe" <rc>"$(boost_native_bin)/windres.exe" : ;' > user-config.jam && \
  cat user-config.jam
endef

else
define $(package)_preprocess_cmds
  echo "using $(boost_toolset_$(host_os)) : : $($(package)_cxx) : <cxxflags>\"$($(package)_cxxflags) $($(package)_cxxflags_$(host_os)) $($(package)_cppflags)\" <linkflags>\"$($(package)_ldflags)\" <archiver>\"$(boost_archiver_$(host_os))\" <striper>\"$(host_STRIP)\" <ranlib>\"$(host_RANLIB)\" <rc>\"$(host_WINDRES)\" : ;" > user-config.jam
endef
endif

define $(package)_config_cmds
  ./bootstrap.sh --without-icu --with-libraries=$(boost_config_libraries)
endef

ifeq ($(AUSTRA_WINDOWS_NATIVE),1)
define $(package)_build_cmds
  ./b2 --debug-configuration -d2 -j2 -d1 --prefix="$(boost_native_staging_prefix)" $($(package)_config_opts) stage
endef

define $(package)_stage_cmds
  ./b2 -d0 -j4 --prefix="$(boost_native_staging_prefix)" $($(package)_config_opts) install
endef
else
define $(package)_build_cmds
  ./b2 -d2 -j2 -d1 --prefix=$($(package)_staging_prefix_dir) $($(package)_config_opts) stage
endef

define $(package)_stage_cmds
  ./b2 -d0 -j4 --prefix=$($(package)_staging_prefix_dir) $($(package)_config_opts) install
endef
endif
