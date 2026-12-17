# Audio Router (Windows 11)

Native Windows desktop utility that routes any active WASAPI capture endpoint (microphone, line input, USB interface, or another driver-provided input) to an independently selected playback endpoint. The Electribe is one possible source. Build it on Windows using the steps below.

## Audio design and limits

- **C++17 + Win32 + WASAPI (Core Audio)**: WASAPI is Windows' native endpoint API. Its COM interfaces and Windows headers are substantially more direct to use from C++ than C. No DAW, ASIO SDK, or third-party audio library is needed.
- **Shared mode is the default**: it leaves Windows audio and other applications usable. The engine can perform some supported conversions, but rate and channel conversion are not assumed. Exclusive mode can avoid the system mixer and expose device formats directly, but takes exclusive control, can be disabled per device, and may fail if another application owns the endpoint. Driver support determines the available formats and timing. This small first version uses shared mode only.
- **Format negotiation is explicit**: the information panel probes both endpoints with `IAudioClient::IsFormatSupported`. With **Samplerraten wandeln** enabled (default), each endpoint uses its own supported Float32-stereo mix rate and a precomputed 64-tap windowed-sinc FIR resampler converts between them. The anti-alias filter is applied only when the rates differ. This is not bit-perfect conversion. If disabled, the app requires a common supported rate and shows a clear error otherwise. Both modes use queried formats; no driver format is guessed. The running status shows the input and output stream rates separately.
- **Signal path**: audio is processed as Float32 stereo. A seven-band parametric EQ can be enabled independently for playback and recording. Each band is a peaking biquad; filter parameters are smoothed while changed. With equal stream rates, a small linear interpolation clock correction follows the FIFO fill level to absorb independent capture/render clock drift. With different rates, a precomputed 64-tap windowed-sinc FIR resampler converts between streams. Windows' shared engine may also convert to endpoint hardware formats. This is not a bit-perfect path. The current implementation requires stereo float shared streams; mono-only or unusual endpoints may therefore be unsupported even when Windows can otherwise play/capture them.
- **Live EQ**: the window draws the combined response from 20 Hz to 20 kHz. Drag each of the seven points horizontally to change frequency and vertically to change gain (−18 to +18 dB); select a point and use the mouse wheel to change Q (bandwidth). **EQ auf Wiedergabe** and **EQ auf Aufnahme** independently choose which paths receive the filter. With both off, each path bypasses EQ. Recording EQ is applied to its own signal copy before the file-writer queue; it does not depend on playback EQ.
- **Scheduling and buffering**: capture and render are event driven, with a preallocated ring and no locks, allocation, or logging in the audio worker's packet loop. A lightweight fill-level correction reduces long-term FIFO drift; render underflow emits silence and a full ring drops incoming frames. The selectable 5/10/20 ms value is a requested WASAPI shared buffer duration and target queue depth. The status shows the actual buffer frame counts and WASAPI-reported stream latencies after initialization. Those API values are not a measured analog round-trip latency; driver periods, USB/device buffering, safety buffers, and scheduling load also affect end-to-end delay.
- **Recording**: the recording button saves the selected input stream to stereo IEEE Float WAV (32-bit samples) at the negotiated stream rate. A separate writer thread owns all file I/O and WAV-header updates. The audio worker copies capture frames into a preallocated 10-second single-producer/single-consumer queue; it never waits for disk writes. This avoids disk latency disturbing playback. If a disk stall exceeds that queue, frames are dropped and the UI reports the count; normal operation is not claimed lossless without checking that status. Recording captures the input frames before the playback clock-drift correction. RIFF/WAV's 4 GiB size limit ends a long recording cleanly; start another file to continue. File creation/flush errors are reported in the recording status.
- Device selection lists active Windows capture and render endpoints. Line-In appears as a capture endpoint only when the audio driver exposes it to Windows. Refresh rebuilds both lists after device changes. If a device disappears, WASAPI stream calls fail and routing stops; refresh and select valid devices again.

### Known implementation limits

The probe set is finite: 8, 11.025, 16, 22.05, 32, 44.1, 48, 88.2, 96, 176.4, and 192 kHz; mono/stereo; Float32/PCM16. It does not enumerate every driver-specific channel mask, integer width, or rate. The route, EQ, and recording use Float32 stereo. The EQ offers seven peaking bands; shelves, pass filters, spectrum analysis, and presets are not implemented. Separate exclusive mode, ASIO, loopback capture, and live Core Audio device notification callbacks are not implemented. Device changes are detected best-effort through Windows device-change messages and are recoverable through Refresh. Resampling and EQ are floating-point processing, not bit-perfect output.

WASAPI Shared is chosen because it is native, supports independent endpoints, and can coexist with system audio. WASAPI Exclusive is useful when native device formats or exclusive access are required, but is more driver/configuration dependent and blocks other audio clients on that endpoint. Legacy waveOut/DirectSound offer legacy abstractions with less direct endpoint/period control. ASIO can be useful with pro interfaces, but requires a vendor driver and a separate SDK/runtime path; it is not a universal Windows endpoint API.

