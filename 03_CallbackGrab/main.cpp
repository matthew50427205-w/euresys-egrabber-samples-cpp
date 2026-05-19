// =============================================================================
//  예제 03 : Callback Grab  -  비동기 콜백으로 영상 받기 + runScript 초기 설정
// =============================================================================
//
//  [목적]
//    - EGrabber를 상속한 클래스에서 onNewBufferEvent()를 override해
//      새 프레임이 도착할 때마다 SDK가 자동으로 콜백을 호출하게 한다.
//    - runScript()로 카메라/보드 파라미터를 외부 JavaScript 파일로 분리해
//      재빌드 없이 설정을 바꿀 수 있다.
//
//  [콜백 모델 3종 비교]
//
//    CallbackOnDemand (예제 02)
//      - SDK가 자동으로 콜백을 호출하지 않는다.
//      - 사용자가 직접 processEvent<NewBufferData>()를 호출해야 이벤트가 처리된다.
//      - 또는 ScopedBuffer(grabber)로 직접 pop한다.
//      - 장점: 처리 타이밍을 사용자가 완전히 제어. 멀티스레드 설계가 단순.
//
//    CallbackSingleThread (이 예제) <- 대부분의 상황에서 권장
//      - SDK가 내부 스레드 1개를 만들어 이벤트를 순서대로 콜백한다.
//      - 프레임 도착 순서가 보장되고 구현이 단순해 범용적으로 권장.
//      - 주의: 콜백 처리가 느리면 다음 프레임이 밀려 큐가 넘칠 수 있다.
//        무거운 처리는 콜백 안에서 직접 하지 말고 별도 작업 큐로 위임한다.
//
//    CallbackMultiThread
//      - SDK가 여러 스레드를 만들어 병렬 처리한다.
//      - 처리 처리량(throughput)이 높지만 콜백이 순서 없이 호출될 수 있다.
//      - onNewBufferEvent 내부에서 공유 자원에 접근할 때 반드시 뮤텍스 사용.
//
//  [runScript()란]
//    - JavaScript(EGenTL Script) 파일을 실행해 카메라와 보드를 설정하는 기능.
//    - 소스코드를 수정/재빌드 없이 .js 파일만 교체해 다른 카메라나 설정을 지원한다.
//    - 파일 경로: 상대 경로(실행 파일 기준) 또는 절대 경로 모두 가능.
//    - config-rg.js: Coaxlink + Racer G 카메라 조합을 위한 설정 파일.
//    - PlayLink 환경에서는 카메라 특화 노드(StrobeDuration 등)가 없어
//      runScript가 일부 실패할 수 있다. try/catch로 감싸고 그랩은 계속한다.
//
//  [콜백 안 ScopedBuffer 생성 방식의 차이]
//    폴링 방식 (예제 02):
//      ScopedBuffer buf(grabber);            // Output Queue에서 pop (블로킹)
//    콜백 방식 (이 예제):
//      ScopedBuffer buf(*this, data);        // 이미 도착한 이 버퍼를 감쌈 (비블로킹)
//    콜백 안에서는 버퍼가 이미 전달되므로 pop이 아닌 "감싸기" 생성자를 사용한다.
//    소멸 시 Input Queue로 자동 반환되는 동작은 동일하다.
//
//  [스레드 안전성]
//    onNewBufferEvent는 SDK 내부 스레드에서 호출된다.
//    framesReceived는 메인 스레드와 콜백 스레드 양쪽에서 읽고 쓰이므로
//    std::atomic<size_t>를 사용해 데이터 레이스를 방지한다.
// =============================================================================

#include <EGrabber.h>
#include <iostream>
#include <iomanip>
#include <atomic>   // std::atomic - 멀티스레드 카운터
#include <thread>   // std::this_thread::sleep_for
#include <chrono>   // std::chrono::milliseconds
#include <string>

using namespace Euresys;

static const size_t BUFFER_COUNT   = 4;    // DMA 버퍼 수 (처리 속도에 따라 조정)
static const size_t FRAMES_TO_GRAB = 20;   // 총 수신 목표 프레임 수

