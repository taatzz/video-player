#pragma once

#include "IVideoRenderer.h"
#include "common.hpp"

#include <atomic>
#include <string>

class SDLRenderer : public IVideoRenderer
{
    std::unique_ptr<SDL_Window,   SDLWindowDeleter>  _window;
    std::unique_ptr<SDL_Renderer, SDLRenderDeleter>  _renderer;
    std::unique_ptr<SDL_Texture,  SDLTextureDeleter> _texture;

    // 非空时把 SDL 绑定到该外部原生窗口（如 Qt 控件的 HWND）；
    // 为空时退回 SDL 自己创建独立窗口的模式。
    void* _nativeWindow = nullptr;

    // Qt 控件尺寸变化时由其他线程写入，Render() 里在本线程应用到 SDL 窗口
    std::atomic<int> _pendingWidth{0};
    std::atomic<int> _pendingHeight{0};

public:
    explicit SDLRenderer(void* nativeWindow = nullptr);
    ~SDLRenderer() override;

    bool Init(int width, int height) override;
    void Render(unsigned char* data, int linesize[]) override;

    // 线程安全：请求把 SDL 窗口尺寸同步为 width x height（下一帧渲染时生效）
    void RequestResize(int width, int height);

private:
    bool err_info(const std::string& what, int errnum);
};
