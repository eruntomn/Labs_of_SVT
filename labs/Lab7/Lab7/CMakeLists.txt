cmake_minimum_required(VERSION 3.10)

# Имя проекта
project(Lab7)

# Стандарт C++
set(CMAKE_CXX_STANDARD 17)

# Создаем 4 отдельные программы
add_executable(TCPServer TCPServer.cpp)
add_executable(TCPClient TCPClient.cpp)
add_executable(UDPServer UDPServer.cpp)
add_executable(UDPClient UDPClient.cpp)

# Подключаем Winsock (если нужно)
if(WIN32)
    target_link_libraries(TCPServer ws2_32)
    target_link_libraries(TCPClient ws2_32)
    target_link_libraries(UDPServer ws2_32)
    target_link_libraries(UDPClient ws2_32)
endif()