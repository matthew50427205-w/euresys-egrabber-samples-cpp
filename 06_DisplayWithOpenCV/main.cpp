// =============================================================================
//  예제 06 : Display With OpenCV  -  영상을 OpenCV 창에 실시간 표시
// =============================================================================
//
//  [목적]
//    - eGrabber 콜백으로 받은 영상을 FormatConverter로 BGR8으로 변환한 뒤
//      OpenCV cv::Mat으로 감싸 화면에 실시간으로 표시한다.
//    - ESC 키를 누를 때까지 계속 표시하며, 1초마다 FPS를 콘솔에 출력한다.
//
//  [빌드 전제조건]
//    - OpenCV 4.x 설치 필요.
//      기본 경로: C:\opencv\build\x64\vc16  (또는 환경변수 OPENCV_DIR 설정)
//    - 06_DisplayWithOpenCV.vcxproj에서 OpenCV 경로와 opencv_world490.lib를 자동 연결.
//    - 실행 시 opencv_world490.dll이 EXE와 같은 디렉터리에 있어야 한다.
//      (vcxproj 빌드 후 자동 복사됨)
//
//  [FormatConverter란]
//    카메라의 원본 픽셀 포맷(Mono8, BayerRG8, CustomJFIF 등)을 다른 포맷으로 변환한다.
//    OpenCV는 BGR8(24비트 컬러, 8비트/채널) 형식을 기본으로 사용하므로
//    FormatConverter로 원본 포맷 -> BGR8 변환이 필요하다.
//
//    사용 패턴:
//      FormatConverter converter(gentl);             // EGenTL 기반 초기화 (1회)
//      FormatConverter::Auto bgr(converter,          // 매 프레임마다 생성
//          FormatConverter::OutputFormat("BGR8"),     // 출력 포맷 지정
//          imgPtr, pixelFmt, width, height, size, pitch);
//      void* p = bgr.getBuffer();                    // 변환된 BGR8 데이터 포인터
//
//    FormatConverter 인스턴스는 내부적으로 변환 버퍼 풀을 관리하므로
//    매 프레임마다 생성/소멸하면 비효율적이다.
//    -> 클래스 멤버로 1회 생성해 재사용하는 것이 권장된다.
//
//  [스레드 분리 설계]
//    eGrabber 콜백은 SDK 내부 스레드에서 호출된다.
//    OpenCV의 imshow/waitKey는 반드시 메인(GUI) 스레드에서만 호출해야 한다.
//    (다른 스레드에서 imshow를 호출하면 크래시 또는 화면이 표시되지 않는 문제 발생)
//
//    따라서 역할을 다음과 같이 분리한다:
//
//      +--------------------+          +---------------------------+
//      |  SDK 콜백 스레드    |          |     메인(GUI) 스레드       |
//      |                    |  mutex   |                           |
//      |  onNewBuffer()     | -------> |  while(running) {         |
//      |  -> 변환 (BGR8)    | g_latest |    imshow(g_latest)       |
//      |  -> g_latest 갱신  |          |    waitKey(15)            |
//      +--------------------+          +---------------------------+
//
//    g_latest: mutex로 보호되는 cv::Mat. 항상 가장 최근 프레임의 복사본을 저장.
//    g_count : atomic 카운터. mutex 없이 양쪽 스레드에서 안전하게 읽고 쓸 수 있다.
//
//  [ScopedBuffer와 cv::Mat 메모리 주의사항]
//    ScopedBuffer는 스코프를 벗어나면 DMA 버퍼를 Input Queue로 반환한다.
//    반환된 버퍼는 다음 프레임으로 덮어써진다.
//
//    따라서 ScopedBuffer가 살아있는 동안만 버퍼 포인터가 유효하다.
//    cv::Mat을 만들 때 항상 clone()으로 독립 메모리에 복사해야 한다:
//
//      cv::Mat wrap(h, w, CV_8UC3, p);   // 얕은 참조: DMA 버퍼를 가리킴
//      cv::Mat frame = wrap.clone();     // 깊은 복사: 독립 메모리로 복사
//      // 이후 ScopedBuffer 소멸 -> wrap은 댕글링 포인터가 되지만 frame은 안전
//
//  [runScript 설정 파일]
//    같은 디렉터리에 config-rg.js (Racer G 카메라용) 또는
//    config-sc.js (Stinger C 카메라용)를 두면 자동으로 적용된다.
//    PlayLink 환경에서는 파일이 없거나 노드가 없어 실패해도 그랩은 계속된다.
// =============================================================================

