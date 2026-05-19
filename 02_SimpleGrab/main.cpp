// =============================================================================
//  예제 02 : Simple Grab  -  동기식(Polling) 그랩의 기본 패턴
// =============================================================================
//
//  [목적]
//    콜백을 사용하지 않고 N장의 영상을 순서대로 받아오는 가장 단순한 패턴.
//    실 카메라 없이도 PlayLink로 동일하게 동작하므로 SDK 입문용으로 적합하다.
//
//  [버퍼 큐 구조]
//    eGrabber 내부에는 두 개의 버퍼 큐가 있다.
//
//      Input Queue  ->  [DMA 전송 중]  ->  Output Queue
//      (비어있는 버퍼)                    (채워진 버퍼)
//
//    reallocBuffers(N) : Input Queue에 N개의 DMA 버퍼를 미리 등록한다.
//    start()           : 카메라에서 영상을 받기 시작. 버퍼가 채워지면 Output Queue로 이동.
//    ScopedBuffer(grabber) : Output Queue에서 꽉 찬 버퍼 하나를 꺼낸다 (블로킹 대기).
//    ~ScopedBuffer()   : 소멸 시 해당 버퍼를 Input Queue로 자동 반환 (재사용).
//
//  [BUFFER_COUNT vs FRAMES_TO_GRAB]
//    BUFFER_COUNT(4)   : DMA 버퍼 수. 충분히 확보해야 카메라가 전송 중일 때 버퍼 부족으로
//                        프레임을 잃지 않는다. 영상 처리 시간이 길면 더 크게 잡는다.
//    FRAMES_TO_GRAB(10): 총 수신할 프레임 수. start(N)에 이 값을 전달하면
//                        N장 수신 후 자동으로 그랩이 멈춘다.
//
//  [CallbackOnDemand 선택 이유]
//    이 예제는 콜백이 필요 없다. 메인 루프에서 직접 ScopedBuffer로 pop하는
//    동기식 패턴이므로 CallbackOnDemand가 적합하다.
//    콜백 방식(비동기)이 필요하면 예제 03을 참고한다.
//
//  [getInfo() 주요 필드]
//    BUFFER_INFO_BASE      : 픽셀 데이터 시작 주소 (void*)
//    BUFFER_INFO_SIZE      : 프레임 전체 바이트 수 (uint64_t)
//    BUFFER_INFO_FRAMEID   : 카메라가 부여한 프레임 일련번호 (uint64_t)
//                            번호가 불연속이면 프레임 드롭이 발생한 것이다.
//    BUFFER_INFO_TIMESTAMP : 카메라 내부 타이머 기준 타임스탬프 (us 단위, uint64_t)
//    BUFFER_INFO_WIDTH     : 프레임 너비 (픽셀)
//    BUFFER_INFO_DELIVERED_IMAGEHEIGHT : 실제 전달된 높이 (ROI보다 작을 수 있음)
//    BUFFER_INFO_PIXELFORMAT : 픽셀 포맷 코드 (uint64_t, PFNC 표준)
// =============================================================================

#include <EGrabber.h>
#include <iostream>
#include <iomanip>  // std::setw (출력 폭 정렬)

using namespace Euresys;

static const size_t FRAMES_TO_GRAB = 10;   // 총 수신할 프레임 수
static const size_t BUFFER_COUNT   = 4;    // 동시에 확보할 DMA 버퍼 수
                                            // 처리 속도가 카메라 속도보다 느리면 늘린다.

// -----------------------------------------------------------------------------
//  makeGenTL()
//    Coaxlink -> PlayLink 순으로 시도해 사용 가능한 EGenTL을 반환한다.
//
//    이 패턴은 모든 예제에서 동일하게 사용된다.
//    실 보드가 있으면 Coaxlink를 쓰고, 없으면 PlayLink로 자동 전환된다.
// -----------------------------------------------------------------------------
static std::string makeGenTL(std::unique_ptr<EGenTL>& out)
{
    try {
        out.reset(new EGenTL(Coaxlink()));
        EGrabberDiscovery d(*out);
        d.discover();
        // grabberCount > 0 이면 실제 Coaxlink 채널이 존재한다고 판단.
        if (d.egrabberCount() > 0) return "Coaxlink";
    } catch (...) {
        // EGenTL 생성 실패(드라이버 없음, 보드 없음) -> PlayLink로 계속 진행.
    }

    // Coaxlink가 없거나 grabber가 없으면 PlayLink 가상 카메라 사용.
    out.reset(new EGenTL(Playlink()));
    return "PlayLink";
}

