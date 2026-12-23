#include "player.h"

#include "SDLRenderer.h"
#include "SDLaudio.h"

#include <chrono>
#include <cstdio>
#include <iostream>

static const size_t MAX_V_FRAME   = 24;     // 视频帧队列上限，防止内存暴涨
static const size_t MAX_V_PACKET  = 48;     // 视频包队列上限（反压）
#define MAX_OUT_SAMPLES 192000

Player::Player()
{
    // 默认实现；外部可用 SetVideoOutput / SetAudioOutput 替换
    _sdlRenderer = std::make_unique<SDLRenderer>();
    _sdlAudio = std::make_unique<SDLaudio>();
}

Player::~Player()
{
    // SDL 资源由 SDLRenderer / SDLaudio 各自释放；
    // 成员按声明逆序析构：_sdlAudio（关设备）先于 _sdlRenderer（SDL_Quit）
    if (_net_inited)
    {
        avformat_network_deinit();
        _net_inited = false;
    }
}

void Player::SetVideoOutput(std::unique_ptr<IVideoRenderer> out)
{
    if (out) _sdlRenderer = std::move(out);
}

void Player::SetAudioOutput(std::unique_ptr<IAudioOutput> out)
{
    if (out) _sdlAudio = std::move(out);
}

void Player::SetClockCallback(std::function<void(double)> clock_cb)
{
    if(clock_cb) this->clock_cb = std::move(clock_cb);
}

void Player::SetSeekTimeCallback(std::function<int()> seek_cb)
{
    if(seek_cb) this->seek_cb = std::move(seek_cb);
}

void Player::SetMediaReadyCallback(std::function<void(const MediaInfo&)> ready_cb)
{
    if (ready_cb) media_ready_cb = std::move(ready_cb);
}

void Player::GetProgress(PlaybackProgress* out) const
{
    if (!out) return;
    out->position = _pubPosition.load(std::memory_order_relaxed);
    out->duration = _duration.load(std::memory_order_relaxed);
    out->paused   = _paused.load(std::memory_order_relaxed);
    out->eos      = !_running.load(std::memory_order_relaxed);
    // out->error    = _error.load(std::memory_order_relaxed);
}

void Player::Post(PlayerCommand id, double arg)
{
    {
        std::lock_guard<std::mutex> lk(_signalMtx);
        _signalQ.push_back({ id, arg });
    }
}

int Player::err_info(const std::string what, int errnum)
{
    char errbuf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(errnum, errbuf, sizeof(errbuf));
    std::cerr << "Error: " << what << " - " << errbuf << std::endl;

    return -1;
}

//  时钟
double Player::computeAudioClock()
{
    int bps = _deviceFormat.BytesPerSec();
    if (bps <= 0)
        return 0.0;

    uint64_t consumed      = _sdlAudio->ConsumedBytes();
    uint64_t base_consumed = _audio_consumed_at_seek.load();
    double   played        = (double)(consumed - base_consumed) / (double)bps;
    double   base          = _clock_base_us.load() / 1e6;

    double t = base + played - _sdlAudio->Latency();
    return t > 0.0 ? t : 0.0;
}

double Player::computeWallClock()
{
    const int64_t base_us = _wall_base_us.load();
    const uint32_t epoch  = _wall_epoch_ticks.load();

    if (!_wall_started.load())
        return base_us / 1e6;

    if (_paused.load())                 // 暂停时冻结在基准上
        return base_us / 1e6;

    const uint64_t elapsed_us = (uint64_t)(SDL_GetTicks() - epoch) * 1000ULL;
    const double t = (double)(base_us + (int64_t)elapsed_us) / 1e6;
    return t > 0.0 ? t : 0.0;
}

double Player::computeClock()
{
    if (!_has_audio.load())
        return computeWallClock();
    return computeAudioClock();
}

bool Player::clockReady()
{
    if (!_has_audio.load())
        return _wall_started.load();
    return _audioOutputReady.load();
}

void Player::pauseWait()
{
    std::unique_lock<std::mutex> lk(_pauseMtx);
    _pauseCond.wait(lk, [this] {
        return !_paused.load() || !_running.load();
    });
}

//  seek
void Player::doSeek(double target_sec)
{
    // 1) 目标已经是绝对秒数（相对跳转在 requestSeekRelative 里换算过）
    double target = target_sec;

    int64_t dur_us = _pFormatCtx->duration > 0 ? _pFormatCtx->duration : 0;
    int64_t tgt_us = (int64_t)(target * AV_TIME_BASE);
    if (tgt_us < 0) tgt_us = 0;
    // 必须减 1，否则 seek 到末尾会直接跳到文件尾，像是闪退
    if (dur_us > 0 && tgt_us >= dur_us) tgt_us = dur_us - 1;
    target = tgt_us / (double)AV_TIME_BASE;

    // 2) 退到目标之前的关键帧
    int ret = avformat_seek_file(_pFormatCtx.get(), -1, INT64_MIN, tgt_us, tgt_us, 0);
    if (ret < 0)
        ret = av_seek_frame(_pFormatCtx.get(), -1, tgt_us, AVSEEK_FLAG_BACKWARD);
    if (ret < 0)
    {
        printf("[seek] failed: ret=%d\n", ret);
        return;
    }

    // 3) bump 代际号：正在解码中的旧帧会被解码线程丢弃
    _seek_generation.fetch_add(1);
    _discard_until.store(target);

    if (_has_audio.load())
    {
        // 4) flush 音频解码器（只有本线程独占的音频解码器能在这里 flush）
        avcodec_flush_buffers(_aCodecCtx.get());

        // 4.1) flush 重采样器，否则残留样本会和新音频混在一起
        if (_audioConvertCtx.get() && _deviceFormat.channels > 0)
        {
            const int cap = 4096;
            BufferPtr tmp((uint8_t*)av_malloc((size_t)cap * _deviceFormat.channels * _deviceFormat.bytes_per_sample));
            if (tmp)
            {
                while (true)
                {
                    uint8_t* out = tmp.get();
                    int n = swr_convert(_audioConvertCtx.get(), &out, cap, nullptr, 0);
                    if (n <= 0)
                        break;
                }
            }
        }

        // 5) 先暂停设备，让 SDL 丢掉设备缓冲里的旧数据
        _sdlAudio->Pause(true);
    }

    // 6) 清空队列，并重置音频时钟参考点
    if (_has_audio.load())
    {
        _sdlAudio->Flush();                 // 清队列 + 已播字节归零
        _audio_consumed_at_seek.store(0);
    }
    {
        std::lock_guard<std::mutex> lock(_vPacketMtx);
        _vPacketQ.clear();
    }
    {
        std::lock_guard<std::mutex> lock(_vFrameMtx);
        _vFrameQ.clear();
    }

    // 7) 重设基准
    if (_has_audio.load())
    {
        _clock_base_us.store((int64_t)(target * 1e6));
    }
    else
    {
        _wall_base_us.store((int64_t)(target * 1e6));
        _wall_epoch_ticks.store(SDL_GetTicks());
        _wall_started.store(true);
    }

    // 8) 恢复音频：此时设备缓冲是空的
    if (_has_audio.load() && !_paused.load())
        _sdlAudio->Pause(false);

    // 9) 队列刚被清空，不唤醒的话生产者/消费者会一直睡着
    _vPacketCond.notify_all();
    _vFrameCond.notify_all();

    printf("[seek] -> %.2f s\n", target);
    fflush(stdout);
}

