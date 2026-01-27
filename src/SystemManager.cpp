#include "SystemManager.h"
#include <iostream>
#include <thread>

SystemManager::SystemManager(const std::string& rtspUrl) : source(rtspUrl) {
    auto now = std::chrono::steady_clock::now();
    lastFrameTime = now;
    lastFpsCalcTime = now;
    nextRetryAt = now;
}

void SystemManager::onFrameReceived() {
    auto now = std::chrono::steady_clock::now();
    lastFrameTime = now;
    state = SystemState::RUNNING;
    reconnectCount = 0; // 연결 성공 시 카운트 리셋!

    // FPS 계산 로직 (1초마다 갱신)
    frameCount++;
    auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastFpsCalcTime).count();
    if (duration >= 1000) {
        currentFps = (frameCount * 1000.0) / duration;
        frameCount = 0;
        lastFpsCalcTime = now;
        // 디버그용 (필요 없으면 삭제)
        // std::cout << "[DEBUG] Real-time RX FPS: " << currentFps << std::endl;
    }
}

void SystemManager::monitor(RtspReceiver*& rx, bool& rxRunning) {
    auto now  = std::chrono::steady_clock::now();
    auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastFrameTime).count();

    if (diff > 1000) currentFps = 0.0;

    if ((diff > 1500 || currentFps < 5.0) && now >= nextRetryAt) {
        reconnectCount++;

        int waitSec = (reconnectCount > 5) ? 15 : 3;

        std::cout << "[SYSTEM] 문제 감지! 재시도 #" << reconnectCount
                  << " (" << waitSec << "초 대기)" << std::endl;

        // 1) 기존 rx 정리
        if (rx) {
            rx->stop();
            delete rx;
            rx = nullptr;
        }
        rxRunning = false;

        // 2) 새로 생성/시작
        rx = new RtspReceiver(source);
        rxRunning = rx->start();

        // 3) "진짜 성공" 판정: 2초 안에 ID가 5번 이상 증가해야 OK
        bool ok = false;
        int good = 0;
        uint64_t prevId = 0;
        auto t0 = std::chrono::steady_clock::now();

        while (std::chrono::steady_clock::now() - t0 < std::chrono::seconds(2)) {
            cv::Mat tmp;
            uint64_t tmpId = 0;

            if (rxRunning && rx && rx->getLatestFrame(tmp, tmpId)) {
                if (tmpId != prevId) {
                    prevId = tmpId;
                    if (++good >= 5) { ok = true; break; }
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }

        if (!ok) {
            std::cout << "[SYSTEM] Reconnect unstable (no enough frames). retry.\n";
            if (rx) {
                rx->stop();
                delete rx;
                rx = nullptr;
            }
            rxRunning = false;
        } else {
            // 진짜 성공이면 실패 카운트 리셋(선택)
            reconnectCount = 0;
        }

        // 4) 다음 재시도 시간 설정 (한 번만!)
        nextRetryAt = std::chrono::steady_clock::now() + std::chrono::seconds(waitSec);
    }
}

bool SystemManager::shouldReconnect() {
    auto now = std::chrono::steady_clock::now();
    auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastFrameTime).count();
    bool isStuck = (currentFps < 5.0 && diff > 1000);

    if ((diff > 1500 || isStuck) && now >= nextRetryAt) {
        nextRetryAt = now + std::chrono::seconds(2);
        return true;
    }
    return false;
}

void SystemManager::resetAfterReconnect() {
    auto now = std::chrono::steady_clock::now();
    lastFrameTime = now;
    lastFpsCalcTime = now;
    currentFps = 0.0;
    frameCount = 0;
}
