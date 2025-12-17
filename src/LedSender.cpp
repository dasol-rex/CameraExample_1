#include "LedSender.h"
#include <cstring>
#include <iostream>
#include <cerrno>   // errno
#include <thread>

///////일반 영상 데이터를 전솽판 하드웨어가 이해할 수 있도록 규격데이터로 실시간 변환하여 송출

#ifdef _WIN32
  #include <winsock2.h>
  #include <ws2tcpip.h>
#else
  #include <sys/socket.h>
  #include <arpa/inet.h>
  #include <unistd.h>
  #include <cerrno>
  #include <algorithm>     // std::min
  #define INVALID_SOCKET -1
  #define SOCKET_ERROR -1
  typedef int SOCKET;
#endif

enum class LedProtoMode {
    WinLike,          // (Length=12+data, LE, CS=sum i=1..end)
    LenIsTotalPacket, // Length가 "전체 패킷 길이"일 가능성
    CsXor             // CS가 XOR일 가능성
};
static constexpr LedProtoMode kProto = LedProtoMode::LenIsTotalPacket;

//외부 IP를 복사과정을 생략하고 바로 옮김
LedSender::LedSender(std::string ip, uint16_t port)
    : ip_(std::move(ip)), port_(port),
      lastAckTime_(std::chrono::steady_clock::now()) {
#ifdef _WIN32
//윈도우 소캣 통신정보 
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
}

LedSender::~LedSender() {
    close();
#ifdef _WIN32
    WSACleanup();
#endif
}

static constexpr bool kLedLog = true;   // 필요할 때만 true

bool LedSender::connectTcp() {
    if (sock_ != INVALID_SOCKET) return true;

    SOCKET s = socket(AF_INET, SOCK_STREAM,
#ifdef _WIN32
                      IPPROTO_TCP
#else
                      0
#endif
    );
    if (s == INVALID_SOCKET) return false;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port_);
    if (inet_pton(AF_INET, ip_.c_str(), &addr.sin_addr) != 1) {
#ifdef _WIN32
        closesocket(s);
#else
        ::close(s);
#endif
        return false;
    }

    if (connect(s, (sockaddr*)&addr, sizeof(addr)) != 0) {
#ifdef _WIN32
        closesocket(s);
#else
        ::close(s);
#endif
        return false;
    }

    sock_ = s;
    return true;
}


void LedSender::close() {
    if (sock_ != INVALID_SOCKET) {
#ifdef _WIN32
        closesocket(sock_);
#else
        ::close(sock_);
#endif
        sock_ = INVALID_SOCKET;
    }
}
static constexpr bool kStripBmpHeader = true;  // true면 BMP 헤더(54B) 제거

bool LedSender::sendImage(const std::vector<uint8_t>& imageBytes,
                          const LedImageRegion& region) {
    if (imageBytes.empty()) return false;

    const std::vector<uint8_t>* dataToSend = &imageBytes;
    std::vector<uint8_t> payload;

    if (!connectTcp()) return false;

    auto pkt = buildPacket(*dataToSend, region);

    auto trySendAndPeek = [&]() -> bool {
        if (!sendAll(pkt.data(), pkt.size())) return false;

        uint8_t buf[64];
        int n = ::recv(sock_, buf, sizeof(buf), MSG_DONTWAIT);

        if (n > 0) {
            // ACK 수신 → 타임스탬프 갱신
             markAck();
        }

        // 🔥 ACK watchdog (예: 5초)
        auto now = std::chrono::steady_clock::now();
        if (now - lastAckTime_ > std::chrono::seconds(5)) {
            std::cerr << "[LED] ACK timeout (5s), reconnect\n";
            close();
            return false;   // 상위에서 재연결 로직 타게 됨
        }

        return true;
    };

    if (trySendAndPeek()) return true;

    // 끊김 계열이면 재연결 후 1회 재시도
    if (errno == EPIPE || errno == ECONNRESET) {
        close();
        if (!connectTcp()) return false;
        return trySendAndPeek();
    }
    return false;
}