// 增益在整块内从 from 线性过渡到 to。
// 直接整块跳变会有"咔哒"声（zipper noise），一块是约 23ms，块内渐变听不出来。
void Player::volumeAdjust(uint8_t* data, size_t bytes, const AudioFormat& fmt,
                          float from, float to)
{
    const size_t n = (fmt.bytes_per_sample == 2) ? bytes / 2 : bytes / 4;
    if (n == 0)
        return;

    const float step = (to - from) / (float)n;
    float g = from;

    if (fmt.bytes_per_sample == 2)
    {
        int16_t* p = reinterpret_cast<int16_t*>(data);
        for (size_t i = 0; i < n; ++i, g += step)
        {
            int v = (int)(p[i] * g + (p[i] >= 0 ? 0.5f : -0.5f));
            p[i] = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));   // 限幅
        }
    }
    else   // FLT
    {
        float* p = reinterpret_cast<float*>(data);
        for (size_t i = 0; i < n; ++i, g += step)
        {
            float v = p[i] * g;
            p[i] = v > 1.0f ? 1.0f : (v < -1.0f ? -1.0f : v);
        }
    }
}

//  解复用线程
void Player::decoder_distribute()
{
    BufferPtr out_buffer;

    // 有音频流才初始化音频设备；没有就退化成纯视频播放
    if (_has_audio.load())
    {
        // 顺序很重要：先打开设备拿到实际格式，再按实际格式建重采样、分配缓冲
        AudioFormat requestedFormat;
        requestedFormat.sample_rate      = 44100;
        requestedFormat.channels         = 2;
        requestedFormat.bytes_per_sample = 2;

        if (!_sdlAudio->Open(requestedFormat, &_deviceFormat))
        {
            printf("音频初始化失败，播放器退出\n");
            _running = false;
            _vPacketCond.notify_all();
            _vFrameCond.notify_all();
            return;
        }

        if (audioResamplerInit() < 0)
        {
            printf("音频重采样初始化失败，播放器退出\n");
            _running = false;
            _vPacketCond.notify_all();
            _vFrameCond.notify_all();
            return;
        }

        _audioOutputReady.store(true);

        out_buffer.reset((uint8_t*)av_malloc((size_t)MAX_OUT_SAMPLES
                                             * _deviceFormat.channels * _deviceFormat.bytes_per_sample));
        if (!out_buffer)
        {
            printf("Could not allocate audio output buffer.\n");
            _running = false;
            _vPacketCond.notify_all();
            _vFrameCond.notify_all();
            return;
        }
    }

    auto decode_audio_packet = [&](PacketPtr& pkt)
    {
        FramePtr frame(av_frame_alloc());
        auto buffer = out_buffer.get();
        if (!frame) return;
        auto codecCtx = _aCodecCtx.get();

        auto drain = [&]() {
            while (avcodec_receive_frame(codecCtx, frame.get()) == 0)
            {
                pauseWait();

                // seek 后：关键帧到目标之间的旧音频必须丢弃，
                // 否则旧声音会播出去，还会把音频时钟推着走，让视频帧全被判过期
                const double discard = _discard_until.load();
                if (discard > 0.0)
                {
                    const int64_t ts = frame->best_effort_timestamp;
                    const double pts = (ts == AV_NOPTS_VALUE) ? -1.0 : ts * _a_time_base;
                    if (pts < 0.0 || pts + 1e-3 < discard)
                    {
                        av_frame_unref(frame.get());
                        continue;
                    }
                }

                int converted = swr_convert(_audioConvertCtx.get(), &buffer, MAX_OUT_SAMPLES,
                                            (const uint8_t**)frame->data, frame->nb_samples);
                av_frame_unref(frame.get());
                if (converted <= 0)
                    continue;

                uint32_t bytes = (uint32_t)converted * _deviceFormat.channels * _deviceFormat.bytes_per_sample;

                // 增益：从上一块的音量平滑过渡到目标音量（_currentVolume 只被本线程改）
                const float target_vol = _volume.load();
                if (_currentVolume < 0.999f || target_vol < 0.999f)
                {
                    volumeAdjust(buffer, bytes, _deviceFormat, _currentVolume, target_vol);
                    _currentVolume = target_vol;
                }
                // buffer 已被 swr_convert 前推，必须传当前位置，不能传缓冲区起点
                if (!_sdlAudio->Push(buffer, bytes))
                    break;                    // 输出端已停止
            }
        };

        int r = AVERROR(EAGAIN);
        for (int tries = 0; tries < 4; ++tries)
        {
            r = avcodec_send_packet(codecCtx, pkt.get());
            if (r != AVERROR(EAGAIN))
                break;
            drain();                     // 先收帧再重发，别把音频包丢掉
        }
        if (r < 0 && r != AVERROR_EOF && r != AVERROR(EAGAIN))
        {
            static int err_cnt = 0;
            if (++err_cnt <= 3)
            {
                char errbuf[AV_ERROR_MAX_STRING_SIZE] = {0};
                av_strerror(r, errbuf, sizeof(errbuf));
                printf("[audio] send_packet: %s (%d)\n", errbuf, r);
            }
            else if (err_cnt == 4)
            {
                printf("[audio] 后续解码错误已静音（源文件该位置可能有损坏）\n");
            }
        }

        drain();
    };

    PacketPtr packet(av_packet_alloc());
    if (!packet)
    {
        printf("Could not allocate packet.\n");
        _running = false;
        _vPacketCond.notify_all();
        _vFrameCond.notify_all();
        return;
    }

    int read_errors = 0;      // 连续读包失败次数

    while (_running)
    {
        pauseWait();

        // seek 请求由主线程发出，但只有本线程能调 av_seek_file / av_read_frame
        if (_seek_requested.exchange(false))
        {
            SeekRequest req;
            {
                std::lock_guard<std::mutex> lk(_seekMtx);
                req = _seekReq;
            }
            double target = req.relative ? computeClock() + req.target   // 相对换算成绝对
                                         : req.target;
            doSeek(target);
            read_errors = 0;
            continue;
        }

        int ret = av_read_frame(_pFormatCtx.get(), packet.get());
        if (ret == AVERROR_EOF)
        {
            // 文件结束：flush 音频解码器
            if (_has_audio.load())
            {
                PacketPtr pkt(nullptr);
                decode_audio_packet(pkt);
            }
            break;
        }
        if (ret < 0)
        {
            // 非 EOF 错误：局部损坏，跳过继续读（很多容器过了坏区能自己恢复）。
            // 计数不能省：某些 demuxer 出错后位置不前进，不加计数会变成 100% CPU 死循环。
            if (++read_errors > 200)
            {
                printf("[demux] 连续读包失败 %d 次，放弃读取\n", read_errors);
                if (_has_audio.load())
                {
                    PacketPtr pkt(nullptr);
                    decode_audio_packet(pkt);
                }
                break;
            }
            av_usleep(1000);
            continue;
        }
        read_errors = 0;

        if (packet->stream_index == _videoIndex)
        {
            // 纯音频模式（audio_run）不起视频线程，视频包必须直接丢掉，
            // 否则队列塞满 48 个后这里会永久阻塞，连音频也读不出来。
            // if (!_videoEnabled.load())
            // {
            //     av_packet_unref(packet.get());
            //     continue;
            // }

            // 反压：队列满了就等消费者
            {
                std::unique_lock<std::mutex> lock(_vPacketMtx);
                _vPacketCond.wait(lock, [this] {
                    return _vPacketQ.size() < MAX_V_PACKET || !_running.load();
                });
            }
            if (!_running.load())
                break;

            PacketPtr copy(av_packet_alloc());
            if (copy && av_packet_ref(copy.get(), packet.get()) >= 0)
            {
                {
                    std::lock_guard<std::mutex> lock(_vPacketMtx);
                    _vPacketQ.push_back(std::move(copy));
                }
                _vPacketCond.notify_all();
            }
        }
        else if (packet->stream_index == _audioIndex)
        {
            if (!_seek_requested.load())
                decode_audio_packet(packet);
        }
    }

    // 给视频解码线程放一个 EOF 标记（没有视频线程时不用放）
    if (_has_video)
    {
        std::unique_lock<std::mutex> lock(_vPacketMtx);
        _vPacketCond.wait(lock, [this] {
            return _vPacketQ.size() < MAX_V_PACKET || !_running.load();
        });
        _vPacketQ.push_back(nullptr);
    }
    _vPacketCond.notify_all();

    _running = false;
    _vPacketCond.notify_all();
    _vFrameCond.notify_all();
}

