# cclib -- libccom's helpers, called by hand-written code rather than b6ccom's,
# so that a helper's fault is not mistaken for the code generator's.  Staged
# outside the paths root.manifest names, like cmd/libaout/rootfs.
set(KINC ${CMAKE_SOURCE_DIR}/include)
file(GLOB KHDRS ${KINC}/*.h ${KINC}/sys/*.h)

set(_lib ${CMAKE_CURRENT_SOURCE_DIR}/..)
b6_prog(cclib DEST test/cclib
        SOURCES cclib.c calls.s
                ${_lib}/frame.s ${_lib}/packed.s ${_lib}/width.s ${_lib}/byte.s
                ${_lib}/cmp.s ${_lib}/lngpar.s ${_lib}/mul.s ${_lib}/tr.s
                ${_lib}/nw.s ${_lib}/arena.c ${_lib}/arenasz.c)
b6_progtest(cclib helpers DEST test/cclib)
