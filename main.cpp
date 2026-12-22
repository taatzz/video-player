#include <QApplication>
#include <QDebug>
#include <SDL.h>
#include "mainwindow.h"

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);

    // SDL 子系统统一在 QApplication 之后初始化、退出前统一关闭：
    // VIDEO 供 SDLRenderer 绑定 Qt 控件窗口，AUDIO 供 SDLaudio，
    // TIMER 供 Player 内部的 SDL_GetTicks / SDL_Delay 使用。
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER) != 0) {
        qCritical("SDL 初始化失败: %s", SDL_GetError());
        return -1;
    }

    MainWindow w;
    w.show();

    const int ret = a.exec();
    SDL_Quit();
    return ret;
}
