// =============================================================================
//  예제 05 : Camera Parameters  -  카메라 / 보드 파라미터 읽기 · 쓰기
// =============================================================================
//
//  [목적]
//    - eGrabber SDK에서 파라미터를 읽고 쓰는 방법(get/set/execute)을 보여준다.
//    - 어떤 모듈 태그를 써야 하는지, 설정 순서상 주의점은 무엇인지 설명한다.
//
//  [모듈 태그 5종]
//    eGrabber의 파라미터는 5개의 모듈 계층으로 분리되어 있다.
//    모든 get/set/execute 호출 시 어느 모듈의 파라미터인지 명시해야 한다.
//
//    SystemModule
//      - GenTL Producer 전체 수준 (SDK 버전, 시스템 정보)
//      - 거의 읽기 전용. 일반 응용에서 직접 쓸 일이 드물다.
//
//    InterfaceModule
//      - Coaxlink 보드 1장 수준 (보드 ID, 펌웨어 버전, PCIe 상태, 디지털 I/O)
//      - 예: InterfaceID, FirmwareVersion, GPIOMode
//
//    DeviceModule  (= GenTL의 "Local Device")
//      - 보드의 카메라 연결 채널 수준 (카메라 제어를 위한 보드 측 설정)
//      - 예: OperatingMode (Standard / DualTap 등), TriggerMode, StrobeDuration
//      - 카메라가 아닌 "보드가 카메라에 무엇을 보낼지" 설정하는 레이어.
//
//    StreamModule
//      - DMA 데이터 스트림 수준 (버퍼 크기, 라인 피치, ROI 클리핑)
//      - 대부분의 경우 SDK가 자동 설정하므로 직접 건드릴 일이 적다.
//
//    RemoteModule  (*) 가장 자주 사용
//      - 카메라 본체(GenICam) 파라미터
//      - 예: Width, Height, OffsetX, OffsetY, PixelFormat,
//             ExposureTime, Gain, TriggerMode, AcquisitionFrameRate
//      - 카메라 제조사마다 노드 이름이 다를 수 있다.
//        예) ExposureTime (SFNC 표준) vs ExposureTimeRaw (구형 카메라)
//            Gain vs GainRaw / GainAbs
//        -> dumpNode()처럼 여러 이름을 시도하거나 카메라 메뉴얼을 확인한다.
//
//  [파라미터 API 요약]
//    읽기:
//      getString<M>(name)       -> std::string 반환 (Enumeration 포함)
//      getInteger<M>(name)      -> int64_t 반환
//      getFloat<M>(name)        -> double 반환
//    쓰기:
//      setString<M>(name, val)  -> 열거형 파라미터 (PixelFormat, TriggerMode 등)
//      setInteger<M>(name, val) -> 정수형 파라미터 (Width, Height, Offset 등)
//      setFloat<M>(name, val)   -> 실수형 파라미터 (ExposureTime, Gain 등)
//    실행:
//      execute<M>("CmdName")    -> 커맨드 노드 실행 (예: AcquisitionStart, UserSetSave)
//
//  [파라미터 변경 시 주의사항]
//    1) 그랩 중에는 일부 노드가 잠긴다(Access Mode = RO).
//       Width, Height, PixelFormat 변경은 stop() 이후에 한다.
//
//    2) ROI 변경 순서:
//       반드시 Offset을 0으로 먼저 줄인 뒤 Width/Height를 변경한다.
//       예) OffsetX=100, Width=640인 상태에서 Width=320으로 줄이려면:
//           (1) OffsetX = 0   <- 먼저 Offset 초기화
//           (2) Width   = 320 <- 그 다음 Width 변경
//           순서가 반대면 "OffsetX + Width > 최대값" 제약 위반으로 예외 발생.
//
//    3) PixelFormat이나 해상도(Width/Height) 변경 후에는
//       reallocBuffers()를 다시 호출해야 버퍼 크기가 재계산된다.
//       재호출 없이 그랩하면 크기 불일치로 오류가 발생할 수 있다.
//
//    4) PlayLink 가상 카메라는 파라미터 변경을 지원하지 않는다.
//       set* 호출은 실패(FAIL)로 표시되지만 코드 자체는 정상이다.
//       실 카메라를 연결하면 동일 코드로 파라미터 변경이 동작한다.
// =============================================================================

