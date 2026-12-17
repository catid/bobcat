find_package(Threads REQUIRED)

add_executable(bench_bobcat bench_bobcat.cpp)
target_link_libraries(bench_bobcat PRIVATE bobcat Threads::Threads ${CMAKE_DL_LIBS})
target_include_directories(bench_bobcat PRIVATE "${CMAKE_SOURCE_DIR}/include")

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(bench_bobcat PRIVATE
        -O3
        -fno-lto
        -Wall
        -Wextra
        -Wpedantic
    )
    if(BOBCAT_WARNINGS_AS_ERRORS)
        target_compile_options(bench_bobcat PRIVATE -Werror)
    endif()
    target_link_options(bench_bobcat PRIVATE -fno-lto)
endif()

# Optional live OSS library discovery (zero mandatory external dependencies)
find_path(BOBCAT_BENCH_LIBFEC_INC NAMES fec.h)
find_library(BOBCAT_BENCH_LIBFEC_LIB NAMES fec)
if(BOBCAT_BENCH_LIBFEC_INC AND BOBCAT_BENCH_LIBFEC_LIB)
    message(STATUS "bench_bobcat: enabling live libfec baseline (${BOBCAT_BENCH_LIBFEC_LIB})")
    target_compile_definitions(bench_bobcat PRIVATE BOBCAT_BENCH_HAVE_LIBFEC=1)
    target_include_directories(bench_bobcat PRIVATE "${BOBCAT_BENCH_LIBFEC_INC}")
    target_link_libraries(bench_bobcat PRIVATE "${BOBCAT_BENCH_LIBFEC_LIB}")
endif()

find_path(BOBCAT_BENCH_LIBCORRECT_INC NAMES correct.h)
find_library(BOBCAT_BENCH_LIBCORRECT_LIB NAMES correct)
if(BOBCAT_BENCH_LIBCORRECT_INC AND BOBCAT_BENCH_LIBCORRECT_LIB)
    message(STATUS "bench_bobcat: enabling live libcorrect baseline (${BOBCAT_BENCH_LIBCORRECT_LIB})")
    target_compile_definitions(bench_bobcat PRIVATE BOBCAT_BENCH_HAVE_LIBCORRECT=1)
    target_include_directories(bench_bobcat PRIVATE "${BOBCAT_BENCH_LIBCORRECT_INC}")
    target_link_libraries(bench_bobcat PRIVATE "${BOBCAT_BENCH_LIBCORRECT_LIB}")
endif()
