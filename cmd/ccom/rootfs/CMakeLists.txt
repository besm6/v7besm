# /usr/bin/ccom1 and /usr/bin/ccom2 -- the compiler itself, its two passes,
# compiled by b6ccom: native.sh is the recipe, b6_prog() having no way to
# compile a .p2c.  On the /usr pack, since cc(1) looks for its passes in
# /usr/bin.  native.sh also builds ccom, the one-pass compiler, which stays in
# this directory for the fixpoint (ccom_self) and simh.sh.
set(_dir ${CMAKE_CURRENT_BINARY_DIR})
set(_src ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(_out ${B6_ROOTFS}/usr/bin/ccom1)
set(_out2 ${B6_ROOTFS}/usr/bin/ccom2)
file(GLOB _units ${_src}/*.p2c ${_src}/*.def)

add_custom_command(OUTPUT ${_out} ${_out2}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${B6_ROOTFS}/usr/bin
    COMMAND ${CMAKE_COMMAND} -E env B6LIBDIR=${B6LIBDIR}
            sh ${_src}/native.sh ${CMAKE_BINARY_DIR} ${_dir}
    COMMAND ${CMAKE_COMMAND} -E copy ${_dir}/ccom1 ${_out}
    COMMAND ${CMAKE_COMMAND} -E copy ${_dir}/ccom2 ${_out2}
    COMMAND sh -c "${B6NM} -n ${_dir}/ccom > ccom.nm"
    COMMAND sh -c "${B6DISASM} -c ${_dir}/ccom > ccom.dis"
    DEPENDS ${_units} ${_src}/unit.sh ${_src}/defs.awk ${_src}/native.sh b6ccom
            ${CMAKE_BINARY_DIR}/cmd/ccom/lib/libccom.a
            ${B6_LIBC_DIR}/crt0.o ${B6_LIBC_DIR}/libc.a
    WORKING_DIRECTORY ${_dir}
    COMMENT "b6ccom usr/bin/ccom1 usr/bin/ccom2" VERBATIM)
add_custom_target(b6prog_ccom ALL DEPENDS ${_out} ${_out2})
add_dependencies(b6prog_ccom libc libccom)
if(TARGET rootfs)
    add_dependencies(rootfs b6prog_ccom)
endif()
if(TARGET build_tests)
    add_dependencies(build_tests b6prog_ccom)
endif()

add_test(NAME rootfs_ccom1_size
    COMMAND sh ${B6_SCRIPTS_DIR}/check-size.sh ${B6SIZE} ${B6NM} ${_out} 28672 32767)
add_test(NAME rootfs_ccom2_size
    COMMAND sh ${B6_SCRIPTS_DIR}/check-size.sh ${B6SIZE} ${B6NM} ${_out2} 28672 32767)
add_test(NAME rootfs_ccom_size
    COMMAND sh ${B6_SCRIPTS_DIR}/check-size.sh ${B6SIZE} ${B6NM} ${_dir}/ccom 28672 32767)
set_tests_properties(rootfs_ccom1_size rootfs_ccom2_size rootfs_ccom_size
    PROPERTIES LABELS rootfs)

# /usr/lib/ccom.err, the error texts, which ccom reads when it reports one.  A
# build step, as yacc's skeleton is, so that `rm -rf build/rootfs' restores it.
add_custom_command(OUTPUT ${B6_ROOTFS}/usr/lib/ccom.err
    COMMAND ${CMAKE_COMMAND} -E make_directory ${B6_ROOTFS}/usr/lib
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_src}/ccom.err ${B6_ROOTFS}/usr/lib/ccom.err
    DEPENDS ${_src}/ccom.err
    COMMENT "stage usr/lib/ccom.err" VERBATIM)
add_custom_target(rootfs_ccomerr ALL DEPENDS ${B6_ROOTFS}/usr/lib/ccom.err)
add_dependencies(b6prog_ccom rootfs_ccomerr)

# The fixpoint: under b6sim it writes what b6ccom writes, of its own units and of
# every other test.
add_test(NAME ccom_self
    COMMAND sh -c "sh ${_src}/test/self.sh ${_src}/test/run/*.p2c ${_src}/test/bad/*.p2c")
set_tests_properties(ccom_self PROPERTIES LABELS ccom)
