#pragma once

#include <functional>
#include <memory>
#include <deque>
#include <mutex>
#include <condition_variable>
extern "C" {
#include <libavformat/avformat.h>
#include "SDL.h"
}

template <typename T, void (*Release)(T**)>
class FFRef
{
    T* p_ = nullptr;
public:
    FFRef() = default;
    // FFRef(T* p) : p_(p) {}
    ~FFRef() { if(p_) Release(&p_); }

    FFRef(const FFRef&) = delete;
    FFRef& operator=(const FFRef&) = delete;

    T* get() { return p_; }
    // 必须先判自赋值：set(x.get()) 这种写法如果直接"先释放再赋值"，
    // 会把已释放的指针存回去，析构时二次释放。
    void set(T* p) { if (p == p_) return; if(p_) Release(&p_); p_ = p; }
    T* operator->() { return p_; }
    T** addr() { return &p_; }
    T* release() { T* p = p_; p_ = nullptr; return p; }
};

struct OutputCtxRelease {
    static void release(AVFormatContext** p) {
        AVFormatContext* ctx = *p;
        if (!ctx) return;
        // if (ctx->pb) avio_closep(&ctx->pb);
        avformat_free_context(ctx);
        *p = nullptr;
    }
};

struct AVFrameDeleter   { void operator()(AVFrame* p)  const { if (p) av_frame_free(&p); } };
struct AVPacketDeleter  { void operator()(AVPacket* p) const { if (p) av_packet_free(&p); } };
struct AVBufferDeleter  { void operator()(uint8_t* p)  const { if (p) av_freep(&p); } };

struct SDLWindowDeleter  { void operator()(SDL_Window* p)   const { if (p) SDL_DestroyWindow(p); } };
struct SDLRenderDeleter  { void operator()(SDL_Renderer* p) const { if (p) SDL_DestroyRenderer(p); } };
struct SDLTextureDeleter { void operator()(SDL_Texture* p)  const { if (p) SDL_DestroyTexture(p); } };

using FramePtr  = std::unique_ptr<AVFrame,  AVFrameDeleter>;
using PacketPtr = std::unique_ptr<AVPacket, AVPacketDeleter>;
using BufferPtr = std::unique_ptr<uint8_t,  AVBufferDeleter>;
