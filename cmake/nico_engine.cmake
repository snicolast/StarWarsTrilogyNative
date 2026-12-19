# The standalone game and the separate DLSS bridge use the same engine archive.
get_filename_component(SWT_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
include(FetchContent)
# SDL3, miniz, the HD pack and NicoEngine (third_party/deps.txt: file, URL, SHA256). build.bat
# downloads them first into third_party/downloads (tools/get_deps.bat, with retries); a
# copy there is used instead of the URL, so a file saved there by hand works too
function(swt_dep name)
    file(STRINGS ${SWT_ROOT}/third_party/deps.txt line REGEX "^${name} ")
    string(STRIP "${line}" line)
    string(REGEX REPLACE "[ \t]+" ";" line "${line}")
    list(GET line 1 file)
    list(GET line 2 url)
    list(GET line 3 hash)
    if(EXISTS ${SWT_ROOT}/third_party/downloads/${file})
        set(url ${SWT_ROOT}/third_party/downloads/${file})
    endif()
    set(${name}_URL ${url} PARENT_SCOPE)
    set(${name}_HASH SHA256=${hash} PARENT_SCOPE)
endfunction()

# Override with -DNICO_ENGINE_DIR=<a NicoEngine checkout>.
set(NICO_ENGINE_DIR "" CACHE PATH "A NicoEngine checkout (empty: downloaded at the commit in third_party/deps.txt)")
file(TO_CMAKE_PATH "${NICO_ENGINE_DIR}" NICO_ENGINE_DIR)
if(NOT NICO_ENGINE_DIR)
    swt_dep(NicoEngine)
    # (SOURCE_SUBDIR: a folder with no CMakeLists.txt, so only its sources are taken, not its project)
    FetchContent_Declare(nicoengine
        URL ${NicoEngine_URL}
        URL_HASH ${NicoEngine_HASH}
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
        SOURCE_SUBDIR render/shaders)
    FetchContent_MakeAvailable(nicoengine)
    set(NICO_ENGINE_DIR ${nicoengine_SOURCE_DIR})   # (not in the cache: the next configure takes the commit fixed then)
endif()
if(NOT EXISTS ${NICO_ENGINE_DIR}/frame/settings.cpp)
    message(FATAL_ERROR "No NicoEngine in NICO_ENGINE_DIR (${NICO_ENGINE_DIR})")
endif()
message(STATUS "NicoEngine: ${NICO_ENGINE_DIR}")
