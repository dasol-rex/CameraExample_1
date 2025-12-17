#pragma once
#include <opencv2/opencv.hpp>
#include <vector>
#include <cstdint>
#include <fstream>

enum class ImageFormat {
   BMP = 1,
   PNG = 2
};

struct ImageEncodeOption {
   //영상의 넓이와 높이
   int targetWidth;
   int targetHeight;
   ImageFormat format;//BMP, PNGdud
};

class ImageEncoder {
public:
    explicit ImageEncoder(const ImageEncodeOption& option); 
    bool encode(const cv::Mat& input, std::vector<uint8_t>& outBytes, ImageFormat type); // 
    bool loadFile(const std::string& path, std::vector<uint8_t>& out);
    static bool toBgr24(const cv::Mat& src, cv::Mat& dst);
private:
    ImageEncodeOption option_;
    void resizeToPanel(const cv::Mat& src, cv::Mat& dst);

};
