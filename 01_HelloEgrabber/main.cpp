// =============================================================================
//  예제 01 : Hello eGrabber  (C++ version)
// =============================================================================
//  목적
//    PC 에 장착된 Coaxlink 보드와 카메라를 찾아 정보를 출력한다.
//    실 보드가 없으면 PlayLink(소프트웨어 시뮬레이터)로 자동 전환되므로
//    하드웨어 없이도 동작을 확인할 수 있다.
//
//  흐름 요약
//    1. EGenTL(Coaxlink()) + EGrabberDiscovery.discover() → 보드 / grabber / camera 목록
//    2. grabber 없으면 EGenTL(Playlink()) 로 재시도
//    3. 첫 번째 grabber 에 연결 → Interface / Device / Remote 파라미터 출력
//
//  C++ SDK 요점
//    - EGenTL(path) : path 는 Coaxlink() / Playlink() 헬퍼 함수가 반환하는 .cti 파일 경로.
//    - discovery.interfaceCount() : 물리 보드 수 (PCIe 카드 단위)
//    - discovery.egrabberCount()  : 카메라 채널 수 (한 보드에 여러 채널 가능)
//    - discovery.cameraCount()    : 실제 감지된 카메라 수
//    - grabber.getString<RemoteModule>("DeviceVendorName") : 카메라(RemoteModule) 노드 읽기
//
//  주의: EGrabberDiscovery 수명
//    EGrabber 는 내부적으로 EGrabberDiscovery 의 정보를 참조한다.
//    discovery 가 살아있는 동안 EGrabber 를 만들고 사용해야 한다.
// =============================================================================

#include <iostream>
#include <stdexcept>
#include <string>

#include <EGrabber.h>
#include <EGrabberDiscovery.h>

using namespace Euresys;

// ── DiscoverWith: 지정 Producer 로 시스템 스캔 후 목록 출력 ──────────────
// cti: Coaxlink() 또는 Playlink() 가 반환한 .cti 경로
// 반환: 발견된 grabber 수 (실패=0)
//
// SDK 용어 정리
//   interface = 물리 PCIe 보드 1장 (Coaxlink Quad 등)
//   egrabber  = 보드 위의 카메라 채널 1개 (한 보드 = N 채널 = N egrabbers)
//   camera    = 실제로 감지된 카메라 디바이스
static int DiscoverWith(const std::string& cti, const std::string& tag) {
    try {
        EGenTL gentl(cti);
        EGrabberDiscovery discovery(gentl);
        discovery.discover();

        std::cout << "\n========================================\n";
        std::cout << "  Scan with " << tag << "\n";
        std::cout << "========================================\n";
        std::cout << "interfaces : " << discovery.interfaceCount()
                  << "   (physical boards)\n";
        std::cout << "egrabbers  : " << discovery.egrabberCount()
                  << "    (camera channels)\n";
        std::cout << "cameras    : " << discovery.cameraCount() << "\n";

        // interfaces (physical boards)
        for (int i = 0; i < discovery.interfaceCount(); ++i) {
            EGrabberInfo info = discovery.interfaceInfo(i);
            std::cout << "  [interface #" << i << "] " << info.interfaceID << "\n";
        }

        // egrabbers (channels) — 어느 interface 에 속하는지 같이 표기
        for (int i = 0; i < discovery.egrabberCount(); ++i) {
            EGrabberInfo info = discovery.egrabbers(i);
            std::cout << "  [egrabber #" << i << "] " << info.deviceID
                      << "  on  " << info.interfaceID;
            if (info.isRemoteAvailable) {
                std::cout << "  (" << info.deviceModelName << ")";
            }
            std::cout << "\n";
        }

        // cameras
        for (int i = 0; i < discovery.cameraCount(); ++i) {
            std::cout << "  [camera #" << i << "]\n";
        }

        return discovery.egrabberCount();
    }
    catch (const std::exception& e) {
        std::cerr << "[" << tag << "] failed: " << e.what() << "\n";
        return 0;
    }
}

// ── InspectFirstGrabber: 첫 번째 grabber 에 연결 → 파라미터 상세 출력 ───
static void InspectFirstGrabber(const std::string& cti) {
    EGenTL gentl(cti);
    EGrabberDiscovery discovery(gentl);
    discovery.discover();
    if (discovery.egrabberCount() == 0) return;

    // EGrabber 는 템플릿 클래스 — 기본은 EGrabber<CallbackOnDemand>
    EGrabber<> grabber(discovery.egrabbers(0));

    std::cout << "\n--- First grabber details ---\n";

    // Interface / Device 모듈 노드
    try {
        std::cout << "  Interface ID  : "
                  << grabber.getString<InterfaceModule>("InterfaceID") << "\n";
    } catch (...) {}
    try {
        std::cout << "  Device ID     : "
                  << grabber.getString<DeviceModule>("DeviceID") << "\n";
    } catch (...) {}

    // Remote 모듈 (카메라 본체) 노드
    try {
        std::cout << "  Camera        : "
                  << grabber.getString<RemoteModule>("DeviceVendorName") << " "
                  << grabber.getString<RemoteModule>("DeviceModelName") << "\n";
        std::cout << "  Width x Height: "
                  << grabber.getInteger<RemoteModule>("Width") << " x "
                  << grabber.getInteger<RemoteModule>("Height") << "\n";
        std::cout << "  PixelFormat   : "
                  << grabber.getString<RemoteModule>("PixelFormat") << "\n";
    }
    catch (const std::exception& e) {
        std::cout << "  Camera        : (no response - " << e.what() << ")\n";
    }
}

// ── 콘솔 창이 즉시 닫히지 않도록 키 입력 대기 ─────────────────────────────
// stdin 이 콘솔에 연결되어 있을 때만 대기 — 파이프/CI 환경에서는 즉시 종료
static void WaitForExit() {
    std::cout << "\nPress any key to exit...\n";
    if (std::cin.good()) {
        std::cin.get();
    }
}

int main() {
    int exitCode = 0;
    try {
        std::cout << "1) Trying to detect a real Coaxlink board...\n";
        int n = DiscoverWith(Coaxlink(), "Coaxlink");

        if (n == 0) {
            std::cout << "\nNo real board found. Retrying with PlayLink.\n";
            n = DiscoverWith(Playlink(), "PlayLink");
            if (n == 0) {
                std::cerr << "No grabber found with any producer.\n";
                exitCode = 1;
            }
            else {
                InspectFirstGrabber(Playlink());
            }
        }
        else {
            InspectFirstGrabber(Coaxlink());
        }
    }
    catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        exitCode = 1;
    }

    WaitForExit();
    return exitCode;
}
