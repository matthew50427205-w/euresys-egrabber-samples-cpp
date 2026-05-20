// =============================================================================
//  예제 05 : Camera Parameters  (C++ version)
// =============================================================================
//  목적
//    Remote(카메라) / Interface / Device 모듈의 파라미터 읽기·쓰기 방법을 익힌다.
//    노출/게인/픽셀포맷/ROI/트리거 모드를 변경한 뒤 짧게 그랩해 효과를 확인한다.
//
//  C++ SDK Get/Set 패턴
//    grabber.getString<RemoteModule>("PixelFormat")           // string/enum 노드
//    grabber.setInteger<RemoteModule>("Width", 640)            // integer 노드
//    grabber.setFloat<RemoteModule>("ExposureTime", 5000.0)    // float 노드
//    grabber.setString<RemoteModule>("TriggerMode", "Off")     // enum 노드
//
//  Helper 패턴
//    try/catch + 결과 출력 을 trySet 헬퍼 함수로 추출하여 중복 제거.
//    각 set 시도가 실패해도 다음 노드로 진행 (예외 흡수).
// =============================================================================

#include <iostream>
#include <memory>
#include <string>

#include <EGrabber.h>
#include <EGrabberDiscovery.h>

using namespace Euresys;

constexpr int SHORT_GRAB_FRAMES = 5;

// ── TrySet 헬퍼: 예외 흡수 + 결과 콘솔 출력 ─────────────────────────────────
static void TrySetString(EGrabber<>& g, const std::string& name, const std::string& v) {
    try { g.setString<RemoteModule>(name, v);
          std::cout << "  setString  " << name << " = \"" << v << "\"  OK\n"; }
    catch (const std::exception& e) {
          std::cout << "  setString  " << name << " = \"" << v << "\"  FAIL ("
                    << e.what() << ")\n"; }
}

static void TrySetInteger(EGrabber<>& g, const std::string& name, int64_t v) {
    try { g.setInteger<RemoteModule>(name, v);
          std::cout << "  setInteger " << name << " = " << v << "  OK\n"; }
    catch (const std::exception& e) {
          std::cout << "  setInteger " << name << " = " << v << "  FAIL ("
                    << e.what() << ")\n"; }
}

static void TrySetFloat(EGrabber<>& g, const std::string& name, double v) {
    try { g.setFloat<RemoteModule>(name, v);
          std::cout << "  setFloat   " << name << " = " << v << "  OK\n"; }
    catch (const std::exception& e) {
          std::cout << "  setFloat   " << name << " = " << v << "  FAIL ("
                    << e.what() << ")\n"; }
}

// ── Dump: RemoteModule 노드를 string → int → double 순으로 읽기 시도 ──────
static void Dump(EGrabber<>& g, const std::string& name) {
    auto pad = name + std::string(22 - (std::min<size_t>(name.size(), 22)), ' ');
    try { std::cout << "  " << pad << " = " << g.getString<RemoteModule>(name) << "\n"; return; } catch (...) {}
    try { std::cout << "  " << pad << " = " << g.getInteger<RemoteModule>(name) << "\n"; return; } catch (...) {}
    try { std::cout << "  " << pad << " = " << g.getFloat<RemoteModule>(name) << "\n"; return; } catch (...) {}
    std::cout << "  " << pad << " = (n/a)\n";
}

static void DumpCurrent(EGrabber<>& g) {
    std::cout << "\n--- Current camera settings ---\n";
    Dump(g, "DeviceVendorName");
    Dump(g, "DeviceModelName");
    Dump(g, "Width");
    Dump(g, "Height");
    Dump(g, "OffsetX");
    Dump(g, "OffsetY");
    Dump(g, "PixelFormat");
    Dump(g, "AcquisitionFrameRate");
    Dump(g, "ExposureTime");
    Dump(g, "Gain");
    Dump(g, "TriggerMode");
}

// ── ApplySettings: 픽셀포맷 / 노출 / 트리거 등 설정 변경 ──────────────────
static void ApplySettings(EGrabber<>& g) {
    std::cout << "\n--- Applying camera settings ---\n";

    TrySetString (g, "PixelFormat", "Mono8");
    TrySetInteger(g, "OffsetX", 0);
    TrySetInteger(g, "OffsetY", 0);

    // Width/Height: 기존 값을 읽어 그대로 다시 set (값 변경 없음).
    // 라인스캔/고정 ROI 카메라에서 임의 해상도 거부 회피.
    try {
        int64_t curWidth  = g.getInteger<RemoteModule>("Width");
        int64_t curHeight = g.getInteger<RemoteModule>("Height");
        TrySetInteger(g, "Width",  curWidth);
        TrySetInteger(g, "Height", curHeight);
    }
    catch (const std::exception& e) {
        std::cout << "  Width/Height read failed: " << e.what() << "\n";
    }

    TrySetFloat (g, "ExposureTime", 5000.0);
    TrySetFloat (g, "Gain",         1.0);
    TrySetString(g, "TriggerMode",  "Off");
}

// ── ShortGrab: 변경된 설정으로 n 장 동기 그랩 ──────────────────────────────
static void ShortGrab(EGrabber<>& g, int n) {
    g.reallocBuffers(4);
    g.start(n, true);

    std::cout << "\n--- Short grab of " << n << " frames with new settings ---\n";
    for (int i = 0; i < n; ++i) {
        try {
            ScopedBuffer buf(g, 1000);
            uint64_t fid  = buf.getInfo<uint64_t>(gc::BUFFER_INFO_FRAMEID);
            size_t   size = buf.getInfo<size_t>(gc::BUFFER_INFO_SIZE);
            std::cout << "  frame " << (i + 1) << "  FID=" << fid << "  size=" << size << " B\n";
        }
        catch (const std::exception& e) {
            std::cout << "  frame " << (i + 1) << " timeout: " << e.what() << "\n";
        }
    }
}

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

        DumpCurrent(grabber);
        ApplySettings(grabber);
        DumpCurrent(grabber);
        ShortGrab(grabber, SHORT_GRAB_FRAMES);
    }
    catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        exitCode = 1;
    }
    WaitForExit();
    return exitCode;
}