//  视频解码线程
void Player::video_decoder()
{
    FramePtr frame(av_frame_alloc());
    if (!frame) return;

    // 坏帧常常没有时间戳。若直接用 0，会被主循环当成"过期帧"丢掉，
    // 连续几个坏帧就等于画面断流。这里用上一帧的 pts 递推兜底。
    double last_pts = 0.0;

    // 队列满就等主线程消费（背压）。丢帧会让解码线程一路解到文件尾，画面变成快进
    auto push_frame = [this](double pts, FramePtr f) {
        std::unique_lock<std::mutex> lock(_vFrameMtx);
        _vFrameCond.wait(lock, [this] {
            return _vFrameQ.size() < MAX_V_FRAME || !_running.load();
        });
        if (!_running.load())
            return;
        _vFrameQ.emplace_back(pts, std::move(f));
        lock.unlock();
        _vFrameCond.notify_all();
    };

    auto drain_frames = [&](int expected_gen) {
        while (avcodec_receive_frame(_vCodecCtx.get(), frame.get()) == 0)
        {
            pauseWait();

            // 发生 seek，代际号不相等的数据全部丢弃
            if (_seek_generation.load() != expected_gen)
            {
                av_frame_unref(frame.get());
                continue;
            }

            double pts_sec = last_pts;
            if (frame->best_effort_timestamp != AV_NOPTS_VALUE)
                pts_sec = frame->best_effort_timestamp * _v_time_base;

            // 按标称帧率往后推一格，作为下一个"没有时间戳的帧"的时间
            const double frame_dur = (_vCodecCtx->framerate.num > 0)
                                   ? av_q2d(av_inv_q(_vCodecCtx->framerate))
                                   : 0.033;
            last_pts = pts_sec + frame_dur;

            // seek 后：跳转的 I 帧可能小于目标时间，这段帧要丢掉，避免旧画面闪一下
            double discard = _discard_until.load();
            if (discard > 0.0 && pts_sec + 1e-3 < discard)
            {
                av_frame_unref(frame.get());
                continue;
            }

            int ret = av_buffersrc_add_frame_flags(_src, frame.get(), AV_BUFFERSRC_FLAG_KEEP_REF);
            if (ret < 0)
            {
                printf("[filter] add_frame 失败: %d（检查 buffer 源的 pix_fmt 是否与解码输出一致）\n", ret);
                av_frame_unref(frame.get());
                continue;
            }

            // 滤镜可能 1 进 0 出，也可能 1 进 N 出，要一直取到 EAGAIN
            while (1)
            {
                FramePtr copy(av_frame_alloc());
                if (!copy) break;                    // 为空时再调 get_frame 会解引用 nullptr
                if (av_buffersink_get_frame(_sink, copy.get()) < 0) break;

                // pts 必须取滤镜输出帧的：滤镜可能改时间戳，1 进 N 出时也不能共用
                const double out_pts = (copy->pts != AV_NOPTS_VALUE)
                                     ? copy->pts * av_q2d(_sink_tb)
                                     : pts_sec;
                push_frame(out_pts, std::move(copy));
            }
            av_frame_unref(frame.get());
        }
    };

    int local_gen = _seek_generation.load();

    while (true)
    {
        pauseWait();

        PacketPtr packet;
        {
            std::unique_lock<std::mutex> packetLock(_vPacketMtx);
            _vPacketCond.wait(packetLock, [this] {
                return !_vPacketQ.empty() || !_running.load();
            });

            // 只能以"队列为空"作为退出条件，否则片尾会丢帧且不做 flush
            if (_vPacketQ.empty())
                break;
            packet = std::move(_vPacketQ.front());
            _vPacketQ.pop_front();
        }
        _vPacketCond.notify_all();

        // seek 后由本线程自己 flush 解码器（跨线程操作 AVCodecContext 不是线程安全的）
        const int gen_now = _seek_generation.load();
        if (gen_now != local_gen)
        {
            local_gen = gen_now;
            avcodec_flush_buffers(_vCodecCtx.get());

            // seek 后 pts 兜底从目标位置续接，别接着上一段的时间往后推
            last_pts = _discard_until.load();
        }

        if (!packet)
        {
            // EOF 标记：flush 解码器
            avcodec_send_packet(_vCodecCtx.get(), nullptr);
            drain_frames(gen_now);

            // 再冲一次滤镜，避免有延迟的滤镜丢片尾
            if (const int fr = av_buffersrc_add_frame_flags(_src, nullptr, 0); fr < 0)
                printf("[filter] 冲刷滤镜失败: %d\n", fr);

            for (;;)
            {
                FramePtr tail(av_frame_alloc());
                if (!tail) break;
                if (av_buffersink_get_frame(_sink, tail.get()) < 0) break;

                const double out_pts = (tail->pts != AV_NOPTS_VALUE)
                                     ? tail->pts * av_q2d(_sink_tb) : 0.0;
                push_frame(out_pts, std::move(tail));
            }
            break;
        }

        auto packetPtr = packet.get();
        int r = AVERROR(EAGAIN);
        for (int tries = 0; tries < 4; ++tries)
        {
            r = avcodec_send_packet(_vCodecCtx.get(), packetPtr);
            if (r != AVERROR(EAGAIN))
                break;

            // EAGAIN 不是错误，是"还没吃够，先收帧再重发"。
            // 丢掉一个 P 包，后面所有 P 帧都会参考错误数据，花屏会一直延续到下一个 I 帧。
            drain_frames(gen_now);
        }
        if (r < 0 && r != AVERROR_EOF && r != AVERROR(EAGAIN))
        {
            // 只打前几条：损坏的素材每帧都会失败，全打会把控制台刷爆
            static int err_cnt = 0;
            if (++err_cnt <= 3)
            {
                char errbuf[AV_ERROR_MAX_STRING_SIZE] = {0};
                av_strerror(r, errbuf, sizeof(errbuf));
                printf("[video] send_packet: %s (%d)\n", errbuf, r);
            }
            else if (err_cnt == 4)
            {
                printf("[video] 后续解码错误已静音（源文件该位置可能有损坏）\n");
            }
        }

        drain_frames(gen_now);
    }

    _vFrameCond.notify_all();
}

