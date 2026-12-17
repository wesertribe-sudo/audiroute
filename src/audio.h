#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>
struct AudioDevice { std::wstring id, name; };
struct DeviceFormatInfo { std::wstring text, capabilities; std::vector<int> commonRates; };
enum class RecordState { Idle, Starting, Recording, Stopping, Complete, Dropped, Failed };
constexpr int EQ_BAND_COUNT = 7;
struct EqBandSettings { float frequency, gainDb, q; };
struct LimiterSettings { float inputDb, thresholdDb, ceilingDb, attackMs, releaseMs, lookaheadMs, kneeDb, outputDb, ratio; };
struct StereoLevel { float peakLeftDb, peakRightDb, rmsLeftDb, rmsRightDb; };
bool EnumerateDevices(bool capture, std::vector<AudioDevice>& out, std::wstring& error);
bool InspectDevice(const std::wstring& id, DeviceFormatInfo& info, std::wstring& error);
bool StartRoute(const std::wstring& inputId, const std::wstring& outputId, int bufferMs, bool allowResampling, std::wstring& status, std::wstring& error);
void StopRoute();
bool RouteRunning();
bool StartRecording(const std::wstring& path, std::wstring& error);
void StopRecording();
RecordState GetRecordState();
uint64_t GetRecordDroppedFrames();
uint64_t GetRecordDiscontinuities();
uint64_t GetRecordTimestampErrors();
uint64_t GetRecordFrames();
uint32_t GetRecordSegmentCount();
int GetRecordSampleRate();
void SetEqDestinations(bool playback, bool recording);
void SetEqBand(int band, EqBandSettings settings);
EqBandSettings GetEqBand(int band);
float GetEqResponseDb(float frequencyHz, int sampleRate);
int GetEqDisplayRate();
void SetLimiterDestinations(bool playback, bool recording);
void ResetLimiterSettings();
void SetLimiterSettings(LimiterSettings settings);
LimiterSettings GetLimiterSettings();
float GetLimiterReduction(bool recording);
StereoLevel GetInputLevel();
StereoLevel GetOutputLevel();
