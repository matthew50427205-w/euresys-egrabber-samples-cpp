// =============================================================================
//  예제 07 : Inspection Pipeline  (C++ version)
// =============================================================================
//  목적
//    실전 머신비전 검사 시스템의 정통 3단계 파이프라인 (C++ 콘솔 + OpenCV 디스플레이):
//      ① SDK 콜백 스레드 (EGrabber<CallbackSingleThread>)
//         · 최소한의 일만 수행 후 즉시 리턴
//         · ScopedBuffer 점유 → BGR8 변환 → 검사 큐에 ConvertedBuffer enqueue
//         · 큐 꽉 차면 드롭 + 카운터 증가
//
//      ② 검사 스레드 (std::thread, 전용)
//         · 큐에서 dequeue 대기 (std::condition_variable)
//         · 사용자 검사 알고리즘 (본 샘플: 256-bin 8-bit 히스토그램)
//         · 다운스케일 + 결과를 디스플레이 슬롯에 publish (단일 슬롯, std::unique_ptr)
//
//      ③ 메인 스레드 (30Hz 디스플레이 루프)
//         · 디스플레이 슬롯 consume → 영상 + 히스토그램 합성 → cv::imshow
//         · cv::waitKey(33) 로 키 입력 + 창 이벤트 처리
//         · ESC/q 종료
//
//  검사와 디스플레이가 분리되어 검사 latency 가 디스플레이 부담의 영향을 안 받음.
//
//  C# 07 과의 차이
//    - C#: BlockingCollection<T> → C++: std::queue + std::mutex + std::condition_variable
//    - C#: Interlocked.Exchange → C++: std::mutex + std::unique_ptr swap
//    - C#: WinForms VideoPanel + HistogramPanel → C++: cv::imshow 단일 창에 합성
//    - C#: 4단계 (display worker 별도) → C++: 3단계 (display worker 가 메인 루프와 합쳐짐)
//
//  사용자 검사 코드 진입점: ComputeHistogram() / InspectFrame()
//
//  의존성
//    - Euresys eGrabber SDK
//    - OpenCV 4 (vcpkg)
// =============================================================================

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdint>
#include <iostream>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <utility>

#include <EGrabber.h>
#include <EGrabberDiscovery.h>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/highgui.hpp>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

using namespace Euresys;

// ── 튜닝 가능 상수 ────────────────────────────────────────────────────────
// BufferCount: SDK DMA 버퍼 수. 검사 latency × fps 만큼 in-flight 흡수 가능해야 함.
//   너무 작으면 BufferLost. 너무 크면 메모리 약간만 더 씀.
constexpr int  BUFFER_COUNT             = 16;

// 검사 큐 용량: 콜백 ↔ 검사 스레드 사이 버퍼링.
//   꽉 차면 콜백은 즉시 드롭 (블로킹 X — 그랩 멈춤 방지).
constexpr int  INSPECTION_QUEUE_CAPACITY = 16;

// 디스플레이용 최대 변(픽셀). 통계/검사는 원본 해상도 기준.
constexpr int  MAX_DISPLAY_DIM          = 960;

// 히스토그램 캔버스 높이
constexpr int  HIST_HEIGHT              = 100;

const std::string WINDOW_NAME = "B2S - Inspection Pipeline";

// ── 디스플레이 슬롯 항목 ──────────────────────────────────────────────────
// 검사 스레드가 만들어 publish → 메인 스레드가 consume.
// 단일 슬롯이라 메인이 못 따라오면 옛 결과는 그냥 덮어쓴다.
struct DisplayItem {
    cv::Mat                  image;         // BGR, 다운스케일 완료, 독립 메모리
    std::array<int, 256>     histogram;     // 256-bin 8-bit
    int                      srcW;
    int                      srcH;
    long                     frameId;
    int64_t                  inspectionUs;  // 검사 처리 latency (microseconds)
};

// ── 다운스케일 크기 계산 ─────────────────────────────────────────────────
static std::pair<int,int> ComputeDisplaySize(int w, int h) {
    int m = std::max(w, h);
    if (m <= MAX_DISPLAY_DIM) return { w, h };
    int dw = static_cast<int>(static_cast<long long>(w) * MAX_DISPLAY_DIM / m) & ~1;
    int dh = static_cast<int>(static_cast<long long>(h) * MAX_DISPLAY_DIM / m) & ~1;
    return { std::max(dw, 2), std::max(dh, 2) };
}