#include <EGrabber.h>       // eGrabber 핵심 클래스 (EGenTL, EGrabber, ScopedBuffer 등)
#include <FormatConverter.h> // FormatConverter: 픽셀 포맷 변환 유틸리티

#include <opencv2/opencv.hpp> // cv::Mat, cv::imshow, cv::waitKey 등

#include <iostream>
#include <memory>   // std::unique_ptr
#include <atomic>   // g_count, g_running (스레드 안전)
#include <mutex>    // std::mutex, std::lock_guard (g_latest 보호)
#include <thread>   // (미사용, 향후 확장 시 활용)
#include <chrono>   // std::chrono::steady_clock (FPS 계산)

using namespace Euresys;

// =============================================================================
//  전역 공유 상태  (콜백 스레드 <-> 메인 스레드 간 통신)
// =============================================================================
static std::mutex          g_mtx;        // g_latest 접근 보호용 뮤텍스
static cv::Mat             g_latest;     // 가장 최근 BGR8 프레임 (deep copy본)
                                         // 콜백에서 쓰고, 메인 스레드에서 읽는다.
static std::atomic<size_t> g_count{0};   // 총 수신 프레임 수 (FPS 계산용)
static std::atomic<bool>   g_running{true}; // false가 되면 메인 루프 종료

// =============================================================================
//  MyGrabber
//    EGrabber<CallbackSingleThread> 상속.
//    콜백에서 포맷 변환 + 메인 스레드용 복사본 생성만 수행한다.
// =============================================================================
class MyGrabber : public EGrabber<CallbackSingleThread>
{
public:
    // -------------------------------------------------------------------------
    //  생성자
    //    info   : EGrabberDiscovery.egrabbers(0)으로 얻은 채널 정보.
    //    script : runScript에 전달할 .js 파일 경로.
    //
    //    converter(getGenTL()): FormatConverter는 EGenTL 참조로 초기화한다.
    //    getGenTL()은 베이스 클래스 EGrabber가 초기화된 뒤 호출 가능하므로
    //    멤버 이니셜라이저 리스트에서 베이스 클래스 다음에 배치한다.
    // -------------------------------------------------------------------------
    MyGrabber(EGrabberInfo info, const std::string& script)
        : EGrabber<CallbackSingleThread>(info)  // 채널 연결 (베이스 클래스 먼저)
        , converter(getGenTL())                 // FormatConverter 초기화
    {
        if (!script.empty()) {
            try {
                runScript(script);
            } catch (const std::exception& e) {
                std::cerr << "runScript 실패 (" << script << "): " << e.what() << "\n";
            }
        }
        enableEvent<NewBufferData>();   // 새 프레임 이벤트 활성화
        reallocBuffers(4);              // DMA 버퍼 4개 확보
    }

private:
    // FormatConverter: 멤버로 유지해 매 프레임마다 재사용.
    // 내부적으로 변환 버퍼 풀을 관리하므로 여기서 1회 생성하는 것이 효율적.
    FormatConverter converter;

