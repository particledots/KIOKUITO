# The KIOKUITO audio engine. Plain C++17, no JUCE, no plugin code. Later plugins can reuse this folder (tape memory in
# chunks, tape reader, deck, loop files).

find_package(Threads REQUIRED)
add_library(kiokuito_engine STATIC
    src/TapeMemory.cpp
    src/Deck.cpp
    src/Engine.cpp
    src/LoopFile.cpp
    src/LoopLibrary.cpp
)
target_include_directories(kiokuito_engine PUBLIC include)
target_compile_features(kiokuito_engine PUBLIC cxx_std_17)
target_link_libraries(kiokuito_engine PUBLIC Threads::Threads)
if(NOT MSVC)
    target_compile_options(kiokuito_engine PRIVATE -O3 -Wall -Wextra)
    set_source_files_properties(src/Deck.cpp PROPERTIES COMPILE_OPTIONS "-fno-math-errno;-fassociative-math;-fno-signed-zeros;-fno-trapping-math")
endif()

if(KIOKUITO_BUILD_TESTS)
    add_executable(kiokuito_engine_test tests/engine_test.cpp)
    target_link_libraries(kiokuito_engine_test PRIVATE kiokuito_engine)
    add_test(NAME engine COMMAND kiokuito_engine_test)
    add_executable(kiokuito_file_test tests/file_test.cpp)
    target_link_libraries(kiokuito_file_test PRIVATE kiokuito_engine)
    add_test(NAME files COMMAND kiokuito_file_test)
    add_executable(kiokuito_reader_test tests/reader_test.cpp)
    target_link_libraries(kiokuito_reader_test PRIVATE kiokuito_engine)
    add_test(NAME reader COMMAND kiokuito_reader_test)
endif()
