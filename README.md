# Euresys eGrabber C++ Samples

Progressively-complex C++ samples for the Euresys eGrabber SDK on **Windows x64 / Visual Studio 2022 / C++17**.

C++ counterpart of [euresys-egrabber-samples-csharp](https://github.com/matthew50427205-w/euresys-egrabber-samples-csharp). The same 7-sample learning ladder, rewritten in idiomatic C++.

## Samples

| # | Project | Type | Pattern | What you learn |
|---|---------|------|---------|----------------|
| 01 | [HelloEgrabber](01_HelloEgrabber) | Console | Discovery | `interfaceCount()` / `egrabberCount()` / `cameraCount()` — telling physical boards apart from channels |
| 02 | [SimpleGrab](02_SimpleGrab) | Console | Polling | `EGrabber<>` (CallbackOnDemand) + `ScopedBuffer` RAII grab |
| 03 | [CallbackGrab](03_CallbackGrab) | Console | Callback | `EGrabber<CallbackSingleThread>` inheritance + `onNewBufferEvent` override + `std::atomic` |
| 04 | [MultiCamera](04_MultiCamera) | Console | Multi-camera | Per-camera class inheriting `EGrabber<CallbackSingleThread>`; each instance owns its own counter |
| 05 | [CameraParameters](05_CameraParameters) | Console | GenICam | `getString/getInteger/setFloat<RemoteModule>()` + `TrySet*` helpers |
| 06 | [OpenCvProcessing](06_OpenCvProcessing) | OpenCV | Live display | `cv::imshow` real-time view + BGR convert + downscale + key-driven snapshot |
| 07 | [InspectionPipeline](07_InspectionPipeline) | OpenCV | Production pattern | SDK callback → inspection thread → 30 Hz main display + live histogram |

Samples 01–05 are console-only. Samples 06–07 use **OpenCV 4** (via vcpkg) for real-time display and visualization.

## Requirements

- Windows 10 / 11 (x64)
- Visual Studio 2022 with **Desktop development with C++** workload
- **Euresys eGrabber** SDK installed (provides `<EGrabber.h>` etc.)
- For samples 06, 07: **OpenCV 4 via vcpkg** (one-time setup, see below)
- Coaxlink / Grablink board, or PlayLink simulator (auto-fallback)

## Build (Visual Studio)

### One-time: install vcpkg + OpenCV (only needed for samples 06, 07)

```cmd
cd %USERPROFILE%
git clone https://github.com/microsoft/vcpkg.git
.\vcpkg\bootstrap-vcpkg.bat
.\vcpkg\vcpkg.exe integrate install
.\vcpkg\vcpkg.exe install opencv4:x64-windows
```

First-time `opencv4` install builds ~17 dependencies from source (~30 min). After that, vcpkg's binary cache makes subsequent installs fast.

### Build & run

1. Open `EuresysSamplesCpp.sln`
2. Configuration: **Release**, Platform: **x64** (mandatory — SDK is x64-only)
3. Build → Build Solution (`Ctrl + Shift + B`)
4. Right-click a project → **Set as Startup Project** → `F5`

The shared `Directory.Build.props` auto-detects the SDK via (in order):

1. MSBuild property `EGrabberDir`
2. Environment variable `EGRABBER_DIR` (set by Euresys installer)
3. Default `C:\Program Files\Euresys\eGrabber`

## EGrabber threading models

The `EGrabber<T>` template parameter chooses how callbacks are dispatched. The naming is unintuitive — `CallbackOnDemand` is the **polling** model:

| Template | Category | SDK threads | Frame delivery |
|---|---|---|---|
| `CallbackOnDemand` (default) | **Polling** | none | User calls `ScopedBuffer buf(grabber, timeout)` — blocking |
| `CallbackSingleThread` | Callback | 1 | SDK calls your `onNewBufferEvent` override |
| `CallbackMultiThread` | Callback (parallel) | many | Multiple dispatcher threads |

Sample 02, 06 use polling (`EGrabber<>` = `CallbackOnDemand`).
Sample 03, 04, 07 use callback (inherit `EGrabber<CallbackSingleThread>`).

## Documentation

- **[docs/B2S_Euresys_Cpp_Samples_Guide.pdf](docs/B2S_Euresys_Cpp_Samples_Guide.pdf)** — 30-page B2S customer guide in Korean. Cover, per-sample walkthroughs with C++ code, vcpkg setup, OpenCV cv::imshow notes, troubleshooting, and a quick-reference appendix.

### Regenerating the PDF

The PDF is built from `docs/B2S_Euresys_Cpp_Samples_Guide.html` via Puppeteer-core + system Edge, then merged page-1 (cover) with page-2+ (body with running header/footer) using `pdf-lib`.

```cmd
cd docs\_pdfgen
npm install         :: first time only
node generate-pdf.js
```

Output overwrites `docs/B2S_Euresys_Cpp_Samples_Guide.pdf`.

## C# vs C++ — key idiom mapping

| C# | C++ |
|---|---|
| `using EG = Euresys.EGrabber;` | `using namespace Euresys;` |
| `using (var x = new T())` | `T x;` (automatic RAII via destructor) |
| `EG.CtiPath.Coaxlink` | `Coaxlink()` (function returning .cti path) |
| `grabber.Remote.Get<string>("X")` | `grabber.getString<RemoteModule>("X")` |
| `RegisterEventCallback + ProcessEventsAsync` | `class : public EGrabber<CallbackSingleThread>` + override `onNewBufferEvent` |
| `Interlocked.Increment(ref n)` | `std::atomic<long> n; ++n;` |
| `BlockingCollection<T>` | `std::queue<T>` + `std::mutex` + `std::condition_variable` |
| `Task.Run` + `CancellationTokenSource` | implicit via `CallbackSingleThread`; or `std::thread` + `std::atomic<bool>` |
| WinForms (`PictureBox`, `Form`) | `cv::imshow` (OpenCV HighGUI) |

## License

The Euresys eGrabber SDK is licensed separately by Euresys s.a. — see Euresys agreement.
This sample code is provided for learning purposes.
