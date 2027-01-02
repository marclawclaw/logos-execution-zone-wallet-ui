cmake_minimum_required(VERSION 3.21)
project(phi_lez_wallet_ui_backend_test LANGUAGES CXX)

# LezIntents and the Explorer's ExplorerService, compiled against fakes/logos_sdk.h instead of the
# typed clients the builder generates: their calls run here end to end, answered by the test.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Core Network Test)

set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_executable(backend_test
    backend_test.cpp
    ${SRC}/lez_intents.h
    ${SRC}/lez_intents.cpp
    ${SRC}/accounts_automate.cpp
    ${SRC}/accounts_select.cpp
    ${SRC}/deposit_requests.cpp)
# logos_module_context.h is the SDK's own (LOGOS_SDK_INCLUDE); logos_sdk.h is the fake.
target_include_directories(backend_test BEFORE PRIVATE fakes ${SRC} ${LOGOS_SDK_INCLUDE})
target_link_libraries(backend_test PRIVATE Qt6::Core Qt6::Test)

# lez.accounts.select's request and receipt: Qt Core alone.
add_executable(accounts_select_test
    accounts_select_test.cpp
    ${SRC}/accounts_select.h
    ${SRC}/accounts_select.cpp)
target_include_directories(accounts_select_test PRIVATE ${SRC})
target_link_libraries(accounts_select_test PRIVATE Qt6::Core Qt6::Test)

# lez.accounts.automate's request, and the grants' store: Qt Core alone.
foreach(name accounts_automate automation_grants)
    add_executable(${name}_test
        ${name}_test.cpp
        ${SRC}/${name}.cpp)
    target_include_directories(${name}_test PRIVATE ${SRC})
    target_link_libraries(${name}_test PRIVATE Qt6::Core Qt6::Test)
endforeach()

# LezAutomation: grants handed to a fake module and taken back.
add_executable(automation_test
    automation_test.cpp
    ${SRC}/lez_automation.h
    ${SRC}/lez_automation.cpp
    ${SRC}/automation_grants.cpp)
target_include_directories(automation_test PRIVATE ${SRC})
target_link_libraries(automation_test PRIVATE Qt6::Core Qt6::Test)

add_executable(explorer_service_test
    explorer_service_test.cpp
    ${SRC}/explorer/ExplorerService.h
    ${SRC}/explorer/ExplorerService.cpp)
target_include_directories(explorer_service_test BEFORE PRIVATE fakes ${SRC})
target_link_libraries(explorer_service_test PRIVATE Qt6::Core Qt6::Network Qt6::Test)