// =============================================================================
//  main()
// =============================================================================
int main()
{
    try {
        // -- Step 1 : GenTL 진입점 생성 ----------------------------------------
        std::unique_ptr<EGenTL> gentl;
        std::string producer = makeGenTL(gentl);
        std::cout << "Producer : " << producer << "\n";

        // -- Step 2 : 첫 번째 grabber 열기 -------------------------------------
        // makeGenTL()이 EGenTL만 만들어줬으므로, 여기서 실제 grabber 채널을 찾는다.
        // EGrabberDiscovery를 두 번 호출하는 이유:
        //   - makeGenTL() 안에서는 grabber 유무 판단용으로만 쓰고,
        //   - 여기서는 EGrabberInfo(채널 식별자)를 얻기 위해 다시 탐색한다.
        EGrabberDiscovery discovery(*gentl);
        discovery.discover();
        if (discovery.egrabberCount() == 0) {
            std::cerr << "사용 가능한 grabber 가 없습니다.\n";
            return 1;
        }

        // egrabbers(0): 첫 번째 채널 (채널 번호는 0부터 시작).
        // 여러 채널이 있다면 egrabbers(1), egrabbers(2) ... 로 접근한다.
        EGrabber<CallbackOnDemand> grabber(discovery.egrabbers(0));

        // 연결된 카메라 정보 출력 (응답 없으면 예외 -> 무시)
        std::cout << "Grabber 열림 - ";
        try {
            std::cout << grabber.getString<RemoteModule>("DeviceModelName")
                      << " ("
                      << grabber.getInteger<RemoteModule>("Width") << " x "
                      << grabber.getInteger<RemoteModule>("Height") << ")\n";
        } catch (...) {
            std::cout << "(카메라 정보 응답 없음)\n";
        }

        // -- Step 3 : DMA 버퍼 확보 --------------------------------------------
        // start() 전에 반드시 호출해야 한다.
        // 해상도나 픽셀포맷을 변경한 뒤에도 reallocBuffers()를 다시 호출해야
        // 버퍼 크기가 새 설정에 맞게 재계산된다.
        grabber.reallocBuffers(BUFFER_COUNT);

        // -- Step 4 : 그랩 시작 ------------------------------------------------
        // start(N): N장만 받고 자동 정지. 인수 없이 start()하면 stop() 전까지 무한 그랩.
        grabber.start(FRAMES_TO_GRAB);
        std::cout << "그랩 시작 (" << FRAMES_TO_GRAB << " frames 요청)\n\n";

        // -- Step 5 : 프레임 수신 루프 -----------------------------------------
        for (size_t i = 0; i < FRAMES_TO_GRAB; ++i) {

            // ScopedBuffer: Output Queue에서 채워진 버퍼 하나를 꺼낸다.
            //   - 버퍼가 채워질 때까지 블로킹된다 (기본 타임아웃: 무한 대기).
            //   - 타임아웃을 지정하려면: ScopedBuffer buf(grabber, 3000); // 3초
            //   - 스코프를 벗어나는 순간 소멸자가 자동으로 Input Queue에 버퍼를 반환.
            //     명시적으로 free/delete 할 필요 없다.
            ScopedBuffer buf(grabber);

            // 버퍼 메타데이터 조회
            void*    base = buf.getInfo<void*>   (gc::BUFFER_INFO_BASE);
            // base: 픽셀 데이터가 저장된 메모리 주소. DMA로 직접 채워진 영역.
            // ScopedBuffer가 살아있는 동안만 유효. 소멸 후 접근은 Undefined Behavior.

            uint64_t ts   = buf.getInfo<uint64_t>(gc::BUFFER_INFO_TIMESTAMP);
            // ts: 카메라 내부 클럭 기준 타임스탬프 (마이크로초).
            // 카메라마다 타임스탬프 주기와 리셋 시점이 다를 수 있다.

            uint64_t fid  = buf.getInfo<uint64_t>(gc::BUFFER_INFO_FRAMEID);
            // fid: 카메라가 전송한 프레임 번호.
            // 연속된 두 프레임의 fid 차이가 1보다 크면 그 사이에 드롭이 발생한 것이다.
            // PlayLink는 fid를 항상 0으로 반환할 수 있다.

            uint64_t size = buf.getInfo<uint64_t>(gc::BUFFER_INFO_SIZE);
            // size: 한 프레임의 전체 바이트 수 = width * height * 픽셀당 바이트.
            // Mono8(1바이트/픽셀), BGR8(3바이트/픽셀) 등 픽셀포맷에 따라 다름.

            std::cout << "Frame " << std::setw(3) << (i + 1)
                      << " | FID=" << std::setw(5) << fid
                      << " | size=" << std::setw(8) << size << " B"
                      << " | ts=" << ts << " us"
                      << " | base=" << base << "\n";

            // ======== 여기서 실제 영상 처리를 수행한다 ========
            //
            //   예시 - 픽셀 데이터를 직접 읽는 경우:
            //     uint8_t* pixels = static_cast<uint8_t*>(base);
            //     // pixels[0], pixels[1], ... 순서로 픽셀 값에 접근
            //
            //   예시 - OpenCV Mat으로 wrapping하는 경우 (픽셀포맷이 Mono8일 때):
            //     size_t w = buf.getInfo<size_t>(gc::BUFFER_INFO_WIDTH);
            //     size_t h = buf.getInfo<size_t>(gc::BUFFER_INFO_DELIVERED_IMAGEHEIGHT);
            //     cv::Mat img(h, w, CV_8UC1, base);
            //     // img는 base 메모리를 참조한다. ScopedBuffer 소멸 전에만 사용 가능.
            //     // 오래 보관하려면 img.clone()으로 복사본을 만든다.
            //
            //   처리 시간이 길면 Output Queue 버퍼가 넘칠 수 있으므로,
            //   무거운 작업은 별도 스레드에서 처리하는 것을 권장한다 (예제 03/06 참고).
            //
            // 스코프 끝 -> ScopedBuffer 소멸자가 버퍼를 Input Queue로 자동 반환.
        }

        std::cout << "\n그랩 완료\n";
        // start(N)으로 시작했으므로 N장 후 자동 정지. 별도 stop() 불필요.
    }
    catch (const std::exception& e) {
        std::cerr << "오류: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
