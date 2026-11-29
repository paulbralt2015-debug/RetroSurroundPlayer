cmake_minimum_required(VERSION 3.24)
project(RetroSurroundPlayer VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Multimedia MultimediaWidgets)
find_package(FFMPEG REQUIRED)

add_executable(RetroSurroundPlayer
    src/main.cpp
    src/MainWindow.h
    src/MainWindow.cpp
    src/Ac3Passthrough.h
    src/Ac3Passthrough.cpp
    src/PcmAudioDevice.h
    src/PcmAudioDevice.cpp
    src/SurroundProcessor.h
    src/SurroundProcessor.cpp
    src/MatrixSurroundDecoder.h
    src/MatrixSurroundDecoder.cpp
    src/DynamicRangeProcessor.h
    src/DynamicRangeProcessor.cpp
    src/FfmpegAudioDecoder.h
    src/FfmpegAudioDecoder.cpp
)

target_include_directories(RetroSurroundPlayer PRIVATE ${FFMPEG_INCLUDE_DIRS})
target_link_directories(RetroSurroundPlayer PRIVATE ${FFMPEG_LIBRARY_DIRS})
target_link_libraries(RetroSurroundPlayer PRIVATE
    Qt6::Widgets
    Qt6::Multimedia
    Qt6::MultimediaWidgets
    ${FFMPEG_LIBRARIES}
    swresample
)

# FFmpeg decodes compressed audio to float PCM; a buffered PCM stream feeds
# Qt's Windows audio output. Matrix surround remains experimental.
# Matrix surround processing remains experimental and is not Dolby-certified.

if(WIN32)
    target_link_libraries(RetroSurroundPlayer PRIVATE ole32 uuid)
endif()
