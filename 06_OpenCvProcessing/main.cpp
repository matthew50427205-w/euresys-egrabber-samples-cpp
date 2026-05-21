// =============================================================================
//  예제 06 : OpenCV Live Display  (C++ version)
// =============================================================================
//  목적
//    eGrabber 로 프레임을 받아 OpenCV 로 BGR 변환 + 다운스케일 후
//    cv::imshow 로 실시간 영상을 띄운다.
//
//    WinForms 같은 무거운 GUI 프레임워크 없이도 OpenCV 한 줄(imshow)로
//    크로스플랫폼 영상 표시가 가능. 검사 시스템에서 디버그 / 시연 / 운영
//    모니터링 용도로 가장 간단한 디스플레이 방식.
//
//  키 조작
//    ESC / q  : 종료
//    s        : 현재 프레임 PNG 로 저장 (snapshot_NNN.png)
//
//  처리 흐름
//    1. EGenTL(Coaxlink) → grabber 없으면 EGenTL(Playlink) 폴백
//    2. RunScript (선택)
//    3. reallocBuffers(N) + start() — 무한 그랩
//    4. cv::namedWindow 생성 (사용자 리사이즈 가능)
//    5. while 루프:
//         ScopedBuffer 로 1프레임 pop (짧은 타임아웃)
//         buf.convert("BGR8") → ConvertedBuffer
//         cv::Mat 으로 wrap → 다운스케일 → cv::imshow
//         cv::waitKey(1) 으로 키 입력 1ms 폴링 (창 이벤트 처리)
//         주기적 fps 콘솔 출력
//    6. ESC/q 누르면 종료 → stop()
//
//  디스플레이 노하우 (C# HighSpeedDisplay_Guide 의 일부 적용)
//    - 통계는 원본 해상도 기준, 표시는 다운스케일 (MAX_DISPLAY_DIM)
//    - 타임아웃 중에도 cv::waitKey 는 항상 호출 → 창이 얼지 않음
//    - cv::resize 는 INTER_AREA (축소에 최적)
//
//  의존성
//    - Euresys eGrabber SDK
//    - OpenCV 4 (vcpkg)
// =============================================================================

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <memory>
#include <string>
#include <utility>

#include <EGrabber.h>
#include <EGrabberDiscovery.h>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/highgui.hpp>

// Windows API : OpenCV 창에 키보드 포커스 강제 부여용 (waitKey 가 키를 받으려면
// 해당 창에 포커스가 있어야 한다. 콘솔에서 실행 시 콘솔이 포커스를 가지므로
// 명시적으로 OpenCV 창을 foreground 로 올린다.)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

using namespace Euresys;

constexpr int  BUFFER_COUNT      = 4;
constexpr int  MAX_DISPLAY_DIM   = 960;
constexpr int  PRINT_EVERY_N     = 30;
const std::string WINDOW_NAME    = "B2S - eGrabber Live";

// ── 다운스케일 크기 계산 (짝수 정렬, 최대 변 제한) ─────────────────────
static std::pair<int,int> ComputeDisplaySize(int w, int h) {
    int m = std::max(w, h);
    if (m <= MAX_DISPLAY_DIM) return { w, h };
    int dw = static_cast<int>(static_cast<long long>(w) * MAX_DISPLAY_DIM / m) & ~1;
    int dh = static_cast<int>(static_cast<long long>(h) * MAX_DISPLAY_DIM / m) & ~1;
    return { std::max(dw, 2), std::max(dh, 2) };
}

