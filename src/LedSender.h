#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <chrono>

#ifdef _WIN32
    #include <winsock2.h>
    #include <ws2tcpip.h>
#else
    #include <sys/socket.h>
    #include <netinet/in.h>
    #include <arpa/inet.h>
    #include <unistd.h>

    // 리눅스에는 없는 윈도우 스타일 매크로 정의
    typedef int SOCKET;
    #define INVALID_SOCKET  (SOCKET)(~0)
    #define SOCKET_ERROR            (-1)
#endif

struct LedImageRegion {
   uint8_t type;
    uint8_t rsv[3];
    uint16_t sx{0};
    uint16_t sy{0};
    uint16_t width{0};
    uint16_t height{0};
};

class LedSender {
public:
    LedSender(std::string ip, uint16_t port);
    ~LedSender();
    //연결관리
    bool connectTcp();
    void close();
    // BMP/PNG "파일 바이트"를 프로토콜 패킷으로 만들어 전송
    bool sendImage(const std::vector<uint8_t>& imageBytes,
                   const LedImageRegion& region); // type 값은 문서 정의에 맞춰 조정
    
    //시스템 제어 및 응답
    bool sendS1A(bool on);                  //외부 신호 A ON/OFF
    bool receiveS1AAck(int timeoutMs);      //S1A 응답 파싱
    //디버그/유틸
    void setRecvTimeoutMs(int timeouts);
    //응답 수신 확인
    bool tryRecvAny(int timeoutMs);
    bool isHealthy(std::chrono::milliseconds maxSilence) const;
    void markAck(); // ACK 수신 시각 갱신 (내부용)

private:
    //프로토콜 패킷 생성 일반 이미지를 전광판용 명령어 패킷으로 만듬
    std::vector<uint8_t> buildPacket(const std::vector<uint8_t>& imageBytes,
                                     const LedImageRegion& region);
    //16비트 정수 값을 Little Endian 방식으로 변환하여 8비트 배열에 순서대로 집어넣는 함수
    static void pushLE16(std::vector<uint8_t>& buf, uint16_t v);

    bool sendAll(const uint8_t* data, size_t len);
    bool recvExact(uint8_t* dst, int needBytes, int timeoutMs);
     // ===== 디버그 출력 =====
    static void dumpHex(const char* tag, const uint8_t* data, int len);

    // ===== S1A용 체크섬/패킷 =====
    static uint8_t CheckSum(const uint8_t* data, int32_t len);
    static std::vector<uint8_t> buildS1APacket(bool on);
    std::chrono::steady_clock::time_point lastAckTime_{std::chrono::steady_clock::now()};
    
private:
    std::string ip_;
    uint16_t port_{0};
    SOCKET sock_{INVALID_SOCKET};
};