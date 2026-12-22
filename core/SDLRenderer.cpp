#include "SDLRenderer.h"

#include <cstdio>
#include <iostream>

SDLRenderer::SDLRenderer(void* nativeWindow)
    : _nativeWindow(nativeWindow)
{
}

SDLRenderer::~SDLRenderer()
{
    // 只释放本对象创建的资源；SDL 子系统统一由 main 中的 SDL_Init / SDL_Quit 管理，
    // 避免在这里 SDL_Quit 把 SDLaudio 还在用的音频子系统一起关掉。
    _texture.reset();
    _renderer.reset();
    _window.reset();
}

bool SDLRenderer::Init(int width, int height)
{
    // Qt 控件绑定模式下视频子系统可能已由 main 初始化，这里做兜底
    if (!SDL_WasInit(SDL_INIT_VIDEO) && SDL_InitSubSystem(SDL_INIT_VIDEO) != 0)
        return err_info("SDL video 初始化失败", AVERROR(EINVAL));

    // 纹理必须是视频原始尺寸，它要装下解码后的完整一帧
    const int video_w = width;
    const int video_h = height;

    if (_nativeWindow)
    {
        // 绑定到 Qt 控件的 HWND：窗口位置、尺寸、销毁全部由 Qt 管理，
        // SDL_DestroyWindow 对这类外部窗口只解绑、不会销毁 Qt 的 HWND。
        _window.reset(SDL_CreateWindowFrom(_nativeWindow));
        if (!_window)
            return err_info("绑定 Qt 原生窗口失败", AVERROR(EINVAL));

        printf("[SDL] 已绑定 Qt 控件窗口，视频 %dx%d\n", video_w, video_h);
        fflush(stdout);
    }
    else
    {
        // 独立窗口 fallback：4K 视频按桌面 90% 等比缩放，避免撑出屏幕
        int win_w = video_w;
        int win_h = video_h;

        SDL_DisplayMode dm;
        if (SDL_GetDesktopDisplayMode(0, &dm) == 0 && dm.w > 0 && dm.h > 0)
        {
            const int max_w = (int)(dm.w * 0.9);
            const int max_h = (int)(dm.h * 0.9);

            if (win_w > max_w || win_h > max_h)
            {
                const double scale_w = (double)max_w / win_w;
                const double scale_h = (double)max_h / win_h;
                const double scale   = (scale_w < scale_h) ? scale_w : scale_h;

                win_w = (int)(win_w * scale);
                win_h = (int)(win_h * scale);

                if (win_w < 320) win_w = 320;
                if (win_h < 180) win_h = 180;
            }
        }

        _window.reset(SDL_CreateWindow(
            "multithread FFmpeg Player SDL2 texture",
            SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
            win_w, win_h,
            SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE));
        if (!_window)
            return err_info("创建窗口失败", AVERROR(EINVAL));

        printf("[SDL] 视频 %dx%d，窗口 %dx%d\n", video_w, video_h, win_w, win_h);
        fflush(stdout);
    }

    // 优先硬件渲染，失败退化软件渲染（部分环境下 D3D 无法在外部 HWND 上初始化）
    _renderer.reset(SDL_CreateRenderer(_window.get(), -1, SDL_RENDERER_ACCELERATED));
    if (!_renderer)
        _renderer.reset(SDL_CreateRenderer(_window.get(), -1, SDL_RENDERER_SOFTWARE));
    if (!_renderer)
        return err_info("创建渲染器失败", AVERROR(EINVAL));

    SDL_SetRenderDrawColor(_renderer.get(), 0, 0, 0, 255);

    // 逻辑坐标系设成视频尺寸，RenderCopy 会自动等比铺满并留黑边
    SDL_RenderSetLogicalSize(_renderer.get(), video_w, video_h);

    _texture.reset(SDL_CreateTexture(
        _renderer.get(),
        SDL_PIXELFORMAT_IYUV,
        SDL_TEXTUREACCESS_STREAMING,
        video_w, video_h));
    if (!_texture)
        return err_info("创建纹理失败", AVERROR(EINVAL));

    return true;
}

void SDLRenderer::RequestResize(int width, int height)
{
    // 先写高再写宽，Render() 里先读宽（exchange 清零）再读高，避免读到半更新状态
    _pendingHeight.store(height, std::memory_order_relaxed);
    _pendingWidth.store(width, std::memory_order_relaxed);
}

void SDLRenderer::Render(unsigned char* data, int linesize[])
{
    // 在渲染线程内应用 Qt 控件的最新尺寸，保证所有 SDL 窗口调用都在同一线程
    const int pending_w = _pendingWidth.exchange(0, std::memory_order_relaxed);
    if (pending_w > 0 && _window)
    {
        const int pending_h = _pendingHeight.load(std::memory_order_relaxed);
        if (pending_h > 0)
            SDL_SetWindowSize(_window.get(), pending_w, pending_h);
    }

    auto tex = _texture.get();
    auto ren = _renderer.get();
    if (!tex || !ren)
        return;

    SDL_UpdateTexture(tex, nullptr, data, linesize[0]);
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, tex, nullptr, nullptr);
    SDL_RenderPresent(ren);
}

bool SDLRenderer::err_info(const std::string& what, int errnum)
{
    char errbuf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(errnum, errbuf, sizeof(errbuf));
    std::cerr << "Error: " << what << " - " << errbuf << std::endl;

    return false;
}
