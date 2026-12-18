# CPack packs the whole install into one archive, such as vkmEngine-1.0.0-linux-x64-gcc. The name says what it runs on, as `vkm package` does (platform_tag in tools/vkmcli/shell.py), and which compiler a game's code must be built with.
string(TOLOWER "${CMAKE_SYSTEM_NAME}" _vkm_system)
string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _vkm_machine)
if(_vkm_machine MATCHES "^(x86_64|amd64)$")
    set(_vkm_machine x64)
elseif(_vkm_machine STREQUAL "aarch64")
    set(_vkm_machine arm64)
endif()
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set(_vkm_compiler gcc)
else()
    string(TOLOWER "${CMAKE_CXX_COMPILER_ID}" _vkm_compiler)
endif()
set(CPACK_PACKAGE_FILE_NAME "vkmEngine-${PROJECT_VERSION}-${_vkm_system}-${_vkm_machine}-${_vkm_compiler}")

if(WIN32)
    set(CPACK_GENERATOR ZIP)
else()
    set(CPACK_GENERATOR TXZ)
endif()

# Compress on every core.
set(CPACK_THREADS 0)

include(CPack)