//  渲染
void Player::renderFrame(AVFrame* frame)
{
    int need = av_image_get_buffer_size(AV_PIX_FMT_YUV420P,
                                        _vCodecCtx->width,
                                        _vCodecCtx->height, 1);
    if (!_yuvBuffer || _yuvBufferSize < need)
    {
        _yuvBuffer.reset((uint8_t*)av_malloc(need));
        if (!_yuvBuffer)
        {
            printf("Could not allocate yuv buffer.\n");
            return;
        }
        _yuvBufferSize = need;
    }

    uint8_t* dst_data[4] = { nullptr };
    int dst_linesize[4] = { 0 };
    av_image_fill_arrays(dst_data, dst_linesize, _yuvBuffer.get(),
                         AV_PIX_FMT_YUV420P,
                         _vCodecCtx->width,
                         _vCodecCtx->height, 1);

    sws_scale(_imgConvertCtx.get(),
              frame->data, frame->linesize,
              0, _vCodecCtx->height,
              dst_data, dst_linesize);

    _sdlRenderer->Render(_yuvBuffer.get(), dst_linesize);
}

//  初始化
int Player::audioResamplerInit()
{
    AVChannelLayout out_layout;
    AVChannelLayout in_layout;
    av_channel_layout_default(&out_layout, _deviceFormat.channels);
    av_channel_layout_default(&in_layout, 2);

    if (_aCodecCtx->ch_layout.nb_channels > 0)
        av_channel_layout_copy(&in_layout, &_aCodecCtx->ch_layout);

    const AVSampleFormat out_fmt =
        (_deviceFormat.bytes_per_sample == 4) ? AV_SAMPLE_FMT_FLT : AV_SAMPLE_FMT_S16;

    SwrContext* raw = nullptr;
    int ret = swr_alloc_set_opts2(&raw,
        &out_layout, out_fmt, _deviceFormat.sample_rate,
        &in_layout, _aCodecCtx->sample_fmt, _aCodecCtx->sample_rate,
        0, nullptr);
    if (ret < 0)
        return err_info("分配重采样上下文失败", ret);

    // 先接管所有权，后续失败由 FFRef 析构兜底
    _audioConvertCtx.set(raw);
    if (swr_init(_audioConvertCtx.get()) < 0)
        return err_info("初始化重采样上下文失败", AVERROR(EINVAL));

    return 0;
}

