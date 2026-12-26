#include "video_widget.h"

#include <QMouseEvent>
#include <QResizeEvent>

VideoWidget::VideoWidget(QWidget* parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_NativeWindow);      // 必须有独立原生窗口（HWND），SDL 才能绑定
    setAttribute(Qt::WA_PaintOnScreen);     // 不走 Qt backing store
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_OpaquePaintEvent);  // 防止 Qt 擦背景造成闪烁
    setFocusPolicy(Qt::NoFocus);            // 焦点/按键留给主窗口
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMinimumSize(320, 180);
}

void* VideoWidget::nativeHandle()
{
    return reinterpret_cast<void*>(winId());
}

QPaintEngine* VideoWidget::paintEngine() const
{
    return nullptr;
}

void VideoWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    emit sizeChanged(event->size().width(), event->size().height());
}

void VideoWidget::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        emit clicked();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}
