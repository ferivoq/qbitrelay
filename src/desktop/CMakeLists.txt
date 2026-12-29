add_library(qbt_desktop STATIC
    commands.h
    commands.cpp
    connection.h
    connection.cpp
    desktopsecrets.h
    desktopsecrets.cpp
    details.h
    details.cpp
    labels.cpp
    maindata.h
    maindata.cpp
    management.h
    management.cpp
    profiles.h
    profiles.cpp
    trackers.h
    trackers.cpp
    uploadmetadata.h
    uploadmetadata.cpp
)

target_link_libraries(qbt_desktop
    PRIVATE
        LibtorrentRasterbar::torrent-rasterbar
    PUBLIC
        qbt_common_cfg
        Qt::Core
        Qt::Network
)

find_package(Qt6Keychain 0.14 QUIET CONFIG)
if (TARGET Qt6Keychain::Qt6Keychain)
    target_link_libraries(qbt_desktop PRIVATE Qt6Keychain::Qt6Keychain)
    target_compile_definitions(qbt_desktop PRIVATE QBITRELAY_KEYCHAIN)
endif()
