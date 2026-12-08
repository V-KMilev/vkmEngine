# Paintball: a walled yard, first person. Ten hits put a player out, and whoever lands the last one gets the point. Online through vkm_server or hosted from the menu, offline a practice range. Configured alone it finds the engine, as a project made by `vkm new` does.
cmake_minimum_required(VERSION 3.28)
project(Paintball LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL)
    find_package(vkmEngine REQUIRED)
endif()

vkm_add_gameplay_module(paintball_module)