#include <EGrabber.h>
#include <iostream>
#include <iomanip>
#include <string>
#include <memory>

using namespace Euresys;

// =============================================================================
//  파라미터 설정 헬퍼 함수들
//    카메라마다 지원하지 않는 노드가 있을 수 있으므로 모두 try/catch로 감싼다.
//    성공/실패 여부를 출력해 어떤 파라미터가 적용됐는지 즉시 확인할 수 있다.
//
//    템플릿 인자:
//      M : 모듈 태그 (RemoteModule, DeviceModule, InterfaceModule 등)
//      G : EGrabber 타입 (CallbackOnDemand / CallbackSingleThread 등, 어느 것이든 동작)
// =============================================================================

template <class M, class G>
static void trySetInteger(G& g, const std::string& name, int64_t v)
{
    try {
        g.template setInteger<M>(name, v);
        std::cout << "  setInteger " << name << " = " << v << "  OK\n";
    } catch (const std::exception& e) {
        // 실패 원인: 노드 없음(NI), 읽기 전용(RO), 값 범위 초과(OutOfRange),
        //            그랩 중 잠김(NotAvailable) 등
        std::cout << "  setInteger " << name << " = " << v
                  << "  FAIL (" << e.what() << ")\n";
    }
}

template <class M, class G>
static void trySetFloat(G& g, const std::string& name, double v)
{
    try {
        g.template setFloat<M>(name, v);
        std::cout << "  setFloat   " << name << " = " << v << "  OK\n";
    } catch (const std::exception& e) {
        std::cout << "  setFloat   " << name << " = " << v
                  << "  FAIL (" << e.what() << ")\n";
    }
}

template <class M, class G>
static void trySetString(G& g, const std::string& name, const std::string& v)
{
    try {
        g.template setString<M>(name, v);
        std::cout << "  setString  " << name << " = \"" << v << "\"  OK\n";
    } catch (const std::exception& e) {
        std::cout << "  setString  " << name << " = \"" << v
                  << "\"  FAIL (" << e.what() << ")\n";
    }
}

// -----------------------------------------------------------------------------
//  dumpNode()
//    지정한 노드의 값을 안전하게 읽어 출력한다.
//    노드 타입(String/Integer/Float)을 모를 때 순서대로 시도하는 범용 헬퍼.
//    모두 실패하면 "(n/a)"를 출력한다.
// -----------------------------------------------------------------------------
template <class M, class G>
static void dumpNode(G& g, const char* tag, const std::string& name)
{
    auto label = std::string("[") + tag + "] " + name;
    // String -> Integer -> Float 순서로 시도. 첫 번째 성공 시 바로 반환.
    try { std::cout << "  " << std::setw(26) << std::left << label
                    << " = " << g.template getString<M>(name) << "\n"; return; }
    catch (...) {}
    try { std::cout << "  " << std::setw(26) << std::left << label
                    << " = " << g.template getInteger<M>(name) << "\n"; return; }
    catch (...) {}
    try { std::cout << "  " << std::setw(26) << std::left << label
                    << " = " << g.template getFloat<M>(name) << "\n"; return; }
    catch (...) {}
    std::cout << "  " << std::setw(26) << std::left << label << " = (n/a)\n";
}

