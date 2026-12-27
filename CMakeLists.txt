# re5-recompiled — build raiz.
#
#   cmake --preset linux-debug && cmake --build --preset linux-debug && ctest --preset linux-debug
#
# Alvos:
#   re5_runtime    biblioteca estática: memória do guest, dispatch, thunks, HLE Win32
#   re5_generated  código gerado (generated/src) ou o stub vazio antes da Fase 2
#   re5            executável host
cmake_minimum_required(VERSION 3.22)
project(re5_recompiled LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(RE5_BUILD_TESTS "Testes unitários e de ponta a ponta" ON)
set(RE5_GENERATED_DIR "${CMAKE_SOURCE_DIR}/generated/src" CACHE PATH
    "Saída do scripts/run_lift.py lift (vazia = usa o stub)")
set(RE5_PCRECOMP_DIR "${CMAKE_SOURCE_DIR}/tools/pcrecomp" CACHE PATH "pcrecomp vendorizado")

find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)

# SDL2 (janela cross-platform, eventos e superfície de apresentação)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/SDL2 EXCLUDE_FROM_ALL)
# Recomp Achievements (RecompLauncher): conquistas do jogo no launcher. Sem RL_SESSION toda chamada é nula.
add_subdirectory(third_party/recomp-achievements/sdk EXCLUDE_FROM_ALL)

if(ANDROID AND CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
    add_subdirectory(third_party/libadrenotools EXCLUDE_FROM_ALL)
    target_link_libraries(hook_impl -lc++_static -lc++abi)
    foreach(hk hook_impl main_hook file_redirect_hook gsl_alloc_hook)
        target_link_options(${hk} PRIVATE -Wl,-z,max-page-size=16384)
    endforeach()
endif()

add_subdirectory(runtime)
add_subdirectory(generated)

if(ANDROID)
    add_library(re5 SHARED runtime/src/host/main.c)
    set_target_properties(re5 PROPERTIES LINKER_LANGUAGE CXX)
    target_link_libraries(re5 PRIVATE "-Wl,--whole-archive,$<TARGET_FILE:SDL2-static>,--no-whole-archive" re5_runtime re5_generated -lc++_static -lc++abi log)
    # O libre5.so exporta ~74 mil simbolos (21,5 mil funcoes L_ do guest) e, sem -Bsymbolic, cada chamada entre
    # elas passa por um stub de PLT (adrp+ldr+br indireto) e por um JUMP_SLOT resolvido na carga (BIND_NOW).
    # Com -Bsymbolic-functions o lld liga as chamadas dentro da lib direto (bl). Nada interpõe simbolos do libre5.
    option(RE5_ANDROID_BSYMBOLIC "Liga as chamadas internas do libre5.so direto, sem PLT" ON)
    if(RE5_ANDROID_BSYMBOLIC)
        target_link_options(re5 PRIVATE -Wl,-Bsymbolic-functions)
    endif()
    # O lld deixa cada .text$hNNNNN (config/hot_functions.txt) como uma seção à parte, na ordem dos arquivos: as 100
    # funções mais quentes ficavam espalhadas em 162 páginas em vez de 103. O script as junta em ordem de calor, com
    # o dispatch do runtime na frente (RE5_HOT_TEXT). Só muda a ligação.
    option(RE5_ANDROID_HOT_LAYOUT "Funções quentes juntas e em ordem de calor no libre5.so" OFF)
    if(RE5_ANDROID_HOT_LAYOUT)
        target_link_options(re5 PRIVATE "-Wl,-T,${CMAKE_SOURCE_DIR}/config/android_hot.ld")
        set_target_properties(re5 PROPERTIES LINK_DEPENDS "${CMAKE_SOURCE_DIR}/config/android_hot.ld")
    endif()
    if(TARGET hook_impl)
        add_dependencies(re5 hook_impl main_hook file_redirect_hook gsl_alloc_hook)
    endif()
    # Estresse do job system e medida em µs por lote no próprio aparelho, sem o jogo (scripts/teste_jobs_android.sh).
    # Fora do build normal: ninja test_job_system.
    add_executable(test_job_system EXCLUDE_FROM_ALL tests/unit/test_job_system.c)
    set_target_properties(test_job_system PROPERTIES LINKER_LANGUAGE CXX)
    target_link_libraries(test_job_system PRIVATE re5_runtime -lc++_static -lc++abi log android)
else()
    add_executable(re5 runtime/src/host/main.c)
    target_link_libraries(re5 PRIVATE re5_runtime re5_generated)
endif()

# Servidor de retransmissao do multiplayer (nao precisa do jogo): re5_server --port 27040
if(NOT ANDROID)
    add_executable(re5_server tools/re5_server/re5_server.c)
    if(WIN32)
        target_link_libraries(re5_server PRIVATE ws2_32)
    endif()
endif()

# Vulkan no Windows: os d3d9.dll x64 da DXVK (scripts/build_dxvk.sh <versão>) vão
# para dxvk/<versão>/ ao lado do re5.exe; o runtime carrega a mais nova que a
# GPU aceita (runtime/src/gfx/d3d9_host.c; RE5_D3D9_DLL=d3d9.dll usa o do sistema).
set(RE5_DXVK_DIR "${CMAKE_SOURCE_DIR}/build/dxvk" CACHE PATH "Build da DXVK (scripts/build_dxvk.sh)")
if(WIN32)
    set(RE5_DXVK_FOUND "")
    foreach(ver 3.1.1 2.6.2)
        if(EXISTS "${RE5_DXVK_DIR}/${ver}/d3d9.dll")
            list(APPEND RE5_DXVK_FOUND ${ver})
            add_custom_command(TARGET re5 POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:re5>/dxvk/${ver}"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${RE5_DXVK_DIR}/${ver}/d3d9.dll"
                        "$<TARGET_FILE_DIR:re5>/dxvk/${ver}/d3d9.dll"
                VERBATIM)
        endif()
    endforeach()
    if(NOT RE5_DXVK_FOUND)
        message(WARNING "Nenhuma DXVK em ${RE5_DXVK_DIR}/<versão>: o re5 usará o d3d9.dll do sistema. "
                        "Rode scripts/build_dxvk.sh 2.6.2 (e 3.1.1) para o Vulkan.")
    endif()
endif()

if(RE5_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
