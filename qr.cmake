# QR reader only. Keep dependencies' flags out of AstraShot and vice versa.
include(FetchContent)
block(SCOPE_FOR VARIABLES)
    set(BUILD_SHARED_LIBS OFF)
    set(CMAKE_AUTOMOC OFF)
    set(ZXING_READERS ON)
    set(ZXING_WRITERS OFF)
    set(ZXING_USE_BUNDLED_ZINT OFF)
    set(ZXING_C_API OFF)
    set(ZXING_UNIT_TESTS OFF)
    set(ZXING_ENABLE_UNICODE ON)
    set(ZXING_ENABLE_QRCODE ON)
    foreach(other 1D AZTEC DATAMATRIX MAXICODE PDF417)
        set(ZXING_ENABLE_${other} OFF)
    endforeach()
    if(ASTRASHOT_ZXING_LIBRARY)
        # Reuse an identically configured local build with its generated Version.h.
        get_filename_component(zxing_generated "${ASTRASHOT_ZXING_LIBRARY}" DIRECTORY)
        if(NOT EXISTS "${FETCHCONTENT_SOURCE_DIR_SHOT_ZXING}/core/src/ReadBarcode.h"
           OR NOT EXISTS "${zxing_generated}/Version.h")
            message(FATAL_ERROR "A matching ZXing-cpp source directory and generated Version.h are required")
        endif()
        add_library(ZXing::ZXing STATIC IMPORTED)
        set_target_properties(ZXing::ZXing PROPERTIES
            IMPORTED_LOCATION "${ASTRASHOT_ZXING_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${FETCHCONTENT_SOURCE_DIR_SHOT_ZXING}/core/src;${zxing_generated}")
    else()
        FetchContent_Declare(shot_zxing
            URL https://codeload.github.com/zxing-cpp/zxing-cpp/tar.gz/refs/tags/v3.2.2
            DOWNLOAD_NAME zxing-cpp-3.2.2.tar.gz
            URL_HASH SHA256=0eedf11b78ec465538c5b168b27fcfcdf702cf6b554e054c8127ceeb7f97f503
            SOURCE_SUBDIR core
        )
        # MinGW GCC 16 emits unresolvable std::string C4 constructors with
        # ZXing's per-file -Os overrides. Keep the regular Release flags here.
        if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16)
            set(COMPILER_KNOWS_Os FALSE)
        endif()
        # The Qt numeric compatibility pre-include is only for the application.
        get_directory_property(shot_flags COMPILE_OPTIONS)
        set_property(DIRECTORY PROPERTY COMPILE_OPTIONS "")
        FetchContent_MakeAvailable(shot_zxing)
        set_property(DIRECTORY PROPERTY COMPILE_OPTIONS "${shot_flags}")
        set_property(DIRECTORY "${shot_zxing_SOURCE_DIR}/core" PROPERTY EXCLUDE_FROM_ALL TRUE)
    endif()
    target_sources(shot_core PRIVATE "${CMAKE_CURRENT_LIST_DIR}/qrcode.h" "${CMAKE_CURRENT_LIST_DIR}/qrcode.cpp")
    target_link_libraries(shot_core PRIVATE ZXing::ZXing)
endblock()
