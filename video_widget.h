#pragma once

#include <QWidget>

// 视频画布：提供原生窗口句柄给 SDLRenderer（SDL_CreateWindowFrom）绘制。
// 不使用 Qt 绘制，所有像素由 SDL 直接渲染到该控件的原生窗口上。
class VideoWidget : public QWidget
{
    Q_OBJECT

public:
    explicit VideoWidget(QWidget* parent = nullptr);

    // 交给 SDL_CreateWindowFrom 的原生窗口句柄（Windows 下为 HWND），必须在 GUI 线程调用
    void* nativeHandle();

signals:
    // 控件尺寸变化（供 SDL 同步窗口大小）
    void sizeChanged(int width, int height);
    // 视频区域被左键单击（用于播放/暂停切换）
    void clicked();

protected:
    QPaintEngine* paintEngine() const override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
};
