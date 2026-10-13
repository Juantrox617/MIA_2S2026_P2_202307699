cmake_minimum_required(VERSION 3.20)

project(extreamfs_backend VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

FetchContent_Declare(
  Asio
  GIT_REPOSITORY https://github.com/chriskohlhoff/asio.git
  GIT_TAG asio-1-30-2
  GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(Asio)

set(
  ASIO_INCLUDE_DIR
  "${asio_SOURCE_DIR}/asio/include"
  CACHE PATH "Asio headers"
  FORCE
)

set(CROW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CROW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CROW_ENABLE_SSL OFF CACHE BOOL "" FORCE)
set(CROW_ENABLE_COMPRESSION OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
  Crow
  GIT_REPOSITORY https://github.com/CrowCpp/Crow.git
  GIT_TAG v1.3.2
  GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(Crow)

add_library(
  extreamfs_command_parser
  src/commands/command_parser.cpp
)

target_include_directories(
  extreamfs_command_parser
  PUBLIC include
)

add_library(
  extreamfs_disk
  include/disk/inicializador_disco.cpp
  src/disk/disk_manager.cpp
  src/disk/administrador_particiones.cpp
  src/disk/catalogo_discos.cpp
)

target_include_directories(
  extreamfs_disk
  PUBLIC include
)

target_link_libraries(
  extreamfs_disk
  PUBLIC extreamfs_command_parser
)

add_library(
  extreamfs_mount
  src/mount/mount_manager.cpp
)

target_include_directories(
  extreamfs_mount
  PUBLIC include
)

target_link_libraries(
  extreamfs_mount
  PUBLIC extreamfs_disk extreamfs_command_parser
)

add_library(
  extreamfs_filesystem
  src/filesystem/filesystem_manager.cpp
  src/filesystem/administrador_journal.cpp
)

target_include_directories(
  extreamfs_filesystem
  PUBLIC include
)

target_link_libraries(
  extreamfs_filesystem
  PUBLIC extreamfs_mount extreamfs_disk extreamfs_command_parser
)

add_library(
  extreamfs_users
  src/users/user_manager.cpp
)

target_include_directories(
  extreamfs_users
  PUBLIC include
)

target_link_libraries(
  extreamfs_users
  PUBLIC extreamfs_filesystem extreamfs_mount extreamfs_command_parser
)

add_library(
  extreamfs_report
  src/report/filesystem_report_builder.cpp
  src/report/report_manager.cpp
)

target_include_directories(
  extreamfs_report
  PUBLIC include
)

target_link_libraries(
  extreamfs_report
  PUBLIC extreamfs_disk extreamfs_mount extreamfs_command_parser
)

add_library(
  extreamfs_commands
  src/commands/command_executor.cpp
  src/explorer/explorador_discos.cpp
)

target_include_directories(
  extreamfs_commands
  PUBLIC include
)

target_link_libraries(
  extreamfs_commands
  PUBLIC extreamfs_disk extreamfs_mount extreamfs_filesystem extreamfs_users extreamfs_report extreamfs_command_parser
)

add_executable(
  extreamfs_backend
  src/main.cpp
)

target_include_directories(
  extreamfs_backend
  PRIVATE include
)

target_link_libraries(
  extreamfs_backend
  PRIVATE Crow::Crow extreamfs_commands
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(
    extreamfs_backend
    PRIVATE -Wall -Wextra -Wpedantic
  )

  target_compile_options(
    extreamfs_command_parser
    PRIVATE -Wall -Wextra -Wpedantic
  )

  target_compile_options(
    extreamfs_disk
    PRIVATE -Wall -Wextra -Wpedantic
  )

  target_compile_options(
    extreamfs_mount
    PRIVATE -Wall -Wextra -Wpedantic
  )

  target_compile_options(
    extreamfs_report
    PRIVATE -Wall -Wextra -Wpedantic
  )

  target_compile_options(
    extreamfs_filesystem
    PRIVATE -Wall -Wextra -Wpedantic
  )

  target_compile_options(
    extreamfs_users
    PRIVATE -Wall -Wextra -Wpedantic
  )

  target_compile_options(
    extreamfs_commands
    PRIVATE -Wall -Wextra -Wpedantic
  )
endif()

include(CTest)

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_api_explorador.py")
  find_package(Python3 QUIET COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(
      NAME api_explorador
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_api_explorador.py" "$<TARGET_FILE:extreamfs_backend>"
    )
    set_tests_properties(api_explorador PROPERTIES TIMEOUT 60)
  endif()
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_explorador.cpp")
  add_executable(prueba_explorador tests/prueba_explorador.cpp)
  target_link_libraries(prueba_explorador PRIVATE extreamfs_commands)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(prueba_explorador PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  add_test(NAME explorador COMMAND prueba_explorador)
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_api_sesion.py")
  find_package(Python3 QUIET COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(
      NAME api_sesion
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_api_sesion.py" "$<TARGET_FILE:extreamfs_backend>"
    )
    set_tests_properties(api_sesion PROPERTIES TIMEOUT 60)
  endif()
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_sesion_compartida.cpp")
  add_executable(
    prueba_sesion_compartida
    tests/prueba_sesion_compartida.cpp
  )
  target_link_libraries(
    prueba_sesion_compartida
    PRIVATE extreamfs_commands
  )
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(
      prueba_sesion_compartida
      PRIVATE -Wall -Wextra -Wpedantic
    )
  endif()
  add_test(
    NAME sesion_compartida
    COMMAND prueba_sesion_compartida
  )
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_api_perdida.py")
  find_package(Python3 QUIET COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    add_test(
      NAME api_perdida_journal
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_api_perdida.py" "$<TARGET_FILE:extreamfs_backend>"
    )
    set_tests_properties(api_perdida_journal PROPERTIES TIMEOUT 60)
  endif()
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_perdida_journal.cpp")
  add_executable(
    prueba_perdida_journal
    tests/prueba_perdida_journal.cpp
  )
  target_link_libraries(
    prueba_perdida_journal
    PRIVATE extreamfs_commands
  )
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(
      prueba_perdida_journal
      PRIVATE -Wall -Wextra -Wpedantic
    )
  endif()
  add_test(
    NAME perdida_journal
    COMMAND prueba_perdida_journal
  )
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_busqueda_propietarios.cpp")
  add_executable(
    prueba_busqueda_propietarios
    tests/prueba_busqueda_propietarios.cpp
  )
  target_link_libraries(
    prueba_busqueda_propietarios
    PRIVATE extreamfs_commands
  )
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(
      prueba_busqueda_propietarios
      PRIVATE -Wall -Wextra -Wpedantic
    )
  endif()
  add_test(
    NAME busqueda_propietarios
    COMMAND prueba_busqueda_propietarios
  )
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_copia_movimiento.cpp")
  add_executable(
    prueba_copia_movimiento
    tests/prueba_copia_movimiento.cpp
  )
  target_link_libraries(
    prueba_copia_movimiento
    PRIVATE extreamfs_commands
  )
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(
      prueba_copia_movimiento
      PRIVATE -Wall -Wextra -Wpedantic
    )
  endif()
  add_test(
    NAME copia_movimiento
    COMMAND prueba_copia_movimiento
  )
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_eliminacion_renombrado.cpp")
  add_executable(
    prueba_eliminacion_renombrado
    tests/prueba_eliminacion_renombrado.cpp
  )
  target_link_libraries(
    prueba_eliminacion_renombrado
    PRIVATE extreamfs_commands
  )
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(
      prueba_eliminacion_renombrado
      PRIVATE -Wall -Wextra -Wpedantic
    )
  endif()
  add_test(
    NAME eliminacion_renombrado
    COMMAND prueba_eliminacion_renombrado
  )
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_journal.cpp")
  add_executable(
    prueba_journal
    tests/prueba_journal.cpp
  )
  target_link_libraries(
    prueba_journal
    PRIVATE extreamfs_commands
  )
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(
      prueba_journal
      PRIVATE -Wall -Wextra -Wpedantic
    )
  endif()
  add_test(
    NAME journal
    COMMAND prueba_journal
  )
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_formateo_ext3.cpp")
  add_executable(
    prueba_formateo_ext3
    tests/prueba_formateo_ext3.cpp
  )
  target_link_libraries(
    prueba_formateo_ext3
    PRIVATE extreamfs_commands
  )
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(
      prueba_formateo_ext3
      PRIVATE -Wall -Wextra -Wpedantic
    )
  endif()
  add_test(
    NAME formateo_ext3
    COMMAND prueba_formateo_ext3
  )
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/prueba_administracion_particiones.cpp")
  add_executable(
    prueba_administracion_particiones
    tests/prueba_administracion_particiones.cpp
  )
  target_link_libraries(
    prueba_administracion_particiones
    PRIVATE extreamfs_commands
  )
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(
      prueba_administracion_particiones
      PRIVATE -Wall -Wextra -Wpedantic
    )
  endif()
  add_test(
    NAME administracion_particiones
    COMMAND prueba_administracion_particiones
  )
endif()
