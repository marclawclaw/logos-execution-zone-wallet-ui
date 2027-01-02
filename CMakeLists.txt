cmake_minimum_required(VERSION 3.14)
project(LEZWalletUi LANGUAGES CXX)

if(DEFINED ENV{LOGOS_MODULE_BUILDER_ROOT})
    include($ENV{LOGOS_MODULE_BUILDER_ROOT}/cmake/LogosModule.cmake)
else()
    message(FATAL_ERROR "LogosModule.cmake not found. Set LOGOS_MODULE_BUILDER_ROOT.")
endif()

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/metadata.json" METADATA_JSON)
string(JSON MODULE_NAME GET ${METADATA_JSON} name)

logos_module(
    NAME ${MODULE_NAME}
    REP_FILE src/LEZWalletBackend.rep
    SOURCES
        src/LEZWalletBackend.h
        src/LEZWalletBackend.cpp
        src/LEZWalletAccountModel.h
        src/LEZWalletAccountModel.cpp
        src/LEZAccountFilterModel.h
        src/LEZAccountFilterModel.cpp
        src/lez_intents.h
        src/lez_intents.cpp
        src/lez_automation.h
        src/lez_automation.cpp
        src/accounts_automate.h
        src/accounts_automate.cpp
        src/accounts_select.h
        src/accounts_select.cpp
        src/automation_grants.h
        src/automation_grants.cpp
        src/deposit_requests.h
        src/deposit_requests.cpp
        src/deposit_target.h
        src/sync_chunks.h
        src/intent_replies.h
        src/explorer/ExplorerService.h
        src/explorer/ExplorerService.cpp
        src/explorer/sync_status.h
        src/explorer/explorer_data.h
        src/network_presets.h
    INCLUDE_DIRS
        src
    FIND_PACKAGES
        Qt6Gui
        Qt6Network
    LINK_LIBRARIES
        Qt6::Gui
        Qt6::Network
)
