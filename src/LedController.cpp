#include "LedController.h"
#include <iostream>
#include <pango/pangocairo.h>



static void alphaBlendBGRA(const cv::Mat& overlayBGRA, cv::Mat& dstBGR, cv::Point pos) {
    CV_Assert(overlayBGRA.type() == CV_8UC4);
    CV_Assert(dstBGR.type() == CV_8UC3);

    for (int y = 0; y < overlayBGRA.rows; ++y) {
        int yy = pos.y + y;
        if (yy < 0 || yy >= dstBGR.rows) continue;

        const cv::Vec4b* oRow = overlayBGRA.ptr<cv::Vec4b>(y);
        cv::Vec3b* dRow = dstBGR.ptr<cv::Vec3b>(yy);

        for (int x = 0; x < overlayBGRA.cols; ++x) {
            int xx = pos.x + x;
            if (xx < 0 || xx >= dstBGR.cols) continue;

            const cv::Vec4b& o = oRow[x];
            float a = o[3] / 255.0f;          // 알파
            if (a <= 0.01f) continue;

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
//BGRA 오버레이를 BGRA 캔버스위에 합성
static void alphaBlendBGRAtoBGRA(const cv::Mat& overlayBGRA, cv::Mat& dstBGRA, cv::Point pos) {
    CV_Assert(overlayBGRA.type() == CV_8UC4);
    CV_Assert(dstBGRA.type() == CV_8UC4);

    for (int y = 0; y < overlayBGRA.rows; ++y) {
        int yy = pos.y + y;
        if (yy < 0 || yy >= dstBGRA.rows) continue;

        const cv::Vec4b* oRow = overlayBGRA.ptr<cv::Vec4b>(y);
        cv::Vec4b* dRow = dstBGRA.ptr<cv::Vec4b>(yy);

        for (int x = 0; x < overlayBGRA.cols; ++x) {
            int xx = pos.x + x;
            if (xx < 0 || xx >= dstBGRA.cols) continue;

            const cv::Vec4b& o = oRow[x];
            float a = o[3] / 255.0f;
            if (a <= 0.01f) continue;

            cv::Vec4b& d = dRow[xx];
            d[0] = cv::saturate_cast<uchar>(d[0] * (1 - a) + o[0] * a);
            d[1] = cv::saturate_cast<uchar>(d[1] * (1 - a) + o[1] * a);
            d[2] = cv::saturate_cast<uchar>(d[2] * (1 - a) + o[2] * a);
            d[3] = std::max(d[3], o[3]); // alpha 보존
        }
    }
}

LedController::LedController(const std::string& ip, int port) 
    : sender(ip, port), encoder({256, 192}) {
    
    // 전송 영역 초기화
    region.type = 1;
    region.sx = 0;
    region.sy = 0;
    region.width = 255; // 256 오버플로우 방지
    region.height = 192;

    failStreak = 0;
    nextRetryAt = std::chrono::steady_clock::now();
    lastRecvTime = std::chrono::steady_clock::now();
}

bool LedController::init() {
    if (!sender.connectTcp()) return false;
    sender.sendS1A(true);
    notifyVideoAlive(); //시작 시점 초기화
    prepareStaticOverlays(); // "안전운전하세요" 등을 미리 그려둠
    return true;
}

void LedController::updateFrame(const cv::Mat& frame, uint64_t id) {
    if (frame.empty()) return;
    if (id == lastId) return;

    // [수정] static 변수로 마지막으로 로그를 찍은 ID를 기억함
    static uint64_t lastPrintedId = 0;

    recvCount++;
    recvLastId = id;

    lastId = id;
    lastRecvTime = std::chrono::steady_clock::now();
    cv::resize(frame, latestFrame, cv::Size(256, 192));

    // 100단위이면서, 이전에 찍었던 ID가 아닐 때만 출력
    if (id % 100 == 0 && id != lastPrintedId) {
        std::cout << "[DEBUG] Frame updated: " << id << std::endl;
        lastPrintedId = id; // 찍었으니까 기억!
    }
}
void LedController::step() {
   auto now = std::chrono::steady_clock::now();
    // --- RX FPS 출력(5초마다) ---
    static auto lastRxPrint = std::chrono::steady_clock::now();
    static uint64_t lastRxCount = 0;

    if (now - lastRxPrint >= std::chrono::seconds(5)) {
        uint64_t c = recvCount.load(std::memory_order_relaxed);
        double rxFps = double(c - lastRxCount) / 5.0;
        std::cout << "[RX FPS] " << rxFps
                  << " fps, lastId=" << recvLastId.load(std::memory_order_relaxed)
                  << "\n";
        lastRxCount = c;
        lastRxPrint = now;
    }

   // --- 영상 끊김 감지 (영상 기준!) -> showError만 갱신 ---
    auto videoAgeMs = nowMs() - lastVideoMs.load(std::memory_order_relaxed);

    bool errNow = (videoAgeMs > 700);  //  더 빨리 에러 진입

    // 에러 해제는 "연속 정상"이 있어야만 풀리게(깜빡임 방지)
    if (!errNow) {
        goodStreak++;
    } else {
        goodStreak = 0;
    }

    //  showError는 errNow가 true면 즉시 ON,
    //  OFF는 연속 정상 3번일 때만
    if (errNow) {
        showError.store(true, std::memory_order_relaxed);
    } else if (goodStreak >= 3) {
        showError.store(false, std::memory_order_relaxed);
    }


    // 에러 프레임은 1번만 생성해두고 계속 재사용
    if (errorFrame.empty()) {
        errorFrame = cv::Mat(192, 256, CV_8UC3, cv::Scalar(0, 0, 0));
        std::string text = "VIDEO ERROR";
        int fontFace = cv::FONT_HERSHEY_SIMPLEX;
        double fontScale = 1.0;
        int thickness = 2;
        int baseline = 0;

        cv::Size textSize = cv::getTextSize(text, fontFace, fontScale, thickness, &baseline);
        cv::Point textOrg((errorFrame.cols - textSize.width) / 2,
                        (errorFrame.rows + textSize.height) / 2);

        cv::putText(errorFrame, text, textOrg, fontFace, fontScale, cv::Scalar(0, 0, 255), thickness);
    }


    // --- 전송 주기 ---
    bool isPeriod  = (now - lastSendTime >= minInterval);
    bool forceSend = (now - lastSendTime >= std::chrono::milliseconds(1000));

    if (isPeriod || forceSend) {
        processAndSend();
        lastSendTime = now;
    }

    maintainConnection(now);
}

// 에러 났던 함수들의 실제 구현
void LedController::prepareStaticOverlays() {
   // 256x192 투명 배경 생성 4cosjf tkdyd 
    staticOverlay = cv::Mat::zeros(192, 256, CV_8UC4);
    
    // 1. "안전운전하세요" 렌더링 및 합성
    cv::Mat msg = renderTextBGRA("안전운전하세요", 200, 40, "Malgun Gothic Bold 18", PANGO_ALIGN_CENTER);
    alphaBlendBGRAtoBGRA(msg,  staticOverlay, cv::Point(28, 140));
    
    // 2. "CCTV-CH1" 렌더링 및 합성
    cv::Mat name = renderTextBGRA("CCTV-CH1", 100, 20, "Arial 10", PANGO_ALIGN_LEFT);
    alphaBlendBGRAtoBGRA(name, staticOverlay, cv::Point(5, 25));
}

bool LedController::isTimeToSend(std::chrono::steady_clock::time_point now) {
    return (now - lastSendTime >= minInterval) && !latestFrame.empty();
}

void LedController::processAndSend() {
    // 1. 성능 측정 시작
    auto start = std::chrono::steady_clock::now();

    // 2. 메모리 재할당 방지 (크기와 타입이 같으면 기존 메모리 재사용)
    if (m_sendFrame.size() != cv::Size(256, 192) || m_sendFrame.type() != CV_8UC3) {
        m_sendFrame.create(192, 256, CV_8UC3);
    }

    // 3. 소스 결정 (Error 또는 영상)
    bool err = showError.load(std::memory_order_relaxed);

    if (err) {
        errorFrame.copyTo(m_sendFrame);
    } else if (!latestFrame.empty()) {
        latestFrame.copyTo(m_sendFrame);
    } else {
        return;
    }

    // 4. 자막 합성
    updateTimeOverlay();
    if (!timeOverlay.empty()) alphaBlendBGRA(timeOverlay, m_sendFrame, cv::Point(5, 5));
    if (!staticOverlay.empty()) alphaBlendBGRA(staticOverlay, m_sendFrame, cv::Point(0, 0));

    // 5. 반전 (Flip)
    cv::flip(m_sendFrame, m_sendFrame, -1);

    // 6. 성능 측정 종료 (인코딩 전까지의 순수 이미지 처리 시간)
    auto end = std::chrono::steady_clock::now();
    lastProcessingMs = std::chrono::duration<double, std::milli>(end - start).count();

    // [디버그 출력] 100프레임마다 한 번씩 속도 보고 (너무 자주 찍으면 성능 저하)
    static int pCount = 0;
    if (++pCount % 100 == 0) {
        std::cout << "[PERF] Image Processing: " << lastProcessingMs << " ms" << std::endl;
    }

    static auto lastTime = std::chrono::steady_clock::now();
    static int frameCount = 0;
    frameCount++;

    auto now = std::chrono::steady_clock::now();
    //초 단위 차이 계산
    auto diff = std::chrono::duration_cast<std::chrono::seconds>(now - lastTime).count();

    if (diff >= 5) { 
    // [수정] 전체 프레임 수를 경과 시간(5초)으로 나누어 평균값 계산
    double avgFps = static_cast<double>(frameCount) / diff;

    std::cout << "--------------------------------------" << std::endl;
    std::cout << "[PERF] Avg Image Processing: " << lastProcessingMs << " ms" << std::endl;
    std::cout << "[FINAL FPS] " << avgFps << " fps (Average over " << diff << "s)" << std::endl;
    std::cout << "--------------------------------------" << std::endl;

    frameCount = 0;
    lastTime = now;
}

    // 7. 인코딩 및 전송
    std::vector<uint8_t> bytes;
    if (encoder.encode(m_sendFrame, bytes, ImageFormat::BMP)) {
        sender.sendImage(bytes, region);
    }
}

int64_t LedController::nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()
    ).count();
}

void LedController::notifyVideoAlive() {
    lastVideoMs.store(nowMs(), std::memory_order_relaxed);
}

void LedController::maintainConnection(std::chrono::steady_clock::time_point now) {
    // 1. 하드웨어 ACK 타임아웃 체크 (5초)
    if (!sender.isHealthy(std::chrono::milliseconds(5000))) {
        if (now >= nextRetryAt) {
            std::cerr << "[Controller] Connection unhealthy, retrying..." << std::endl;
            sender.close();
            if (sender.connectTcp()) {
                sender.sendS1A(true);
                failStreak = 0;
            } else {
                failStreak++;
                // 실패할수록 재시도 간격을 늘림 (백오프)
                int backoffMs = std::min(2000, 200 * failStreak);
                nextRetryAt = now + std::chrono::milliseconds(backoffMs);
            }
        }
    }
}

void LedController::updateTimeOverlay() {
    auto now = std::chrono::steady_clock::now();
    if (now - lastTimeUpdate < std::chrono::seconds(1) && !timeOverlay.empty()) return;

    lastTimeUpdate = now;
    time_t t = time(nullptr);
    struct tm tm_info;
    localtime_r(&t, &tm_info);
    char buf[32];
    strftime(buf, sizeof(buf), "CAM 178 | %H:%M:%S", &tm_info);
    
    timeOverlay = renderTextBGRA(buf, 180, 20, "Arial 9", PANGO_ALIGN_LEFT);
}