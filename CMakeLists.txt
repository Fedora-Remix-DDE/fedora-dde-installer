cmake_minimum_required(VERSION 3.20)
project(fedora-dde-installer VERSION 0.4.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CTest)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
option(FEDORA_DDE_BUILD_GUI "Build the Qt 6 / DTK 6 desktop" ON)
set(ANACONDA_SOURCE "" CACHE PATH "Path to the Fedora 45 pyanaconda package")
set(INSTALL_TARGET "${CMAKE_INSTALL_FULL_DATADIR}/fedora-dde-installer")

if(BUILD_TESTING)
    add_test(NAME simulation COMMAND ${Python3_EXECUTABLE} -B -m unittest discover -v -s tests/session)
    set_tests_properties(simulation PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        ENVIRONMENT "PYTHONPATH=${PROJECT_SOURCE_DIR}/engine")
endif()
if(NOT FEDORA_DDE_BUILD_GUI)
    return()
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network Xml DBus Concurrent Test LinguistTools)
find_package(Dtk6Core REQUIRED)
find_package(Dtk6Gui REQUIRED)
find_package(Dtk6Widget REQUIRED)
find_package(ICU REQUIRED COMPONENTS uc i18n)

add_compile_definitions(DI_PLATFORM_BUILD_ARCH_ENV="${CMAKE_SYSTEM_PROCESSOR}")
foreach(key IN ITEMS DI_HOME_DIR_ENV DI_INSTALL_TOOLS_DIR_ENV DI_CONFIG_DIR_ENV
        DI_SRC_DIR_ENV DI_INSTALL_MODULE_DIR_ENV DI_CONFIG_FILE_ENV DI_LIVE_DIR_ENV
        DI_I18N_DIR_ENV DI_OS_VERSION_ENV)
    add_compile_definitions(${key}="${key}")
endforeach()
add_compile_definitions(
    FEDORA_DDE_SOURCE_CONFIG_DIR="${PROJECT_SOURCE_DIR}/configs"
    FEDORA_DDE_INSTALL_CONFIG_DIR="${INSTALL_TARGET}/configs"
    FEDORA_DDE_BUILD_I18N_DIR="${PROJECT_BINARY_DIR}/i18n"
    FEDORA_DDE_INSTALL_I18N_DIR="${INSTALL_TARGET}/i18n"
    FEDORA_DDE_SOURCE_ROOT_DIR="${PROJECT_SOURCE_DIR}/src"
    FEDORA_DDE_INSTALL_SOURCE_DIR="${INSTALL_TARGET}/src"
    FEDORA_DDE_INSTALL_LIBEXECDIR="${CMAKE_INSTALL_FULL_LIBEXECDIR}/${PROJECT_NAME}")

add_subdirectory(i18n)

add_library(installer-core STATIC
    src/desktop/core/model.cpp src/desktop/core/volume.cpp
    src/desktop/core/encode.cpp src/desktop/core/decode.cpp src/desktop/core/controller.cpp)
target_include_directories(installer-core PUBLIC src/desktop)
target_link_libraries(installer-core PUBLIC Qt6::Core)

add_library(session-client STATIC src/desktop/transport/client.cpp)
target_link_libraries(session-client PUBLIC installer-core Qt6::Network)

set(UI_INCLUDE_DIRS
    src/desktop src/commons src/services src/widgets src/interfaces src/bases
    src/modules/frame_languages src/modules/frame_partitions src/modules/frame_prepare
    src/modules/frame_progress src/modules/frame_userinfo src/modules/frame_regionformat
    src/modules/frame_config_progress)

