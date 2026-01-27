#pragma once
#include <opencv2/opencv.hpp>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>

class RtspReceiver {
public:
    explicit RtspReceiver(std::string url);
    ~RtspReceiver();

    bool start();
    void stop();

    // 최신 프레임 1장을 안전하게 복사해서 가져오기 (clone)
    bool getLatestFrame(cv::Mat& outFrame);

    // 상태 확인용
    bool isRunning() const { return running_; }
    bool getLatestFrame(cv::Mat& outFrame, uint64_t& outId);


private:
    void loop();

private:
    std::string url_;
    cv::VideoCapture cap_;

    std::thread th_;
    std::atomic<bool> running_{false};
    std::atomic<bool> closeReq_{false};   // ★ 클래스 멤버로!


    std::mutex m_;
    cv::Mat latest_;
    uint64_t frameId_{0};
};