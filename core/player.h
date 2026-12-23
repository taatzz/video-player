#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <functional>

#include "common.hpp"
#include "IAudioOutput.h"
#include "IVideoRenderer.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/imgutils.h>
#include <libavutil/mem.h>
#include <libavutil/time.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

struct PlaybackProgress
{
    double position = 0.0;   // 秒，当前播放位置
    double duration = 0.0;   // 秒，0 表示未知（留给以后的直播源）
    bool   paused   = false;
    bool   eos      = false;
    // int    error    = 0;     // AVERROR，0 正常
};

// 媒体初始化完成后可获取的基本信息（时长等只有 ffmpeg_init 成功后才有效）
struct MediaInfo
{
    double duration  = 0.0;  // 秒，0 表示未知
    int    width     = 0;
    int    height    = 0;
    bool   has_audio = false;
    bool   has_video = false;
};

enum class PlayerCommand
{
    Play,
    Pause,
    TogglePause,
    Stop,
    SeekTo,          // arg = 目标秒
    SeekRelative,    // arg = ±秒
    SetVolume,       // arg = 0.0 ~ 1.0
};

struct PlayerCommandArgs
{
    PlayerCommand id;
    double        arg = 0.0;
};

// sws_freeContext 的参数是 SwsContext*（不是 **），不能直接给 FFRef
struct SwsRelease {
    static void release(SwsContext** p) { if (*p) { sws_freeContext(*p); *p = nullptr; } }
};

class Player
{
public:
    explicit Player();
    ~Player();

    Player(const Player&)            = delete;
    Player& operator=(const Player&) = delete;

    // 注入输出端（不注入就用默认的 SDL 实现）
    void SetVideoOutput(std::unique_ptr<IVideoRenderer> out);
    void SetAudioOutput(std::unique_ptr<IAudioOutput> out);
    void SetClockCallback(std::function<void(double)> clock_cb);
    void SetSeekTimeCallback(std::function<int()> seek_cb);
    // 媒体初始化完成后回调（在播放线程触发，UI 侧需自行切回 GUI 线程）
    void SetMediaReadyCallback(std::function<void(const MediaInfo&)> ready_cb);

    void GetProgress(PlaybackProgress* out) const;
    void Post(PlayerCommand id, double arg = 0.0);

    // 初始化 + 播放，0 成功、负数失败
    int run(std::string file_path);
    int audio_run();
    double get_duration() const { return _duration.load(); }

private:
    // 线程
    void decoder_distribute();   // 解复用：音频直接解码入队，视频包入 _vPacketQ
    void video_decoder();        // 视频：包 -> 解码 -> 滤镜 -> 帧入 _vFrameQ

    int  ffmpeg_init();
    int  initSDL();
    int  audioResamplerInit();   // 按设备实际格式建 Swr
    int  err_info(const std::string what, int errnum);

    void doSeek(double target_sec);
    void volumeAdjust(uint8_t* data, size_t bytes, const AudioFormat& fmt,
                      float from, float to);
    void pauseWait();
    void renderFrame(AVFrame* frame);
    bool pumpEvents();
    void requestPause();
    void requestPlay();
    void togglePause();
    void requestSeekTo(double target_sec);
    void requestSeekRelative(double delta_sec);

    // 时钟：有音频用音频时钟，纯视频用墙钟
    double computeAudioClock();
    double computeWallClock();
    double computeClock();
    bool   clockReady();

private:
    // ffmpeg
    FFRef<AVFormatContext, avformat_close_input> _pFormatCtx;
    FFRef<AVCodecContext, avcodec_free_context> _aCodecCtx;
    FFRef<AVCodecContext, avcodec_free_context> _vCodecCtx;

    FFRef<SwsContext, SwsRelease::release> _imgConvertCtx;
    FFRef<SwrContext, swr_free> _audioConvertCtx;   // 重采样留在 Player 侧

    int _videoIndex = -1;
    int _audioIndex = -1;
    double _v_time_base = 0.0;
    double _a_time_base = 0.0;

    // 滤镜
    FFRef<AVFilterGraph, avfilter_graph_free> _graph;
    AVFilterContext* _src = nullptr;      // 归 _graph
    AVFilterContext* _sink = nullptr;     // 归 _graph
    FFRef<AVFilterInOut, avfilter_inout_free> _inputs;
    FFRef<AVFilterInOut, avfilter_inout_free> _outputs;
    AVRational _sink_tb = { 1, 1 };

    // 输出端
    std::unique_ptr<IVideoRenderer> _sdlRenderer;
    std::unique_ptr<IAudioOutput>   _sdlAudio;
    bool _sdl_inited = false;

    AudioFormat       _deviceFormat;              // 设备实际参数（Open 之后有效）
    std::atomic<bool> _audioOutputReady{false};

    // 时钟基准：clock = base + (consumed - consumed_at_seek) / bytes_per_sec - latency
    std::atomic<uint64_t> _audio_consumed_at_seek{0};
    std::atomic<int64_t>  _clock_base_us{0};

    // seek 请求由主线程发出，只有解复用线程能执行
    // target 和 relative 必须一起读写：分成两个原子量时，
    // 连续两条指令可能被拼成"上一条的数值 + 下一条的模式"，跳到完全错误的位置
    struct SeekRequest
    {
        double target   = 0.0;
        bool   relative = false;
    };
    std::mutex        _seekMtx;
    SeekRequest       _seekReq;
    std::atomic<bool> _seek_requested{false};
    bool _seek_cb_fired = false;      // 仅测试钩子用，主线程独占
    std::atomic<float> _volume{1.0f};      // 目标音量（UI 线程写）
    float _currentVolume = 1.0f;           // 上一块用的音量（只由解复用线程读写）

    std::atomic<bool> _paused{false};
    std::mutex        _pauseMtx;
    std::condition_variable _pauseCond;

    // 纯视频模式的墙钟
    std::atomic<bool>     _has_audio{false};
    std::atomic<bool>     _has_video{false};
    // std::atomic<bool>     _videoEnabled{false};   // 本次播放是否启用视频（解复用据此丢视频包）
    std::atomic<int64_t>  _wall_base_us{0};
    std::atomic<uint32_t> _wall_epoch_ticks{0};
    std::atomic<bool>     _wall_started{false};

    // 代际号作废队列里取出的旧数据；discard_until 丢弃关键帧到目标之间的帧
    std::atomic<int>    _seek_generation{0};
    std::atomic<double> _discard_until{0.0};

    BufferPtr _yuvBuffer;
    std::atomic<double> _duration{0.0};  // 容器时长（初始化线程写，UI 线程可读）
    double    _videoEnd = 0.0;           // 视频流实际结束时间（可能比 _duration 短）
    std::atomic<double> _pubPosition{0.0};
    int       _stallTicks = 0;           // 连续无帧的 100ms 计数（主线程独占）
    int       _stallRecoveries = 0;      // 已尝试自愈的次数
    int       _yuvBufferSize = 0;

    std::deque<PacketPtr>                   _vPacketQ;
    std::deque<std::pair<double, FramePtr>> _vFrameQ;
    std::deque<PlayerCommandArgs> _signalQ;
    std::mutex _signalMtx;

    std::atomic<bool> _running{true};
    std::mutex        _vPacketMtx, _vFrameMtx;
    std::condition_variable _vPacketCond, _vFrameCond;
    std::thread       _demuxThread, _videoThread;

    SDL_Event _event{};

    bool _net_inited = false;

    // file
    std::string _filePath;

    // clock call baclk
    std::function<void(double)> clock_cb;
    std::function<int()> seek_cb;
    std::function<void(const MediaInfo&)> media_ready_cb;
};
