idf_component_register(SRCS "balloon_presence.cpp" "balloon_observer.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_driver_jpeg esp_timer)
