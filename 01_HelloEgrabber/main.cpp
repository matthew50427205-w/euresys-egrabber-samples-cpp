// =============================================================================
//  예제 01 : Hello eGrabber  -  보드 / 카메라 탐지 (+ PlayLink fallback)
// =============================================================================
//
//  [목적]
//    PC에 장착된 Coaxlink 보드와 연결된 카메라를 검색해 기본 정보를 출력한다.
//    실 보드가 없으면 PlayLink(가상 Producer)로 자동 전환해 동일한 코드로 테스트한다.
//
//  [핵심 SDK 개념]
//
//    EGenTL
//      - GenTL(Generic Transport Layer) Producer를 로드하는 진입점 객체.
//      - 생성 시 어떤 Producer를 쓸지 지정한다.
//          EGenTL gentl;              // 환경변수/시스템에서 자동 탐지
//          EGenTL gentl(Coaxlink());  // Coaxlink 보드 전용 드라이버 명시
//          EGenTL gentl(Playlink());  // PlayLink 가상 카메라 명시
//      - 이 객체가 살아있는 동안 드라이버가 메모리에 유지된다.
//        EGrabber보다 반드시 오래 살아야 하므로 unique_ptr로 수명 관리한다.
//
//    EGrabberDiscovery
//      - 연결된 보드/카메라를 스캔하는 유틸리티 클래스.
//      - discover()를 호출해야 실제 탐색이 실행된다.
//      - 두 가지 관점으로 결과를 조회할 수 있다:
//          egrabbers(i) : 보드 채널(DMA 스트림) 단위. 한 채널 = 한 EGrabber.
//          cameras(i)   : 카메라 단위. 멀티뱅크 카메라도 논리적으로 하나로 묶는다.
//      - 일반적으로 cameras(i)를 기준으로 작업하는 것이 권장된다 (예제 04 참고).
//
//    EGrabber<CallbackOnDemand>
//      - 실제 영상을 취득하는 핵심 클래스. 하나의 카메라 채널을 대표한다.
//      - 템플릿 인자로 콜백 처리 방식을 선택한다 (예제 03 참고).
//      - EGrabberDiscovery로 얻은 EGrabberInfo를 넘겨 생성한다.
//
//    모듈 태그 (파라미터 읽기/쓰기 시 사용)
//      - SystemModule    : GenTL Producer 전체 (SDK 버전 등)
//      - InterfaceModule : 보드 1장 (보드 ID, 펌웨어 버전 등)
//      - DeviceModule    : 보드의 카메라 연결 채널 (OperatingMode, Trigger 타이밍)
//      - StreamModule    : DMA 데이터 스트림 (버퍼 관련 설정)
//      - RemoteModule    : (*)카메라 본체 (해상도, 노출, 게인, 픽셀포맷 등)
//                          대부분의 카메라 파라미터는 여기서 읽고 쓴다.
//
//  [PlayLink란]
//    - Euresys가 제공하는 가상 GenTL Producer.
//    - 미리 녹화해둔 영상이나 SDK 내장 데모 영상을, 실제 카메라가 붙어 있는 것처럼
//      동일한 API로 재생해 준다.
//    - 실 하드웨어 없이 PC에서 개발/테스트할 때 매우 유용하다.
//    - SDK 설치 후 30일 무료 평가판이 자동 활성화되며, 이후에는 라이선스 필요.
//
//  [빌드 전제조건]
//    - Visual Studio 2019 이상, x64 구성
//    - eGrabber SDK 설치 (기본 경로: C:\Program Files\Euresys\eGrabber)
//    - 헤더 온리(header-only) SDK: 별도 .lib 링크 불필요
//    - Common.props에서 SDK include 경로 자동 설정됨
//
//  [실행 흐름]
//    1) Coaxlink로 EGenTL 생성 -> 탐색 -> grabber 발견 시 사용
//    2) grabber가 0개면 PlayLink로 재시도
//    3) 발견된 첫 번째 grabber의 카메라 상세 정보 출력
// =============================================================================

