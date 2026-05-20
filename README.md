# Euresys eGrabber C++ Samples

Progressively-complex C++ samples for the Euresys eGrabber SDK on **Windows x64 / Visual Studio 2022 / C++17**.

This is the C++ counterpart of [euresys-egrabber-samples-csharp](https://github.com/matthew50427205-w/euresys-egrabber-samples-csharp). The C# guide explains the learning order and core concepts; this repo mirrors the same samples in idiomatic C++.

## Status — work in progress

| # | Project | Pattern | Status |
|---|---------|---------|--------|
| 01 | HelloEgrabber | Discovery (interface / grabber / camera) | ✅ |
| 02 | SimpleGrab | Polling grab via `ScopedBuffer` | ✅ |
| 03 | CallbackGrab | `EGrabber<CallbackSingleThread>` + `onNewBufferEvent` override | ✅ |
| 04 | MultiCamera | Per-camera `CameraUnit` (inherits `EGrabber<CallbackSingleThread>`) | ✅ |
| 05 | CameraParameters | `Remote.getString/getInteger/setFloat<...>()` + `TrySet*` helpers | ✅ |
| 06 | OpenCvProcessing | BGR convert + downscale + save PNGs (OpenCV via vcpkg) | ⏳ planned |
| 07 | InspectionPipeline | Callback → inspection thread → console histogram | ⏳ planned |

All current samples are **console-only**. No GUI (WinForms equivalent) — display patterns from the C# version are intentionally omitted for portability.

## Requirements

- Windows 10 / 11 (x64)
- Visual Studio 2022 with **Desktop development with C++** workload
- **Euresys eGrabber** installed (provides `<EGrabber.h>` etc. under `C:\Program Files\Euresys\eGrabber\include`)
- Coaxlink / Grablink board, or PlayLink simulator (auto-fallback)

## Build (Visual Studio)

1. Open `EuresysSamplesCpp.sln`
2. Configuration: **Release**, Platform: **x64** (mandatory — SDK is x64-only)
3. Build → Build Solution (`Ctrl + Shift + B`)
4. Right-click a project → **Set as Startup Project** → `F5`

The shared `Directory.Build.props` auto-detects the SDK via (in order):

1. MSBuild property `EGrabberDir`
2. Environment variable `EGRABBER_DIR` (set by Euresys installer)
3. Default `C:\Program Files\Euresys\eGrabber`

## C# vs C++ — key idiom mapping

| C# | C++ |
|---|---|
| `using EG = Euresys.EGrabber;` | `using namespace Euresys;` |
| `using (var x = new T())` | `T x;` (automatic RAII) |
| `EG.CtiPath.Coaxlink` | `Coaxlink()` (function returning .cti path) |
| `grabber.Remote.Get<string>("X")` | `grabber.getString<RemoteModule>("X")` |
| `RegisterEventCallback + ProcessEventsAsync` | `class : public EGrabber<CallbackSingleThread>` + override `onNewBufferEvent` |
| `Interlocked.Increment(ref n)` | `std::atomic<long> n; ++n;` |
| `Task.Run`, `CancellationTokenSource` | Implicit via `CallbackSingleThread` template |
| `Console.WriteLine` | `std::cout << ... << '\n'` |

## License

The Euresys eGrabber SDK is licensed separately by Euresys s.a. — see Euresys agreement.
This sample code is provided for learning purposes.