    // =========================================================================
    //  onNewBufferEvent()  -- SDK 내부 스레드에서 호출됨
    //    처리 흐름:
    //      1. 버퍼 메타데이터 추출 (픽셀 포인터, 포맷, 크기)
    //      2. FormatConverter::Auto로 원본 포맷 -> BGR8 변환
    //      3. cv::Mat으로 얕은 래핑 -> clone()으로 독립 복사본 생성
    //      4. mutex 잠금 후 g_latest 갱신 -> 메인 스레드가 읽어 imshow
    // =========================================================================
    void onNewBufferEvent(const NewBufferData& data) override
    {
        // 콜백 안 ScopedBuffer: (*this, data) 생성자 사용 (큐 pop이 아닌 감싸기)
        ScopedBuffer buf(*this, data);

        // -- Step 1 : 버퍼 메타데이터 추출 -------------------------------------
        uint8_t* imgPtr = buf.getInfo<uint8_t*>(gc::BUFFER_INFO_BASE);
        // imgPtr: 원본 픽셀 데이터 시작 주소. DMA로 직접 채워진 메모리.
        // ScopedBuffer가 소멸(이 함수 종료)하면 이 포인터는 무효가 된다.

        uint64_t pfmt   = buf.getInfo<uint64_t>(gc::BUFFER_INFO_PIXELFORMAT);
        // pfmt: PFNC(Pixel Format Naming Convention) 코드.
        // FormatConverter::Auto의 uint64_t 오버로드에 그대로 전달한다.

        size_t   w      = buf.getInfo<size_t>(gc::BUFFER_INFO_WIDTH);
        size_t   h      = buf.getInfo<size_t>(gc::BUFFER_INFO_DELIVERED_IMAGEHEIGHT);
        // DELIVERED_IMAGEHEIGHT: 실제 전달된 높이. ROI나 부분 전송 시 Height와 다를 수 있다.

        size_t   sz     = buf.getInfo<size_t>(gc::BUFFER_INFO_SIZE);
        // sz: 버퍼 전체 바이트 수. FormatConverter에 전달해 오버런을 방지한다.

        size_t   pitch  = buf.getInfo<size_t>(ge::BUFFER_INFO_CUSTOM_LINE_PITCH);
        // pitch: 한 라인의 바이트 수 (= width x 픽셀당 바이트 + 패딩).
        // 패킹된 포맷(Mono10p 등)이나 라인 패딩이 있을 때 정확한 변환을 위해 필요.

        // -- Step 2 : FormatConverter::Auto로 BGR8 변환 ------------------------
        // FormatConverter::Auto는 스코프 내에서 유효한 임시 변환 결과를 관리한다.
        // uint64_t 오버로드를 사용해 pfmt를 직접 전달한다.
        // 지원하지 않는 포맷이면 예외 발생 -> 필요 시 try/catch 추가.
        FormatConverter::Auto bgr(converter,
                                  FormatConverter::OutputFormat("BGR8"),
                                  imgPtr, pfmt, w, h, sz, pitch);

        void* p = bgr.getBuffer();  // 변환된 BGR8 데이터 포인터
        if (w == 0 || h == 0 || p == nullptr) return;  // 비정상 프레임 방어

        // -- Step 3 : cv::Mat 래핑 및 deep copy --------------------------------
        // wrap: FormatConverter 내부 버퍼를 가리키는 얕은 참조 Mat.
        //        bgr이 소멸되면 이 포인터도 무효가 된다.
        cv::Mat wrap((int)h, (int)w, CV_8UC3, p);

        // frame = wrap.clone(): 독립된 메모리를 가진 깊은 복사본.
        //   이 복사본이 g_latest에 저장되어 메인 스레드에서 imshow에 사용된다.
        //   (*) clone() 없이 wrap을 g_latest에 저장하면 bgr/ScopedBuffer 소멸 후
        //       댕글링 포인터로 인한 크래시가 발생한다.
        cv::Mat frame = wrap.clone();

        // -- Step 4 : 메인 스레드와 공유 ---------------------------------------
        // std::lock_guard: 생성 시 잠금, 소멸 시 자동 해제 (RAII).
        // 잠금 구간을 짧게 유지해 메인 스레드의 imshow 지연을 최소화한다.
        {
            std::lock_guard<std::mutex> lock(g_mtx);
            g_latest = std::move(frame);  // move로 복사 비용 없이 소유권 이전
        }
        ++g_count;  // atomic: 잠금 없이 안전하게 증가
    }
};

