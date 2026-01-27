cmake_minimum_required(VERSION 3.16)
project(CameraProject LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 1. 패키지 찾기
find_package(PkgConfig REQUIRED)
pkg_check_modules(PANGOCAIRO REQUIRED IMPORTED_TARGET pangocairo)

# # 터미널에 경로 출력
# message(STATUS "PangoCairo Include Dirs: ${PANGOCAIRO_INCLUDE_DIRS}")
# message(STATUS "PangoCairo Libraries: ${PANGOCAIRO_LIBRARIES}")

# 리눅스용 OpenCV는 보통 opencv4로 검색됩니다.
pkg_check_modules(OPENCV REQUIRED IMPORTED_TARGET opencv4)

# 2. 실행 파일 생성
add_executable(CameraProject
    src/main.cpp
    src/LedSender.cpp
    src/RtspReceiver.cpp
    src/ImageEncoder.cpp
    src/LedController.cpp
    src/SystemManager.cpp
)

# 3. 헤더 경로 설정
target_include_directories(CameraProject PRIVATE
    include
    ${PANGOCAIRO_INCLUDE_DIRS}
    ${OPENCV_INCLUDE_DIRS}
    /usr/include/glib-2.0
    /usr/lib/aarch64-linux-gnu/glib-2.0/include
)

# 4. 라이브러리 링크 (OS별 분기 처리)
target_link_libraries(CameraProject PRIVATE
    PkgConfig::PANGOCAIRO
    PkgConfig::OPENCV
    ${PANGOCAIRO_LIBRARIES} # 추가적인 링크 에러 방지
    gobject-2.0  # <--- 이 부분이 glib-object.h 에러를 잡음
    glib-2.0
)

if(WIN32)
    target_link_libraries(CameraProject PRIVATE ws2_32)
else()
    # 리눅스에서는 pthread가 필요함
    find_package(Threads REQUIRED)
    target_link_libraries(CameraProject PRIVATE Threads::Threads)
endif()