# CMakeList.txt: проект CMake для Lab8; включите исходный код и определения,
# укажите здесь логику для конкретного проекта.
#

# Добавьте источник в исполняемый файл этого проекта.
add_executable (Lab8 "Lab8.cpp" "Lab8.h")

if (CMAKE_VERSION VERSION_GREATER 3.12)
  set_property(TARGET Lab8 PROPERTY CXX_STANDARD 20)
endif()

# TODO: Добавьте тесты и целевые объекты, если это необходимо.
