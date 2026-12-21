#include "SDLaudio.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

#include "SDL_audio.h"
#include "SDL_stdinc.h"
#include "SDL.h"

SDLaudio::~SDLaudio()
{
    Close();
}

bool SDLaudio::Open(const AudioFormat& want, AudioFormat* actual)
{
    if (!SDL_WasInit(SDL_INIT_AUDIO))
    {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
        {
            printf("SDL audio 初始化失败: %s\n", SDL_GetError());
            return false;
        }
    }

    SDL_AudioSpec wanted_spec, obtained;
    SDL_zero(wanted_spec);
    SDL_zero(obtained);

    wanted_spec.freq     = want.sample_rate;
    wanted_spec.format   = AUDIO_S16SYS;
    wanted_spec.channels = (Uint8)want.channels;
    wanted_spec.silence  = 0;
    wanted_spec.samples  = 1024;
    wanted_spec.callback = &SDLaudio::audioCallback;
    wanted_spec.userdata = this;

    if (SDL_OpenAudio(&wanted_spec, &obtained) < 0)
    {
        printf("can't open audio: %s\n", SDL_GetError());
        return false;
    }

    // 以设备实际参数为准，否则会变调
    _out_channels     = obtained.channels;
    _bytes_per_sample = SDL_AUDIO_ISFLOAT(obtained.format) ? 4 : 2;
    _bytes_per_sec.store(obtained.freq * _out_channels * _bytes_per_sample);

    // 设备缓冲延迟（一帧 SDL 缓冲），用于校正音频时钟
    _dev_latency = obtained.freq > 0
                 ? (double)obtained.samples / (double)obtained.freq
                 : 0.0;

    // 缓冲上限按实际速率算，约 200ms
    _maxBufferedBytes = (size_t)_bytes_per_sec.load() / 5;
    if (_maxBufferedBytes < 16 * 1024)
        _maxBufferedBytes = 16 * 1024;

    {
        std::lock_guard<std::mutex> lk(_queueMutex);
        _aBuffQ.clear();
        _aBuffPos       = 0;
        _bufferedBytes  = 0;
        _audio_consumed = 0;
        _outputStopped  = false;
    }

    if (actual)
    {
        actual->sample_rate      = obtained.freq;
        actual->channels         = _out_channels;
        actual->bytes_per_sample = _bytes_per_sample;
    }

    _deviceOpened = true;
    SDL_PauseAudio(0);
    return true;
}

void SDLaudio::Close()
{
    if (!_deviceOpened)
        return;

    Stop();
    SDL_CloseAudio();
    _deviceOpened = false;
}

bool SDLaudio::Push(const uint8_t* data, size_t bytes)
{
    if (!data || bytes == 0)
        return false;

    // 锁外拷贝：音频回调只等一次入队
    PcmChunk pcmChunk;
    pcmChunk.pcmData.assign(data, data + bytes);

    std::unique_lock<std::mutex> lk(_queueMutex);

    // 最多等 300ms。设备被暂停/关闭、或回调停摆时，生产线程绝不能永久卡在这里，
    // 否则解复用线程停摆 → 视频包也读不出来 → 画面卡死而声音看起来还在。
    const bool hasSpace = _spaceAvailableCond.wait_for(
        lk, std::chrono::milliseconds(300), [&] {
            return _outputStopped
                || _aBuffQ.empty()
                || _bufferedBytes + bytes <= _maxBufferedBytes;
        });

    if (_outputStopped)
        return false;

    if (!hasSpace)
        return false;              // 超时：丢掉这一块，让调用方继续往下走

    _bufferedBytes += bytes;
    _aBuffQ.push_back(std::move(pcmChunk));
    return true;
}

size_t SDLaudio::BufferedBytes() const
{
    std::lock_guard<std::mutex> lk(_queueMutex);
    return _bufferedBytes;
}

void SDLaudio::Pause(bool on)
{
    SDL_PauseAudio(on ? 1 : 0);
}

void SDLaudio::Flush()
{
    {
        std::lock_guard<std::mutex> lk(_queueMutex);
        _aBuffQ.clear();
        _aBuffPos       = 0;
        _bufferedBytes  = 0;
        _audio_consumed = 0;
    }
    _spaceAvailableCond.notify_all();
}

void SDLaudio::Stop()
{
    {
        std::lock_guard<std::mutex> lk(_queueMutex);
        _outputStopped = true;
    }
    _spaceAvailableCond.notify_all();
    SDL_PauseAudio(1);
}

uint64_t SDLaudio::ConsumedBytes() const
{
    std::lock_guard<std::mutex> lk(_queueMutex);
    return _audio_consumed;
}

double SDLaudio::Latency() const
{
    return _dev_latency;
}

void SDLaudio::audioCallback(void* userdata, unsigned char* stream, int len)
{
    SDL_memset(stream, 0, len);

    SDLaudio* self = static_cast<SDLaudio*>(userdata);
    if (!self)
        return;

    {
        std::lock_guard<std::mutex> lk(self->_queueMutex);

        int offset = 0;
        while (offset < len && !self->_aBuffQ.empty())
        {
            PcmChunk& pcmChunk = self->_aBuffQ.front();
            const size_t avail = pcmChunk.pcmData.size() - self->_aBuffPos;

            if (avail == 0)
            {
                self->_aBuffQ.pop_front();
                self->_aBuffPos = 0;
                continue;
            }

            const size_t n = std::min<size_t>((size_t)(len - offset), avail);
            SDL_memcpy(stream + offset,
                       pcmChunk.pcmData.data() + self->_aBuffPos,
                       n);

            self->_aBuffPos       += n;
            self->_audio_consumed += n;
            self->_bufferedBytes  -= n;
            offset                += (int)n;
        }
    }

    // 腾出了空间，唤醒可能在 Push 里等待的生产者
    self->_spaceAvailableCond.notify_all();
}
