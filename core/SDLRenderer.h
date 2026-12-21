#pragma once

#include "IVideoRenderer.h"
#include "common.hpp"

#include <string>

class SDLRenderer : public IVideoRenderer
{
    std::unique_ptr<SDL_Window,   SDLWindowDeleter>  _window;
    std::unique_ptr<SDL_Renderer, SDLRenderDeleter>  _renderer;
    std::unique_ptr<SDL_Texture,  SDLTextureDeleter> _texture;
    SDL_Event _event{};

    bool _sdl_inited = false;
    bool _net_inited = false;
    // int _width, _height;
public:
    SDLRenderer() = default;
    SDLRenderer(int, int);
    ~SDLRenderer();
    bool Init(int width, int height) override;
    void Render(unsigned char* data, int linesize[]) override;
    // void PollEvents() override;

private:
    bool err_info(const std::string& what, int errnum);
};