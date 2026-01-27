#pragma once
#include <chrono>
#include <string>
#include "RtspReceiver.h"

enum class SystemState { RUNNING, SUSPECT, RECONNECT, BACKOFF };

class SystemManager {
private:
    SystemState state = SystemState::RUNNING;
    std::chrono::steady_clock::time_point lastFrameTime;
    std::chrono::steady_clock::time_point nextRetryAt;
    
    // --- FPS 직접 계산용 변수 ---
    int frameCount = 0;
    std::chrono::steady_clock::time_point lastFpsCalcTime;
    double currentFps = 0.0;
    // -----------------------

    int reconnectCount = 0;
    std::string source;

public:
    SystemManager(const std::string& rtspUrl);
    // 이제 외부에서 FPS를 안 넘겨줘도 됩니다.
    bool shouldReconnect();        // ★ 추가
    void resetAfterReconnect();    // ★ (선택) 추가
    void monitor(RtspReceiver*& rx, bool& rxRunning); 
    void onFrameReceived();
};