// =============================================================================
//  MyGrabber
//    EGrabber<CallbackSingleThread>를 상속해 onNewBufferEvent()를 구현한다.
//    SDK 내부 스레드가 이 클래스의 메서드를 직접 호출한다.
// =============================================================================
class MyGrabber : public EGrabber<CallbackSingleThread>
{
public:
    // 콜백 스레드와 메인 스레드 양쪽에서 접근하므로 atomic으로 선언
    std::atomic<size_t> framesReceived{0};

    // -------------------------------------------------------------------------
    //  생성자
    //    gentl      : EGenTL 참조. 이 예제에서는 직접 사용하지 않지만
    //                 EGrabber 내부적으로 gentl의 수명에 의존하므로 반드시 전달.
    //    info       : EGrabberDiscovery로 얻은 채널 식별자.
    //    scriptPath : runScript에 전달할 .js 파일 경로. 빈 문자열이면 스킵.
    // -------------------------------------------------------------------------
    MyGrabber(EGenTL& gentl, EGrabberInfo info, const std::string& scriptPath)
        : EGrabber<CallbackSingleThread>(info)  // 베이스 클래스 초기화: 채널 연결
    {
        // Step 1 : 외부 JS 파일로 카메라/보드 초기 설정
        if (!scriptPath.empty()) {
            try {
                runScript(scriptPath);
                std::cout << "runScript OK : " << scriptPath << "\n";
            } catch (const std::exception& e) {
                // 실패 원인 예시:
                //   - 파일이 없음 (경로 오류)
                //   - 카메라가 해당 GenICam 노드를 지원하지 않음
                //   - PlayLink 환경에서 카메라 전용 노드 접근 시도
                // 실패해도 그랩 자체는 시도한다 (기본 카메라 설정으로 동작).
                std::cerr << "runScript 실패 (" << scriptPath << "): "
                          << e.what() << "\n  -> 기본 설정으로 진행합니다.\n";
            }
        }

        // Step 2 : 수신할 이벤트 등록
        // enableEvent<NewBufferData>(): 새 프레임 도착 이벤트를 활성화한다.
        // 이 호출 없이는 onNewBufferEvent()가 절대 호출되지 않는다.
        enableEvent<NewBufferData>();

        // Step 3 : DMA 버퍼 확보
        // start()는 main에서 호출하므로 여기서는 버퍼 할당만 한다.
        reallocBuffers(BUFFER_COUNT);
    }

private:
    // =========================================================================
    //  onNewBufferEvent()  -- 핵심 콜백
    //    - SDK 내부 스레드가 새 프레임이 도착할 때마다 자동으로 호출한다.
    //    - 이 함수가 빠르게 반환되지 않으면 다음 프레임이 쌓여 큐가 넘친다.
    //    - 무거운 처리(파일 저장, 딥러닝 추론 등)는 여기서 직접 하지 않고
    //      std::queue + 조건 변수 등으로 worker 스레드에 위임하는 것을 권장한다.
    // =========================================================================
    void onNewBufferEvent(const NewBufferData& data) override
    {
        // 콜백 내부에서의 ScopedBuffer 생성: (*this, data) 형태를 쓴다.
        //   - data: SDK가 전달한 이 버퍼의 식별 정보.
        //   - 큐에서 새로 pop하는 것이 아니라 이미 도착한 버퍼를 RAII로 감싼다.
        //   - 스코프를 벗어나면 자동으로 Input Queue로 반환된다.
        ScopedBuffer buf(*this, data);

        uint64_t fid  = buf.getInfo<uint64_t>(gc::BUFFER_INFO_FRAMEID);
        uint64_t ts   = buf.getInfo<uint64_t>(gc::BUFFER_INFO_TIMESTAMP);
        uint64_t size = buf.getInfo<uint64_t>(gc::BUFFER_INFO_SIZE);

        // ++framesReceived: atomic 전위 증가. 반환값 = 증가 후의 값.
        size_t n = ++framesReceived;
        std::cout << "[callback] frame " << std::setw(3) << n
                  << " | FID=" << std::setw(5) << fid
                  << " | size=" << size
                  << " | ts=" << ts << " us\n";

        // ======== 여기서 영상 처리를 수행한다 ========
        //
        //   buf.getInfo<void*>(gc::BUFFER_INFO_BASE)로 픽셀 데이터 주소를 얻는다.
        //
        //   처리 시간이 1프레임 주기보다 길면 큐가 차서 프레임 드롭이 발생한다.
        //   해결책: 처리 결과를 큐에 넣고 별도 스레드에서 처리한다.
        //     예) std::queue<cv::Mat> 또는 std::queue<std::vector<uint8_t>>
        //
        // =============================================
    }
};