// -----------------------------------------------------------------------------
//  dumpCurrent()
//    주요 파라미터를 한 번에 출력한다.
//    설정 변경 전후로 호출해 실제로 값이 바뀌었는지 확인하는 용도.
// -----------------------------------------------------------------------------
template <class G>
static void dumpCurrent(G& grabber)
{
    std::cout << "\n--- 현재 설정 ---\n";

    // RemoteModule: 카메라 본체 파라미터
    dumpNode<RemoteModule>   (grabber, "Cam ", "DeviceVendorName");    // 제조사
    dumpNode<RemoteModule>   (grabber, "Cam ", "DeviceModelName");     // 모델명
    dumpNode<RemoteModule>   (grabber, "Cam ", "Width");               // 현재 출력 너비 (px)
    dumpNode<RemoteModule>   (grabber, "Cam ", "Height");              // 현재 출력 높이 (px)
    dumpNode<RemoteModule>   (grabber, "Cam ", "OffsetX");             // ROI X 오프셋
    dumpNode<RemoteModule>   (grabber, "Cam ", "OffsetY");             // ROI Y 오프셋
    dumpNode<RemoteModule>   (grabber, "Cam ", "PixelFormat");         // 픽셀 포맷 (Mono8, BayerRG8 등)
    dumpNode<RemoteModule>   (grabber, "Cam ", "AcquisitionFrameRate");// 프레임레이트 (fps)
    dumpNode<RemoteModule>   (grabber, "Cam ", "ExposureTime");        // 노출 시간 (us)
    dumpNode<RemoteModule>   (grabber, "Cam ", "Gain");                // 디지털 게인
    dumpNode<RemoteModule>   (grabber, "Cam ", "TriggerMode");         // 트리거 모드 (On/Off)

    // DeviceModule: 보드 채널 수준 파라미터
    dumpNode<DeviceModule>   (grabber, "Dev ", "OperatingMode");       // 보드 동작 모드

    // InterfaceModule: 보드 수준 파라미터
    dumpNode<InterfaceModule>(grabber, "Brd ", "InterfaceID");         // 보드 식별자
}

// -----------------------------------------------------------------------------
//  applySettings()
//    실제 파라미터 변경을 수행한다.
//    각 set* 함수는 실패해도 예외를 전파하지 않으므로 그랩은 계속된다.
// -----------------------------------------------------------------------------
template <class G>
static void applySettings(G& grabber)
{
    std::cout << "\n--- 설정 변경 ---\n";

    // 1) 픽셀 포맷 변경
    //    Mono8   : 8비트 그레이스케일 (1바이트/픽셀). 가장 일반적.
    //    BayerRG8: 8비트 Bayer 배열 컬러. OpenCV나 FormatConverter로 디베이어링 필요.
    //    BGR8    : 24비트 컬러. 카메라 내부 ISP가 디베이어링을 지원할 때 사용.
    //    (*) 픽셀포맷 변경 후 reallocBuffers()를 반드시 다시 호출해야 한다.
    trySetString<RemoteModule>(grabber, "PixelFormat", "Mono8");

    // 2) ROI(Region of Interest) 변경
    //    (*) 반드시 Offset을 0으로 줄인 뒤 Width/Height를 변경한다.
    //    예: 현재 Width=1920, OffsetX=640 인 상태에서 Width=640으로 줄이려면:
    //      Step 1) OffsetX = 0    (먼저 오프셋 초기화)
    //      Step 2) Width   = 640  (그 다음 크기 변경)
    //    반대 순서(Width 먼저 줄이면)는 "OffsetX(640) + Width(640) > 1920"로 에러.
    trySetInteger<RemoteModule>(grabber, "OffsetX", 0);
    trySetInteger<RemoteModule>(grabber, "OffsetY", 0);
    trySetInteger<RemoteModule>(grabber, "Width",   640);
    trySetInteger<RemoteModule>(grabber, "Height",  480);

    // 3) 노출 시간 (ExposureTime)
    //    단위: 마이크로초 (us). 5000us = 5ms.
    //    값이 너무 작으면 이미지가 어두워지고, 너무 크면 모션 블러 발생.
    //    최솟값/최댓값은 카메라 스펙에 따라 다르며 범위를 벗어나면 예외 발생.
    trySetFloat<RemoteModule>(grabber, "ExposureTime", 5000.0);

    // 4) 게인 (Gain)
    //    단위: dB 또는 순수 배율 (카메라마다 다름).
    //    값이 높을수록 밝지만 노이즈 증가. 일반적으로 0.0(최솟값)부터 시작.
    trySetFloat<RemoteModule>(grabber, "Gain", 1.0);

    // 5) 트리거 모드
    //    "Off" : Free-run 모드. 카메라가 자체적으로 AcquisitionFrameRate에 따라 촬영.
    //    "On"  : 외부 또는 소프트웨어 트리거 대기 모드.
    //    (*) 트리거가 "On" 상태에서는 트리거 신호 없이 그랩하면 타임아웃 발생.
    trySetString<RemoteModule>(grabber, "TriggerMode", "Off");
}