file(GLOB BASE_SOURCES CONFIGURE_DEPENDS bases/*.cpp)
file(GLOB COMMON_SOURCES CONFIGURE_DEPENDS src/commons/*.cpp)
file(GLOB SERVICE_SOURCES CONFIGURE_DEPENDS src/services/*.cpp)
file(GLOB WIDGET_SOURCES CONFIGURE_DEPENDS src/widgets/*.cpp)
set(UI_SOURCES
    ${COMMON_SOURCES}
    src/bases/Process.cpp src/bases/ThreadObject.cpp src/bases/MutexObject.cpp
    src/services/DeviceManager.cpp src/services/LibpartedManager.cpp
    src/services/PartitionSeniorManager.cpp src/services/PartitionCustomManager.cpp
    src/services/PartitionFullDiskManager.cpp src/services/PartitionOperateManager.cpp
    src/services/KeyboardLayoutManager.cpp src/services/KeyboardManager.cpp
    src/services/TimezoneManager.cpp src/services/UsernameManager.cpp
    src/services/PasswordManager.cpp src/services/HostnameManager.cpp
    src/services/MapCoordinateManager.cpp
    ${WIDGET_SOURCES}
    src/modules/frame_languages/SelectLanguageFrame.cpp
    src/modules/frame_partitions/PartitionFrameBase.cpp
    src/modules/frame_partitions/PartitionNavFrame.cpp
    src/modules/frame_partitions/FullDiskPartitionFrame.cpp
    src/modules/frame_partitions/MultipleDiskPartitionFrame.cpp
    src/modules/frame_partitions/CustomPartitionFrame.cpp
    src/modules/frame_partitions/SeniorPartitionFrame.cpp
    src/modules/frame_partitions/SeniorLVMFrame.cpp
    src/modules/frame_prepare/InstallPrepare.cpp
    src/modules/frame_progress/ProgressFrame.cpp
    src/modules/frame_progress/ProgressUpdateFrame.cpp
    src/modules/frame_progress/ProgressFailedFrame.cpp
    src/modules/frame_userinfo/UserInfoFrame.cpp
    src/modules/frame_userinfo/UserInfoWidget.cpp
    src/modules/frame_regionformat/RegionFormatFrame.cpp
    src/modules/frame_config_progress/ConfigProgressFrame.cpp
    src/desktop/bridge.cpp)

add_library(installer-ui STATIC ${UI_SOURCES})
target_include_directories(installer-ui PUBLIC ${UI_INCLUDE_DIRS})
target_link_libraries(installer-ui PUBLIC
    installer-core session-client Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Xml Qt6::DBus Qt6::Concurrent
    Dtk6::Core Dtk6::Gui Dtk6::Widget ICU::uc ICU::i18n)

add_executable(${PROJECT_NAME} src/desktop/main.cpp src/resources/images/images.qrc)
target_include_directories(${PROJECT_NAME} PRIVATE ${UI_INCLUDE_DIRS})
target_link_libraries(${PROJECT_NAME} PRIVATE installer-ui)
add_dependencies(${PROJECT_NAME} installer-qm-update anaconda-overlay)

if(BUILD_TESTING)
    add_executable(controller-test tests/controller.cpp)
    target_include_directories(controller-test PRIVATE src/desktop tests)
    target_link_libraries(controller-test PRIVATE installer-core Qt6::Test)
    add_executable(client-test tests/client.cpp)
    target_include_directories(client-test PRIVATE src/desktop tests)
    target_link_libraries(client-test PRIVATE session-client Qt6::Test)
    add_executable(legacy-ui-test tests/legacy_ui.cpp src/resources/images/images.qrc)
    target_include_directories(legacy-ui-test PRIVATE ${UI_INCLUDE_DIRS} tests)
    target_link_libraries(legacy-ui-test PRIVATE installer-ui Qt6::Test)
    add_test(NAME controller COMMAND controller-test)
    add_test(NAME client COMMAND client-test)
    add_test(NAME legacy-ui COMMAND legacy-ui-test)
    set_tests_properties(controller client PROPERTIES TIMEOUT 45)
    set_tests_properties(legacy-ui PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_IM_MODULES=compose;QT_IM_MODULE=compose")
    add_test(NAME anaconda45 COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/tests/anaconda45.py")
    foreach(reference boot storage queue)
        add_test(NAME ${reference}-reference COMMAND ${Python3_EXECUTABLE} -B
            "${PROJECT_SOURCE_DIR}/tests/compare_reference.py" ${reference}
            "${PROJECT_BINARY_DIR}/overlay" "${ANACONDA_SOURCE}")
    endforeach()
    set_tests_properties(storage-reference PROPERTIES TIMEOUT 120)
    set_tests_properties(anaconda45 PROPERTIES
        ENVIRONMENT "UI_PYTHON=${Python3_EXECUTABLE};PYTHONPATH=${PROJECT_SOURCE_DIR}/engine:${PROJECT_BINARY_DIR}/overlay:$ENV{PYTHONPATH}")
endif()

if(ANACONDA_SOURCE)
    set(source_args --source "${ANACONDA_SOURCE}")
endif()
set(overlay "${PROJECT_BINARY_DIR}/overlay")
file(GLOB patches CONFIGURE_DEPENDS engine/f45/*.patch)
add_custom_command(OUTPUT "${overlay}/ready"
    COMMAND ${CMAKE_COMMAND} -E rm -rf "${overlay}/pyanaconda"
    COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/engine/build_overlay.py" ${source_args} "${overlay}"
    COMMAND ${CMAKE_COMMAND} -E touch "${overlay}/ready"
    DEPENDS engine/build_overlay.py engine/f45/display.py ${patches}
    VERBATIM)
add_custom_target(anaconda-overlay ALL DEPENDS "${overlay}/ready")

install(TARGETS ${PROJECT_NAME} DESTINATION ${CMAKE_INSTALL_BINDIR})
install(PROGRAMS packaging/fedora-dde-installer-launch DESTINATION ${CMAKE_INSTALL_BINDIR})
install(PROGRAMS engine/session DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/${PROJECT_NAME}")
install(DIRECTORY engine/dde_session "${overlay}/pyanaconda"
    DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/${PROJECT_NAME}" FILES_MATCHING PATTERN "*.py")
install(FILES packaging/fedora-dde-installer.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES packaging/org.fedoradde.installer.policy
    DESTINATION ${CMAKE_INSTALL_DATADIR}/polkit-1/actions)
install(FILES configs/branding/fedora-dde-installer.png
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps)
install(DIRECTORY configs/settings DESTINATION "${INSTALL_TARGET}/configs")
install(DIRECTORY configs/org.fedoradde.installer
    DESTINATION "${CMAKE_INSTALL_DATADIR}/dsg/configs")
install(DIRECTORY configs/slides/Fedora DESTINATION "${INSTALL_TARGET}/configs/slides")
install(FILES src/resources/timezone_alias DESTINATION "${INSTALL_TARGET}/src/resources")
