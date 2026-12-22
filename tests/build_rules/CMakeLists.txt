# Each case is a small project built with our real cmake/ scripts. Its expect.txt lists, one per line,
# the messages that must appear, so a failure for any other reason does not pass.
function(de_add_rule_test name mode)
    add_test(NAME build_rules.${name}
        COMMAND ${CMAKE_COMMAND}
            -DMODE=${mode}
            -DCASE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/cases/${name}
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/${name}
            -DDE_CMAKE_DIR=${PROJECT_SOURCE_DIR}/cmake
            -DGENERATOR=${CMAKE_GENERATOR}
            -DCXX=${CMAKE_CXX_COMPILER}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run.cmake)
endfunction()

de_add_rule_test(allowed pass)
de_add_rule_test(forbidden_include build_fails)
de_add_rule_test(forbidden_class build_fails)
de_add_rule_test(header_change change_fails)
de_add_rule_test(forbidden_link configure_fails)
de_add_rule_test(public_link configure_fails)
de_add_rule_test(qt_without_flag configure_fails)
