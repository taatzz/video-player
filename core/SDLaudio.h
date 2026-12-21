#pragma once

#include "IAudioOutput.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <vector>

/**
 * SDL 音频输出。
 * 只认"设备格式的 PCM 字节流"，不依赖 FFmpeg：
 * 重采样在 Player 侧完成，这里拿到的已经是最终格式。
 */
class SDLaudio : public IAudioOutput
{
public:
    SDLaudio() = default;
    ~SDLaudio() override;

    bool Open(const AudioFormat& want, AudioFormat* actual) override;
    void Close() override;

    bool   Push(const uint8_t* data, size_t bytes) override;
    size_t BufferedBytes() const override;

    void Pause(bool on) override;
    void Flush() override;
    void Stop() override;

    uint64_t ConsumedBytes() const override;
    double   Latency() const override;

private:
    // 一块待播的 PCM
    struct PcmChunk
    {
        std::vector<uint8_t> pcmData;
    };

    static void audioCallback(void* userdata, unsigned char* stream, int len);

    mutable std::mutex      _queueMutex;            // 保护 _aBuffQ / _aBuffPos / _bufferedBytes / _audio_consumed
    std::condition_variable _spaceAvailableCond;    // Push 等空位

    std::deque<PcmChunk> _aBuffQ;
    uint32_t _aBuffPos = 0;

    size_t _bufferedBytes    = 0;                   // 队列里未播的字节数
    size_t _maxBufferedBytes = 64 * 1024;           // 缓冲上限，Open 里按实际速率算

    int              _out_channels     = 2;
    int              _bytes_per_sample = 2;
    std::atomic<int> _bytes_per_sec{0};             // 0 表示音频还没初始化好
    double           _dev_latency    = 0.0;         // 设备缓冲延迟（秒）
    uint64_t         _audio_consumed = 0;           // 累计交给声卡的字节

    bool _deviceOpened  = false;
    bool _outputStopped = false;
};
