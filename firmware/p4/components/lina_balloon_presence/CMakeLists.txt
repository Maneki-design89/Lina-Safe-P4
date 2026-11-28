idf_component_register(SRCS "balloon_presence.cpp" "balloon_observer.cpp" "nozzle_tracker.cpp" "balloon_profile.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_driver_jpeg esp_timer)
