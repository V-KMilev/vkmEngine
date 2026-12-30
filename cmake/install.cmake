# Installs the SDK, which is what games are built with, and lays the build tree out in the same way (docs/tools/building.md, "Installing an SDK").

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(${CMAKE_CURRENT_LIST_DIR}/compiler_runtime.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/licenses.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/engine_json.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/sdk_readme.cmake)

# The folder of the CMake package a module builds against, in the build tree and in an install.
set(VKM_PACKAGE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/${PROJECT_NAME})

# A folder that an install script reads must be absolute, because the script would resolve a relative one against the build tree. A backslash is an escape inside the script.
macro(vkm_install_source_dir variable)
    if(${variable})
        if(NOT IS_ABSOLUTE "${${variable}}")
            message(FATAL_ERROR "${variable} must be an absolute path, not '${${variable}}'")
        endif()
        file(TO_CMAKE_PATH "${${variable}}" ${variable})
    endif()
endmacro()

# A project links only vkm_core. CMake does not export a target without its dependencies, not even without the private ones.
set(_vkm_exported
    glm
    glm-header-only
    glfw
    vkm_log
    vkm_platform
    nlohmann_json
    miniaudio
    vkm_audio
    vkm_network
    vkm_physics
)
if(VKM_PROFILER)
    list(APPEND _vkm_exported TracyClient)
endif()

