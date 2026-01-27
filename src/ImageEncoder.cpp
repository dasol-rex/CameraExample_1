#include "ImageEncoder.h"
///영상 프레임을 전광판 규격에 맞춰 실시간으로 가공하고 인코딩하는 클래스
ImageEncoder::ImageEncoder(const ImageEncodeOption& opt)
    : option_(opt) {}

bool ImageEncoder::encode(const cv::Mat& input,
                          std::vector<uint8_t>& outBytes,
                          ImageFormat type) {
    if (input.empty()) return false;

    cv::Mat resized;
    resizeToPanel(input, resized);

    cv::Mat bgr24;
    if (!toBgr24(resized, bgr24)) return false;

    // BMP 24bpp 고정
    return cv::imencode(".bmp", bgr24, outBytes);

}
//전광판으로 보내는 진짜 이미지 데이터 정보 
bool ImageEncoder::loadFile(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;

    out.assign(std::istreambuf_iterator<char>(ifs),
               std::istreambuf_iterator<char>());
    return true;
}


void ImageEncoder::resizeToPanel(const cv::Mat& src, cv::Mat& dst) {
    cv::resize(
        src,
        dst,
        cv::Size(option_.targetWidth, option_.targetHeight),
        0, 0,
        cv::INTER_LINEAR
    );
}

bool ImageEncoder::toBgr24(const cv::Mat& src, cv::Mat& dst) {
    if (src.empty()) return false;

    if (src.channels() == 3) {
        dst = src;
        return true;
    }
    if (src.channels() == 4) {
        cv::cvtColor(src, dst, cv::COLOR_BGRA2BGR);
        return true;
    }
    if (src.channels() == 1) {
        cv::cvtColor(src, dst, cv::COLOR_GRAY2BGR);
        return true;
    }
    return false;
}