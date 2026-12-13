include_guard(GLOBAL)
add_library(winlite_descriptor STATIC "${CMAKE_CURRENT_LIST_DIR}/ludashix11/base/owned_descriptor.cpp")
target_include_directories(winlite_descriptor PUBLIC "${CMAKE_CURRENT_LIST_DIR}/ludashix11")
target_compile_features(winlite_descriptor PRIVATE cxx_std_17)
set_target_properties(winlite_descriptor PROPERTIES POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
