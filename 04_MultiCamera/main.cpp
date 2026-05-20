// =============================================================================
//  예제 04 : Multi Camera  (C++ version)
// =============================================================================
//  목적
//    EGrabberDiscovery.cameraCount() 만큼 EGrabber 인스턴스를 만들어
//    각각 콜백 그랩을 동시에 돌린다. 카메라별 수신 프레임 수를 집계해 fps 출력.
//
//  흐름 요약
//    1. CameraUnit 객체 N개 생성 (각각 EGrabber<CallbackSingleThread> 상속)
//    2. 모든 CameraUnit.start() 동시 호출 → 병렬 그랩
//    3. GRAB_DURATION_SEC 후 모든 CameraUnit.stop()
//    4. 카메라별 FPS 출력
//
//  C++ vs C# 의 핵심 차이
//    - C# 는 콜백을 별도 메서드로 등록 (composition)
//    - C++ 는 EGrabber 를 상속해서 onNewBufferEvent override (inheritance)
//      → 인스턴스마다 자기 자신의 count 필드를 자연스럽게 접근
//    - IDisposable / using 대신 RAII 소멸자가 자동으로 dispose
//    - std::vector<std::unique_ptr<T>> 로 다형성 + 자동 해제 동시 처리
// =============================================================================

#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <EGrabber.h>
#include <EGrabberDiscovery.h>

using namespace Euresys;

constexpr int GRAB_DURATION_SEC = 5;

// ── CameraUnit: 카메라 한 대 단위 (EGrabber 상속 + 통계) ──────────────────────
// EGrabber<CallbackSingleThread> 를 상속해서 onNewBufferEvent override.
// 인스턴스 메서드라 자동으로 자기 객체의 count 필드를 가리킨다.
class CameraUnit : public EGrabber<CallbackSingleThread> {
public:
    int          cameraIndex;
    std::string  modelName;
    std::atomic<long> count{0};

    CameraUnit(const EGrabberCameraInfo& info, int idx)
        : EGrabber<CallbackSingleThread>(info)
        , cameraIndex(idx)
    {
        // 카메라 모델명 조회 (없으면 unknown)
        try { modelName = getString<RemoteModule>("DeviceModelName"); }
        catch (...) { modelName = "(unknown)"; }

        // 이벤트 활성화 + DMA 버퍼 확보 (start 전에 수행)
        reallocBuffers(4);
    }

    // 콜백 — SDK 내부 스레드에서 호출. 카메라당 별도 객체이므로 count 충돌 없음.
    void onNewBufferEvent(const NewBufferData& data) override {
        ScopedBuffer buf(*this, data);
        ++count;
    }
};

// ── OpenGenTL: Coaxlink → PlayLink 폴백 ──────────────────────────────────
static std::unique_ptr<EGenTL> OpenGenTL(std::string& producer) {
    try {
        auto g = std::make_unique<EGenTL>(Coaxlink());
        EGrabberDiscovery d(*g);
        d.discover();
        if (d.cameraCount() > 0) { producer = "Coaxlink"; return g; }
    }
    catch (...) {}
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

        EGrabberDiscovery discovery(*gentl);
        discovery.discover();

        int n = discovery.cameraCount();
        std::cout << "Producer        : " << producer << "\n";
        std::cout << "Physical boards : " << discovery.interfaceCount() << "\n";
        std::cout << "Cameras found   : " << n << "\n";
        if (n == 0) {
            std::cerr << "No cameras connected.\n";
            WaitForExit();
            return 1;
        }

        // 카메라 N대 분량의 CameraUnit 생성
        std::vector<std::unique_ptr<CameraUnit>> units;
        units.reserve(n);
        for (int i = 0; i < n; ++i) {
            auto u = std::make_unique<CameraUnit>(discovery.cameras(i), i);
            std::cout << "  [cam " << i << "] " << u->modelName << "\n";
            units.push_back(std::move(u));
        }

        std::cout << "\nStarting grab for " << GRAB_DURATION_SEC << " seconds\n";

        // 모든 카메라 동시 시작
        for (auto& u : units) u->start();

        std::this_thread::sleep_for(std::chrono::seconds(GRAB_DURATION_SEC));

        // 모든 카메라 중단
        for (auto& u : units) u->stop();

        std::cout << "\n--- Results ---\n";
        for (auto& u : units) {
            double fps = static_cast<double>(u->count.load()) / GRAB_DURATION_SEC;
            std::cout << "  cam " << u->cameraIndex
                      << " (" << u->modelName << ")"
                      << " : " << u->count.load() << " frames"
                      << " (" << fps << " fps)\n";
        }
    }
    catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        exitCode = 1;
    }
    WaitForExit();
    return exitCode;
}
