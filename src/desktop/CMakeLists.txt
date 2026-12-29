add_library(qbt_desktop STATIC
    commands.h
    commands.cpp
    connection.h
    connection.cpp
    details.h
    details.cpp
    maindata.h
    maindata.cpp
    management.h
    management.cpp
    profiles.h
    profiles.cpp
)

target_link_libraries(qbt_desktop
    PRIVATE
        LibtorrentRasterbar::torrent-rasterbar
    PUBLIC
        qbt_common_cfg
        Qt::Core
        Qt::Network
)