## Build on Windows 11

Requirements: Windows 11, Visual Studio 2022 Build Tools or Visual Studio with **Desktop development with C++**, the Windows 10/11 SDK, and CMake 3.21+. The project uses only Windows SDK headers/libraries (`ole32`, `uuid`, `propsys`, `comctl32`, `comdlg32`) and the MSVC static runtime. There are no third-party library licenses or DLLs. The source project currently declares no separate redistribution license; Windows SDK and Visual Studio Build Tools are governed by Microsoft's terms.

From PowerShell in this project folder:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
```

The executable is `build\Release\AudioRouter.exe`. CMake uses `/MT` in Release, so the MSVC runtime does not need to be separately installed. Windows system components (Core Audio/WASAPI, COM, Win32, and common controls) remain required and are supplied by Windows; no extra DLL or asset is bundled. The resulting program is a standalone application executable in that sense, not a portable program that can run without Windows audio services.

## Start and operate

Double-click `AudioRouter.exe` (or `build\Release\AudioRouter.exe`). Choose any active capture endpoint and a playback endpoint independently. Leave **Samplerraten wandeln** checked to bridge devices using different rates, or turn it off to require one shared rate. Enable EQ independently for playback and recording; drag a point horizontally for frequency and vertically for gain, and use the mouse wheel to change its bandwidth. For Discord, select the same playback endpoint in Discord and in this app; WASAPI Shared lets Windows mix both streams. Press **Start** to route. Press **Aufnahme ...**, choose a `.wav` filename, and stop with **Aufnahme stoppen**. Wait for the saved status before closing. **Stopp** ends routing; **Aktualisieren** rebuilds the device lists. Windows privacy settings and the audio driver must permit desktop applications to access the input.

## Manual test plan

1. Connect a source, such as a microphone, line input, or USB interface. For the Electribe, connect it to the PC's line input or audio interface. Check that the input appears under **Audioeingang** in Windows Sound settings and in the app. Verify that playback endpoints appear independently and selecting either combo does not change the other.
2. Select each available input/output pair. Confirm the information panel shows each device's mix format and tested capabilities. For a pair with different mix rates, start with **Samplerraten wandeln** checked and confirm the status shows both rates and resampling active. Uncheck it and confirm the app clearly requires a shared rate.
3. Route a known test tone or music source at low level. Check left/right channel mapping, absence of unintended gain, clipping, or persistent crackling. Raise source level gradually. The application does not control analog input gain; set that in the interface/Windows driver.
4. Repeat with requested 5, 10, and 20 ms buffers under idle and CPU load. Record subjective crackles/dropouts and compare. Larger buffers usually tolerate more scheduling delay but increase latency; the shown value is a request, not the measured hardware round trip.
5. Test 44.1/48 kHz and other available endpoint mix rates by changing Windows device format, restarting the app's route, and confirming selected shared rate. Verify conversion is audible-free using listening or a recorded loopback comparison; differences can be introduced by Windows/device conversion.
6. Unplug/replug the selected input and output during operation. Confirm routing stops/errors rather than continuing to claim active, press **Aktualisieren**, reselect endpoints, and start again. Also test a device already held in exclusive mode by another application.
7. Record a known tone to Float WAV, stop and wait for finalization, then inspect the file's channel count, 32-bit float format, sample rate, duration, and peak values in an audio editor. Compare it with the source/loopback recording. Repeat under disk load; watch the recording status for dropped frames and verify the playback route remains clean.
8. Run Discord and the app together with the same playback endpoint selected in both. Confirm both are audible. If Windows reports the output device busy, open that device's Sound control panel properties > Advanced and disable exclusive control for applications; also verify Discord is not routed to a different output endpoint.
9. With a low-level source, enable playback EQ and recording EQ separately. Drag the seven points to alter frequency and gain, then adjust Q with the mouse wheel. Verify playback follows the curve and that a recorded WAV receives EQ only when recording EQ is enabled. Check for clipping with positive gain.

## Official API references

- [Enumerating Audio Devices (MMDevice API)](https://learn.microsoft.com/en-us/windows/win32/coreaudio/enumerating-audio-devices)
- [IAudioClient::IsFormatSupported](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudioclient-isformatsupported)
- [IAudioClient::Initialize](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudioclient-initialize)
- [Capturing a Stream](https://learn.microsoft.com/en-us/windows/win32/coreaudio/capturing-a-stream)
- [Rendering a Stream](https://learn.microsoft.com/en-us/windows/win32/coreaudio/rendering-a-stream)
- [Exclusive-Mode Streams](https://learn.microsoft.com/en-us/windows/win32/coreaudio/exclusive-mode-streams)
