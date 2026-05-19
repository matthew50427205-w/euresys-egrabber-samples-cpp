// =============================================================================
//  예제 04 : Multi Camera  -  복수 카메라 동시 그랩
// =============================================================================
//
//  [목적]
//    - EGrabberDiscovery로 연결된 모든 카메라를 자동 검색해 동시에 그랩한다.
//    - 카메라마다 독립적인 grabber 인스턴스를 두어 서로 간섭 없이 동작시킨다.
//    - 5초간 그랩 후 카메라별 수신 프레임 수와 FPS를 출력한다.
//
//  [cameras(i) vs egrabbers(i) 선택 기준]
//
//    discovery.egrabbers(i)  : 보드 채널 단위
//      - 보드의 물리적 채널(DMA 스트림)을 하나씩 열거한다.
//      - 멀티뱅크 카메라(예: 4채널을 동시에 쓰는 고속 라인스캔)라면
//        카메라 1대가 여러 egrabber로 분리되어 나온다.
//      - 낮은 수준의 제어가 필요하거나 채널별로 다른 설정을 쓸 때 사용.
//
//    discovery.cameras(i)  <- 이 예제에서 사용, 일반적으로 권장
//      - 카메라 단위로 묶어서 열거한다.
//      - 멀티뱅크 카메라도 논리적으로 하나의 카메라로 보이므로 코드가 단순해진다.
//      - 일반적인 카메라 N대 -> N개의 cameras(i)가 반환되므로 직관적이다.
//
//  [EGrabberCallbackSingleThread vs EGrabber<CallbackSingleThread>]
//    두 형태는 동일하다. EGrabberCallbackSingleThread는 자주 쓰이는 형태의 typedef:
//      typedef EGrabber<CallbackSingleThread> EGrabberCallbackSingleThread;
//    cameras(i) 기반 생성자를 쓸 때 이 이름이 더 자연스럽게 읽히므로 이 예제에서 사용.
//
//  [소멸자에서 shutdown() 호출]
//    CameraGrabber 소멸자에서 shutdown()을 호출한다.
//    shutdown()은 SDK 내부 콜백 스레드를 안전하게 종료한다.
//    unique_ptr의 자동 소멸이나 벡터 소멸 시 EGenTL이 먼저 소멸되면 문제가 생길 수 있어
//    명시적으로 소멸 순서를 보장하기 위해 소멸자 안에서 호출한다.
//
//  [스레드 모델]
//    카메라 1대 = SDK 내부 스레드 1개.
//    각 CameraGrabber는 독립적인 내부 스레드를 가지므로 N대의 카메라는 N개 스레드.
//    onNewBufferEvent()는 각 카메라의 스레드에서 호출된다.
//    count는 각 CameraGrabber 인스턴스 안에 있으므로 다른 카메라와 공유되지 않는다.
//    메인 스레드에서 count를 읽을 때 데이터 레이스가 없도록 atomic을 사용한다.
// =============================================================================

#include <EGrabber.h>
#include <iostream>
#include <iomanip>
#include <vector>
#include <memory>   // std::unique_ptr
#include <atomic>   // std::atomic (스레드 안전 카운터)
#include <thread>   // std::this_thread::sleep_for
#include <chrono>   // std::chrono::seconds

using namespace Euresys;

static const size_t BUFFER_COUNT      = 4;   // 카메라 1대당 DMA 버퍼 수
static const size_t GRAB_DURATION_SEC = 5;   // 그랩 지속 시간 (초)

// =============================================================================
//  CameraGrabber
//    카메라 1대를 담당하는 grabber 클래스.
//    EGrabberCallbackSingleThread(= EGrabber<CallbackSingleThread>) 상속.
// =============================================================================
class CameraGrabber : public EGrabberCallbackSingleThread
{
public:
    int                 cameraIndex;  // 카메라 인덱스 (결과 출력용)
    std::string         label;        // 카메라 모델명 (결과 출력용)
    std::atomic<size_t> count{0};     // 수신 프레임 수 (콜백 스레드에서 증가)

    // -------------------------------------------------------------------------
    //  생성자
    //    info : EGrabberDiscovery.cameras(i)로 얻은 카메라 단위 정보.
    //           내부적으로 이 카메라를 구성하는 모든 채널을 묶어서 처리한다.
    //    idx  : 카메라 인덱스 번호 (로그 출력용).
    // -------------------------------------------------------------------------
    CameraGrabber(const EGrabberCameraInfo& info, int idx)
        : EGrabberCallbackSingleThread(info)  // cameras(i) 기반 생성자
        , cameraIndex(idx)
    {
        // 카메라 모델명 읽기 (응답 없으면 unknown으로 처리)
        try {
            label = getString<RemoteModule>("DeviceModelName");
        } catch (...) {
            label = "(model unknown)";
        }

        enableEvent<NewBufferData>();
        reallocBuffers(BUFFER_COUNT);
    }

