#include <signal.h>
#include "RtspReceiver.h"
#include "ImageEncoder.h"
#include "LedSender.h"
#include <iostream>
#include <opencv2/opencv.hpp>
#include <pango/pangocairo.h>
#include <chrono>
#include <thread>   

// 1. 알파 블렌딩 함수
static void alphaBlendBGRA(const cv::Mat& overlayBGRA, cv::Mat& dstBGR, cv::Point pos) {
    for (int y = 0; y < overlayBGRA.rows; ++y) {
        int yy = pos.y + y;
        if (yy < 0 || yy >= dstBGR.rows) continue;
        const cv::Vec4b* oRow = overlayBGRA.ptr<cv::Vec4b>(y);
        cv::Vec3b* dRow = dstBGR.ptr<cv::Vec3b>(yy);
        for (int x = 0; x < overlayBGRA.cols; ++x) {
            int xx = pos.x + x;
            if (xx < 0 || xx >= dstBGR.cols) continue;
            const cv::Vec4b& o = oRow[x];
            float a = o[3] / 255.0f;
            if (a <= 0.05f) continue; // 투명도 임계값
            cv::Vec3b& d = dRow[xx];
            d[0] = cv::saturate_cast<uchar>(d[0] * (1 - a) + o[0] * a);
            d[1] = cv::saturate_cast<uchar>(d[1] * (1 - a) + o[1] * a);
            d[2] = cv::saturate_cast<uchar>(d[2] * (1 - a) + o[2] * a);
        }
    }
}

// 2. 텍스트 렌더링 함수 (중앙 정렬 옵션 추가)
static cv::Mat renderTextBGRA(const std::string& utf8, int w, int h, const char* fontDesc, PangoAlignment align = PANGO_ALIGN_LEFT) {
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(surface);
    cairo_set_source_rgba(cr, 0, 0, 0, 1);//1=검은배경, 0=투명배경
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_paint(cr);

    PangoLayout* layout = pango_cairo_create_layout(cr);
    pango_layout_set_text(layout, utf8.c_str(), -1);
    PangoFontDescription* desc = pango_font_description_from_string(fontDesc);
    pango_layout_set_font_description(layout, desc);
    pango_font_description_free(desc);

    pango_layout_set_width(layout, w * PANGO_SCALE);
    pango_layout_set_alignment(layout, align);

    cairo_set_source_rgba(cr, 1, 1, 1, 1); // 흰색 글자
    pango_cairo_show_layout(cr, layout);

    unsigned char* data = cairo_image_surface_get_data(surface);
    int stride = cairo_image_surface_get_stride(surface);
    cv::Mat argb(h, w, CV_8UC4, data, stride);
    cv::Mat bgra; argb.copyTo(bgra);

    g_object_unref(layout);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    return bgra;
}

