#pragma once

#include <cstddef>
#include <cstdint>

// 设备参数：打开前是"期望值"，打开后是"实际值"（设备可能改采样率/声道）
struct AudioFormat
{
    int sample_rate      = 44100;
    int channels         = 2;
    int bytes_per_sample = 2;      // S16 = 2, FLT = 4

    int BytesPerSec() const { return sample_rate * channels * bytes_per_sample; }
};

// 音频输出接口：只认"设备格式的 PCM 字节流"，不认 FFmpeg
class IAudioOutput
{
public:
    virtual ~IAudioOutput() = default;

    // 打开设备，实际参数通过 actual 回填
    virtual bool Open(const AudioFormat& want, AudioFormat* actual) = 0;
    virtual void Close() = 0;

    // 阻塞直到有空位（或 Stop 被调用）；返回 false 表示已停止
    virtual bool Push(const uint8_t* data, size_t bytes) = 0;
    // 已缓冲但还没播的字节数
    virtual size_t BufferedBytes() const = 0;

    virtual void Pause(bool on) = 0;
    virtual void Flush()        = 0;      // seek：丢弃未播数据
    virtual void Stop()         = 0;      // 退出：唤醒阻塞中的 Push

    // 时钟用
    virtual uint64_t ConsumedBytes() const = 0;
    virtual double   Latency() const       = 0;
};
