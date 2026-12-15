cmake_minimum_required(VERSION 3.25)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
get_filename_component(_latin_repo "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
add_executable(epocanva_latin_backend_tests main.cc)
target_link_libraries(epocanva_latin_backend_tests PRIVATE epocanva_backend epocanva_latin
  epocanva_latin_pins epocanva_locale epocanva_french_dictionary psapi)
target_compile_definitions(epocanva_latin_backend_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_features(epocanva_latin_backend_tests PRIVATE cxx_std_17)
target_compile_options(epocanva_latin_backend_tests PRIVATE /utf-8 /permissive- /W4 /WX /EHsc)
set_target_properties(epocanva_latin_backend_tests PROPERTIES CXX_EXTENSIONS OFF)
foreach(_mode es-ES de-DE isolation)
  add_test(NAME backend.latin.${_mode} COMMAND epocanva_latin_backend_tests
    "${_latin_repo}/build/latin/resources" "${CMAKE_CURRENT_LIST_DIR}/cases.tsv" "${_mode}")
  set_tests_properties(backend.latin.${_mode} PROPERTIES
    LABELS "backend;latin;real-resources" RUN_SERIAL TRUE TIMEOUT 120)
endforeach()
add_test(NAME backend.latin.corpus
  COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_LIST_DIR}/check_cases.py")
add_test(NAME backend.latin.dictionary_lock_offline
  COMMAND "${Python3_EXECUTABLE}" -I "${_latin_repo}/tools/latin/stage_dictionaries.py" --check)
add_test(NAME backend.latin.inventory_offline
  COMMAND "${Python3_EXECUTABLE}" -I "${_latin_repo}/tools/latin/stage_manifest.py")
add_test(NAME backend.latin.frequency_lock_offline
  COMMAND "${Python3_EXECUTABLE}" -I "${_latin_repo}/tools/latin/stage_frequency.py" --verify)
