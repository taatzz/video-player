#include "SDLRenderer.h"
#include <iostream>

// SDLRenderer::SDLRenderer(int w, int h)
// {
//     _sdl_inited = false;
//     _net_inited = false;
//     Init(w, h);
// }

SDLRenderer::~SDLRenderer()
{
    _texture.reset();
    _renderer.reset();
    _window.reset();
    if (_sdl_inited) { SDL_Quit(); _sdl_inited = false; }
}

bool SDLRenderer::Init(int width, int height)
{
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER | SDL_INIT_AUDIO) != 0)
        return err_info("SDL 初始化失败", AVERROR(EINVAL));
    _sdl_inited = true;

    // 纹理必须是视频原始尺寸，它要装下解码后的完整一帧
    const int video_w = width;
    const int video_h = height;

    // 窗口不能直接用视频尺寸：4K 在 1080p 屏上会撑出屏幕，按桌面 90% 等比缩放
    int win_w = video_w;
    int win_h = video_h;

    SDL_DisplayMode dm;
    if (SDL_GetDesktopDisplayMode(0, &dm) == 0 && dm.w > 0 && dm.h > 0)
    {
        const int max_w = (int)(dm.w * 0.9);
        const int max_h = (int)(dm.h * 0.9);

        if (win_w > max_w || win_h > max_h)
        {
            // 取更受限的一边，保证不变形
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

    _renderer.reset(SDL_CreateRenderer(_window.get(), -1, SDL_RENDERER_ACCELERATED));
    if (!_renderer)
        return err_info("创建渲染器失败", AVERROR(EINVAL));

    // 逻辑坐标系设成视频尺寸，RenderCopy 会自动等比铺满并留黑边
    SDL_RenderSetLogicalSize(_renderer.get(), video_w, video_h);

    _texture.reset(SDL_CreateTexture(
        _renderer.get(),
        SDL_PIXELFORMAT_IYUV,
        SDL_TEXTUREACCESS_STREAMING,
        video_w, video_h));
    if (!_texture)
        return err_info("创建纹理失败", AVERROR(EINVAL));

    printf("[SDL] 视频 %dx%d，窗口 %dx%d（逻辑尺寸 %dx%d，等比缩放不留变形）\n",
           video_w, video_h, win_w, win_h, video_w, video_h);
    fflush(stdout);

    return true;
}

void SDLRenderer::Render(unsigned char* data, int linesize[])
{
    auto tex = _texture.get();
    auto ren = _renderer.get();
    SDL_UpdateTexture(tex, nullptr, data, linesize[0]);
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, tex, nullptr, nullptr);
    SDL_RenderPresent(ren);
}

// void SDLRenderer::PollEvents()
// {
    
// }

bool SDLRenderer::err_info(const std::string& what, int errnum)
{
    char errbuf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(errnum, errbuf, sizeof(errbuf));
    std::cerr << "Error: " << what << " - " << errbuf << std::endl;

    return false;
}