int main() {
    signal(SIGPIPE, SIG_IGN);
    LedSender sender("192.168.10.250", 7531);

    // [빌드/실행 직후 첫 메시지]
    std::cout << "========================================" << std::endl;
    std::cout << " LED System Started (Build: " << __DATE__ << " " << __TIME__ << ")" << std::endl;
    std::cout << " Target: 192.168.10.250, Resolution: 256x192" << std::endl;
    std::cout << "========================================" << std::endl;


    LedImageRegion region{};
    region.type = 1;
    region.sx = 0;
    region.sy = 0;
    region.width = 256;
    region.height = 192;
    //에러 재연결 시도
    static int failStreak = 0;
    static auto nextRetryAt = std::chrono::steady_clock::now();

    

    // --- [1. 여기에 첫 번째 에러 처리 삽입] ---
    if (!sender.connectTcp()) {
        std::cerr << "TCP Connect Failed! Check IP or Network: " << strerror(errno) << "\n";
        return 1; 
    }
    sender.sendS1A(true); // 연결 직후 초기화 명령 전송
    // ----------------------------------------
    //카메라 소스 설정 (RTSP 주소나 파일경로 지정)
    std::string videoSource = "/home/rex/20161027_143105825.mp4";
    RtspReceiver rx(videoSource);
    if (!rx.start()) {
        std::cerr << "Video file open failed!\n";
        return 1;
    }

    ImageEncoder encoder({256, 192});

    cv::Mat centerOverlay = renderTextBGRA("안전운전하세요", 200, 40, "Malgun Gothic Bold 18", PANGO_ALIGN_CENTER);
    //CamName
    cv::Mat infoOverlay   = renderTextBGRA("CCTV-CH1", 100, 20, "Arial 10", PANGO_ALIGN_LEFT);

    uint64_t lastId = 0;
    auto lastSend = std::chrono::steady_clock::now();
    auto lastTimeUpdate = std::chrono::steady_clock::now();
    const auto minInterval = std::chrono::milliseconds(30);

    cv::Mat timeOverlay;

    cv::Mat latestFrame;
    uint64_t latestId = 0;

    // --- [성능 모니터링 변수] ---
    int frameCount = 0;
    auto lastFpsTime = std::chrono::steady_clock::now();
    const auto reportInterval = std::chrono::minutes(1); // (원하는 대로 변경 가능)
    // --------------------------

    while (true) {
        // 1) 최신 프레임 갱신 (가능할 때만)
        cv::Mat frame;
        uint64_t id = 0;
        if (rx.getLatestFrame(frame, id) && id != latestId) {
            latestId = id;
            cv::resize(frame, latestFrame, cv::Size(256, 192));

            // 오버레이는 여기서 latestFrame에 적용해도 되고,
            // 보내기 직전에 복사본 만들어 적용해도 됨(아래 설명)
        }

        auto now = std::chrono::steady_clock::now();

        // 1. 주기적 성능 보고 로직
        auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - lastFpsTime);
        if (elapsed >= reportInterval) {
            double avgFps = (double)frameCount / elapsed.count();
            
            // 현재 시간 가져오기 (보고용)
            time_t t = time(nullptr);
            struct tm tm_info;
            localtime_r(&t, &tm_info);
            char logTime[32];
            strftime(logTime, sizeof(logTime), "%Y-%m-%d %H:%M:%S", &tm_info);

            std::cout << "[" << logTime << "] Status Report:" << std::endl;
            std::cout << "  - Average FPS: " << avgFps << " (Total Frames: " << frameCount << ")" << std::endl;
            std::cout << "  - Connection: Healthy" << std::endl;
            std::cout << "----------------------------------------" << std::endl;

            frameCount = 0;      // 카운트 초기화
            lastFpsTime = now;   // 기준 시간 갱신
        }

        // 2) 전송 주기 도달 시에만 encode+send
        if (!latestFrame.empty() && now - lastSend >= minInterval) {
            lastSend = now;

            cv::Mat sendFrame = latestFrame.clone(); // ✅ 최신 프레임 복사본

            // 시간 레이어 업데이트(1초마다)
            if (now - lastTimeUpdate >= std::chrono::seconds(1) || timeOverlay.empty()) {
                lastTimeUpdate = now;
                time_t t = time(nullptr);
                struct tm tm_info;
                localtime_r(&t, &tm_info);
                char timeBuf[32];
                strftime(timeBuf, sizeof(timeBuf), "%H:%M:%S", &tm_info);
                //카메라 정보 지정
                std::string fullLabel = "CAM 178 | " + std::string(timeBuf);
                timeOverlay = renderTextBGRA(fullLabel, 180, 20, "Arial 9", PANGO_ALIGN_LEFT);
            }

            // 오버레이 합성
            if (!timeOverlay.empty()) alphaBlendBGRA(timeOverlay, sendFrame, cv::Point(5, 5));
            alphaBlendBGRA(centerOverlay, sendFrame, cv::Point(28, 140));
            alphaBlendBGRA(infoOverlay, sendFrame, cv::Point(5, 25));

            // 필요할 때만 flip
            cv::flip(sendFrame, sendFrame, -1);

            std::vector<uint8_t> bytes;
           if (encoder.encode(sendFrame, bytes, ImageFormat::BMP)) {

                bool ok = sender.sendImage(bytes, region);

                if (ok) {
                    frameCount++;
                    failStreak = 0;  // ✅ 성공하면 실패 카운트 리셋
                } else {
                    failStreak++;

                    auto now = std::chrono::steady_clock::now();

                    if (now >= nextRetryAt) {
                        std::cerr << "[MAIN] send failed, recovery attempt (streak="
                                << failStreak << ")\n";

                        sender.close();

                        if (sender.connectTcp()) {
                            sender.sendS1A(true); // 전광판 재초기화
                        }

                        int backoffMs = std::min(2000, 200 * failStreak);
                        nextRetryAt = now + std::chrono::milliseconds(backoffMs);
                    }
                }
            }

            //5초 이상 ACK 없으면 복구 
            static auto lastWatch = std::chrono::steady_clock::now();
            if (now - lastWatch >= std::chrono::seconds(1)) {
                lastWatch = now;

                if (!sender.isHealthy(std::chrono::milliseconds(5000))) {
                    std::cerr << "[LED] ACK timeout -> reconnect\n";
                    sender.close();
                    if (sender.connectTcp()) {
                        sender.sendS1A(true);
                    }
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    rx.stop();
    return 0;
}
