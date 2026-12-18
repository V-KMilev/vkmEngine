# Paintball: a walled yard, first person, first to 10 hits. Online through vkm_server, offline a practice yard.
# Configured alone it finds the engine, as a project made by `vkm new` does.
cmake_minimum_required(VERSION 3.28)
project(Paintball LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL)
    find_package(vkmEngine REQUIRED)
endif()

vkm_add_gameplay_module(paintball_module)