// -----------------------------------------------------------------------------
//  openFirstGrabber()
//    Coaxlink -> PlayLink 순으로 시도해 사용 가능한 EGenTL과 첫 번째 채널 정보를 반환.
//    EGenTL과 EGrabberInfo를 pair로 묶어 반환한다.
//
//    (!) EGenTL은 EGrabber보다 반드시 오래 살아야 한다.
//        unique_ptr로 반환해 main에서 수명을 관리한다.
// -----------------------------------------------------------------------------
static std::pair<std::unique_ptr<EGenTL>, EGrabberInfo>
openFirstGrabber()
{
    // Coaxlink 시도
    try {
        auto gentl = std::unique_ptr<EGenTL>(new EGenTL(Coaxlink()));
        EGrabberDiscovery d(*gentl);
        d.discover();
        if (d.egrabberCount() > 0) {
            std::cout << "Producer : Coaxlink\n";
            return std::make_pair(std::move(gentl), d.egrabbers(0));
        }
    } catch (...) {}

    // PlayLink 폴백
    std::cout << "Producer : PlayLink (Coaxlink 미감지)\n";
    auto gentl = std::unique_ptr<EGenTL>(new EGenTL(Playlink()));
    EGrabberDiscovery d(*gentl);
    d.discover();
    if (d.egrabberCount() == 0) {
        throw std::runtime_error("PlayLink 에도 사용 가능한 grabber 가 없습니다.");
    }
    return std::make_pair(std::move(gentl), d.egrabbers(0));
}

// =============================================================================
//  main()
// =============================================================================
int main()
{
    try {
        // EGenTL과 채널 정보를 pair로 가져온다.
        // pair.first = EGenTL (수명 관리), pair.second = EGrabberInfo (채널 식별자)
        auto pair = openFirstGrabber();

        // config-rg.js: Coaxlink + Racer G 카메라용 설정 파일.
        //   실행 파일(EXE)과 같은 디렉터리에 위치해야 상대 경로로 찾을 수 있다.
        //   PlayLink 환경에서는 runScript 실패 메시지가 출력되지만 그랩은 정상 진행.
        const std::string script = "config-rg.js";

        // MyGrabber 생성: EGenTL(*pair.first)과 채널 정보(pair.second) 전달
        MyGrabber grabber(*pair.first, pair.second, script);

        std::cout << "프레임 " << FRAMES_TO_GRAB << " 장 받을 때까지 대기...\n\n";

        // start(): 인수 없이 호출 -> 무한 그랩 모드. stop()을 호출하기 전까지 계속된다.
        grabber.start();

        // 메인 스레드 폴링: FRAMES_TO_GRAB장을 받을 때까지 10ms 간격으로 대기.
        // framesReceived는 콜백 스레드에서 증가시키는 atomic 변수이므로 뮤텍스 불필요.
        while (grabber.framesReceived < FRAMES_TO_GRAB) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        // 그랩 정지: stop() 호출 후 진행 중인 콜백이 모두 완료될 때까지 대기 후 반환.
        grabber.stop();
        std::cout << "\n총 " << grabber.framesReceived << " frames 수신 후 종료\n";
    }
    catch (const std::exception& e) {
        std::cerr << "오류: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