// =============================================================================
//  PipelineGrabber : ① SDK 콜백 스레드 (EGrabber<CallbackSingleThread> 상속)
// =============================================================================
class PipelineGrabber : public EGrabber<CallbackSingleThread> {
public:
    using EGrabber<CallbackSingleThread>::EGrabber;

    // 카운터 (모든 스레드 공유)
    std::atomic<long> totalFrames   {0};
    std::atomic<long> droppedFrames {0};

    // 콜백 → 검사 스레드 큐 (ConvertedBuffer 는 move 가능, ScopedBuffer 는 X)
    std::queue<ConvertedBuffer>  inspectionQueue;
    std::mutex                   inspectionMutex;
    std::condition_variable      inspectionCv;

    // 종료 신호 — 검사 스레드 깨우는 데 사용
    std::atomic<bool>            running {true};

    // SDK 콜백 — 가벼움 유지: BGR8 convert + enqueue + 리턴.
    // 큐 꽉 차면 드롭 (블로킹 시 SDK 큐 오버플로우 위험).
    void onNewBufferEvent(const NewBufferData& data) override {
        try {
            ScopedBuffer buf(*this, data);
            ConvertedBuffer conv = buf.convert("BGR8");
            ++totalFrames;

            {
                std::lock_guard<std::mutex> lock(inspectionMutex);
                if (static_cast<int>(inspectionQueue.size()) >= INSPECTION_QUEUE_CAPACITY) {
                    ++droppedFrames;
                    return;
                }
                inspectionQueue.push(std::move(conv));
            }
            inspectionCv.notify_one();
        }
        catch (...) {
            ++droppedFrames;
        }
    }
};

