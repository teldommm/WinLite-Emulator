file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders.inc" shader_entries REGEX "^AIFG_SHADER\\(")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS Shaders.inc)
set(shader_headers)
set(shader_includes "")
foreach(entry IN LISTS shader_entries)
    string(REGEX REPLACE "^AIFG_SHADER\\(([a-zA-Z0-9_]+),.*" "\\1" name "${entry}")
    set(input "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${name}.spv")
    set(header "${CMAKE_CURRENT_BINARY_DIR}/${name}.inc")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${CMAKE_COMMAND}" "-DINPUT_FILE=${input}" "-DOUTPUT_FILE=${header}"
            "-DSHADER_NAME=${name}" -P "${CMAKE_CURRENT_SOURCE_DIR}/EmbedShader.cmake"
        DEPENDS "${input}" "${CMAKE_CURRENT_SOURCE_DIR}/EmbedShader.cmake"
        VERBATIM)
    list(APPEND shader_headers "${header}")
    string(APPEND shader_includes "#include \"${name}.inc\"\n")
endforeach()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ShaderData.inc" CONTENT "${shader_includes}")

add_library(winlite_aifg STATIC Pipelines.cpp FeaturePyramid.cpp Interpolation.cpp FrameGenerator.cpp Pacer.cpp RendererFrameGeneration.cpp ${shader_headers})
target_compile_features(winlite_aifg PUBLIC cxx_std_17)
target_include_directories(winlite_aifg PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
set_target_properties(winlite_aifg PROPERTIES POSITION_INDEPENDENT_CODE ON)
