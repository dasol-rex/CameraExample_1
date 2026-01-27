#include "RtspReceiver.h"
#include <iostream>
#include <cstdlib>

///네트워크 카메라로부터 실시간 영상 스트림을 끊김 없이 받아 옴
RtspReceiver::RtspReceiver(std::string url) : url_(url) {}

RtspReceiver::~RtspReceiver() {
    stop();
}

bool RtspReceiver::start() {
    closeReq_ = false;
    running_ = false;

    if (th_.joinable()) th_.join();
    if (cap_.isOpened()) cap_.release();

    {   
        std::lock_guard<std::mutex> lock(m_);
        latest_.release();
        frameId_ = 0;
    }

    cap_.open(url_, cv::CAP_FFMPEG);

    if (!cap_.isOpened()) {
        std::cerr << "RTSP 연결 실패: " << url_ << std::endl;
        return false;
    }

    running_ = true;
    th_ = std::thread(&RtspReceiver::loop, this);
    return true;
}

void RtspReceiver::stop() {
    closeReq_ = true;
    running_  = false;

    if (th_.joinable()) th_.join();

    // cap 해제는 스레드가 끝난 후(안전)
    if (cap_.isOpened()) cap_.release();

    closeReq_ = false;
}

void RtspReceiver::loop() {
    int failStreak = 0;

    while (running_) {
        if (closeReq_) break;

        cv::Mat frame;

        // 1) 프레임 읽기
        if (!cap_.read(frame) || frame.empty()) {
            // 연속 실패 누적
            failStreak++;

            // 2) 너무 오래 실패하면 "이 연결은 죽었다"로 판단하고 종료
            // (10ms sleep 기준: 200회면 약 2초)
            if (failStreak >= 200) {
                std::cerr << "[RtspReceiver] read failed too long, forcing reconnect\n";
                running_ = false;   // 스레드 종료 유도 -> monitor가 재연결
                break;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }

        // 성공하면 실패 카운트 리셋
        failStreak = 0;

        // 3) 최신 프레임 저장
        {
            std::lock_guard<std::mutex> lock(m_);
            latest_ = frame;      // clone() 굳이 안 해도 됨(여기서 frame이 새 Mat)
            frameId_++;
        }
    }
}


bool RtspReceiver::getLatestFrame(cv::Mat& outFrame) {
    std::lock_guard<std::mutex> lock(m_);
    if (latest_.empty()) return false;
    
    latest_.copyTo(outFrame); // 안전하게 복사본 전달
    return true;
}

bool RtspReceiver::getLatestFrame(cv::Mat& outFrame, uint64_t& outId) {
    std::lock_guard<std::mutex> lock(m_);
    if (latest_.empty()) return false;
    latest_.copyTo(outFrame);
    outId=frameId_;
    return true;

}