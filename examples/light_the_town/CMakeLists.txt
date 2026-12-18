# Light the Town: light a square's lamps at dusk, then the harbor's at night, against the clock.
# Configured alone it finds the engine, as a project made by `vkm new` does.
cmake_minimum_required(VERSION 3.28)
project(LightTheTown LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL)
    find_package(vkmEngine REQUIRED)
endif()

vkm_add_gameplay_module(light_the_town_module)
