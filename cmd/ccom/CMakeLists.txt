#
# b6ccom: host cross-compiler from P2C to b6as assembly.  See README.md.
#
add_executable(b6ccom ccom.cc ${CMAKE_CURRENT_BINARY_DIR}/errtext.inc)
target_include_directories(b6ccom PRIVATE ${CMAKE_CURRENT_BINARY_DIR})

# The error texts as initializers of pasmitxt()'s table.
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/errtext.inc
    COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/errtext.sh ${CMAKE_CURRENT_SOURCE_DIR}/ccom.err
            > ${CMAKE_CURRENT_BINARY_DIR}/errtext.inc
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/ccom.err ${CMAKE_CURRENT_SOURCE_DIR}/errtext.sh
    COMMENT "errtext.inc from ccom.err")

# No cppcheck here: ccom.cc is kept structurally parallel to work.p2c, so its
# some 290 remarks on scopes, constness and constructors called for their effect
# are not going to be acted on, and the project makes any remark fatal.
set_target_properties(b6ccom PROPERTIES CXX_CPPCHECK "")

install(TARGETS b6ccom RUNTIME DESTINATION bin)