// -----------------------------------------------------------------------------
//  shortGrab()
//    변경된 설정으로 n장 그랩해 결과를 확인한다.
//    (*) 픽셀포맷/해상도를 변경한 경우 반드시 reallocBuffers()를 다시 호출한다.
// -----------------------------------------------------------------------------
template <class G>
static void shortGrab(G& grabber, size_t n)
{
    // 설정 변경 후 버퍼를 재할당해야 새 크기에 맞는 DMA 버퍼가 준비된다.
    grabber.reallocBuffers(4);
    grabber.start(n);   // n장만 받고 자동 정지

    std::cout << "\n--- 변경된 설정으로 " << n << "장 그랩 ---\n";
    for (size_t i = 0; i < n; ++i) {
        ScopedBuffer buf(grabber);
        uint64_t fid  = buf.getInfo<uint64_t>(gc::BUFFER_INFO_FRAMEID);
        uint64_t size = buf.getInfo<uint64_t>(gc::BUFFER_INFO_SIZE);
        // size가 예상과 다르면 PixelFormat이 실제로 바뀌지 않았거나
        // reallocBuffers()가 호출되지 않은 것이다.
        std::cout << "  frame " << (i+1) << "  FID=" << fid
                  << "  size=" << size << " B\n";
    }
}

// -----------------------------------------------------------------------------
//  makeGenTL() - Coaxlink -> PlayLink 폴백
// -----------------------------------------------------------------------------
static std::unique_ptr<EGenTL> makeGenTL(std::string& usedProducer)
{
    try {
        auto g = std::unique_ptr<EGenTL>(new EGenTL(Coaxlink()));
        EGrabberDiscovery d(*g);
        d.discover();
        if (d.egrabberCount() > 0) {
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
        std::string producer;
        auto gentl = makeGenTL(producer);
        std::cout << "Producer : " << producer << "\n";

        EGrabberDiscovery discovery(*gentl);
        discovery.discover();
        if (discovery.egrabberCount() == 0) {
            std::cerr << "사용 가능한 grabber 없음.\n";
            return 1;
        }

        // CallbackOnDemand: 파라미터 읽기/쓰기 전용 목적이면 이 모드가 적합.
        // 콜백 스레드가 없으므로 단순하다.
        EGrabber<CallbackOnDemand> grabber(discovery.egrabbers(0));

        // 1) 변경 전 현재 설정 출력
        dumpCurrent(grabber);

        // 2) 파라미터 변경 시도
        //    (*) PlayLink 환경에서는 모두 FAIL이 출력된다. 정상 동작임.
        //    실 카메라를 연결하면 OK가 출력된다.
        applySettings(grabber);

        // 3) 변경 후 현재 설정 재출력 (변경이 실제로 적용됐는지 확인)
        dumpCurrent(grabber);

        // 4) 변경된 설정으로 짧은 그랩 테스트
        shortGrab(grabber, 5);
    }
    catch (const std::exception& e) {
        std::cerr << "오류: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
