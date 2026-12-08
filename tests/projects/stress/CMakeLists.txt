# The stress project, which the determinism tests hash. Configured by itself it finds the engine, as a project made by `vkm new` does.
cmake_minimum_required(VERSION 3.28)
project(Stress LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL)
    find_package(vkmEngine REQUIRED)
endif()

vkm_add_gameplay_module(stress_module)
