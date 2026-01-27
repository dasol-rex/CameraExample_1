#include <signal.h>
#include "RtspReceiver.h"
#include "ImageEncoder.h"
#include "LedSender.h"
#include "LedController.h"
#include "SystemManager.h"
#include <iostream>
#include <opencv2/opencv.hpp>
#include <pango/pangocairo.h>
#include <chrono>
#include <thread>  

std::mutex rxMtx;

int main() {
    signal(SIGPIPE, SIG_IGN);

    LedController led("192.168.10.250", 7531);
    if (!led.init()) return 1;

    std::string videoSource = "rtsp://admin:rex6885!@172.20.0.179:554/video1";
    
    RtspReceiver* rx = new RtspReceiver(videoSource);
    SystemManager manager(videoSource);
    

    bool rxRunning = rx->start();
    
    // 재연결 시 rx 객체가 교체될 때를 위한 뮤텍스 (SystemManager와 공유)
    // 혹은 monitor 내부에서만 처리가 완결된다면 safe-check를 강화해야 함

    cv::Mat lastGood;
    uint64_t lastGoodId = 0;
    auto lastLedSend = std::chrono::steady_clock::now();

    while (true) {
        cv::Mat frame;
        uint64_t id = 0;
        bool got = false;

        {
            std::lock_guard<std::mutex> lk(rxMtx);
            if (rxRunning && rx && rx->getLatestFrame(frame, id)) {
                got = true;
                lastGood = frame;
                lastGoodId = id;
                manager.onFrameReceived();
            }
        }

        auto now = std::chrono::steady_clock::now();

        if (!lastGood.empty() && (now - lastLedSend) > std::chrono::milliseconds(500)) {
        led.updateFrame(got ? frame : lastGood, got ? id : lastGoodId);  // 수정
        lastLedSend = now;
    }

        {
            std::lock_guard<std::mutex> lk(rxMtx);
            manager.monitor(rx, rxRunning);   // 여기서 rx를 stop/delete/new 할 수 있으니 보호 필수
        }

        led.step();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    if (rx) { rx->stop(); delete rx; }
    return 0;
}