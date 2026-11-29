# Embed the content packs in the library as bytes (a string literal would hit
# MSVC's length limit). Re-runs automatically when a JSON file changes.
foreach(_pack species phonology culture diseases techniques goods religions)
    string(TOUPPER "${_pack}" _PACK)
    set(_file "${PROJECT_SOURCE_DIR}/data/${_pack}.json")
    file(READ "${_file}" _hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," HISTSIM_${_PACK}_BYTES "${_hex}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_file}")
endforeach()
configure_file(src/content_data.cpp.in "${CMAKE_CURRENT_BINARY_DIR}/generated/content_data.cpp" @ONLY)
# Earth's relief on the level-7 grid (tools/bake_earth.cpp), for Earth worlds.
set(_earth "${PROJECT_SOURCE_DIR}/data/earth/elevation_l7.bin")
file(READ "${_earth}" _hex HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," HISTSIM_EARTH_BYTES "${_hex}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_earth}")
configure_file(src/earth_data.cpp.in "${CMAKE_CURRENT_BINARY_DIR}/generated/earth_data.cpp" @ONLY)

add_library(histsim
    "${CMAKE_CURRENT_BINARY_DIR}/generated/content_data.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/earth_data.cpp"
    src/content.cpp
    src/figures.cpp
    src/grid.cpp
    src/interventions.cpp
    src/json.cpp
    src/language.cpp
    src/parallel.cpp
    src/systems/conditions.cpp
    src/systems/contacts.cpp
    src/systems/culture.cpp
    src/systems/disease.cpp
    src/systems/economy.cpp
    src/systems/farming.cpp
    src/systems/polity.cpp
    src/systems/religion.cpp
    src/systems/bondage.cpp
    src/systems/technology.cpp
    src/systems/war.cpp
    src/systems/diplomacy.cpp
    src/rng.cpp
    src/scheduler.cpp
    src/simulation.cpp
    src/state.cpp
    src/world.cpp
    src/systems/climate.cpp
    src/systems/people.cpp
)
add_library(histsim::histsim ALIAS histsim)

target_include_directories(histsim PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)

target_compile_features(histsim PUBLIC cxx_std_20)
find_package(Threads REQUIRED)
target_link_libraries(histsim PRIVATE histsim_flags PUBLIC Threads::Threads)
# The Godot extension is a shared library that links this one.
set_target_properties(histsim PROPERTIES POSITION_INDEPENDENT_CODE ON)
