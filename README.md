# Euresys eGrabber C++ Samples

Euresys eGrabber SDK를 처음 사용하는 개발자를 위한 단계별 C++ 예제 모음입니다.  
각 예제는 소스 코드 내 주석만으로 동작 원리를 이해할 수 있도록 상세하게 작성되어 있습니다.

## 예제 목록

| 번호 | 예제 | 설명 |
|------|------|------|
| 01 | HelloEgrabber | EGenTL / EGrabberDiscovery로 보드·카메라 탐지. PlayLink 폴백. |
| 02 | SimpleGrab | ScopedBuffer를 이용한 동기식(폴링) N프레임 그랩. |
| 03 | CallbackGrab | `CallbackSingleThread` 상속으로 비동기 콜백 그랩. `runScript` 초기 설정. |
| 04 | MultiCamera | `EGrabberDiscovery.cameras(i)` 기반 복수 카메라 동시 그랩. |
| 05 | CameraParameters | `get/setInteger/Float/String`으로 ROI·노출·게인·트리거 등 파라미터 읽기·쓰기. |
| 06 | DisplayWithOpenCV | `FormatConverter`로 BGR8 변환 후 OpenCV `cv::imshow`로 실시간 표시. |

## 빌드 요구사항

- **Visual Studio 2019 이상** (v143 이상 툴셋), x64 구성
- **Euresys eGrabber SDK** 설치  
  기본 경로: `C:\Program Files\Euresys\eGrabber`  
  환경변수 `EGRABBER_DIR`로 경로 재정의 가능
- **예제 06 한정** — OpenCV 4.x 설치 필요  
  기본 경로: `C:\opencv`  
  `.vcxproj`에서 `C:\opencv\build\x64\vc16\lib` 및 `opencv_world490.lib` 참조

## 빌드 방법

Visual Studio에서 `EuresysSamples.sln`을 열고 **빌드 → 솔루션 빌드** (Ctrl+Shift+B).

또는 MSBuild CLI:

```bat
MSBuild EuresysSamples.sln /p:Configuration=Release /p:Platform=x64
```

## 실 하드웨어 없이 실행하기 (PlayLink)

Euresys eGrabber SDK에는 **PlayLink** 가상 Producer가 포함되어 있습니다.  
Coaxlink 보드나 CoaXPress 카메라 없이도 PC에서 동일한 코드를 테스트할 수 있습니다.  
SDK 설치 후 30일 무료 평가판이 자동으로 활성화됩니다.

## 주요 개념 요약

```
EGenTL
  └─ EGrabberDiscovery ── 보드/카메라 탐색
       └─ EGrabber<CallbackOnDemand|CallbackSingleThread>
            ├─ reallocBuffers()   DMA 버퍼 확보
            ├─ start() / stop()  그랩 제어
            └─ ScopedBuffer      프레임 RAII 관리 (자동 큐 반환)
```

## 라이선스

예제 코드는 자유롭게 사용·수정할 수 있습니다.  
eGrabber SDK 자체는 Euresys의 라이선스 조건을 따릅니다.