//영상을 보낼 때 사용
std::vector<uint8_t> LedSender::buildPacket(const std::vector<uint8_t>& imageBytes,
                                            const LedImageRegion& region) {
    std::vector<uint8_t> p;

    // STX(1) + CMD(1) + Len(4) + Header(12) + Data(N) + CS(1)
    const uint32_t dataLen = 12u + (uint32_t)imageBytes.size(); // CS 제외 (사진/구조 기준)
    const size_t totalLen = 1 + 1 + 4 + 12 + imageBytes.size() + 1;

    p.resize(totalLen);

    size_t off = 0;

    // 1) STX, CMD
    p[off++] = 0xAA;
    p[off++] = 0xB1;

    // 2) Length (little-endian) : header(12)+data(N)  (CS 제외)
    p[off++] = (uint8_t)(dataLen & 0xFF);
    p[off++] = (uint8_t)((dataLen >> 8) & 0xFF);
    p[off++] = (uint8_t)((dataLen >> 16) & 0xFF);
    p[off++] = (uint8_t)((dataLen >> 24) & 0xFF);

    // 3) Header 12 bytes
    p[off++] = (uint8_t)region.type;
    p[off++] = (uint8_t)region.rsv[0];
    p[off++] = (uint8_t)region.rsv[1];
    p[off++] = (uint8_t)region.rsv[2];

    auto putLE16 = [&](uint16_t v) {
        p[off++] = (uint8_t)(v & 0xFF);
        p[off++] = (uint8_t)((v >> 8) & 0xFF);
    };

    putLE16((uint16_t)region.sx);
    putLE16((uint16_t)region.sy);
    putLE16((uint16_t)region.width);
    putLE16((uint16_t)region.height);

    // 4) Image Data
    if (!imageBytes.empty()) {
        std::memcpy(&p[off], imageBytes.data(), imageBytes.size());
        off += imageBytes.size();
    }

    // 5) CS 자리 확보(마지막 바이트). CheckSum()이 length-1은 제외하므로 0으로 둠
    p[off] = 0x00;

    // 6) 기존 CheckSum 규칙 그대로 적용: i=1..length-2
    uint8_t cs = LedSender::CheckSum(p.data(), (int32_t)p.size());
    p.back() = cs;

    return p;
}

//전광판이 켜져 있는지 확인을 하기 위해 신호를 주고 받는 함수
std::vector<uint8_t> LedSender::buildS1APacket(bool on){
     std::vector<uint8_t> p;
    p.reserve(7);

    p.push_back(0x02);      // STX
    p.push_back(0x87);      // Type = S1A
    p.push_back(0x01);      // Length LSB (1)
    p.push_back(0x00);      // Length MSB
    p.push_back(on ? 0x01 : 0x00); // Data: ON=1, OFF=0 (가정)

   p.push_back(0x00);      // CS 자리(0으로 채움)
    p.push_back(0x03);      // ETX

    // 규칙대로: i=1..len-2 합산 (STX와 ETX 제외)
    uint8_t cs = 0;
    for (size_t i = 1; i < p.size() - 1; ++i) {
        cs += p[i];
    }
    p[p.size() - 2] = cs;   // CS 위치에 기록

    return p;
}
//나와있는 대로 구성
uint8_t LedSender::CheckSum(const uint8_t* buffer, int32_t length) {
    uint8_t checksum = 0;
    for (int i = 1; i < length - 1; i++) {
        checksum += buffer[i];
    }
    return checksum;
}
//리틀 엔디언
void LedSender::pushLE16(std::vector<uint8_t>& buf, uint16_t v) {
    //1. 하위 8비트를 추출해서 먼저 넣기
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    //2. 숫자를 오른쪽으로 8칸 밀어서 상위 8비트를 추출해 넣기
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}
bool LedSender::sendAll(const uint8_t* data, size_t len) {
    if (sock_ == INVALID_SOCKET) return false;

    size_t sent = 0;
    while (sent < len) {
#ifdef _WIN32
        int n = ::send(sock_, (const char*)(data + sent), (int)(len - sent), 0);
        if (n <= 0) return false;
#else
        ssize_t n = ::send(sock_, data + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
#endif
        sent += (size_t)n;
    }
    return true;
}

//타임 아웃 설정
void LedSender::setRecvTimeoutMs(int timeoutMs) {
    if (sock_ == INVALID_SOCKET) return;
#ifdef _WIN32
    DWORD tv = (DWORD)timeoutMs;
    setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
#else
    struct timeval tv;
    tv.tv_sec = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;
    setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
}

bool LedSender::recvExact(uint8_t* dst, int needBytes, int timeoutMs) {
    if (sock_ == INVALID_SOCKET) return false;
    setRecvTimeoutMs(timeoutMs);

    int got = 0;
    while (got < needBytes) {
        int n = recv(sock_, (char*)dst + got, needBytes - got, 0);
        if (n <= 0) return false;
        got += n;
    }
    return true;
}
//헥스 덤프 사람이 볼 수 있도록 16진수 문자로 변환해서 화면에 출력하는 도구 
void LedSender::dumpHex(const char* tag, const uint8_t* data, int len) {
    std::cout << "\n[" << tag << "] " << len << " bytes\n";
    for (int i = 0; i < len; ++i) {
        printf("%02X ", data[i]);
        if ((i % 16) == 15) printf("\n");
    }
    if ((len % 16) != 0) printf("\n");
}
//전광판에 on,off특정 명령을 보냄
bool LedSender::sendS1A(bool on) {
    if (!connectTcp()) return false;

    if (sock_ == INVALID_SOCKET) {
        std::cerr << "[LED] invalid socket\n";
        return false;
    }

    auto pkt = buildS1APacket(on);
    //지금 전광판에 어떤 신호를 보냈는지 실시간응로 감시하기 위해서 넣음
   // dumpHex(on ? "TX S1A ON" : "TX S1A OFF", pkt.data(), (int)pkt.size());

    if (!sendAll(pkt.data(), pkt.size())) {
        std::cerr << "[LED] sendS1A: sendAll failed\n";
        return false;
    }

    return true;
}
// 오면 일단 받기
bool LedSender::tryRecvAny(int timeoutMs) {
#ifdef _WIN32
    if (sock_ == INVALID_SOCKET) return false;

    DWORD tv = (DWORD)timeoutMs;
    setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));

    uint8_t buf[512];
    int n = recv(sock_, (char*)buf, (int)sizeof(buf), 0);
    if (n > 0) {
        dumpHex("RX ANY", buf, n);
        return true;
    }
    return false;
