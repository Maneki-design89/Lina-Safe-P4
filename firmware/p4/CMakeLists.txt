cmake_minimum_required(VERSION 3.16)

# Reconfigure when the local header is added or removed after an earlier build.
file(GLOB local_wifi_secrets CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/main/secrets.h")
if(local_wifi_secrets AND NOT DEFINED SDKCONFIG AND NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig")
    configure_file(sdkconfig.cloud-example "${CMAKE_CURRENT_LIST_DIR}/sdkconfig" COPYONLY)
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(lina_p4_basis)

if(local_wifi_secrets)
    idf_component_get_property(main_component main COMPONENT_LIB)
    target_compile_definitions(${main_component} PRIVATE LINA_LOCAL_WIFI_SECRETS=1)
endif()
