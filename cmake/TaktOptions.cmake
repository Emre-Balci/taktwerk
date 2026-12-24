# Interface target carrying the project's compiler policy. Link it PRIVATE to apply the same
# warnings and code-generation rules to your own targets:
#   target_link_libraries(my_app PRIVATE takt::takt takt::options)

add_library(takt_options INTERFACE)
add_library(takt::options ALIAS takt_options)

if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    # /W4 plus the off-by-default warnings closest to the GCC/Clang set below. Headers included with
    # <...> (the standard library, the Windows SDK) are external and are not checked.
    set(TAKT_MSVC_WARNINGS
        /W4
        /w14061  # enumerator not handled by a case label (-Wswitch-enum)
        /w14062  # enumerator not handled in a switch without default (-Wswitch)
        /w14242  # conversion with possible loss of data (-Wconversion)
        /w14254  # bit-field conversion with possible loss of data (-Wconversion)
        /w14263  # member function hides a virtual function (-Woverloaded-virtual)
        /w14265  # virtual functions but a non-virtual destructor (-Wnon-virtual-dtor)
        /w14287  # unsigned/negative constant mismatch
        /w14296  # comparison that is always true or false (-Wtype-limits)
        /w14365  # signed/unsigned conversion (-Wsign-conversion)
        /w14388  # signed/unsigned comparison (-Wsign-compare)
        /w14668  # undefined macro in #if (-Wundef)
        /w14826  # sign-extending conversion
        /w15038  # members initialised out of declaration order (-Wreorder)
        /w15262  # implicit fall-through (-Wimplicit-fallthrough)
        /wd4324  # the padding that alignas(kCacheLineSize) adds is intended
        /external:anglebrackets
        /external:W0)

    target_compile_options(takt_options INTERFACE
        ${TAKT_MSVC_WARNINGS}
        $<$<BOOL:${TAKT_WARNINGS_AS_ERRORS}>:/WX>
        /permissive-
        /Zc:__cplusplus
        /utf-8
        # Floating point: /fp:precise never contracts a*b+c into FMA (MSVC 19.30, i.e. VS 2022, and
        # later), so results are identical across optimisation levels. /fp:fast is rejected in
        # core/config.hpp.
        /fp:precise
        $<$<NOT:$<BOOL:${TAKT_ENABLE_EXCEPTIONS}>>:/EHs-c->
        $<$<NOT:$<BOOL:${TAKT_ENABLE_EXCEPTIONS}>>:/GR->)
    # Without exceptions, the standard library must not use them either (it would warn, C4530).
    target_compile_definitions(takt_options INTERFACE
        $<$<NOT:$<BOOL:${TAKT_ENABLE_EXCEPTIONS}>>:_HAS_EXCEPTIONS=0>)
else()
    set(TAKT_WARNINGS
        -Wall
        -Wextra
        -Wpedantic
        -Wconversion
        -Wsign-conversion
        -Wshadow
        -Wold-style-cast
        -Wcast-align
        -Wcast-qual
        -Wdouble-promotion
        -Wfloat-equal
        -Wnull-dereference
        -Wundef
        -Wnon-virtual-dtor
        -Woverloaded-virtual
        -Wswitch-enum
        -Wimplicit-fallthrough
        -Wformat=2
        -Wmissing-declarations
        -Wvla)

    # Clang 20 and later check the functions marked with TAKT_NONBLOCKING (core/config.hpp).
    include(CheckCXXCompilerFlag)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        check_cxx_compiler_flag(-Wfunction-effects TAKT_HAS_FUNCTION_EFFECTS)
        if(TAKT_HAS_FUNCTION_EFFECTS)
            list(APPEND TAKT_WARNINGS -Wfunction-effects)
        endif()
    endif()

    set(TAKT_GCC_WARNINGS
        -Wuseless-cast
        -Wduplicated-cond
        -Wduplicated-branches
        -Wlogical-op)

    target_compile_options(takt_options INTERFACE
        ${TAKT_WARNINGS}
        $<$<CXX_COMPILER_ID:GNU>:${TAKT_GCC_WARNINGS}>
        $<$<BOOL:${TAKT_WARNINGS_AS_ERRORS}>:-Werror>
        # Floating point: never contract a*b+c into FMA behind our back, so results are identical
        # across optimisation levels and compilers. -ffast-math is rejected in core/config.hpp.
        -ffp-contract=off
        $<$<NOT:$<BOOL:${TAKT_ENABLE_EXCEPTIONS}>>:-fno-exceptions>
        $<$<NOT:$<BOOL:${TAKT_ENABLE_EXCEPTIONS}>>:-fno-rtti>)
endif()

if(TAKT_SANITIZER)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        # MSVC only has address; link.exe adds its runtime libraries by itself, and ignores
        # incremental linking for such modules (with a warning) unless it is turned off.
        target_compile_options(takt_options INTERFACE /fsanitize=${TAKT_SANITIZER})
        target_link_options(takt_options INTERFACE /INCREMENTAL:NO)
    else()
        target_compile_options(takt_options INTERFACE -fsanitize=${TAKT_SANITIZER} -fno-omit-frame-pointer)
        target_link_options(takt_options INTERFACE -fsanitize=${TAKT_SANITIZER})
    endif()
endif()

if(TAKT_ENABLE_CLANG_TIDY)
    find_program(TAKT_CLANG_TIDY_EXE NAMES clang-tidy clang-tidy-18 REQUIRED)
    set(CMAKE_CXX_CLANG_TIDY ${TAKT_CLANG_TIDY_EXE})
endif()
