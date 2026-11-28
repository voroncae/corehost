add_executable(test_coreio
    test_coreio.cpp
)
target_link_libraries(test_coreio PRIVATE libcoreio)
add_test(NAME CoreIO.Reference COMMAND test_coreio)
set_tests_properties(CoreIO.Reference PROPERTIES LABELS "coreio" TIMEOUT 30)
add_executable(test_source_mailbox
    test_source_mailbox.cpp
)
target_link_libraries(test_source_mailbox PRIVATE libcoreio)
add_test(NAME SourceMailbox.Reference COMMAND test_source_mailbox)
set_tests_properties(SourceMailbox.Reference PROPERTIES LABELS "coreio" TIMEOUT 30)
add_executable(test_condrv_server_source
    test_condrv_server_source.cpp
)
target_link_libraries(test_condrv_server_source PRIVATE libcoreio)
add_test(NAME CondrvServerSource.Reference COMMAND test_condrv_server_source)
set_tests_properties(CondrvServerSource.Reference PROPERTIES LABELS "coreio" TIMEOUT 30)