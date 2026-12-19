file(GLOB_RECURSE PI_SOURCES  src/pi/*.cpp)
file(GLOB_RECURSE CA_SOURCES  src/coreaudio/*.cpp)
file(GLOB_RECURSE MM_SOURCES  src/coreaudio/*.mm)   # Objective-C++ (AVAudioSession)

add_library(${PROJECT_NAME} STATIC
    ${PI_SOURCES}
    ${CA_SOURCES}
    ${MM_SOURCES}
)

target_link_libraries(${PROJECT_NAME}
    vector_math
    "-framework AudioToolbox"
    "-framework AudioUnit"
    "-framework AVFoundation"
    "-framework CoreAudio"
    "-framework Foundation"
)

target_include_directories(${PROJECT_NAME} PRIVATE
    ${PROJECT_SOURCE_DIR}/inc
    ${PROJECT_SOURCE_DIR}/src
    ${dr_libs_SOURCE_DIR}
    ${stb_SOURCE_DIR}
)

target_compile_definitions(${PROJECT_NAME} PRIVATE
    CAMPELLO_AUDIO_BACKEND_COREAUDIO
    CAMPELLO_AUDIO_IOS
)
