cmake_minimum_required(VERSION 3.20)
project(modrinth_sandbox_jni LANGUAGES C)
find_package(Java 17 REQUIRED COMPONENTS Development)
find_package(JNI REQUIRED)
find_library(SANDBOX_LIBRARY NAMES modrinth_sandbox
    HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../../../target/release" REQUIRED)

set(source "${CMAKE_CURRENT_SOURCE_DIR}/src/com/modrinth/sandbox/Sandbox.java")
set(header "${CMAKE_CURRENT_BINARY_DIR}/com_modrinth_sandbox_Sandbox.h")
set(classes "${CMAKE_CURRENT_BINARY_DIR}/classes")
set(jar "${CMAKE_CURRENT_BINARY_DIR}/modrinth-sandbox.jar")
add_custom_command(OUTPUT "${header}" "${jar}"
    COMMAND "${Java_JAVAC_EXECUTABLE}" --release 17 -encoding UTF-8 -h "${CMAKE_CURRENT_BINARY_DIR}" -d "${classes}" "${source}"
    COMMAND "${Java_JAR_EXECUTABLE}" --create --file "${jar}" -C "${classes}" .
    DEPENDS "${source}" VERBATIM)
add_library(modrinth_sandbox_jni SHARED sandbox.c "${header}")
target_compile_features(modrinth_sandbox_jni PRIVATE c_std_11)
target_include_directories(modrinth_sandbox_jni PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" ${JNI_INCLUDE_DIRS})
target_link_libraries(modrinth_sandbox_jni PRIVATE "${SANDBOX_LIBRARY}")

include(CTest)
if(BUILD_TESTING AND UNIX)
    add_test(NAME jni_smoke COMMAND "${Java_JAVA_EXECUTABLE}" -Xcheck:jni
        "-Djava.library.path=$<TARGET_FILE_DIR:modrinth_sandbox_jni>"
        -cp "${jar}" "${CMAKE_CURRENT_SOURCE_DIR}/test/Smoke.java")
    set_tests_properties(jni_smoke PROPERTIES TIMEOUT 30)
endif()