    // -------------------------------------------------------------------------
    //  소멸자
    //    shutdown()을 명시적으로 호출해 콜백 스레드를 안전하게 종료한다.
    //    이 호출 없이 소멸되면 SDK 내부 스레드가 정리되지 않아
    //    프로그램 종료 시 크래시나 리소스 누수가 발생할 수 있다.
    // -------------------------------------------------------------------------
    ~CameraGrabber()
    {
        shutdown();
    }

private:
    // =========================================================================
    //  onNewBufferEvent()
    //    각 카메라의 SDK 내부 스레드에서 호출된다.
    //    카메라별로 독립 스레드이므로 다른 카메라의 콜백과 동시에 실행된다.
    // =========================================================================
    void onNewBufferEvent(const NewBufferData& data) override
    {
        // 콜백 내부에서는 (*this, data) 생성자 사용
        ScopedBuffer buf(*this, data);
        ++count;  // atomic 증가: 스레드 안전

        // (void)buf: 이 예제에서는 픽셀 데이터를 쓰지 않아 컴파일러 경고 억제용.
        // 실제 응용에서는 여기서 buf.getInfo<void*>(gc::BUFFER_INFO_BASE)로
        // 픽셀 데이터를 읽어 처리한다.
        (void)buf;

        // ======== 여기서 카메라별 영상 처리를 수행한다 ========
        //
        //   카메라별로 다른 처리가 필요하면 cameraIndex로 분기한다:
        //     if (cameraIndex == 0) { /* 카메라 0 처리 */ }
        //     else                  { /* 카메라 1 처리 */ }
        //
        //   여러 카메라의 프레임을 묶어 처리(stereo, multi-view)하려면
        //   공유 큐 + 동기화 메커니즘(타임스탬프 기반 매칭 등)이 필요하다.
        //
        // =====================================================
    }
};

// -----------------------------------------------------------------------------
//  makeGenTL()
//    Coaxlink -> PlayLink 순으로 시도해 카메라가 발견된 EGenTL을 반환한다.
//    이 함수에서는 cameraCount()로 판단한다 (egrabberCount() 대신).
// -----------------------------------------------------------------------------
static std::unique_ptr<EGenTL> makeGenTL(std::string& usedProducer)
{
    try {
        auto g = std::unique_ptr<EGenTL>(new EGenTL(Coaxlink()));
        EGrabberDiscovery d(*g);
        d.discover();
        if (d.cameraCount() > 0) {
            usedProducer = "Coaxlink";
            return g;
        }
    } catch (...) {}

    usedProducer = "PlayLink";
    return std::unique_ptr<EGenTL>(new EGenTL(Playlink()));
}

// =============================================================================
//  main()
// =============================================================================
int main()
{
    try {
        // -- Step 1 : GenTL 생성 및 카메라 탐색 --------------------------------
        std::string producer;
        auto gentl = makeGenTL(producer);

        EGrabberDiscovery discovery(*gentl);
        discovery.discover();

        const int nCameras = discovery.cameraCount();
        std::cout << "Producer  : " << producer << "\n";
        std::cout << "발견 카메라 : " << nCameras << "\n";

        if (nCameras == 0) {
            std::cerr << "연결된 카메라가 없습니다.\n";
            return 1;
        }

        // -- Step 2 : 카메라마다 grabber 객체 생성 ----------------------------
        // vector<unique_ptr>로 관리: 소멸 시 소멸자가 자동 호출되어 shutdown()이 실행됨.
        std::vector<std::unique_ptr<CameraGrabber>> cams;
        cams.reserve(nCameras);
        for (int i = 0; i < nCameras; ++i) {
            cams.emplace_back(new CameraGrabber(discovery.cameras(i), i));
            std::cout << "  [cam " << i << "] " << cams.back()->label << "\n";
        }

        // -- Step 3 : 모든 카메라 동시 그랩 시작 ------------------------------
        // start()는 각 카메라의 내부 스레드를 활성화한다.
        // 루프로 순차 호출하지만 내부적으로는 거의 동시에 시작된다.
        std::cout << "\n" << GRAB_DURATION_SEC << " 초간 그랩\n";
        for (auto& g : cams) g->start();

        // -- Step 4 : 그랩 지속 -----------------------------------------------
        // 메인 스레드는 지정 시간 동안 대기한다.
        // 이 동안 각 카메라의 콜백 스레드에서 onNewBufferEvent()가 독립적으로 호출된다.
        std::this_thread::sleep_for(std::chrono::seconds(GRAB_DURATION_SEC));

        // -- Step 5 : 모든 카메라 정지 ----------------------------------------
        // stop() 후 진행 중인 콜백이 완료될 때까지 대기.
        for (auto& g : cams) g->stop();

        // -- Step 6 : 결과 출력 -----------------------------------------------
        std::cout << "\n--- 결과 ---\n";
        for (const auto& g : cams) {
            // FPS = 수신 프레임 수 / 그랩 시간(초)
            double fps = g->count / (double)GRAB_DURATION_SEC;
            std::cout << "  cam " << g->cameraIndex
                      << " (" << std::setw(20) << std::left << g->label << ")"
                      << " : " << g->count << " frames ("
                      << fps << " fps)\n";
        }
        // cams 소멸 -> 각 CameraGrabber 소멸자 -> shutdown() 자동 호출

    }
    catch (const std::exception& e) {
        std::cerr << "오류: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