#else
    (void)timeoutMs;
    return false;
#endif
}
//ACK 수신 시각 갱신 함수 
void LedSender::markAck() {
    lastAckTime_ = std::chrono::steady_clock::now();
}
//헬시 체크
bool LedSender::isHealthy(std::chrono::milliseconds maxSilence) const {
    return (std::chrono::steady_clock::now() - lastAckTime_) <= maxSilence;
}
//7바이트 ACK를 모아서 검사하는 코드 
bool LedSender::receiveS1AAck(int timeoutMs) {
    uint8_t buf[7];
    // recvExact 내부에서 이미 리눅스/윈도우 분기 처리를 하도록 만들었으므로
    // 여기서 호출만 하면 양쪽 OS 모두에서 7바이트를 정확히 받아옵니다.
    if (!recvExact(buf, 7, timeoutMs)) {
        std::cout << "\n[RX S1A ACK] timeout/disconnect\n";
        return false;
    }

    dumpHex("RX S1A ACK", buf, 7);

    // --- 전광판 하드웨어 규칙 (수정 금지 영역) ---
    if (buf[0] != 0x02) return false; // STX
    if (buf[1] != 0x87) return false; // Type
    if (buf[2] != 0x01) return false; // LEN LSB
    if (buf[3] != 0x00) return false; // LEN MSB
    if (buf[6] != 0x03) return false; // ETX

    // 체크섬 검증 (하드웨어 공식 그대로)
    uint8_t csCalc = 0;
    for (int i = 1; i <= 4; ++i) csCalc += buf[i];

    if (csCalc != buf[5]) {
        std::cout << "[S1A] checksum mismatch: calc=" << std::hex << (int)csCalc
                << " recv=" << (int)buf[5] << std::dec << "\n";
        return false;
    }

    // 결과 분석
    if (buf[4] == 0x01) {
        std::cout << "[S1A] ACK SUCCESS\n";
        return true;
    } else if (buf[4] == 0x02) {
        std::cout << "[S1A] ACK FAIL\n";
        return false;
    } else {
        std::cout << "[S1A] ACK UNKNOWN code=" << (int)buf[4] << "\n";
        return false;
    }
}