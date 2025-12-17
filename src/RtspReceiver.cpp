#include "RtspReceiver.h"
#include <iostream>

///네트워크 카메라로부터 실시간 영상 스트림을 끊김 없이 받아 옴
RtspReceiver::RtspReceiver(std::string url) : url_(url) {}

RtspReceiver::~RtspReceiver() {
    stop();
}

bool RtspReceiver::start() {
    cap_.open(url_, cv::CAP_FFMPEG);
    if (!cap_.isOpened()) {
        std::cerr << "RTSP 연결 실패: " << url_ << std::endl;
        return false;
    }

    running_ = true;
    // 백그라운드에서 영상을 계속 받는 스레드 시작
    th_ = std::thread(&RtspReceiver::loop, this);
    return true;
}

void RtspReceiver::stop() {
    running_ = false;
    if (th_.joinable()) {
        th_.join();
    }
    if (cap_.isOpened()) {
        cap_.release();
    }
}

void RtspReceiver::loop() {
    while (running_) {
        cv::Mat frame;
        if (!cap_.read(frame)) {
            // 파일 끝에 도달했을 경우
            if (url_.find("rtsp://") == std::string::npos) { // RTSP가 아니라 파일이라면
                cap_.set(cv::CAP_PROP_POS_FRAMES, 0); // 처음으로 되돌리기
                continue;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }

        {
            std::lock_guard<std::mutex> lock(m_);
            latest_ = frame.clone();
            frameId_++;
        }
        
        // 파일의 경우 너무 빨리 읽지 않도록 약간의 지연시간 추가 (예: 30fps)
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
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