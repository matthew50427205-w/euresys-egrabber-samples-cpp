// =============================================================================
//  예제 02 : Simple Grab  (C++ version)
// =============================================================================
//  목적
//    콜백 없이 N 장의 영상을 동기식으로 차례로 받아오는 가장 기본 패턴.
//    보드 없으면 PlayLink 로 자동 전환.
//
//  흐름 요약
//    1. EGenTL(Coaxlink) → grabber 없으면 EGenTL(Playlink) 로 재시도
//    2. reallocBuffers(N) : DMA 버퍼 미리 확보 (start 전에 반드시 호출)
//    3. start(M, true) : M 장 수신 후 자동 stop.
//                         controlRemoteDevice=true 로 AcquisitionStart 자동 전송.
//    4. ScopedBuffer 루프 : 블록 종료 시 버퍼가 자동으로 큐에 반환됨 (RAII).
//
//  C# 과의 차이
//    - using (var x = new T) → T x; (자동 RAII, 별도 키워드 없음)
//    - ScopedBuffer 가 std::unique_ptr 대신 자체 소멸자로 반환 처리
//    - GenTL BUFFER_INFO_CMD 상수는 gc:: 네임스페이스 안에 정의됨
// =============================================================================

#include <iostream>
#include <memory>
#include <string>

#include <EGrabber.h>
#include <EGrabberDiscovery.h>

using namespace Euresys;

constexpr int FRAMES_TO_GRAB = 10;
constexpr int BUFFER_COUNT   = 4;

// ── OpenGenTL: Coaxlink → PlayLink 순서로 EGenTL 열기 ────────────────────────
// unique_ptr 로 소유권 이전 — 호출자가 받아서 자동 해제.
// producer: 실제 사용된 Producer 이름 (out 파라미터 비슷)
static std::unique_ptr<EGenTL> OpenGenTL(std::string& producer) {
    try {
        auto g = std::make_unique<EGenTL>(Coaxlink());
        EGrabberDiscovery d(*g);
        d.discover(false);  // grabber-oriented 만 빠르게 스캔
        if (d.egrabberCount() > 0) {
            producer = "Coaxlink";
            return g;
        }
    }
    catch (...) { /* fallthrough */ }

    producer = "PlayLink";
    return std::make_unique<EGenTL>(Playlink());
}

static void WaitForExit() {
    std::cout << "\nPress any key to exit...\n";
    if (std::cin.good()) std::cin.get();
}

int main() {
    int exitCode = 0;
    try {
        std::string producer;
        auto gentl = OpenGenTL(producer);
        std::cout << "Producer : " << producer << "\n";

        EGrabberDiscovery discovery(*gentl);
        discovery.discover();
        if (discovery.egrabberCount() == 0) {
            std::cerr << "No grabber available.\n";
            WaitForExit();
            return 1;
        }

        EGrabber<> grabber(discovery.egrabbers(0));

        std::cout << "Grabber opened - ";
        try {
            std::cout << grabber.getString<RemoteModule>("DeviceModelName")
                      << " ("
                      << grabber.getInteger<RemoteModule>("Width") << " x "
                      << grabber.getInteger<RemoteModule>("Height") << ")\n";
        }
        catch (...) {
            std::cout << "(no camera info)\n";
        }

        // 1) DMA 버퍼 할당
        grabber.reallocBuffers(BUFFER_COUNT);

        // 2) start(frameCount, controlRemoteDevice)
        //    controlRemoteDevice=true : AcquisitionStart 명령 자동 실행.
        grabber.start(FRAMES_TO_GRAB, true);

        std::cout << "Grab started (requesting " << FRAMES_TO_GRAB << " frames)\n\n";

        // 3) N 장 pop — ScopedBuffer 가 자동으로 SDK 큐에 반환 (RAII)
        for (int i = 0; i < FRAMES_TO_GRAB; ++i) {
            try {
                ScopedBuffer buf(grabber, 1000);  // 1000ms 타임아웃

                void*    base = buf.getInfo<void*>   (gc::BUFFER_INFO_BASE);
                uint64_t ts   = buf.getInfo<uint64_t>(gc::BUFFER_INFO_TIMESTAMP);
                uint64_t fid  = buf.getInfo<uint64_t>(gc::BUFFER_INFO_FRAMEID);
                size_t   size = buf.getInfo<size_t>  (gc::BUFFER_INFO_SIZE);

                std::cout << "Frame " << (i + 1)
                          << " | FID=" << fid
                          << " | size=" << size << " B"
                          << " | ts=" << ts << " us"
                          << " | base=" << base
                          << "\n";

                // === 영상 처리 ===
                // base : 원본 픽셀 데이터 시작 포인터
                // size : 한 프레임 바이트 수
                // 사용자 알고리즘 호출 자리
            }
            catch (const gentl_error&) {
                // 타임아웃 등 — 무시하고 다음 시도
                std::cerr << "(timeout)\n";
            }
        }

        std::cout << "\nGrab complete\n";
    }
    catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        exitCode = 1;
    }
    WaitForExit();
    return exitCode;
}