# Into bin/ beside the hosts, where Windows and the rpath look for them.
install(TARGETS vkm_core ${_vkm_exported}
    EXPORT  ${PROJECT_NAME}Targets
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_BINDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

# The hosts load these, but a project never links them, so they ship as files and not as imported targets.
install(TARGETS vkm_render vkm_opengl
    LIBRARY DESTINATION ${CMAKE_INSTALL_BINDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

# The shipping engine that an SDK carries for `vkm package`: a VKM_SHIPPING build tree of this source, installed whole into <prefix>/VKM_SHIPPING_FOLDER.
set(VKM_SHIPPING_ENGINE "" CACHE PATH "A VKM_SHIPPING build tree whose engine the SDK carries")
set(VKM_SHIPPING_FOLDER shipping)
vkm_install_source_dir(VKM_SHIPPING_ENGINE)
if(VKM_SHIPPING_ENGINE AND NOT VKM_SHIPPING)
    install(CODE "
        execute_process(
            COMMAND \"${CMAKE_COMMAND}\" --install \"${VKM_SHIPPING_ENGINE}\"
                --prefix \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${VKM_SHIPPING_FOLDER}\"
            RESULT_VARIABLE _vkm_shipping_installed
        )
        if(_vkm_shipping_installed)
            message(FATAL_ERROR \"The shipping engine in ${VKM_SHIPPING_ENGINE} did not install\")
        endif()
    ")
endif()

# Laid out as the include path has them ("ecs/scene.h").
install(DIRECTORY ${CMAKE_SOURCE_DIR}/src/engine/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.h"
)

# Every third-party header that the engine's public headers include.
install(DIRECTORY ${CMAKE_SOURCE_DIR}/modules/glm/glm
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.hpp" PATTERN "*.h" PATTERN "*.inl"
)
install(DIRECTORY ${CMAKE_SOURCE_DIR}/modules/json/single_include/nlohmann
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

# The libraries' public headers, without each library's private detail/. Nothing a project can reach names a graphics or a window API.
foreach(_vkm_library Log Platform Audio Network Physics)
    string(TOLOWER ${_vkm_library} _vkm_folder)
    install(DIRECTORY ${CMAKE_SOURCE_DIR}/modules/vkm${_vkm_library}/vkm_${_vkm_folder}
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        FILES_MATCHING PATTERN "*.h"
        PATTERN "detail" EXCLUDE
        PATTERN "glfw_api.h" EXCLUDE     # for code that links glfw itself, which a game never does
        PATTERN "windows_api.h" EXCLUDE  # for the library's sources and glfw_api.h
    )
endforeach()

# Tracy.hpp includes "../common/..." and "../client/...", so the three folders stay side by side.
if(VKM_PROFILER)
    install(DIRECTORY
        ${CMAKE_SOURCE_DIR}/modules/tracy/public/tracy
        ${CMAKE_SOURCE_DIR}/modules/tracy/public/client
        ${CMAKE_SOURCE_DIR}/modules/tracy/public/common
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/tracy
        FILES_MATCHING PATTERN "*.h" PATTERN "*.hpp"
    )
endif()

vkm_compiler_runtime(_vkm_compiler_runtime _vkm_runtime_licenses)
install(FILES ${_vkm_compiler_runtime} DESTINATION ${CMAKE_INSTALL_BINDIR})

# Every install carries the licenses, a shipping engine inside an SDK too.
set(_vkm_licenses ${CMAKE_BINARY_DIR}/licenses)
vkm_gather_licenses(${_vkm_licenses} ${_vkm_runtime_licenses})
install(DIRECTORY ${_vkm_licenses} DESTINATION .)

# The Python the SDK runs vkm with, as `vkm toolchain python --dir` leaves it. Without it, vkm runs with the system's.
set(VKM_PYTHON "" CACHE PATH "The pinned Python an SDK carries, unpacked")
vkm_install_source_dir(VKM_PYTHON)

# The names of what the tools write into a project, which vkm reads too.
set(_vkm_generated_file ${CMAKE_SOURCE_DIR}/tools/generated.txt)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_vkm_generated_file})
file(STRINGS ${_vkm_generated_file} _vkm_generated REGEX "^[^#]")
list(TRANSFORM _vkm_generated REPLACE "^/|/$" "")

# A shipping engine installs only into an SDK's VKM_SHIPPING_FOLDER, and `vkm package` takes the data and the tool below from the SDK's root.
if(NOT VKM_SHIPPING)
    install(DIRECTORY ${CMAKE_SOURCE_DIR}/${VKM_SHADERS_FOLDER} DESTINATION .)

    # The cook this tree builds cooks the engine's own folder (vkm_cook --engine) into the tree's own cooked folder, because every tree of one source cooks it separately. The cook's table is touched afterwards, because a cook that changed nothing writes nothing.
    if(CMAKE_CROSSCOMPILING AND NOT CMAKE_CROSSCOMPILING_EMULATOR)
        message(FATAL_ERROR "A cross build cooks the engine's folder with the cook it builds: name what runs that program here as CMAKE_CROSSCOMPILING_EMULATOR in the toolchain file")
    endif()
    file(GLOB_RECURSE _vkm_engine_sources CONFIGURE_DEPENDS
        ${CMAKE_SOURCE_DIR}/${VKM_ASSETS_FOLDER}/*
        ${CMAKE_SOURCE_DIR}/${VKM_SHADERS_FOLDER}/*
    )
    set(_vkm_engine_table ${CMAKE_BINARY_DIR}/${VKM_COOKED_FOLDER}/${VKM_TABLE_FILE})
    add_custom_command(
        OUTPUT  ${_vkm_engine_table}
        COMMAND vkm_cook_app --engine
        COMMAND ${CMAKE_COMMAND} -E touch_nocreate ${_vkm_engine_table}
        DEPENDS vkm_cook_app ${_vkm_engine_sources}
        COMMENT "Cooking the engine's own folder"
        VERBATIM
    )
    add_custom_target(vkm_engine_assets ALL DEPENDS ${_vkm_engine_table})

    # The SDK keeps the engine's own assets and their cook in its folder as a project keeps its own.
    install(DIRECTORY ${CMAKE_SOURCE_DIR}/${VKM_ASSETS_FOLDER} DESTINATION .)
    install(DIRECTORY ${CMAKE_BINARY_DIR}/${VKM_COOKED_FOLDER} DESTINATION .)

    # What `vkm new` copies, without the files that running a project writes.
    set(_vkm_skip "")
    foreach(_vkm_name ${_vkm_generated})
        list(APPEND _vkm_skip REGEX "/(templates|examples)/[^/]+/${_vkm_name}$" EXCLUDE)
    endforeach()
    install(DIRECTORY ${CMAKE_SOURCE_DIR}/templates ${CMAKE_SOURCE_DIR}/examples DESTINATION . ${_vkm_skip})

    # The manual, which the examples, the templates and the headers name by its path. Its pages link CONTRIBUTING.md and CHANGELOG.md, which `vkm update` names too, and none shows a picture.
    install(DIRECTORY ${CMAKE_SOURCE_DIR}/docs DESTINATION . PATTERN "api" EXCLUDE PATTERN "pictures" EXCLUDE)

    install(FILES ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/CONTRIBUTING.md ${CMAKE_SOURCE_DIR}/CHANGELOG.md DESTINATION .)
    vkm_write_sdk_readme(${CMAKE_BINARY_DIR}/install/README.md)
    install(FILES ${CMAKE_BINARY_DIR}/install/README.md DESTINATION .)

    # The command a person runs is at the root. The program behind it, and the files it reads, are in bin/.
    install(PROGRAMS ${CMAKE_SOURCE_DIR}/tools/vkm DESTINATION .)
    if(WIN32)
        install(PROGRAMS ${CMAKE_SOURCE_DIR}/tools/vkm.cmd DESTINATION .)
    endif()
    install(PROGRAMS ${CMAKE_SOURCE_DIR}/tools/vkm.py DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(DIRECTORY ${CMAKE_SOURCE_DIR}/tools/vkmcli
        DESTINATION ${CMAKE_INSTALL_BINDIR}
        FILES_MATCHING PATTERN "*.py"
    )
    install(FILES
        ${CMAKE_SOURCE_DIR}/tools/toolchain.json
        ${CMAKE_SOURCE_DIR}/tools/utf8.manifest
        ${_vkm_generated_file}
        DESTINATION ${CMAKE_INSTALL_BINDIR}
    )

    # Leave out what vkm never imports.
    if(VKM_PYTHON)
        install(DIRECTORY ${VKM_PYTHON}/
            DESTINATION python
            USE_SOURCE_PERMISSIONS
            PATTERN "include" EXCLUDE
            PATTERN "share" EXCLUDE
            PATTERN "Scripts" EXCLUDE
            PATTERN "pkgconfig" EXCLUDE
            PATTERN "site-packages" EXCLUDE
            PATTERN "ensurepip" EXCLUDE
            PATTERN "idlelib" EXCLUDE
            PATTERN "tkinter" EXCLUDE
            PATTERN "turtledemo" EXCLUDE
            REGEX "/(tcl|tk|itcl|thread)[0-9.]*$" EXCLUDE
            REGEX "/(lib)?(tcl|tk)[^/]*\\.(so|dll)$" EXCLUDE
            REGEX "/_tkinter[^/]*$" EXCLUDE
        )
    endif()
endif()

install(EXPORT ${PROJECT_NAME}Targets
    FILE        ${PROJECT_NAME}Targets.cmake
    NAMESPACE   ${PROJECT_NAME}::
    DESTINATION ${VKM_PACKAGE_DIR}
)

# The build tree is a complete package too, so a project can build against the engine before anything is installed.
set(_vkm_tree_package ${CMAKE_BINARY_DIR}/${VKM_PACKAGE_DIR})

export(EXPORT ${PROJECT_NAME}Targets
    FILE      ${_vkm_tree_package}/${PROJECT_NAME}Targets.cmake
    NAMESPACE ${PROJECT_NAME}::
)

# Written into the build tree's package and installed from there, because neither file names a path.
configure_file(
    ${CMAKE_SOURCE_DIR}/cmake/vkmEngineConfig.cmake.in
    ${_vkm_tree_package}/${PROJECT_NAME}Config.cmake
    @ONLY
)
configure_file(
    ${CMAKE_SOURCE_DIR}/cmake/gameplay_module.cmake
    ${_vkm_tree_package}/gameplay_module.cmake
    COPYONLY
)

# For a project that gives find_package a version. vkm_check_engine_version checks the one in project.json.
write_basic_package_version_file(
    ${_vkm_tree_package}/${PROJECT_NAME}ConfigVersion.cmake
    VERSION       ${PROJECT_VERSION}
    COMPATIBILITY SameMinorVersion
)

install(FILES
    ${_vkm_tree_package}/${PROJECT_NAME}Config.cmake
    ${_vkm_tree_package}/${PROJECT_NAME}ConfigVersion.cmake
    ${_vkm_tree_package}/gameplay_module.cmake
    DESTINATION ${VKM_PACKAGE_DIR}
)

vkm_write_engine_json()
