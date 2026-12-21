#pragma once

class IVideoRenderer {
public:
    virtual ~IVideoRenderer() = default;
    virtual bool Init(int width, int height) = 0;
    virtual void Render(unsigned char* data, int linesize[]) = 0;
    // virtual void PollEvents() = 0; // 接收关闭、ESC 等事件
};