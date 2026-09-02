#
# THE WEBSITE: BESM-6 Unix in a browser tab, on two screens.  braam/README.md is
# the account; this file only assembles build/web/ out of three trees.
#
#   braam-core   the wasm kernel and the browser-side modules, prebuilt
#   braam-apps   emulators/simbesm, the simulator, prebuilt
#   here         the BESM-6 kernel `unix' and the two disk packs, built by us
#
# NOT IN ALL.  `make web' at the top of the tree is what builds it -- the
# assembly wants two foreign trees to be built first, and an ordinary `make'
# must not depend on either.
#

set(BRAAM_CORE_DIR "${CMAKE_SOURCE_DIR}/../../Braam/braam-core" CACHE PATH
    "braam-core checkout, already built (make release there)")
set(SIMBESM_WASM
    "${CMAKE_SOURCE_DIR}/../../Braam/braam-apps/build/emulators/simbesm/besm6.wasm"
    CACHE FILEPATH "the besm6 program, already built from braam-apps")

set(BRAAM_WEB_SRC ${BRAAM_CORE_DIR}/build/web)
set(BRAAM_ROOTFS_SRC ${BRAAM_CORE_DIR}/build/rootfs)
set(BRAAM_PACK ${BRAAM_CORE_DIR}/tools/pack.py)

find_program(PYTHON3 NAMES python3)
find_program(NODE NAMES node)

#
# Everything the assembly reads, checked once.  A tree without a Braam checkout
# beside it must still configure and build the rest of v7besm, so a missing
# input is a message and no target -- not an error.
#
set(_missing "")
foreach(_f ${BRAAM_WEB_SRC}/kernel.wasm ${BRAAM_WEB_SRC}/braam.js
           ${BRAAM_ROOTFS_SRC} ${BRAAM_PACK} ${SIMBESM_WASM})
    if(NOT EXISTS ${_f})
        list(APPEND _missing ${_f})
    endif()
endforeach()
if(NOT PYTHON3)
    list(APPEND _missing "python3")
endif()

if(_missing)
    string(REPLACE ";" "\n    " _list "${_missing}")
    message(STATUS "braam/: no website target -- missing:\n    ${_list}")
    return()
endif()

#
# THE KERNEL HAS TO KNOW ABOUT /etc/init, which is how the page starts the
# simulator instead of a shell (braam-core src/user/boot.cpp).  It is a recent
# addition there, and a braam-core built before it produces a site that comes up
# at a Braam prompt with no sign of why -- so the string is looked for in the
# image rather than assumed.  `grep -q' on a binary is exactly this test.
#
execute_process(COMMAND grep -q "/etc/init" ${BRAAM_WEB_SRC}/kernel.wasm
                RESULT_VARIABLE _rc OUTPUT_QUIET ERROR_QUIET)
if(NOT _rc EQUAL 0)
    message(STATUS "braam/: no website target -- ${BRAAM_WEB_SRC}/kernel.wasm has no /etc/init;"
                   " rebuild braam-core")
    return()
endif()

#
# The browser-side modules, globbed rather than listed: braam-core is free to
# add one, and a list here would rot silently.  Its own pages are not copied --
# index.html on this site is ours.
#
file(GLOB BRAAM_JS ${BRAAM_WEB_SRC}/*.js)

set(WEB_OUT ${CMAKE_BINARY_DIR}/web)
# build/braam/rootfs, NOT build/rootfs: that one is the BESM-6 disk image's
# staging tree and has nothing to do with this.
set(WEB_STAGE ${CMAKE_BINARY_DIR}/braam/rootfs)

set(_copy_js "")
foreach(_js ${BRAAM_JS})
    list(APPEND _copy_js COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_js} ${WEB_OUT}/)
endforeach()

#
# The three BESM-6 files go to /pkg/share/besm6 because that is the LAST place
# simbesm's find_data() looks -- $BESM6_PREFIX, then the /pkg/bin/besm6 link,
# then a /pkg/store/simbesm-* scan, then this.  It needs no environment
# variable, no symlink and no version number in a path, so nothing in the
# simulator changes to be served from here.
#
add_custom_target(web
    COMMAND ${CMAKE_COMMAND} -E make_directory ${WEB_OUT}

    # the platform
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${BRAAM_WEB_SRC}/kernel.wasm ${WEB_OUT}/kernel.wasm
    ${_copy_js}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_CURRENT_SOURCE_DIR}/index.html ${WEB_OUT}/index.html

    # the boot archive: braam's own /bin and /etc, ours over the top of it
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${BRAAM_ROOTFS_SRC} ${WEB_STAGE}
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_CURRENT_SOURCE_DIR}/rootfs ${WEB_STAGE}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SIMBESM_WASM} ${WEB_STAGE}/bin/besm6
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_BINARY_DIR}/kernel/unix ${WEB_STAGE}/pkg/share/besm6/unix
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_BINARY_DIR}/kernel/test/root3072.disk
            ${WEB_STAGE}/pkg/share/besm6/root3072.disk
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_BINARY_DIR}/kernel/test/usr3100.disk
            ${WEB_STAGE}/pkg/share/besm6/usr3100.disk
    COMMAND ${PYTHON3} ${BRAAM_PACK} ${WEB_STAGE} ${WEB_OUT}/rootfs.zip

    COMMENT "Assembling ${WEB_OUT}" VERBATIM)

# `unix' and the two packs.  rootimg and usrimg are in the test aggregate rather
# than ALL, which is why they are named here: `make web' from a clean tree has
# to build them.
add_dependencies(web kernel rootimg usrimg)

add_custom_target(serve
    COMMAND ${PYTHON3} -m http.server --directory ${WEB_OUT} 8080
    DEPENDS web
    USES_TERMINAL
    COMMENT "Serving ${WEB_OUT} at http://localhost:8080/")

#
# The end-to-end test: the site, booted headless under braam-core's own system
# harness, on two screens.  It skips rather than fails when the site has not
# been assembled, since `make run' does not build it (`web' is not in ALL).
#
if(NODE AND EXISTS ${BRAAM_CORE_DIR}/test/system/harness.mjs)
    add_test(NAME web_boot
        COMMAND ${NODE} ${CMAKE_CURRENT_SOURCE_DIR}/test/boot.mjs
                --core ${BRAAM_CORE_DIR} --web ${WEB_OUT})
    set_tests_properties(web_boot PROPERTIES LABELS web SKIP_RETURN_CODE 77 TIMEOUT 600)
endif()