int Player::initSDL()
{
    if(!_has_video) return 0;
    if (_sdl_inited)
        return 0;

    if (!_sdlRenderer || !_sdlRenderer->Init(_vCodecCtx->width, _vCodecCtx->height))
        return err_info("视频输出初始化失败", AVERROR(EINVAL));

    _sdl_inited = true;
    return 0;
}

int Player::ffmpeg_init()
{
    avformat_network_init();
    _net_inited = true;

    // 不能写 &_pFormatCtx.get()：get() 返回 prvalue，取地址不合法；
    // 即便放行，open 也只会写进那个临时指针，真正打开的上下文反而泄漏。
    AVFormatContext* fmtCtxTmp = nullptr;
    int ret = avformat_open_input(&fmtCtxTmp, _filePath.c_str(), nullptr, nullptr);
    if (ret < 0)
        return err_info("打开文件失败", ret);
    _pFormatCtx.set(fmtCtxTmp);

    ret = avformat_find_stream_info(_pFormatCtx.get(), nullptr);
    if (ret < 0)
        return err_info("查询流信息失败", ret);

    // 时长必须在 find_stream_info 之后取：在那之前 duration 通常还是 0，
    // 会导致进度条刻度为 0、seek 目标夹取失效（seek 到片尾就"卡死在最后一帧"）
    _duration.store(_pFormatCtx->duration > 0
              ? _pFormatCtx->duration / (double)AV_TIME_BASE
              : 0.0, std::memory_order_relaxed);

    _videoIndex = av_find_best_stream(_pFormatCtx.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    _audioIndex = av_find_best_stream(_pFormatCtx.get(), AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (_videoIndex == -1 && _audioIndex == -1)
        return err_info("文件中未找到任何流信息", AVERROR_STREAM_NOT_FOUND);
    _has_audio = (_audioIndex >= 0);
    _has_video = (_videoIndex >= 0);

    // 视频轨自己的时长可能比容器短。seek 超过这个点就只有声音没有画面，
    // 表现就是"画面停在最后一帧、音频还在走"，所以单独记下来做 seek 上界。
    _videoEnd = _duration.load(std::memory_order_relaxed);
    if (_has_video)          // 纯音频文件 _videoIndex == -1，绝不能访问 streams[-1]
    {
        AVStream* vStream = _pFormatCtx->streams[_videoIndex];
        if (vStream->duration != AV_NOPTS_VALUE && vStream->duration > 0)
        {
            const double st_start = (vStream->start_time != AV_NOPTS_VALUE)
                                  ? vStream->start_time * av_q2d(vStream->time_base)
                                  : 0.0;
            const double v_end = st_start + vStream->duration * av_q2d(vStream->time_base);
            if (v_end > 0.0 && v_end < _videoEnd)
                _videoEnd = v_end;
        }
    }

    // 有音频流才走音频分支；_audioIndex == -1 时绝不能访问 streams[-1]
    if(_has_video)
    {
        auto vPar = _pFormatCtx->streams[_videoIndex]->codecpar;
        auto vCodec = avcodec_find_decoder(vPar->codec_id);
        if (!vCodec)
            return err_info("未找到视频解码器", AVERROR_DECODER_NOT_FOUND);

        _vCodecCtx.set(avcodec_alloc_context3(vCodec));
        if (!_vCodecCtx.get())
            return err_info("视频解码器上下文分配失败", AVERROR(ENOMEM));
        if (avcodec_parameters_to_context(_vCodecCtx.get(), vPar) < 0)
            return err_info("视频参数转上下文失败", AVERROR(EINVAL));

        // 容错：遇到码流错误继续解，尽量输出带瑕疵的帧，而不是整包失败
        _vCodecCtx->err_recognition = AV_EF_IGNORE_ERR;

        if (avcodec_open2(_vCodecCtx.get(), vCodec, nullptr) < 0)
            return err_info("打开视频解码器失败", AVERROR(EINVAL));

        // 缓存视频流时间基：解码线程只读副本，不再碰 _pFormatCtx（seek 时会竞争）
        _v_time_base = av_q2d(_pFormatCtx->streams[_videoIndex]->time_base);

        // 滤镜链末尾固定输出 yuv420p，sws 的源格式也必须写 yuv420p：
        // 解码器给的可能是 yuvj420p，滤镜已压成 yuv420p，再按 yuvj420p 解释会二次拉伸
        _imgConvertCtx.set(sws_getContext(
            _vCodecCtx->width, _vCodecCtx->height, AV_PIX_FMT_YUV420P,
            _vCodecCtx->width, _vCodecCtx->height, AV_PIX_FMT_YUV420P,
            SWS_POINT, nullptr, nullptr, nullptr));
        if (!_imgConvertCtx.get())
            return err_info("创建像素格式转换上下文失败", AVERROR(ENOMEM));

        _graph.set(avfilter_graph_alloc());
        if (!_graph.get())
            return err_info("滤镜图分配失败", AVERROR(ENOMEM));

        // 入口必须给出完整参数，否则报 "Unspecified pixel format"
        char args[512];
        snprintf(args, sizeof(args),
                "video_size=%dx%d:pix_fmt=%d:time_base=%d/%d:pixel_aspect=%d/%d",
                _vCodecCtx->width, _vCodecCtx->height, (int)_vCodecCtx->pix_fmt,
                _pFormatCtx->streams[_videoIndex]->time_base.num,
                _pFormatCtx->streams[_videoIndex]->time_base.den,
                _vCodecCtx->sample_aspect_ratio.num ? _vCodecCtx->sample_aspect_ratio.num : 1,
                _vCodecCtx->sample_aspect_ratio.den ? _vCodecCtx->sample_aspect_ratio.den : 1);

        ret = avfilter_graph_create_filter(&_src, avfilter_get_by_name("buffer"),
                                        "in", args, nullptr, _graph.get());
        if (ret < 0)
            return err_info("创建 buffer 源失败", ret);

        ret = avfilter_graph_create_filter(&_sink, avfilter_get_by_name("buffersink"),
                                        "out", nullptr, nullptr, _graph.get());
        if (ret < 0)
            return err_info("创建 buffersink 失败", ret);

        // 滤镜串：Windows 路径的 C: 要过两层解析，所以写 4 个反斜杠 → 运行时 C\\:
        // 位置放左上角，避免和推流端烧在右下角的水印重叠
        const std::string filter_desc =
            "drawtext=fontfile=C\\\\:/Windows/Fonts/arial.ttf"
            ":text='PULL %{localtime\\:%X}'"
            ":x=20:y=20"
            ":fontsize=32:fontcolor=yellow:box=1:boxcolor=black@0.6"
            ",format=yuv420p";

        // FFmpeg 的固定写法（容易搞反）：inputs 里放 buffersink 叫 "out"，outputs 里放 buffer 叫 "in"
        _inputs.set(avfilter_inout_alloc());
        _outputs.set(avfilter_inout_alloc());
        if (!_inputs.get() || !_outputs.get())
            return err_info("滤镜出入口分配失败", AVERROR(ENOMEM));

        _outputs->name       = av_strdup("in");
        _outputs->filter_ctx = _src;
        _outputs->pad_idx    = 0;
        _outputs->next       = nullptr;

        _inputs->name       = av_strdup("out");
        _inputs->filter_ctx = _sink;
        _inputs->pad_idx    = 0;
        _inputs->next       = nullptr;

        ret = avfilter_graph_parse_ptr(_graph.get(), filter_desc.c_str(),
                                    _inputs.addr(), _outputs.addr(), nullptr);
        if (ret < 0)
            return err_info("解析滤镜图失败", ret);

        ret = avfilter_graph_config(_graph.get(), nullptr);
        if (ret < 0)
            return err_info("配置滤镜图失败", ret);

        _sink_tb = av_buffersink_get_time_base(_sink);
    }
    
    // 有音频流才会去初始化音频解码器
    if (_has_audio)
    {
        auto aPar = _pFormatCtx->streams[_audioIndex]->codecpar;
        auto aCodec = avcodec_find_decoder(aPar->codec_id);
        if (!aCodec)
            return err_info("未找到音频解码器", AVERROR_DECODER_NOT_FOUND);

        _aCodecCtx.set(avcodec_alloc_context3(aCodec));
        if (!_aCodecCtx.get())
            return err_info("音频解码器上下文分配失败", AVERROR(ENOMEM));
        if (avcodec_parameters_to_context(_aCodecCtx.get(), aPar) < 0)
            return err_info("音频参数转上下文失败", AVERROR(EINVAL));

        // 同样开启坏码流容错
        _aCodecCtx->err_recognition = AV_EF_IGNORE_ERR;

        if (avcodec_open2(_aCodecCtx.get(), aCodec, nullptr) < 0)
            return err_info("打开音频解码器失败", AVERROR(EINVAL));

        _a_time_base = av_q2d(_pFormatCtx->streams[_audioIndex]->time_base);

        // 音频流起始时间，作为时钟初始基准（媒体信息，留在 Player 侧）
        double audio_start = 0.0;
        AVStream* aStream = _pFormatCtx->streams[_audioIndex];
        if (aStream->start_time != AV_NOPTS_VALUE)
            audio_start = aStream->start_time * av_q2d(aStream->time_base);
        _clock_base_us.store((int64_t)(audio_start * 1e6));
    }
    else
    {
        std::cout << "未找到音频流，以纯视频模式播放（墙钟同步）" << '\n';
    }
    if(!_has_video && _has_audio) std::cout << "纯音频不创建窗口" << '\n';

    return 0;
}

//  事件
bool Player::pumpEvents()
{
    while (!_signalQ.empty())
    {
        PlayerCommandArgs cmd;
        {
            std::lock_guard<std::mutex> lk(_signalMtx);
            if (_signalQ.empty()) break;
            cmd = _signalQ.front();
            _signalQ.pop_front();
        }

        switch (cmd.id)
        {
        case PlayerCommand::Play:         requestPlay();  break;
        case PlayerCommand::Pause:        requestPause(); break;
        case PlayerCommand::TogglePause:  togglePause();  break;
        case PlayerCommand::SeekTo:
            requestSeekTo(cmd.arg);
            break;
        case PlayerCommand::SeekRelative:
            if (cmd.arg != 0.0)
                requestSeekRelative(cmd.arg);
            break;
        case PlayerCommand::Stop:
            _running = false;              // 让主循环立刻收尾
            return false;
        case PlayerCommand::SetVolume:
        {
            // 夹到 [0,1]：>1 会放大并削波，<0 会相位翻转
            double v = cmd.arg < 0.0 ? 0.0 : (cmd.arg > 1.0 ? 1.0 : cmd.arg);
            _volume.store((float)v);
            break;
        }
        default: break;
        }
    }
    return true;
}

void Player::requestPause()
{
    if (_paused.load())
        return;                             // 已经暂停

    _sdlAudio->Pause(true);

    // 纯视频：把当前时刻冻结进基准，暂停期间时钟停在原地
    if (!_has_audio.load())
        _wall_base_us.store((int64_t)(computeWallClock() * 1e6));

    std::lock_guard<std::mutex> lk(_pauseMtx);
    _paused.store(true);
}

void Player::requestPlay()
{
    if (!_paused.load())
        return;                             // 本来就在播

    // 纯视频：先把计时起点改到"现在"，再解除暂停
    if (!_has_audio.load())
        _wall_epoch_ticks.store(SDL_GetTicks());

    {
        std::lock_guard<std::mutex> lk(_pauseMtx);
        _paused.store(false);
    }
    _pauseCond.notify_all();
    _sdlAudio->Pause(false);
}

void Player::togglePause()
{
    // 原来是"无条件解除暂停"，所以 TogglePause 在播放中等于没反应
    if (_paused.load())
        requestPlay();
    else
        requestPause();
}

void Player::requestSeekTo(double target_sec)
{
    if (target_sec < 0.0) target_sec = 0.0;

    // 上界取"视频轨结束时间"而不是容器时长：
    // 超过视频轨结尾的区域只有音频，seek 过去就是"有声无画"
    const double upper = _videoEnd > 0.0 ? _videoEnd : _duration.load(std::memory_order_relaxed);
    if (upper > 0.0 && target_sec > upper - 0.2)
        target_sec = upper - 0.2;

    {
        std::lock_guard<std::mutex> lk(_seekMtx);
        _seekReq.target   = target_sec;
        _seekReq.relative = false;
    }
    _seek_requested.store(true);
}

void Player::requestSeekRelative(double delta_sec)
{
    {
        std::lock_guard<std::mutex> lk(_seekMtx);
        _seekReq.target   = delta_sec;
        _seekReq.relative = true;
    }
    _seek_requested.store(true);
}

//  主循环
int Player::run(std::string file_path)
{
    if(file_path.empty()) return -1;
    else _filePath = file_path;

    if (!_pFormatCtx.get())
    {
        int ret = ffmpeg_init();
        if (ret < 0)
            return ret;
    }
    if (initSDL() < 0)
        return -1;

    // 初始化完成、即将开始播放前通知媒体信息（时长此时才有效）
    if (media_ready_cb)
    {
        MediaInfo info;
        info.duration  = _duration.load(std::memory_order_relaxed);
        info.has_audio = _has_audio.load();
        info.has_video = _has_video.load();
        if (_vCodecCtx.get())
        {
            info.width  = _vCodecCtx->width;
            info.height = _vCodecCtx->height;
        }
        media_ready_cb(info);
    }

    // 纯视频：没有音频时钟可用，从 0 秒开始以此刻为墙钟起点
    if (!_has_audio.load())
    {
        _wall_base_us.store(0);
        _wall_epoch_ticks.store(SDL_GetTicks());
        _wall_started.store(true);
    }

    // _videoEnabled = _has_video.load();     // 解复用据此决定是否往视频包队列推包

    _demuxThread = std::thread(&Player::decoder_distribute, this);
    if (_has_video)
        _videoThread = std::thread(&Player::video_decoder, this);

    double last_clock = 0.0;
    int    last_generation = _seek_generation.load();

    while (true)
    {
        if (!pumpEvents())
        {
            _running = false;
            break;
        }

        if (_paused.load())
        {
            SDL_Delay(10);
            continue;
        }

        // 时钟还没就绪时先别出帧，否则开头会按解码速度快进
        if (!clockReady())
        {
            // 这里也要处理命令队列，否则音频初始化失败时 Stop 永远收不到，析构时 join 会卡死
            if (!pumpEvents())
            {
                _running = false;
                break;
            }
            if (!_running)
                break;
            SDL_Delay(1);
            continue;
        }

        // seek 后基准变了，必须重置单调保护，否则向后跳转会被 last_clock 挡住
        int gen = _seek_generation.load();
        if (gen != last_generation)
        {
            last_generation = gen;
            last_clock = 0.0;
        }

        double clock = computeClock();
        if (clock < last_clock)
            clock = last_clock;
        last_clock = clock;
        _pubPosition.store(clock, std::memory_order_relaxed);

        // 数据读完（_running == false）时不再受时钟约束：音频可能比视频短
        bool eos = !_running;

        // seek 后音频队列刚清空，时钟会冻结在 target 上，此时放行出帧让画面立刻恢复
        const double discard     = _discard_until.load();
        const bool   catching_up = (discard > 0.0 && clock < discard + 0.05);

        // 已经播过 seek 目标，丢弃阈值就该解除。
        // 否则一旦目标后面没有帧（seek 到片尾、关键帧过远），解码线程会永久丢帧，画面卡死。
        if (discard > 0.0 && !catching_up)
            _discard_until.store(0.0);

        FramePtr frame;
        {
            std::unique_lock<std::mutex> lock(_vFrameMtx);

            // 带超时的等待：万一解码线程把帧全丢了（seek 目标不可达、关键帧过远），
            // 主线程不能在这里永久阻塞，否则表现就是"音频还在走、画面卡死"。
            // 超时后主动解除丢弃阈值，让后续帧能重新进来。
            if (!_vFrameCond.wait_for(lock, std::chrono::milliseconds(100), [this] {
                    return !_vFrameQ.empty() || !_running.load();
                }))
            {
                lock.unlock();

                if (_discard_until.load() > 0.0)
                {
                    printf("[stall] 无新帧 discard=%.2f\n", _discard_until.load());
                    fflush(stdout);
                    _discard_until.store(0.0);
                }

                // 连续 2 秒都没有新帧，说明解复用/解码管线是真的卡住了，
                // 不只是"丢弃阈值没解除"。重新定位到当前位置，
                // 让队列、解码器、滤镜一起复位一次。
                if (++_stallTicks >= 20)
                {
                    _stallTicks = 0;

                    size_t pending_packets = 0;
                    {
                        std::lock_guard<std::mutex> plk(_vPacketMtx);
                        pending_packets = _vPacketQ.size();
                    }

                    printf("[stall] 连续 2s 无新帧 clock=%.2f pktQ=%zu\n",
                           clock, pending_packets);
                    fflush(stdout);

                    const double upper = _videoEnd > 0.0 ? _videoEnd : _duration.load(std::memory_order_relaxed);
                    if (_stallRecoveries < 5 && upper > 0.0 && clock < upper - 1.0)
                    {
                        ++_stallRecoveries;
                        requestSeekTo(clock);          // 重新定位自愈
                    }
                }
                continue;
            }

            _stallTicks = 0;          // 有帧了，清零

            if (_vFrameQ.empty())
                break;

            // 落后太多就丢帧追赶，但至少保留最新一帧；追赶阶段不丢
            if (!catching_up)
            {
                while (_vFrameQ.size() > 1 && _vFrameQ[1].first <= clock - 0.05)
                    _vFrameQ.pop_front();
            }

            // 还没到显示时间就把帧留在队列里，提前 pop 会让画面停住
            if (!eos && !catching_up && _vFrameQ.front().first > clock + 0.005)
            {
                lock.unlock();
                SDL_Delay(1);
                continue;
            }

            frame = std::move(_vFrameQ.front().second);
            _vFrameQ.pop_front();
        }
        _vFrameCond.notify_all();
        if (clock_cb) clock_cb(clock);

        // 临时测试钩子：播到 10 秒时跳到 seek_cb 返回的绝对位置（验证完可整段删除）
        // 注意这里是"跳到"而不是"前进"，且只用 >= 触发一次
        if (seek_cb && !_seek_cb_fired && clock >= 10.0)
        {
            _seek_cb_fired = true;
            requestSeekTo(seek_cb());
        }

        renderFrame(frame.get());
    }

    // 先让两个线程结束，再释放资源
    _running = false;

    // 唤醒可能阻塞在 Push 里的解复用线程
    _sdlAudio->Stop();

    {
        std::lock_guard<std::mutex> lk(_vPacketMtx);
        _running.store(false);
    }
    _vPacketCond.notify_all();

    {
        std::lock_guard<std::mutex> lk(_vFrameMtx);
        _running.store(false);
    }
    _vFrameCond.notify_all();

    {
        std::lock_guard<std::mutex> lk(_pauseMtx);
        _running.store(false);
    }
    _pauseCond.notify_all();

    if (_demuxThread.joinable())
        _demuxThread.join();
    if (_videoThread.joinable())
        _videoThread.join();

    if (_has_audio.load())
        _sdlAudio->Close();

    _vFrameQ.clear();
    _vPacketQ.clear();

    return 0;
}

int Player::audio_run()
{
    if (!_pFormatCtx.get())
    {
        const int ret = ffmpeg_init();      // 里面已放开"必须有视频"的限制
        if (ret < 0)
            return ret;
    }

    if (!_has_audio.load())
        return err_info("没有音频流，无法纯音频播放", AVERROR_STREAM_NOT_FOUND);

    if (media_ready_cb)
    {
        MediaInfo info;
        info.duration  = _duration.load(std::memory_order_relaxed);
        info.has_audio = _has_audio.load();
        info.has_video = _has_video.load();
        if (_vCodecCtx.get())
        {
            info.width  = _vCodecCtx->width;
            info.height = _vCodecCtx->height;
        }
        media_ready_cb(info);
    }

    // _videoEnabled = false;              // 关键：解复用据此丢弃视频包，不建窗口也不起视频线程

    _demuxThread = std::thread(&Player::decoder_distribute, this);

    while (true)
    {
        if (!pumpEvents())                  // 复用同一个命令泵，seek 在里面被拦掉
        {
            _running = false;
            break;
        }

        if (!_paused.load() && _audioOutputReady.load())
            _pubPosition.store(computeClock(), std::memory_order_relaxed);

        // 读完 + 播放缓冲排空 → 正常结束（少了第二个条件会切掉最后 200ms）
        if (!_running.load() && _sdlAudio->BufferedBytes() == 0)
            break;

        SDL_Delay(10);
    }

    // ---- 收尾：和 run() 尾部保持一致 ----
    _running = false;
    _sdlAudio->Stop();

    {
        std::lock_guard<std::mutex> lk(_vPacketMtx);
        _running.store(false);
    }
    _vPacketCond.notify_all();

    {
        std::lock_guard<std::mutex> lk(_pauseMtx);
        _running.store(false);
    }
    _pauseCond.notify_all();

    if (_demuxThread.joinable())
        _demuxThread.join();

    _sdlAudio->Close();
    return 0;
}

/*
    SDL事件处理
    // while (SDL_PollEvent(&_event))
    // {
    //     if (_event.type == SDL_QUIT)
    //         return false;
    //     if (_event.type != SDL_KEYDOWN)
    //         continue;

    //     switch (_event.key.keysym.sym)
    //     {
    //     case SDLK_ESCAPE:
    //         return false;
    //     case SDLK_LEFT:
    //         _seek_delta_sec.fetch_add(-3);
    //         _seek_requested.store(true);
    //         break;
    //     case SDLK_RIGHT:
    //         _seek_delta_sec.fetch_add(+3);
    //         _seek_requested.store(true);
    //         break;
    //     case SDLK_SPACE:
    //         if (_paused.load())
    //         {
    //             // 纯视频：先把计时起点改到"现在"，再解除暂停
    //             if (!_has_audio.load())
    //                 _wall_epoch_ticks.store(SDL_GetTicks());

    //             {
    //                 std::lock_guard<std::mutex> lk(_pauseMtx);
    //                 _paused.store(false);
    //             }
    //             _pauseCond.notify_all();
    //             _sdlAudio->Pause(false);
    //         }
    //         else
    //         {
    //             _sdlAudio->Pause(true);

    //             // 纯视频：把当前时刻冻结进基准，暂停期间时钟停在原地
    //             if (!_has_audio.load())
    //                 _wall_base_us.store((int64_t)(computeWallClock() * 1e6));

    //             std::lock_guard<std::mutex> lk(_pauseMtx);
    //             _paused.store(true);
    //         }
    //         break;
    //     default:
    //         break;
    //     }
    // }

*/