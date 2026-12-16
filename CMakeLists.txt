cmake_minimum_required(VERSION 3.7)
project(Filters)

include(filters.cmake)

add_definitions(-fpic)

SET(SIMPLEVID_SRC
        ${CMAKE_CURRENT_SOURCE_DIR}/dec_simplevid.c
        ${CMAKE_CURRENT_SOURCE_DIR}/simplevid.c
)

# No third-party archive: the decoders are in simplevid.c.
SET(SIMPLEVID_LIBS)

SET(SIMPLEVID_INC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

add_filter(simplevid
        "${SIMPLEVID_SRC}"
        "${SIMPLEVID_LIBS}"
        []
        ""
        "${SIMPLEVID_INC}"
        ""
        "1")
