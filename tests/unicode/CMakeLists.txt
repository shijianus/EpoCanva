add_executable(epocanva_unicode_tests main.cc)
target_link_libraries(epocanva_unicode_tests PRIVATE epocanva_unicode epocanva_strict)
add_test(NAME unicode.grapheme.conformance COMMAND epocanva_unicode_tests
  "${CMAKE_CURRENT_SOURCE_DIR}/GraphemeBreakTest.txt")
add_test(NAME unicode.editing.contract COMMAND epocanva_unicode_tests)
set_tests_properties(unicode.grapheme.conformance unicode.editing.contract
  PROPERTIES TIMEOUT 60 LABELS "unicode;editor;offline")

add_executable(epocanva_unicode_reference_tests reference.cc)
target_link_libraries(epocanva_unicode_reference_tests PRIVATE epocanva_unicode epocanva_strict)
add_test(NAME unicode.editing.differential COMMAND epocanva_unicode_reference_tests
  --report "${CMAKE_CURRENT_BINARY_DIR}/differential.json")
add_test(NAME unicode.editing.reduction COMMAND epocanva_unicode_reference_tests --self-test)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_test(NAME unicode.data.integrity COMMAND "${Python3_EXECUTABLE}" -I -B
  "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/generate_grapheme_data.py" --check)
set_tests_properties(unicode.data.integrity PROPERTIES TIMEOUT 30 LABELS "unicode;offline")
add_test(NAME unicode.editing.protocol COMMAND "${Python3_EXECUTABLE}" -I -B
  "${CMAKE_CURRENT_SOURCE_DIR}/test_protocol.py" $<TARGET_FILE:epocanva_unicode_reference_tests>)
set_tests_properties(unicode.editing.differential unicode.editing.reduction unicode.editing.protocol
  PROPERTIES TIMEOUT 300 LABELS "unicode;editor;offline;reference-model")
if(WIN32)
  add_test(NAME unicode.editor.tsf_protocol COMMAND "${Python3_EXECUTABLE}" -I -B
    "${CMAKE_CURRENT_SOURCE_DIR}/test_protocol.py" $<TARGET_FILE:epocanva_editor_reference_tests> --tsf)
  set_tests_properties(unicode.editor.tsf_protocol PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE
    LABELS "unicode;editor;windows;tsf;reference-model")
endif()