// -----------------------------------------------------------------------------
//  openFirst()  -  Coaxlink -> PlayLink 폴백
// -----------------------------------------------------------------------------
static std::pair<std::unique_ptr<EGenTL>, EGrabberInfo> openFirst()
{
    try {
        auto g = std::unique_ptr<EGenTL>(new EGenTL(Coaxlink()));
        EGrabberDiscovery d(*g);
        d.discover();
        if (d.egrabberCount() > 0) {
            std::cout << "Producer: Coaxlink\n";
            return std::make_pair(std::move(g), d.egrabbers(0));
        }
    } catch (...) {}

    std::cout << "Producer: PlayLink (Coaxlink 미감지)\n";
    auto g = std::unique_ptr<EGenTL>(new EGenTL(Playlink()));
    EGrabberDiscovery d(*g);
    d.discover();
    if (d.egrabberCount() == 0)
        throw std::runtime_error("사용 가능한 grabber 가 없습니다.");
    return std::make_pair(std::move(g), d.egrabbers(0));
}

// =============================================================================
//  main()
// =============================================================================
int main()
{
    try {
        // -- Step 1 : grabber 열기 + 그랩 시작 ---------------------------------
        auto pair = openFirst();

        // config-rg.js: Racer G 카메라용 초기 설정 파일.
        //   config-sc.js 를 쓰고 싶으면 파일명을 바꾸면 된다.
        //   파일이 없어도 runScript 실패 메시지만 출력되고 그랩은 정상 진행.
        MyGrabber grabber(pair.second, "config-rg.js");
        grabber.start();    // 무한 그랩 시작. 메인 루프 종료 후 stop() 호출.

        std::cout << "\nESC 를 누르면 종료합니다.\n";

        // -- Step 2 : OpenCV 창 생성 -------------------------------------------
        // WINDOW_NORMAL: 창 크기를 마우스로 조절 가능. WINDOW_AUTOSIZE는 크기 고정.
        cv::namedWindow("eGrabber + OpenCV", cv::WINDOW_NORMAL);
        cv::resizeWindow("eGrabber + OpenCV", 800, 600);

        // FPS 계산용 변수 초기화
        auto   t0        = std::chrono::steady_clock::now();
        size_t lastCount = 0;

        // -- Step 3 : 메인(GUI) 스레드 루프 ------------------------------------
        // (*) imshow와 waitKey는 반드시 이 루프(메인 스레드)에서만 호출한다.
        while (g_running) {

            // g_latest를 짧은 잠금 안에서만 꺼낸다.
            // 잠금 구간 밖에서 imshow를 호출해야 콜백 스레드를 오래 블로킹하지 않는다.
            cv::Mat frame;
            {
                std::lock_guard<std::mutex> lock(g_mtx);
                if (!g_latest.empty()) {
                    // 얕은 참조: 복사 비용 없이 포인터만 가져온다.
                    // g_latest.clone() 없이도 안전한 이유:
                    //   cv::Mat의 참조 카운팅 덕분에 g_latest가 갱신되어도
                    //   frame이 가리키는 메모리는 frame이 소멸될 때까지 유지된다.
                    frame = g_latest;
                }
            }

            if (!frame.empty()) {
                // FPS 계산: 1초마다 갱신
                auto   now     = std::chrono::steady_clock::now();
                double elapsed = std::chrono::duration<double>(now - t0).count();
                if (elapsed >= 1.0) {
                    size_t delta = g_count - lastCount;
                    double fps   = delta / elapsed;
                    std::cout << "FPS: " << fps
                              << "  (total " << g_count << " frames)\n";
                    t0        = now;
                    lastCount = g_count;
                }

                cv::imshow("eGrabber + OpenCV", frame);
            }

            // waitKey(15): 약 15ms 대기하며 키 입력 이벤트를 처리한다.
            //   - 이 호출이 없으면 OpenCV 창이 응답하지 않는다(필수 호출).
            //   - 15ms = 약 66Hz 갱신율. 카메라 FPS가 더 높아도 화면은 ~66Hz로 표시된다.
            //   - 0을 전달하면 키 입력이 있을 때까지 무한 대기한다.
            int key = cv::waitKey(15);
            if (key == 27) {    // 27 = ESC 키 코드
                g_running = false;
            }
        }

        // -- Step 4 : 정리 -----------------------------------------------------
        grabber.stop();             // 그랩 정지 및 콜백 스레드 종료 대기
        cv::destroyAllWindows();    // OpenCV 창 모두 닫기
        std::cout << "총 " << g_count << " frames 수신 후 종료.\n";
    }
    catch (const std::exception& e) {
        std::cerr << "오류: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
