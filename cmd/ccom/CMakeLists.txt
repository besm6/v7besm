#
# b6ccom: host cross-compiler from P2C to b6as assembly.  See README.md.
#
add_executable(b6ccom ccom.cc)
install(TARGETS b6ccom RUNTIME DESTINATION bin)