// ── OpenGenTL : Coaxlink → PlayLink 폴백 ──────────────────────────────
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

        EGrabber<> grabber(discovery.egrabbers(0));

        try {
            grabber.runScript("config-rg.js");
            std::cout << "runScript OK : config-rg.js\n";
        }
        catch (const std::exception&) {
            std::cout << "runScript skipped (config-rg.js not found, OK)\n";
        }

        grabber.reallocBuffers(BUFFER_COUNT);
        grabber.start();   // 무한 그랩

        std::cout << "\nLive display started.\n";
        std::cout << "  >>> Click on the OpenCV window first, then use these keys <<<\n";
        std::cout << "  [ESC] or [q] : quit\n";
        std::cout << "  [s]          : save snapshot\n";
        std::cout << "  Or close the OpenCV window with the X button.\n\n";

        // 창 생성 (사용자 리사이즈 가능)
        cv::namedWindow(WINDOW_NAME, cv::WINDOW_NORMAL);
        cv::resizeWindow(WINDOW_NAME, 1280, 480);

        // 키보드 포커스를 OpenCV 창에 강제 부여 (Windows API)
        // 첫 imshow 한 번 호출해서 창을 표시한 다음 SetForegroundWindow.
        cv::imshow(WINDOW_NAME, cv::Mat::zeros(100, 100, CV_8UC3));
        cv::waitKey(1);
        if (HWND hwnd = FindWindowA(nullptr, WINDOW_NAME.c_str())) {
            SetForegroundWindow(hwnd);
            SetActiveWindow(hwnd);
        }

        cv::Mat displayMat;            // 직전 프레임 보존 (타임아웃 시에도 창 갱신용)
        bool running = true;
        int  frameCount   = 0;
        int  snapshotIdx  = 0;
        int  srcW = 0, srcH = 0;
        auto t0    = std::chrono::steady_clock::now();
        auto tLast = t0;

        while (running) {
            try {
                // 짧은 타임아웃 — 창 이벤트 처리(waitKey) 가 빨리 돌도록
                ScopedBuffer buf(grabber, 100);

                // SDK 내부에서 BGR8 변환 (ConvertedBuffer 가 자체 메모리 보유)
                ConvertedBuffer conv = buf.convert("BGR8");
                int  w   = static_cast<int>(conv.getWidth());
                int  h   = static_cast<int>(conv.getHeight());
                void* p  = conv.getPixels();
                srcW = w; srcH = h;

                // cv::Mat 으로 wrap (메모리 복사 없음 — conv 가 유효한 동안 안전)
                cv::Mat src(h, w, CV_8UC3, p);

                // 다운스케일
                auto [dw, dh] = ComputeDisplaySize(w, h);
                if (dw == w && dh == h)
                    src.copyTo(displayMat);   // 원본 그대로 복사 (이후 conv 소멸 대비)
                else
                    cv::resize(src, displayMat, cv::Size(dw, dh), 0, 0, cv::INTER_AREA);

                ++frameCount;

                // 주기적 fps 출력 (콘솔)
                if (frameCount % PRINT_EVERY_N == 0) {
                    auto now = std::chrono::steady_clock::now();
                    double sec = std::chrono::duration<double>(now - t0).count();
                    double fps = frameCount / sec;
                    std::cout << "  frames=" << frameCount
                              << "  elapsed=" << static_cast<int>(sec) << "s"
                              << "  src=" << srcW << "x" << srcH
                              << "  fps=" << fps << "\n";
                    tLast = now;
                }
            }
            catch (const gentl_error&) {
                // 타임아웃 — 그냥 통과해서 waitKey 만 처리 (창 응답성 유지)
            }

            // 창 갱신 + 키 입력 처리
            if (!displayMat.empty()) {
                cv::imshow(WINDOW_NAME, displayMat);
            }

            int key = cv::waitKey(1);
            if (key == 27 /*ESC*/ || key == 'q' || key == 'Q') {
                running = false;
            }
            else if (key == 's' || key == 'S') {
                if (!displayMat.empty()) {
                    char filename[64];
                    std::snprintf(filename, sizeof(filename),
                                  "snapshot_%03d.png", ++snapshotIdx);
                    cv::imwrite(filename, displayMat);
                    std::cout << "  saved " << filename << "\n";
                }
            }

            // cv::getWindowProperty: 사용자가 창의 X 버튼을 눌렀을 때 감지
            if (cv::getWindowProperty(WINDOW_NAME, cv::WND_PROP_VISIBLE) < 1) {
                running = false;
            }
        }

        cv::destroyAllWindows();
        grabber.stop();

        auto totalSec = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - t0).count();
        double avgFps = totalSec > 0 ? frameCount / totalSec : 0.0;

        std::cout << "\n--- Stopped ---\n";
        std::cout << "  total frames : " << frameCount << "\n";
        std::cout << "  duration     : " << totalSec << " sec\n";
        std::cout << "  avg fps      : " << avgFps << "\n";
        std::cout << "  snapshots    : " << snapshotIdx << " saved\n";
    }
    catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        exitCode = 1;
    }
    return exitCode;
}