#include <EGrabber.h>   // EGenTL / EGrabber / EGrabberDiscovery 등 모든 핵심 클래스 포함
                        // 이 헤더 하나로 Euresys SDK 대부분의 기능을 사용할 수 있다.
#include <iostream>
#include <string>
#include <memory>       // std::unique_ptr (EGenTL 수명 관리용)

using namespace Euresys;

// -----------------------------------------------------------------------------
//  discoverWith()
//    지정한 Producer(Coaxlink 또는 PlayLink)로 시스템을 스캔하고 결과를 출력한다.
//    반환값: grabber가 1개 이상 발견되면 true, 없으면 false.
//
//    주의: EGenTL 생성 자체가 실패할 수 있다 (보드 드라이버 미설치, 라이선스 없음 등).
//    그래서 함수 전체를 try/catch로 감싼다.
// -----------------------------------------------------------------------------
template <typename ProducerT>
static bool discoverWith(const ProducerT& producer, const std::string& tag)
{
    try {
        // EGenTL 생성: 드라이버 로드 + 초기화. 실패 시 예외 발생.
        EGenTL gentl(producer);

        // EGrabberDiscovery: 연결된 보드와 카메라를 스캔하는 헬퍼.
        // discover() 호출 전까지는 아무 결과도 없다.
        EGrabberDiscovery discovery(gentl);
        discovery.discover();   // 실제 하드웨어/가상 장치 탐색 실행

        std::cout << "\n========================================\n"
                  << "  " << tag << " 로 스캔\n"
                  << "========================================\n";
        std::cout << "egrabbers : " << discovery.egrabberCount() << "\n";
        std::cout << "cameras   : " << discovery.cameraCount()   << "\n";

        // -- egrabbers 목록 출력 -----------------------------------------------
        // EGrabberInfo에는 해당 채널을 식별하는 정보가 담겨 있다.
        //   interfaceID     : 보드를 구분하는 문자열 (예: "Coaxlink Qdo PCIe #0")
        //   deviceID        : 보드 내 디바이스 번호 (예: "Device0")
        //   streamID        : DMA 스트림 번호 (예: "Stream0")
        //   deviceModelName : 연결된 카메라 모델명. isRemoteAvailable=true일 때만 유효.
        for (int i = 0; i < discovery.egrabberCount(); ++i) {
            EGrabberInfo info = discovery.egrabbers(i);
            std::cout << "  [egrabber #" << i << "] "
                      << info.interfaceID << " / "  // 보드 식별자
                      << info.deviceID    << " / "  // 채널 식별자
                      << info.streamID;             // DMA 스트림 식별자
            if (info.isRemoteAvailable) {
                // isRemoteAvailable == true : 카메라가 응답하고 있음.
                // false인 경우: 케이블 미연결, 카메라 전원 OFF 등의 상황.
                std::cout << "  (" << info.deviceModelName << ")";
            }
            std::cout << "\n";
        }

        // -- cameras 목록 출력 ------------------------------------------------
        // 카메라 단위 뷰: 멀티뱅크 카메라(복수 채널에 걸쳐 동작하는 카메라)는
        // 하나의 cameras(i)에 여러 grabbers가 묶여 있다.
        // 일반적인 단일 채널 카메라라면 grabbers.size() == 1.
        for (int i = 0; i < discovery.cameraCount(); ++i) {
            EGrabberCameraInfo info = discovery.cameras(i);
            std::cout << "  [camera #" << i << "] "
                      << info.grabbers.size() << " bank(s)\n";
            for (size_t j = 0; j < info.grabbers.size(); ++j) {
                std::cout << "      bank " << j << " : "
                          << info.grabbers[j].interfaceID << " / "
                          << info.grabbers[j].deviceID;
                if (info.grabbers[j].isRemoteAvailable) {
                    std::cout << "  (" << info.grabbers[j].deviceModelName << ")";
                }
                std::cout << "\n";
            }
        }

        return discovery.egrabberCount() > 0;
    }
    catch (const std::exception& e) {
        // 드라이버 미설치, 라이선스 만료, 하드웨어 오류 등이 여기에 걸린다.
        std::cerr << "[" << tag << "] 실패: " << e.what() << "\n";
        return false;
    }
}

