# Install rules and the find_package(CyEIP) package.

include_guard(GLOBAL)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

get_property(cyeip_module_targets GLOBAL PROPERTY CYEIP_MODULE_TARGETS)

install(TARGETS ${cyeip_module_targets} cyeip
        EXPORT CyEIPTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/cyeip DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES "${CYEIP_GENERATED_INCLUDE_DIR}/cyeip/Version.h" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/cyeip)
if(TARGET cyeip_relay)
    install(TARGETS cyeip_relay RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

set(cyeip_config_dir ${CMAKE_INSTALL_LIBDIR}/cmake/CyEIP)
install(EXPORT CyEIPTargets NAMESPACE CyEIP:: DESTINATION ${cyeip_config_dir})
configure_package_config_file(cmake/CyEIPConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/CyEIPConfig.cmake"
    INSTALL_DESTINATION ${cyeip_config_dir})
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/CyEIPConfigVersion.cmake"
    COMPATIBILITY SameMinorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/CyEIPConfig.cmake" "${CMAKE_CURRENT_BINARY_DIR}/CyEIPConfigVersion.cmake"
        DESTINATION ${cyeip_config_dir})
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/CyEIP)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/Documentation"
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/CyEIP)
