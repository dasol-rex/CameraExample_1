#pragma once
#include <opencv2/opencv.hpp>
#include <chrono>
#include <vector>
#include <atomic>
#include <cstdint>
#include <fstream>
#include "LedSender.h"
#include "ImageEncoder.h"

class LedController {
public:
    LedController(const std::string& ip, int port);
    void notifyVideoAlive();
    LedImageRegion region;

    bool init();                                     // 초기 연결 및 설정
    void updateFrame(const cv::Mat& frame, uint64_t id); // 새 프레임 입력
    void step();                                     // 주기적 실행 (main의 while 내부용)
    std::atomic<bool> showError{false};  // 

private:

    // 통신 및 상태 관리 변수들은 내부에서만 쓰므로 private
    int failStreak = 0;
    int goodStreak = 0;
    std::chrono::steady_clock::time_point nextRetryAt;
    
    // --- 자막 관련 내부 함수 추가 ---
    void prepareStaticOverlays(); // "안전운전", "CCTV-CH1" 미리 그리기
    void updateTimeOverlay();      // 매초 시간을 업데이트해서 그리기

    // 내부 헬퍼 함수 (에러가 났던 부분들)
    bool isTimeToSend(std::chrono::steady_clock::time_point now);
    void processAndSend();
    void maintainConnection(std::chrono::steady_clock::time_point now);

    // 멤버 변수
    LedSender sender;
    ImageEncoder encoder;
    cv::Mat latestFrame;
    cv::Mat errorFrame;
    cv::Mat sendFrame; // 전송용 프레임 버퍼
    cv::Mat m_sendFrame;


    //자막 저장용 변수 추가
    cv::Mat staticOverlay; // 안전운전 + 채널명 (합본)
    cv::Mat timeOverlay;   // 실시간 시간 정보
    
    uint64_t lastId = 0;
    std::chrono::steady_clock::time_point lastRecvTime;
    std::chrono::steady_clock::time_point lastSendTime;
    std::chrono::steady_clock::time_point lastTimeUpdate; // 시간 갱신 주기 관리
    std::chrono::steady_clock::time_point lastProcessTime;
    std::atomic<int64_t> lastVideoMs{0};
    static int64_t nowMs();
    std::atomic<uint64_t> recvCount{0};
    std::atomic<uint64_t> recvLastId{0};
    double lastProcessingMs = 0; // copyTo + 합성 + flip에 걸린 시간
    const std::chrono::milliseconds minInterval{30};
};