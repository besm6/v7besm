# The tests of b6ccom: each case is a ctest named ccom_<case>, label `ccom'.
# Added from the top level, below the libruntime.a guard.
set(KINC ${CMAKE_SOURCE_DIR}/include)
file(GLOB KHDRS ${KINC}/*.h ${KINC}/sys/*.h)

b6_obj(_o1 ${CMAKE_CURRENT_SOURCE_DIR}/support.c)
b6_obj(_o2 ${CMAKE_CURRENT_SOURCE_DIR}/mixed.c)
b6_obj(_o3 ${CMAKE_CURRENT_SOURCE_DIR}/layout.c)
set(_support ${CMAKE_CURRENT_BINARY_DIR}/libsupport.a)
add_custom_command(OUTPUT ${_support}
    COMMAND ${B6AR} cr libsupport.a support.o mixed.o layout.o
    COMMAND ${B6RANLIB} libsupport.a
    DEPENDS ${_o1} ${_o2} ${_o3}
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    COMMENT "b6ar libsupport.a" VERBATIM)
add_custom_target(ccom_support ALL DEPENDS ${_support})
if(TARGET build_tests)
    add_dependencies(build_tests ccom_support b6ccom libccom)
endif()

file(GLOB _cases CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/run/*.p2c ${CMAKE_CURRENT_SOURCE_DIR}/bad/*.p2c)
foreach(_c ${_cases})
    get_filename_component(_n ${_c} NAME_WE)
    string(REGEX REPLACE "\\.p2c$" "" _stem ${_c})
    add_test(NAME ccom_${_n}
        COMMAND ${CMAKE_COMMAND} -E env B6CPP=$<TARGET_FILE:b6cpp>
                "B6CPPFLAGS=-I${CMAKE_SOURCE_DIR}/include -I${B6_STAGE_FREEINC_SRC}"
                sh ${CMAKE_CURRENT_SOURCE_DIR}/run1.sh
                $<TARGET_FILE:b6ccom> ${B6AS} ${B6LD} ${B6SIM}
                ${CMAKE_BINARY_DIR}/lib/libc/crt0.o ${_support}
                "${CMAKE_BINARY_DIR}/cmd/ccom/lib/libccom.a -L${CMAKE_BINARY_DIR}/lib/libc -lc ${B6RUNTIME_LIB}"
                ${_stem})
    set_tests_properties(ccom_${_n} PROPERTIES LABELS ccom)
endforeach()

# The two passes: -1 then -2 write what one pass writes, of every case and unit.
add_test(NAME ccom_twopass COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/twopass.sh)
set_tests_properties(ccom_twopass PROPERTIES LABELS ccom)

# The native first pass: ccom1 writes the IR b6ccom -1 writes.
add_test(NAME ccom_pass1 COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/pass.sh 1)
set_tests_properties(ccom_pass1 PROPERTIES LABELS ccom)

# The native second pass: from b6ccom -1's IR, ccom2 writes what b6ccom -2 writes.
add_test(NAME ccom_pass2 COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/pass.sh 2)
set_tests_properties(ccom_pass2 PROPERTIES LABELS ccom)
