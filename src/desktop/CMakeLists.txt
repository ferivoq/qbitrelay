add_library(qbt_desktop STATIC
    connection.h
    connection.cpp
    details.h
    details.cpp
    maindata.h
    maindata.cpp
    profiles.h
    profiles.cpp
)

target_link_libraries(qbt_desktop
    PUBLIC
        qbt_common_cfg
        Qt::Core
        Qt::Network
)