// =============================================================================
//  사용자 검사 코드 진입점
// =============================================================================
// 256-bin 8-bit 픽셀 히스토그램.
// 큰 이미지는 stride 로 서브샘플링 — 200K 샘플이면 분포 통계로 충분.
static std::array<int, 256> ComputeHistogram(const uint8_t* data, size_t bytes) {
    std::array<int, 256> hist{};
    if (data == nullptr || bytes == 0) return hist;

    size_t stride = std::max<size_t>(1, bytes / 200'000);
    for (size_t i = 0; i < bytes; i += stride) {
        hist[data[i]]++;
    }
    return hist;
}

// 사용자 검사 알고리즘 자리. raw pixel pointer 접근 가능.
// 예시 구현: 히스토그램 계산만. 실제 시스템에서는:
//   · OpenCV Mat 으로 wrap 후 결함 검출, ROI 평균, 패턴 매칭, OCR, NG/OK 판정
//   · 결과는 별도 큐를 통해 PLC/MES/로그 시스템에 비동기 전송 권장
static std::array<int, 256> InspectFrame(const ConvertedBuffer& conv) {
    const uint8_t* p = static_cast<const uint8_t*>(conv.getPixels());
    size_t bytes = conv.getBufferSize();
    return ComputeHistogram(p, bytes);
}

// =============================================================================
//  ② 검사 스레드 루프
// =============================================================================
// 큐에서 ConvertedBuffer 를 가져와 검사(히스토그램) + 다운스케일 → 디스플레이 슬롯.
// 디스플레이 슬롯은 단일: 옛 결과는 덮어쓰여진다 (메인이 못 따라오면 드롭).
static void InspectionLoop(
    PipelineGrabber&             grabber,
    std::unique_ptr<DisplayItem>& displaySlot,
    std::mutex&                  displayMutex)
{
    long frameId = 0;
    while (true) {
        // 큐에서 하나 꺼내기 (없으면 wait, 종료 신호 오면 break)
        std::unique_lock<std::mutex> lock(grabber.inspectionMutex);
        grabber.inspectionCv.wait(lock, [&]{
            return !grabber.inspectionQueue.empty() || !grabber.running;
        });
        if (!grabber.running && grabber.inspectionQueue.empty()) break;

        ConvertedBuffer conv = std::move(grabber.inspectionQueue.front());
        grabber.inspectionQueue.pop();
        lock.unlock();

        ++frameId;
        auto t0 = std::chrono::steady_clock::now();

        // 검사 — 히스토그램 계산
        std::array<int, 256> hist = InspectFrame(conv);

        // 다운스케일 — 디스플레이용. 이후 conv 는 폐기되므로 .clone() 으로 독립 메모리.
        int w = static_cast<int>(conv.getWidth());
        int h = static_cast<int>(conv.getHeight());
        auto [dw, dh] = ComputeDisplaySize(w, h);
        cv::Mat src(h, w, CV_8UC3, conv.getPixels());
        cv::Mat display;
        if (dw == w && dh == h) display = src.clone();
        else cv::resize(src, display, cv::Size(dw, dh), 0, 0, cv::INTER_AREA);

        auto t1 = std::chrono::steady_clock::now();
        int64_t latencyUs = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();

        // 디스플레이 슬롯에 publish (단일 슬롯 — 이전 항목 자동 폐기)
        auto item = std::make_unique<DisplayItem>(
            DisplayItem{ std::move(display), hist, w, h, frameId, latencyUs });
        {
            std::lock_guard<std::mutex> lock(displayMutex);
            displaySlot = std::move(item);
        }
    }
}

// =============================================================================
//  히스토그램 캔버스 그리기 (검사 결과 시각화)
// =============================================================================
static cv::Mat ComposeCanvas(const DisplayItem& item) {
    const cv::Mat& img = item.image;
    int W = std::max(img.cols, 256);
    int H = img.rows + HIST_HEIGHT + 30;          // 이미지 + 히스토그램 + 상태바

    cv::Mat canvas(H, W, CV_8UC3, cv::Scalar(20, 20, 20));

    // 영상 (중앙 배치)
    int imgX = (W - img.cols) / 2;
    img.copyTo(canvas(cv::Rect(imgX, 0, img.cols, img.rows)));

    // 구분선
    cv::line(canvas, cv::Point(0, img.rows + 1),
                     cv::Point(W, img.rows + 1),
                     cv::Scalar(40, 90, 40), 1);

    // 히스토그램 (라임그린 막대)
    int histY0 = img.rows + 5;
    int histH  = HIST_HEIGHT;
    int maxV = *std::max_element(item.histogram.begin(), item.histogram.end());
    if (maxV > 0) {
        for (int i = 0; i < 256; i++) {
            int x  = i * W / 256;
            int x2 = (i + 1) * W / 256;
            int barH = static_cast<int>(static_cast<long long>(item.histogram[i]) * (histH - 4) / maxV);
            cv::rectangle(canvas,
                cv::Point(x,     histY0 + histH - barH),
                cv::Point(x2-1,  histY0 + histH - 1),
                cv::Scalar(60, 220, 60),
                cv::FILLED);
        }
    }

    // 상태바: src 해상도 / frame / 검사 latency
    char status[200];
    std::snprintf(status, sizeof(status),
        "src %dx%d  |  frame %ld  |  inspect %.2f ms",
        item.srcW, item.srcH, item.frameId, item.inspectionUs / 1000.0);
    cv::putText(canvas, status,
        cv::Point(10, H - 8),
        cv::FONT_HERSHEY_SIMPLEX, 0.5,
        cv::Scalar(220, 220, 220), 1, cv::LINE_AA);

    return canvas;
}

// =============================================================================
//  OpenGenTL : Coaxlink → PlayLink 폴백
// =============================================================================
static std::unique_ptr<EGenTL> OpenGenTL(std::string& producer) {
    try {
        auto g = std::make_unique<EGenTL>(Coaxlink());
        EGrabberDiscovery d(*g);
        d.discover(false);
        if (d.egrabberCount() > 0) { producer = "Coaxlink"; return g; }
    } catch (...) {}
    producer = "PlayLink";
    return std::make_unique<EGenTL>(Playlink());
}

// =============================================================================
//  main : 그래버/검사 스레드/메인 디스플레이 루프 운영
// =============================================================================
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
            return 1;
        }

        // 그래버 (검사 큐 + 콜백 포함)
        PipelineGrabber grabber(discovery.egrabbers(0));

        try { grabber.runScript("config-rg.js"); }
        catch (...) { /* 없으면 무시 */ }

        grabber.reallocBuffers(BUFFER_COUNT);

        // 디스플레이 슬롯 (검사 스레드 → 메인 스레드)
        std::unique_ptr<DisplayItem> displaySlot;
        std::mutex                   displayMutex;

        // 검사 스레드 시작 (그랩 시작 전에 준비)
        std::thread inspectionThread(InspectionLoop,
            std::ref(grabber), std::ref(displaySlot), std::ref(displayMutex));

        grabber.start();   // 무한 그랩

        std::cout << "\nInspection pipeline started.\n";
        std::cout << "  >>> Click on the OpenCV window first for keyboard input <<<\n";
        std::cout << "  [ESC] or [q] : quit\n\n";
        std::cout << "  Buffers: "       << BUFFER_COUNT
                  << "  Queue capacity: " << INSPECTION_QUEUE_CAPACITY << "\n\n";

        // OpenCV 창 + 포커스 강제
        cv::namedWindow(WINDOW_NAME, cv::WINDOW_NORMAL);
        cv::resizeWindow(WINDOW_NAME, 1280, 600);
        cv::imshow(WINDOW_NAME, cv::Mat::zeros(200, 400, CV_8UC3));
        cv::waitKey(1);
        if (HWND hwnd = FindWindowA(nullptr, WINDOW_NAME.c_str())) {
            SetForegroundWindow(hwnd);
            SetActiveWindow(hwnd);
        }

        // 메인 디스플레이 루프 (30Hz)
        bool running = true;
        auto t0 = std::chrono::steady_clock::now();
        auto tStatLast = t0;
        long lastTotalFrames = 0;

        while (running) {
            // 디스플레이 슬롯 consume (단일 슬롯)
            std::unique_ptr<DisplayItem> item;
            {
                std::lock_guard<std::mutex> lock(displayMutex);
                item = std::move(displaySlot);
            }

            if (item) {
                cv::Mat canvas = ComposeCanvas(*item);
                cv::imshow(WINDOW_NAME, canvas);
            }

            int key = cv::waitKey(33);   // ~30Hz
            if (key == 27 || key == 'q' || key == 'Q') running = false;
            if (cv::getWindowProperty(WINDOW_NAME, cv::WND_PROP_VISIBLE) < 1) running = false;

            // 콘솔 stats 1초마다
            auto now = std::chrono::steady_clock::now();
            auto sinceStat = std::chrono::duration<double>(now - tStatLast).count();
            if (sinceStat >= 1.0) {
                long total = grabber.totalFrames.load();
                long dropped = grabber.droppedFrames.load();
                long delta = total - lastTotalFrames;
                int qDepth;
                {
                    std::lock_guard<std::mutex> lock(grabber.inspectionMutex);
                    qDepth = static_cast<int>(grabber.inspectionQueue.size());
                }
                std::cout << "  frames=" << total
                          << "  fps~" << static_cast<int>(delta / sinceStat)
                          << "  Q=" << qDepth << "/" << INSPECTION_QUEUE_CAPACITY
                          << "  Drop=" << dropped << "\n";
                lastTotalFrames = total;
                tStatLast = now;
            }
        }

        // 종료 시퀀스 — C# 07 과 동일한 순서
        std::cout << "\nStopping...\n";

        // 1) 그랩 정지 — 새 콜백 차단
        grabber.stop();

        // 2) 검사 스레드 종료 신호 + 깨우기
        grabber.running = false;
        grabber.inspectionCv.notify_all();

        // 3) 검사 스레드 완료 대기
        if (inspectionThread.joinable()) inspectionThread.join();

        // 4) OpenCV 창 정리
        cv::destroyAllWindows();

        // 최종 stats
        auto totalSec = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - t0).count();
        std::cout << "\n--- Results ---\n";
        std::cout << "  total frames : " << grabber.totalFrames.load() << "\n";
        std::cout << "  dropped      : " << grabber.droppedFrames.load() << "\n";
        std::cout << "  duration     : " << totalSec << " sec\n";
        std::cout << "  avg fps      : "
                  << (totalSec > 0 ? grabber.totalFrames.load() / totalSec : 0.0) << "\n";
    }
    catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        exitCode = 1;
    }
    return exitCode;
}