// -----------------------------------------------------------------------------
//  inspectFirstGrabber()
//    발견된 첫 번째 grabber에 직접 연결해 카메라의 상세 파라미터를 읽어 출력한다.
//
//    RemoteModule을 통해 카메라 본체(GenICam) 파라미터에 접근한다.
//    PlayLink 환경에서도 동일하게 동작한다.
// -----------------------------------------------------------------------------
template <typename ProducerT>
static void inspectFirstGrabber(const ProducerT& producer)
{
    try {
        EGenTL gentl(producer);
        EGrabberDiscovery discovery(gentl);
        discovery.discover();
        if (discovery.egrabberCount() == 0) return;

        // EGrabber 생성: 첫 번째 채널(egrabbers(0))에 연결.
        // CallbackOnDemand: SDK가 자동으로 콜백을 호출하지 않는 모드.
        //   파라미터 조회나 단순 탐색 목적에는 이 모드가 가장 적합하다.
        EGrabber<CallbackOnDemand> grabber(discovery.egrabbers(0));

        std::cout << "\n--- 첫번째 grabber 상세 ---\n";

        // InterfaceModule: 보드 수준 파라미터
        std::cout << "  Interface ID  : "
                  << grabber.getString<InterfaceModule>("InterfaceID") << "\n";

        // DeviceModule: 보드-카메라 간 채널 수준 파라미터
        std::cout << "  Device ID     : "
                  << grabber.getString<DeviceModule>("DeviceID") << "\n";

        // RemoteModule: 카메라 본체 파라미터 (GenICam 노드)
        // 카메라가 응답하지 않으면 (케이블 미연결 등) 예외가 발생하므로 별도 try/catch.
        try {
            std::cout << "  Camera        : "
                      << grabber.getString<RemoteModule>("DeviceVendorName")  // 제조사
                      << " "
                      << grabber.getString<RemoteModule>("DeviceModelName") << "\n"; // 모델명
            std::cout << "  Width x Height: "
                      << grabber.getInteger<RemoteModule>("Width") << " x "
                      << grabber.getInteger<RemoteModule>("Height") << "\n";
            std::cout << "  PixelFormat   : "
                      << grabber.getString<RemoteModule>("PixelFormat") << "\n";
        } catch (const std::exception& e) {
            std::cout << "  Camera        : (응답 없음 - " << e.what() << ")\n";
        }
    }
    catch (const std::exception& e) {
        std::cerr << "inspect 실패: " << e.what() << "\n";
    }
}

// =============================================================================
//  main()
// =============================================================================
int main()
{
    try {
        // -- Step 1 : 실 Coaxlink 보드 탐지 ------------------------------------
        std::cout << "1) 실 Coaxlink 보드 탐지 시도...\n";
        bool ok = discoverWith(Coaxlink(), "Coaxlink");

        if (!ok) {
            // Coaxlink 보드가 없거나 응답이 없으면 PlayLink로 전환.
            // 개발/테스트 PC에서는 이 경로가 정상적으로 실행된다.
            std::cout << "\n실 보드가 없습니다. PlayLink 로 재시도합니다.\n";
            ok = discoverWith(Playlink(), "PlayLink");
            if (!ok) {
                // PlayLink도 실패하면 SDK 설치 문제일 가능성이 높다.
                std::cerr << "어느 Producer 로도 grabber 를 찾지 못했습니다.\n";
                return 1;
            }
            // -- Step 2 : 발견된 첫 번째 grabber의 상세 정보 출력 --------------
            inspectFirstGrabber(Playlink());
        } else {
            inspectFirstGrabber(Coaxlink());
        }
    }
    catch (const std::exception& e) {
        std::cerr << "오류: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
