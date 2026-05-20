// =============================================================================
//  예제 03 : Callback Grab  (C++ version)
// =============================================================================
//  목적
//    새 프레임이 들어올 때마다 콜백이 자동 호출되도록 설정한다.
//    카메라/보드 초기 설정은 외부 .js 파일(runScript)으로 한 번에 적용한다.
//
//  C++ SDK 콜백 패턴 (C# 과의 차이)
//    - C# : RegisterEventCallback<NewBufferData>(OnNewBuffer) + ProcessEventsAsync
//    - C++: EGrabber<CallbackSingleThread> 를 상속하고 onNewBufferEvent 를 override
//           → SDK 가 내부 스레드에서 자동으로 콜백을 디스패치한다.
//             ProcessEventsAsync 같은 별도 호출이 필요 없음.
//
//  스레드 안전성
//    - 콜백은 SDK 내부 스레드에서 호출됨
//    - 공유 카운터는 std::atomic 으로 보호 (C# Interlocked 와 동등)
// =============================================================================

#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

#include <EGrabber.h>
#include <EGrabberDiscovery.h>

using namespace Euresys;

constexpr int BUFFER_COUNT   = 4;
constexpr int FRAMES_TO_GRAB = 20;

// ── 콜백 그래버 : EGrabber<CallbackSingleThread> 를 상속 ───────────────────
// onNewBufferEvent override → SDK 가 새 프레임마다 자동 호출 (별도 스레드).
class CallbackGrabber : public EGrabber<CallbackSingleThread> {
public:
    using EGrabber<CallbackSingleThread>::EGrabber;   // 생성자 상속

    std::atomic<long> received{0};

    // 새 프레임 콜백 — SDK 내부 스레드에서 호출됨
    void onNewBufferEvent(const NewBufferData& data) override {
        ScopedBuffer buf(*this, data);

        uint64_t fid  = buf.getInfo<uint64_t>(gc::BUFFER_INFO_FRAMEID);
        uint64_t ts   = buf.getInfo<uint64_t>(gc::BUFFER_INFO_TIMESTAMP);
        size_t   size = buf.getInfo<size_t>  (gc::BUFFER_INFO_SIZE);

        long n = ++received;
        std::cout << "[callback] frame " << n
                  << " | FID=" << fid
                  << " | size=" << size << " B"
                  << " | ts=" << ts << " us\n";
    }
};

// ── OpenGenTL: Coaxlink → PlayLink 폴백 ──────────────────────────────────
static std::unique_ptr<EGenTL> OpenGenTL(std::string& producer) {
    try {
        auto g = std::make_unique<EGenTL>(Coaxlink());
        EGrabberDiscovery d(*g);
        d.discover(false);
        if (d.egrabberCount() > 0) { producer = "Coaxlink"; return g; }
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
        std::cout << "Producer : " << producer << "\n";

        EGrabberDiscovery discovery(*gentl);
        discovery.discover();
        if (discovery.egrabberCount() == 0) {
            std::cerr << "No grabber available.\n";
            WaitForExit();
            return 1;
        }

        // 콜백 모델로 그래버 생성
        CallbackGrabber grabber(discovery.egrabbers(0));

        // 1) RunScript : 카메라/보드 초기 설정 파일 적용 (없으면 무시)
        const std::string script = "config-rg.js";
        try {
            grabber.runScript(script);
            std::cout << "runScript OK : " << script << "\n";
        }
        catch (const std::exception& e) {
            std::cerr << "runScript failed (" << script << "): " << e.what() << "\n";
            std::cerr << "  -> Falling back to default settings.\n";
        }

        // 2) DMA 버퍼 확보 + 무한 그랩 시작
        //    EGrabber<CallbackSingleThread> 는 start() 시 자동으로 내부 스레드를 띄워
        //    NewBufferData 이벤트가 발생할 때마다 onNewBufferEvent 를 호출한다.
        grabber.reallocBuffers(BUFFER_COUNT);
        grabber.start();   // 인자 생략 = GENTL_INFINITE (무한 그랩, 공식 권장)

        std::cout << "\nWaiting for " << FRAMES_TO_GRAB << " frames...\n";

        // 3) N 장 수신 완료를 폴링으로 대기
        while (grabber.received < FRAMES_TO_GRAB) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        // 4) 그랩 정지 — SDK 가 내부 콜백 스레드도 자동 종료
        grabber.stop();

        std::cout << "\nDone. Received " << grabber.received.load() << " frames.\n";
    }
    catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        exitCode = 1;
    }
    WaitForExit();
    return exitCode;
}
