find_package(Qt6 REQUIRED COMPONENTS Test)

enable_testing(true)
add_custom_target(check COMMAND ${CMAKE_CTEST_COMMAND} --output-on-failure)

include_directories("../src")

set(testFiles
    testalgorithm.cpp
    testbittorrentpeeraddress.cpp
    testbittorrenttorrentdescriptor.cpp
    testbittorrenttrackerentry.cpp
    testconceptsexplicitlyconvertibleto.cpp
    testconceptsstringable.cpp
    testglobal.cpp
    testhttprequestparser.cpp
    testlocalsession.cpp
    testorderedset.cpp
    testpath.cpp
    testutilsbytearray.cpp
    testutilscompare.cpp
    testutilsdatetime.cpp
    testutilsdict.cpp
    testutilsfs.cpp
    testutilsgzip.cpp
    testutilshashvalue.cpp
    testutilsio.cpp
    testutilsmisc.cpp
    testutilsnet.cpp
    testutilsnumber.cpp
    testutilsstring.cpp
    testutilsversion.cpp
)

foreach(testFile ${testFiles})
    get_filename_component(testFilename "${testFile}" NAME_WLE)

    add_executable("${testFilename}" "${testFile}")
    target_link_libraries("${testFilename}" PRIVATE Qt::Test qbt_base)
    add_test(NAME "${testFilename}" COMMAND "${testFilename}")

    add_dependencies(check "${testFilename}")
endforeach()

if (GUI)
    target_link_libraries(testlocalsession PRIVATE qbt_gui)
    if (WEBUI)
        target_link_libraries(testlocalsession PRIVATE qbt_webui)
    endif()
    target_sources(testlocalsession PRIVATE "${qBittorrent_SOURCE_DIR}/src/icons/icons.qrc")
    set_tests_properties(testlocalsession PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_dependencies(testlocalsession qbt_app)
    set_property(TEST testlocalsession APPEND PROPERTY ENVIRONMENT "QBT_TEST_APP=$<TARGET_FILE:qbt_app>")
endif()
set_tests_properties(testlocalsession PROPERTIES LABELS "local-session" TIMEOUT 120)

if (GUI)
    add_executable(testremoteconnection testremoteconnection.cpp)
    target_link_libraries(testremoteconnection PRIVATE qbt_desktop Qt::Test OpenSSL::Crypto)
    add_test(NAME testremoteconnection COMMAND testremoteconnection)
    add_dependencies(check testremoteconnection)
    set_tests_properties(testremoteconnection PROPERTIES LABELS "remote-connection" TIMEOUT 90)
endif()
